#include <iostream>
#include <vector>
#include <chrono>
#include <random>
#include <numeric>
#include <seal/seal.h>
#include <execution>
#include "movie_loader.hpp"

using namespace std;
using namespace seal;

// ======================= 사용자 구조체 =======================
struct User {
    CKKSEncoder encoder;
    Encryptor encryptor;
    double scale;

    User(shared_ptr<SEALContext> context, const PublicKey& pk)
        : encoder(*context), encryptor(*context, pk), scale(pow(2.0, 40)) {
    }

    Ciphertext encrypt_vector_packed(const vector<vector<double>>& vecs) {
        vector<double> packed;
        size_t d = vecs[0].size();
        for (const auto& vec : vecs)
            packed.insert(packed.end(), vec.begin(), vec.end());

        if (packed.size() > encoder.slot_count()) {
            packed.resize(encoder.slot_count(), 0.0); // truncate or zero-pad
        }

        Plaintext pt;
        encoder.encode(packed, scale, pt);
        Ciphertext ct;
        encryptor.encrypt(pt, ct);
        return ct;
    }
};

// ======================= SP 구조체 =======================
struct SP {
    Evaluator evaluator;
    CKKSEncoder encoder;
    double scale;

    SP(shared_ptr<SEALContext> context)
        : evaluator(*context), encoder(*context), scale(pow(2.0, 40)) {
    }

    Ciphertext compute_batched_dot_products(const Ciphertext& enc_user_vec,
        const Ciphertext& enc_movies,
        size_t d,
        size_t num_movies,
        const RelinKeys& relin_keys,
        const GaloisKeys& galois_keys) {
        Ciphertext prod;
        evaluator.multiply(enc_user_vec, enc_movies, prod);
        evaluator.relinearize_inplace(prod, relin_keys);
        evaluator.rescale_to_next_inplace(prod);

        // 각 영화 벡터마다 d 차원 내적 수행
        for (size_t offset = 1; offset < d; offset *= 2) {
            Ciphertext rotated;
            evaluator.rotate_vector(prod, offset, galois_keys, rotated);
            evaluator.add_inplace(prod, rotated);
        }

        return prod; // 각 영화의 내적이 d 간격으로 슬롯에 저장됨
    }

    Ciphertext mask_ciphertext(const Ciphertext& ct, const SEALContext& context) {
        vector<double> mask(encoder.slot_count(), 0.0);
        random_device rd;
        mt19937 gen(rd());
        uniform_real_distribution<> dis(-5.0, 5.0);
        for (double& val : mask) val = dis(gen);

        Plaintext pt_mask;
        encoder.encode(mask, ct.scale(), pt_mask);
        evaluator.mod_switch_to_inplace(pt_mask, ct.parms_id());

        Ciphertext masked;
        evaluator.add_plain(ct, pt_mask, masked);
        return masked;
    }
};

// ======================= PSP 구조체 =======================
struct PSP {
    Decryptor decryptor;
    CKKSEncoder encoder;

    PSP(shared_ptr<SEALContext> context, const SecretKey& sk)
        : decryptor(*context, sk), encoder(*context) {
    }

    vector<double> decrypt_and_decode(const Ciphertext& ct) {
        Plaintext pt;
        decryptor.decrypt(ct, pt);
        vector<double> result;
        encoder.decode(pt, result);
        return result;
    }
};

// ======================= 추천 실행 함수 =======================
void run_recommendation(vector<Movie>& movies) {
    cout << "\n[🔒 Packed Batch Recommendation 실행 중...]\n";

    // 전체 실행 시간 측정을 위한 시간 시작 기록
    auto t1 = chrono::high_resolution_clock::now();

    // SEAL 암호화 환경 초기화
    // CKKS 방식의 암호화를 사용하기 위한 파라미터 객체 생성
    EncryptionParameters parms(scheme_type::ckks);
    // 폴리노미얼 차수 설정. slot 수는 대략 절반인 4196개.
    parms.set_poly_modulus_degree(8192);
    // 암호화 계수 모듈 설정. 레벨이 4단계이며, 각각의 bit 크기를 설정.
    parms.set_coeff_modulus(CoeffModulus::Create(8192, { 60, 40, 40, 60 }));
    // SEAL 연산에 필요한 컨텍스트를 생성.
    auto context = make_shared<SEALContext>(parms);

    // KEY 생성
    KeyGenerator keygen(*context);
    PublicKey pk;
    keygen.create_public_key(pk);
    SecretKey sk = keygen.secret_key();
    // 곱셈 후 재선형화를 위한 키.
    RelinKeys relin_keys;
    keygen.create_relin_keys(relin_keys);
    // 벡터 회전(Rotate) 연산을 위한 키.
    GaloisKeys galois_keys;
    keygen.create_galois_keys(galois_keys);

    // 객체 초기화
    User user(context, pk);
    SP sp(context);
    PSP psp(context, sk);

    size_t d = movies[0].v_dense.size();
    vector<vector<double>> movie_vecs; // 사용자 평점이 없는 영화들의 벡터들
    vector<size_t> indices; // 해당 영화의 원래 index
    vector<vector<double>> rated_vectors; // 사용자가 평점을 남긴 영화들의 벡터들

    // 모든 영화에 대해 사용자 평점 여부 확인
    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating > 0.0) {
            rated_vectors.push_back(movies[i].v_dense);
        }
        else {
            movie_vecs.push_back(movies[i].v_dense);
            indices.push_back(i);
        }
    }

    // 예외 처리
    if (rated_vectors.empty()) {
        cout << "[!] 사용자 평점이 없습니다.\n";
        return;
    }

    // 사용자 벡터들을 하나의 암호문에 패킹하여 암호화
    Ciphertext enc_user = user.encrypt_vector_packed(rated_vectors);
    // 평균을 계산하기 위한 1/N 스칼라 벡터 구성. 크기는 d x N(사용자 벡터 수)만큼
    vector<double> scalar(enc_user.parms_id() == context->first_parms_id() ? d : d * rated_vectors.size(), 1.0 / static_cast<double>(rated_vectors.size()));
    // 평문 스칼라 벡터를 CKKS encoding
    Plaintext pt_scalar;
    user.encoder.encode(scalar, user.scale, pt_scalar);

    // 암호화된 사용자 벡터와 스칼라 벡터를 곱하여 평균 벡터 암호문 생성
    Evaluator evaluator(*context);
    evaluator.mod_switch_to_inplace(pt_scalar, enc_user.parms_id());
    evaluator.multiply_plain_inplace(enc_user, pt_scalar);
    evaluator.rescale_to_next_inplace(enc_user);

    // 모든 추천 대상 영화 벡터들을 하나의 CKKS 암호문에 패킹하여 암호화
    Ciphertext enc_movies = user.encrypt_vector_packed(movie_vecs);
    // 곱셈을 위해 사용자 벡터와 같은 파라미터 레벨로 설정
    evaluator.mod_switch_to_inplace(enc_movies, enc_user.parms_id());

    // dot product를 한 번에 병렬 계산 -> 결과로 d 간격으로 각 영화의 유사도값이 slot에 저장됨
    Ciphertext enc_sims = sp.compute_batched_dot_products(enc_user, enc_movies, d, movie_vecs.size(), relin_keys, galois_keys);
    // 마스킹 노이즈를 더해 유사도 결과를 보호
    Ciphertext masked_sims = sp.mask_ciphertext(enc_sims, *context);

    // PSP 복호화 및 유사도 추출
    vector<double> sim_scores = psp.decrypt_and_decode(masked_sims);

    // 유사도 임계값 필터링
    const double THRESHOLD = 0.05;
    vector<pair<size_t, double>> scored;
    for (size_t i = 0; i < indices.size(); ++i) {
        double score = i * d < sim_scores.size() ? sim_scores[i * d] : 0.0;
        if (score >= THRESHOLD)
            scored.emplace_back(indices[i], score);
    }

    // 예측 점수를 기준으로 내림차순 정렬
    sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) {
        return a.second > b.second;
        });

    cout << "\n[🎯 유사한 영화 추천 결과: 상위 30개 (임계값 " << THRESHOLD << " 이상)]\n";
    int shown = 0;
    for (const auto& [idx, score] : scored) {
        const auto& m = movies[idx];
        cout << "- " << m.title << " (예측 점수: " << score << ")\n"
            << "출시 일자: " << m.release_date << "\n"
            << "줄거리: " << (m.overview.size() > 200 ? m.overview.substr(0, 200) + "..." : m.overview) << "\n"
            << "평균 평점: " << m.vote_average << "\n\n";
        if (++shown >= 30) break;
    }

    auto t2 = chrono::high_resolution_clock::now();
    chrono::duration<double> elapsed = t2 - t1;
    cout << "\n[⏱️ 연산 소요 시간]: " << elapsed.count() << "초\n";
    cout << "[⚙️  시간복잡도]: O(1 × d + log d + decrypt + filter) (batch packed dot products)\n";
}
