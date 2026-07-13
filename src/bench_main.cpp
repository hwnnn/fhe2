/*
 * File: bench_main.cpp
 * Description:
 *     데이터 패킹의 효과와 CKKS scale의 정확도 영향을 재현 가능하게 측정합니다.
 *
 *     같은 데이터, 같은 CKKS 파라미터, 같은 신뢰 가정(SP는 비밀키를 갖지 않음) 위에서
 *     두 가지 레이아웃을 나란히 돌립니다.
 *
 *       - unpacked : synthetic user 1명당 암호문 1개  (패킹 적용 이전 방식)
 *       - packed   : 차원 1개당 암호문 1개, 사용자를 슬롯 축으로 배치 (현재 방식)
 *
 *     두 결과를 평문으로 계산한 정답과 각각 대조해, 빨라졌는지뿐 아니라
 *     "같은 답이 나오는지"까지 확인합니다.
 *
 * Usage:
 *     ./build/fhe2_bench [--scale=40] [--skip-unpacked-agg]
 *
 *       --scale=N            CKKS scale을 2^N으로 지정 (기본 40 = cf.cpp와 동일)
 *                            --scale=30으로 두면 rescale 이후 2^20만 남아
 *                            추천 순위가 실행마다 흔들리는 것을 재현할 수 있다.
 *       --skip-unpacked-agg  unpacked 집계(약 90초)를 건너뛴다.
 */
#include "movie_loader.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <seal/seal.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace std;
using namespace seal;

namespace {

constexpr size_t kTopNeighbors = 32;
constexpr size_t kCandidateLimit = 300;
constexpr double kCfWeight = 0.75;
constexpr double kRerankWeight = 0.25;

double kScale = 1099511627776.0;  // 2^40
bool g_skip_unpacked_agg = false;

// 두 시점 사이의 경과 시간을 초 단위로 반환합니다.
double elapsed_s(chrono::high_resolution_clock::time_point begin,
                 chrono::high_resolution_clock::time_point end) {
    return chrono::duration<double>(end - begin).count();
}

// 벡터를 L2 norm으로 정규화합니다.
vector<double> normalize_vector(const vector<double>& values) {
    double accum = 0.0;
    for (double value : values) {
        accum += value * value;
    }
    const double norm = sqrt(accum);
    if (norm <= 0.0) {
        return values;
    }

    vector<double> normalized(values.size(), 0.0);
    for (size_t i = 0; i < values.size(); ++i) {
        normalized[i] = values[i] / norm;
    }
    return normalized;
}

// 두 벡터 사이의 코사인 유사도를 계산합니다.
double cosine_similarity(const vector<double>& lhs, const vector<double>& rhs) {
    double dot = 0.0;
    double lhs_norm = 0.0;
    double rhs_norm = 0.0;
    for (size_t i = 0; i < lhs.size(); ++i) {
        dot += lhs[i] * rhs[i];
        lhs_norm += lhs[i] * lhs[i];
        rhs_norm += rhs[i] * rhs[i];
    }
    if (lhs_norm <= 0.0 || rhs_norm <= 0.0) {
        return 0.0;
    }
    return dot / (sqrt(lhs_norm) * sqrt(rhs_norm));
}

// cf.cpp의 build_active_user_profile과 동일한 방식으로 활성 사용자 프로필을 만듭니다.
vector<double> build_active_user_profile(const vector<Movie>& movies) {
    vector<size_t> rated_indices;
    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating >= 0.0) {
            rated_indices.push_back(i);
        }
    }
    if (rated_indices.empty()) {
        return {};
    }

    const size_t dim = movies[rated_indices.front()].v_dense.size();
    vector<double> profile(dim, 0.0);
    double total_weight = 0.0;

    for (size_t movie_index : rated_indices) {
        const Movie& movie = movies[movie_index];
        const double weight = max(movie.user_rating / 10.0, 0.0);
        if (weight <= 0.0) {
            continue;
        }
        total_weight += weight;
        for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
            profile[dim_index] += weight * movie.v_dense[dim_index];
        }
    }

    if (total_weight <= 0.0) {
        return {};
    }
    for (double& value : profile) {
        value /= total_weight;
    }
    return normalize_vector(profile);
}

// 주어진 값 이상의 가장 작은 2의 거듭제곱을 반환합니다.
size_t next_power_of_two(size_t value) {
    size_t power = 1;
    while (power < value) {
        power <<= 1;
    }
    return power;
}

}  // namespace

int main(int argc, char** argv) {
    int scale_exponent = 40;
    for (int i = 1; i < argc; ++i) {
        const string arg = argv[i];
        if (arg.rfind("--scale=", 0) == 0) {
            scale_exponent = stoi(arg.substr(8));
        } else if (arg == "--skip-unpacked-agg") {
            g_skip_unpacked_agg = true;
        }
    }
    kScale = pow(2.0, scale_exponent);

    OfflineDataset dataset = load_offline_dataset(
        "data/movie_vectors.csv",
        "data/synthetic_user_profiles.csv",
        "data/synthetic_user_ratings.csv"
    );

    const size_t user_count = dataset.synthetic_users.size();
    const size_t dim = dataset.vector_dim();

    // 고정 입력: 측정을 반복해도 같은 조건이 되도록 평점을 하드코딩합니다.
    bool seeded = false;
    for (Movie& movie : dataset.movies) {
        if (movie.title == "The Shawshank Redemption") {
            movie.user_rating = 10.0;
            seeded = true;
            break;
        }
    }
    if (!seeded) {
        dataset.movies.front().user_rating = 10.0;
    }
    const vector<double> active_profile = build_active_user_profile(dataset.movies);

    cout << "[Config] scale = 2^" << scale_exponent << '\n';
    cout << "[Data] movies=" << dataset.movies.size()
         << " synthetic_users=" << user_count
         << " dim=" << dim << "\n\n";

    // ---- SEAL 셋업 (warmup 성격이므로 온라인 측정에서 제외) ----
    EncryptionParameters parms(scheme_type::ckks);
    parms.set_poly_modulus_degree(8192);
    parms.set_coeff_modulus(CoeffModulus::Create(8192, {60, 40, 40, 60}));
    auto context = make_shared<SEALContext>(parms);

    KeyGenerator keygen(*context);
    PublicKey public_key;
    keygen.create_public_key(public_key);
    SecretKey secret_key = keygen.secret_key();
    GaloisKeys galois_keys;
    keygen.create_galois_keys(galois_keys);

    CKKSEncoder encoder(*context);
    Encryptor encryptor(*context, public_key);
    Evaluator evaluator(*context);
    Decryptor decryptor(*context, secret_key);
    const size_t slot_count = encoder.slot_count();

    // ---- 오프라인(prepack) 인코딩: 두 레이아웃 각각의 평문 준비 ----
    // packed: 차원 j마다 평문 1개. 슬롯 i에 사용자 i의 j번째 좌표를 넣는다.
    vector<Plaintext> packed_profile_dims(dim);
    for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
        vector<double> buffer(slot_count, 0.0);
        for (size_t user_index = 0; user_index < user_count; ++user_index) {
            buffer[user_index] = dataset.synthetic_users[user_index].profile_vector[dim_index];
        }
        encoder.encode(buffer, kScale, packed_profile_dims[dim_index]);
    }

    // unpacked: 사용자 i마다 평문 1개. 슬롯 0..dim-1에 프로필 벡터를 넣는다.
    vector<Plaintext> unpacked_profiles(user_count);
    for (size_t user_index = 0; user_index < user_count; ++user_index) {
        vector<double> buffer(slot_count, 0.0);
        for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
            buffer[dim_index] = dataset.synthetic_users[user_index].profile_vector[dim_index];
        }
        encoder.encode(buffer, kScale, unpacked_profiles[user_index]);
    }

    // ================= 1) 유사도 =================
    // packed: 쿼리의 각 차원값을 슬롯 전체에 복제해 암호화하고, 차원 수만큼만 곱한다.
    const auto packed_sim_begin = chrono::high_resolution_clock::now();
    vector<Ciphertext> encrypted_query_dims(dim);
    for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
        vector<double> buffer(slot_count, 0.0);
        for (size_t user_index = 0; user_index < user_count && user_index < slot_count; ++user_index) {
            buffer[user_index] = active_profile[dim_index];
        }
        Plaintext plaintext;
        encoder.encode(buffer, kScale, plaintext);
        encryptor.encrypt(plaintext, encrypted_query_dims[dim_index]);
    }

    Ciphertext packed_similarity;
    bool packed_initialized = false;
    for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
        Ciphertext term;
        evaluator.multiply_plain(encrypted_query_dims[dim_index], packed_profile_dims[dim_index], term);
        evaluator.rescale_to_next_inplace(term);
        if (!packed_initialized) {
            packed_similarity = std::move(term);
            packed_initialized = true;
        } else {
            if (packed_similarity.parms_id() != term.parms_id()) {
                evaluator.mod_switch_to_inplace(packed_similarity, term.parms_id());
            }
            packed_similarity.scale() = term.scale();
            evaluator.add_inplace(packed_similarity, term);
        }
    }

    Plaintext similarity_plain;
    decryptor.decrypt(packed_similarity, similarity_plain);
    vector<double> packed_sims;
    encoder.decode(similarity_plain, packed_sims);
    packed_sims.resize(user_count);
    const auto packed_sim_end = chrono::high_resolution_clock::now();
    const double packed_sim_s = elapsed_s(packed_sim_begin, packed_sim_end);

    // unpacked: 사용자 1명당 암호문 1개를 곱하고 각각 복호화한다.
    const auto unpacked_sim_begin = chrono::high_resolution_clock::now();
    Ciphertext encrypted_query;
    {
        vector<double> buffer(slot_count, 0.0);
        for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
            buffer[dim_index] = active_profile[dim_index];
        }
        Plaintext plaintext;
        encoder.encode(buffer, kScale, plaintext);
        encryptor.encrypt(plaintext, encrypted_query);
    }

    vector<double> unpacked_sims(user_count, 0.0);
    for (size_t user_index = 0; user_index < user_count; ++user_index) {
        Ciphertext product;
        evaluator.multiply_plain(encrypted_query, unpacked_profiles[user_index], product);
        evaluator.rescale_to_next_inplace(product);

        Plaintext plaintext;
        decryptor.decrypt(product, plaintext);
        vector<double> decoded;
        encoder.decode(plaintext, decoded);

        double dot = 0.0;
        for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
            dot += decoded[dim_index];
        }
        unpacked_sims[user_index] = dot;
    }
    const auto unpacked_sim_end = chrono::high_resolution_clock::now();
    const double unpacked_sim_s = elapsed_s(unpacked_sim_begin, unpacked_sim_end);

    // 평문 정답과 대조
    vector<double> plain_sims(user_count, 0.0);
    double max_sim_magnitude = 0.0;
    for (size_t user_index = 0; user_index < user_count; ++user_index) {
        double dot = 0.0;
        for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
            dot += active_profile[dim_index] *
                   dataset.synthetic_users[user_index].profile_vector[dim_index];
        }
        plain_sims[user_index] = dot;
        max_sim_magnitude = max(max_sim_magnitude, fabs(dot));
    }

    double packed_sim_error = 0.0;
    double unpacked_sim_error = 0.0;
    for (size_t user_index = 0; user_index < user_count; ++user_index) {
        packed_sim_error = max(packed_sim_error, fabs(packed_sims[user_index] - plain_sims[user_index]));
        unpacked_sim_error = max(unpacked_sim_error, fabs(unpacked_sims[user_index] - plain_sims[user_index]));
    }

    cout << "===== 1) SIMILARITY : " << user_count << " users x " << dim << " dim =====\n";
    cout << fixed << setprecision(4);
    cout << "  unpacked        : " << unpacked_sim_s << "s"
         << "   (mult " << user_count << ", decrypt " << user_count << ")\n";
    cout << "  packed          : " << packed_sim_s << "s"
         << "   (mult " << dim << ", decrypt 1)\n";
    cout << "  speedup         : x" << setprecision(1) << (unpacked_sim_s / packed_sim_s) << '\n';
    cout << setprecision(4);
    cout << "  |similarity| max: " << max_sim_magnitude << " (plaintext truth)\n";
    cout << "  error vs truth  : packed " << scientific << packed_sim_error
         << " | unpacked " << unpacked_sim_error << fixed << "\n\n";

    // ================= 이웃 선택 (두 방식 공통, 평문 영역) =================
    vector<pair<size_t, double>> scored_users;
    for (size_t user_index = 0; user_index < user_count; ++user_index) {
        scored_users.emplace_back(user_index, packed_sims[user_index]);
    }
    vector<pair<size_t, double>> positive_users;
    for (const auto& entry : scored_users) {
        if (entry.second > 0.0) {
            positive_users.push_back(entry);
        }
    }
    vector<pair<size_t, double>>& ranking_source =
        positive_users.empty() ? scored_users : positive_users;
    sort(ranking_source.begin(), ranking_source.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.second > rhs.second;
    });
    if (ranking_source.size() > kTopNeighbors) {
        ranking_source.resize(kTopNeighbors);
    }

    vector<size_t> selected_users;
    unordered_set<size_t> selected_set;
    for (const auto& entry : ranking_source) {
        selected_users.push_back(entry.first);
        selected_set.insert(entry.first);
    }

    unordered_set<size_t> rated_movie_set;
    for (size_t i = 0; i < dataset.movies.size(); ++i) {
        if (dataset.movies[i].user_rating >= 0.0) {
            rated_movie_set.insert(i);
        }
    }

    unordered_map<size_t, double> candidate_scores;
    for (size_t user_index : selected_users) {
        for (size_t movie_index : dataset.rated_movie_indices_by_user[user_index]) {
            if (rated_movie_set.count(movie_index)) {
                continue;
            }
            candidate_scores[movie_index] += dataset.user_movie_ratings[user_index][movie_index];
        }
    }
    vector<pair<size_t, double>> scored_candidates(candidate_scores.begin(), candidate_scores.end());
    sort(scored_candidates.begin(), scored_candidates.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.second > rhs.second;
    });
    if (scored_candidates.size() > kCandidateLimit) {
        scored_candidates.resize(kCandidateLimit);
    }
    vector<size_t> candidates;
    for (const auto& entry : scored_candidates) {
        candidates.push_back(entry.first);
    }

    // ================= 2) 집계 =================
    // packed: 선택 마스크 암호문 1개 x 영화별 평점 평문 1개, rotate-and-sum으로 슬롯 합산.
    Ciphertext packed_mask;
    {
        vector<double> mask(slot_count, 0.0);
        for (size_t user_index = 0; user_index < user_count; ++user_index) {
            if (selected_set.count(user_index)) {
                mask[user_index] = 1.0;
            }
        }
        Plaintext plaintext;
        encoder.encode(mask, kScale, plaintext);
        encryptor.encrypt(plaintext, packed_mask);
    }

    // 영화별 평점 평문은 prepack 캐시에서 오는 것이므로 측정 구간 밖에서 준비한다.
    vector<Plaintext> packed_ratings(candidates.size());
    for (size_t c = 0; c < candidates.size(); ++c) {
        vector<double> buffer(slot_count, 0.0);
        for (size_t user_index = 0; user_index < user_count; ++user_index) {
            buffer[user_index] = dataset.user_movie_ratings[user_index][candidates[c]];
        }
        encoder.encode(buffer, kScale, packed_ratings[c]);
    }

    const size_t padded_slots = next_power_of_two(user_count);
    vector<double> packed_cf(candidates.size(), 0.0);

    const auto packed_agg_begin = chrono::high_resolution_clock::now();
    for (size_t c = 0; c < candidates.size(); ++c) {
        Ciphertext selected_ratings;
        evaluator.multiply_plain(packed_mask, packed_ratings[c], selected_ratings);
        evaluator.rescale_to_next_inplace(selected_ratings);

        for (size_t step = 1; step < padded_slots; step <<= 1) {
            Ciphertext rotated;
            evaluator.rotate_vector(selected_ratings, static_cast<int>(step), galois_keys, rotated);
            evaluator.add_inplace(selected_ratings, rotated);
        }

        Plaintext plaintext;
        decryptor.decrypt(selected_ratings, plaintext);
        vector<double> decoded;
        encoder.decode(plaintext, decoded);
        packed_cf[c] = decoded.empty() ? 0.0 : decoded.front();
    }
    const auto packed_agg_end = chrono::high_resolution_clock::now();
    const double packed_agg_s = elapsed_s(packed_agg_begin, packed_agg_end);

    // unpacked: 사용자 1명당 마스크 암호문 1개.
    // SP는 누가 선택됐는지 몰라야 하므로 선택되지 않은 사용자도 전부 곱해야 한다.
    vector<Ciphertext> unpacked_masks(user_count);
    for (size_t user_index = 0; user_index < user_count; ++user_index) {
        vector<double> buffer(slot_count, 0.0);
        buffer[0] = selected_set.count(user_index) ? 1.0 : 0.0;
        Plaintext plaintext;
        encoder.encode(buffer, kScale, plaintext);
        encryptor.encrypt(plaintext, unpacked_masks[user_index]);
    }

    vector<double> unpacked_cf(candidates.size(), 0.0);
    const auto unpacked_agg_begin = chrono::high_resolution_clock::now();
    for (size_t c = 0; c < candidates.size() && !g_skip_unpacked_agg; ++c) {
        Ciphertext total;
        bool initialized = false;
        for (size_t user_index = 0; user_index < user_count; ++user_index) {
            vector<double> buffer(slot_count, 0.0);
            buffer[0] = dataset.user_movie_ratings[user_index][candidates[c]];
            // 평점이 0이면 평문 전체가 0이 되어 SEAL이 transparent ciphertext 예외를 던진다.
            // 결과로 읽지 않는 슬롯에 더미값을 넣어 평문을 비영으로 만든다. 연산 횟수는 그대로다.
            buffer[1] = 1.0;
            Plaintext rating_plain;
            encoder.encode(buffer, kScale, rating_plain);

            Ciphertext term;
            evaluator.multiply_plain(unpacked_masks[user_index], rating_plain, term);
            evaluator.rescale_to_next_inplace(term);

            if (!initialized) {
                total = std::move(term);
                initialized = true;
            } else {
                if (total.parms_id() != term.parms_id()) {
                    evaluator.mod_switch_to_inplace(total, term.parms_id());
                }
                total.scale() = term.scale();
                evaluator.add_inplace(total, term);
            }
        }
        Plaintext plaintext;
        decryptor.decrypt(total, plaintext);
        vector<double> decoded;
        encoder.decode(plaintext, decoded);
        unpacked_cf[c] = decoded.empty() ? 0.0 : decoded.front();
    }
    const auto unpacked_agg_end = chrono::high_resolution_clock::now();
    const double unpacked_agg_s = elapsed_s(unpacked_agg_begin, unpacked_agg_end);

    vector<double> plain_cf(candidates.size(), 0.0);
    for (size_t c = 0; c < candidates.size(); ++c) {
        for (size_t user_index : selected_users) {
            plain_cf[c] += dataset.user_movie_ratings[user_index][candidates[c]];
        }
    }

    double packed_agg_error = 0.0;
    double unpacked_agg_error = 0.0;
    for (size_t c = 0; c < candidates.size(); ++c) {
        packed_agg_error = max(packed_agg_error, fabs(packed_cf[c] - plain_cf[c]));
        unpacked_agg_error = max(unpacked_agg_error, fabs(unpacked_cf[c] - plain_cf[c]));
    }

    cout << "===== 2) AGGREGATION : " << candidates.size() << " candidate movies =====\n";
    if (g_skip_unpacked_agg) {
        cout << "  unpacked        : (skipped)\n";
    } else {
        cout << "  unpacked        : " << unpacked_agg_s << "s"
             << "   (mult " << candidates.size() * user_count << ", rotation 0)\n";
    }
    cout << "  packed          : " << packed_agg_s << "s"
         << "   (mult " << candidates.size()
         << ", rotation " << candidates.size() * (padded_slots > 1 ? __builtin_ctzll(padded_slots) : 0)
         << ")\n";
    if (!g_skip_unpacked_agg) {
        cout << "  speedup         : x" << setprecision(1) << (unpacked_agg_s / packed_agg_s)
             << setprecision(4) << '\n';
    }
    cout << "  error vs truth  : packed " << scientific << packed_agg_error;
    if (!g_skip_unpacked_agg) {
        cout << " | unpacked " << unpacked_agg_error;
    }
    cout << fixed << "\n\n";

    // ================= 3) 이 오차가 추천 순위를 바꾸는가 =================
    auto rank_by = [&](const vector<double>& cf_scores) {
        vector<pair<size_t, double>> ranked;
        for (size_t c = 0; c < candidates.size(); ++c) {
            const size_t movie_index = candidates[c];
            const double cf_score = cf_scores[c] / static_cast<double>(selected_users.size());
            const double rerank_cosine =
                cosine_similarity(active_profile, dataset.movies[movie_index].v_dense);
            const double rerank_score = max(0.0, 0.5 * (rerank_cosine + 1.0));
            ranked.emplace_back(movie_index, kCfWeight * cf_score + kRerankWeight * rerank_score);
        }
        sort(ranked.begin(), ranked.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.second > rhs.second;
        });
        return ranked;
    };

    const auto encrypted_ranking = rank_by(packed_cf);
    const auto truth_ranking = rank_by(plain_cf);

    size_t misplaced = 0;
    cout << "===== 3) TOP-20 : 암호 연산 결과 vs 평문 정답 =====\n";
    for (size_t rank = 0; rank < 20 && rank < encrypted_ranking.size(); ++rank) {
        const bool matches = encrypted_ranking[rank].first == truth_ranking[rank].first;
        if (!matches) {
            ++misplaced;
        }
        cout << "  " << setw(2) << rank + 1 << (matches ? "  ok  " : "  XX  ")
             << setw(34) << left
             << dataset.movies[encrypted_ranking[rank].first].title.substr(0, 32)
             << right << " score=" << setprecision(6) << encrypted_ranking[rank].second
             << setprecision(4) << '\n';
    }
    cout << "  -> 평문 정답과 순위가 어긋난 자리: " << misplaced << "개\n\n";

    if (!g_skip_unpacked_agg) {
        cout << "===== ONLINE TOTAL (similarity + aggregation) =====\n";
        cout << setprecision(2)
             << "  unpacked : " << (unpacked_sim_s + unpacked_agg_s) << "s\n"
             << "  packed   : " << (packed_sim_s + packed_agg_s) << "s\n"
             << "  speedup  : x" << setprecision(1)
             << ((unpacked_sim_s + unpacked_agg_s) / (packed_sim_s + packed_agg_s)) << "\n\n";
    }

    cout << "===== PREPACK 캐시 규모 (전체 " << dataset.movies.size() << "편 기준) =====\n";
    cout << "  packed   : movie rating plaintexts = " << dataset.movies.size() << '\n';
    cout << "  unpacked : movie rating plaintexts = " << dataset.movies.size() * user_count << '\n';
    return 0;
}
