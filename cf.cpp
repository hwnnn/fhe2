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

    auto t1 = chrono::high_resolution_clock::now();

    EncryptionParameters parms(scheme_type::ckks);
    parms.set_poly_modulus_degree(8192);
    parms.set_coeff_modulus(CoeffModulus::Create(8192, { 60, 40, 40, 60 }));
    auto context = make_shared<SEALContext>(parms);

    KeyGenerator keygen(*context);
    PublicKey pk;
    keygen.create_public_key(pk);
    SecretKey sk = keygen.secret_key();
    RelinKeys relin_keys;
    keygen.create_relin_keys(relin_keys);
    GaloisKeys galois_keys;
    keygen.create_galois_keys(galois_keys);

    User user(context, pk);
    SP sp(context);
    PSP psp(context, sk);

    size_t d = movies[0].v_dense.size();
    vector<vector<double>> movie_vecs;
    vector<size_t> indices;
    vector<vector<double>> rated_vectors;

    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating > 0.0) {
            rated_vectors.push_back(movies[i].v_dense);
        }
        else {
            movie_vecs.push_back(movies[i].v_dense);
            indices.push_back(i);
        }
    }

    if (rated_vectors.empty()) {
        cout << "[!] 사용자 평점이 없습니다.\n";
        return;
    }

    Ciphertext enc_user = user.encrypt_vector_packed(rated_vectors);
    vector<double> scalar(enc_user.parms_id() == context->first_parms_id() ? d : d * rated_vectors.size(), 1.0 / static_cast<double>(rated_vectors.size()));
    Plaintext pt_scalar;
    user.encoder.encode(scalar, user.scale, pt_scalar);

    Evaluator evaluator(*context);
    evaluator.mod_switch_to_inplace(pt_scalar, enc_user.parms_id());
    evaluator.multiply_plain_inplace(enc_user, pt_scalar);
    evaluator.rescale_to_next_inplace(enc_user);

    // 영화 벡터들을 하나의 평탄화된 벡터로 구성
    Ciphertext enc_movies = user.encrypt_vector_packed(movie_vecs);
    evaluator.mod_switch_to_inplace(enc_movies, enc_user.parms_id());

    // dot product를 한 번에 병렬 계산
    Ciphertext enc_sims = sp.compute_batched_dot_products(enc_user, enc_movies, d, movie_vecs.size(), relin_keys, galois_keys);
    Ciphertext masked_sims = sp.mask_ciphertext(enc_sims, *context);

    vector<double> sim_scores = psp.decrypt_and_decode(masked_sims);

    const double THRESHOLD = 0.05;
    vector<pair<size_t, double>> scored;
    for (size_t i = 0; i < indices.size(); ++i) {
        double score = i * d < sim_scores.size() ? sim_scores[i * d] : 0.0;
        if (score >= THRESHOLD)
            scored.emplace_back(indices[i], score);
    }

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
