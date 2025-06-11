#include <iostream>
#include <vector>
#include <numeric>
#include <chrono>
#include <random>
#include <seal/seal.h>
#include "movie_loader.hpp"

using namespace std;
using namespace seal;

// 사용자 구조체
struct User {
    CKKSEncoder encoder;
    Encryptor encryptor;
    double scale;

    User(shared_ptr<SEALContext> context, const PublicKey& pk)
        : encoder(*context), encryptor(*context, pk), scale(pow(2.0, 40)) {
    }

    Ciphertext encrypt_dense_vector(const vector<double>& v_dense) {
        Plaintext pt;
        encoder.encode(v_dense, scale, pt);
        Ciphertext ct;
        encryptor.encrypt(pt, ct);
        return ct;
    }
};

// SP 구조체
struct SP {
    Evaluator evaluator;
    CKKSEncoder encoder;
    double scale;

    SP(shared_ptr<SEALContext> context)
        : evaluator(*context), encoder(*context), scale(pow(2.0, 40)) {
    }

    Ciphertext compute_encrypted_similarity(const Ciphertext& enc_vec, const vector<double>& plain_vec,
        const RelinKeys& relin_keys, const SEALContext& context) {
        Plaintext pt;
        encoder.encode(plain_vec, scale, pt);
        evaluator.mod_switch_to_inplace(pt, enc_vec.parms_id());

        Ciphertext result;
        evaluator.multiply_plain(enc_vec, pt, result);
        evaluator.relinearize_inplace(result, relin_keys);
        evaluator.rescale_to_next_inplace(result);
        return result;
    }

    Ciphertext mask_for_psp(const Ciphertext& ct, const SEALContext& context) {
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

// PSP 구조체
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

// 시간복잡도 추정
static void estimate_complexity(size_t n_movies, size_t d) {
    cout << "[⚙️  시간복잡도 추정] Packed 방식이므로 전체 O(n × d) ≈ O(" << n_movies << " × " << d << ") = ";
    cout << n_movies * d << " vector multiplications\n";
}

// 추천 수행
void run_packed_recommendation(vector<Movie>& movies) {
    cout << "\n[🔐 Packed Recommendation Protocol 실행]\n";

    auto t1 = chrono::high_resolution_clock::now();

    // CKKS 초기화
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

    User user(context, pk);
    SP sp(context);
    PSP psp(context, sk);

    vector<double> user_vec(movies[0].v_dense.size(), 0.0);
    int count = 0;
    for (const auto& m : movies) {
        if (m.user_rating > 0.0) {
            for (size_t i = 0; i < m.v_dense.size(); ++i)
                user_vec[i] += m.v_dense[i];
            count++;
        }
    }

    if (count == 0) {
        cout << "[!] 사용자 평가가 없습니다.\n";
        return;
    }

    for (double& v : user_vec) v /= count;

    Ciphertext enc_user_vec = user.encrypt_dense_vector(user_vec);

    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating > 0.0) continue;

        Ciphertext enc_sim = sp.compute_encrypted_similarity(enc_user_vec, movies[i].v_dense, relin_keys, *context);
        Ciphertext masked = sp.mask_for_psp(enc_sim, *context);
        vector<double> decrypted = psp.decrypt_and_decode(masked);

        double sim_score = accumulate(decrypted.begin(), decrypted.end(), 0.0);
        movies[i].predicted_score = sim_score;
    }

    auto t2 = chrono::high_resolution_clock::now();
    chrono::duration<double> elapsed = t2 - t1;

    // 결과 정렬 및 출력
    sort(movies.begin(), movies.end(), [](const Movie& a, const Movie& b) {
        return a.predicted_score > b.predicted_score;
        });

    cout << "\n[🎯 추천 결과 (Top 30)]\n";
    int shown = 0;
    for (const auto& m : movies) {
        if (m.user_rating > 0.0 || m.predicted_score <= 0.0) continue;
        cout << "- " << m.title << " (예상 점수: " << m.predicted_score << ")\n";
        if (++shown >= 30) break;
    }

    // 시간 출력
    cout << "\n[⏱️ 연산 시간]: " << elapsed.count() << "초\n";
    estimate_complexity(movies.size(), user_vec.size());
}
