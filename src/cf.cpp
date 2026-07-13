/*
 * File: cf.cpp
 * Description:
 *     협력 필터링 기반 추천 시스템을 구현합니다.
 *     Prepacked database 구축, 암호화된 유사도 계산, 이웃 선택, 결과 집계를 수행합니다.
 */
#include "cf.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <numeric>
#include <seal/seal.h>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace std;
using namespace seal;

namespace {

constexpr size_t kPrintedRecommendationCount = 20;

// CKKS scale.
// coeff_modulus의 데이터 소수가 40비트이므로 곱셈 후 rescale하면 scale은 (kScale^2 / 2^40)로 돌아온다.
// kScale이 2^30이면 rescale 이후 2^20만 남아 암호문 노이즈에 파묻히고,
// 그 결과 같은 입력에도 추천 순위가 실행마다 달라진다. 2^40이어야 rescale 후에도 2^40이 유지된다.
constexpr double kScale = 1099511627776.0;  // 2^40

const char* kPackedDatabaseCachePath = "data/prepacked_offline_db.bin";

// 캐시 포맷 식별자. 인코딩 규칙(특히 scale)이 바뀌면 반드시 올린다.
const char* kPackedDatabaseMagic = "FHE2PDB2";

struct RecommendationTuning {
    size_t top_neighbor_count = 32;
    size_t encrypted_candidate_limit = 300;
    double cf_weight = 0.75;
    double rerank_weight = 0.25;
};

struct PackedUserBatch {
    vector<size_t> user_indices;
    vector<Plaintext> profile_dimension_plains;
    size_t active_user_count = 0;
};

struct PackedOfflineDatabase {
    vector<PackedUserBatch> profile_batches;
    vector<vector<Plaintext>> movie_rating_blocks;
    size_t users_per_batch = 0;
};

struct NeighborSelection {
    vector<size_t> selected_user_indices;
    vector<Ciphertext> encrypted_selection_masks;
};

struct RecommendationRuntime {
    shared_ptr<SEALContext> context;
    PublicKey public_key;
    SecretKey secret_key;
    GaloisKeys galois_keys;
    PackedOfflineDatabase packed_db;
};

unique_ptr<RecommendationRuntime> g_runtime;

// 64비트 정수를 바이너리 스트림에 씁니다.
void write_u64(ostream& stream, uint64_t value) {
    stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

// 바이너리 스트림에서 64비트 정수를 읽습니다.
uint64_t read_u64(istream& stream) {
    uint64_t value = 0;
    stream.read(reinterpret_cast<char*>(&value), sizeof(value));
    return value;
}

// double을 바이너리 스트림에 씁니다.
void write_double(ostream& stream, double value) {
    stream.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

// 바이너리 스트림에서 double을 읽습니다.
double read_double(istream& stream) {
    double value = 0.0;
    stream.read(reinterpret_cast<char*>(&value), sizeof(value));
    return value;
}

// Prepacked database를 바이너리 파일로 저장합니다.
bool save_packed_offline_database(const PackedOfflineDatabase& packed_db) {
    ofstream out(kPackedDatabaseCachePath, ios::binary | ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    out.write(kPackedDatabaseMagic, 8);
    write_double(out, kScale);
    write_u64(out, static_cast<uint64_t>(packed_db.users_per_batch));
    write_u64(out, static_cast<uint64_t>(packed_db.profile_batches.size()));
    write_u64(out, static_cast<uint64_t>(packed_db.movie_rating_blocks.size()));

    for (const PackedUserBatch& batch : packed_db.profile_batches) {
        write_u64(out, static_cast<uint64_t>(batch.active_user_count));
        write_u64(out, static_cast<uint64_t>(batch.user_indices.size()));
        for (size_t user_index : batch.user_indices) {
            write_u64(out, static_cast<uint64_t>(user_index));
        }

        write_u64(out, static_cast<uint64_t>(batch.profile_dimension_plains.size()));
        for (const Plaintext& plaintext : batch.profile_dimension_plains) {
            plaintext.save(out);
        }
    }

    for (const auto& movie_blocks : packed_db.movie_rating_blocks) {
        write_u64(out, static_cast<uint64_t>(movie_blocks.size()));
        for (const Plaintext& plaintext : movie_blocks) {
            plaintext.save(out);
        }
    }

    return static_cast<bool>(out);
}

// Prepacked database 캐시 파일이 최신 데이터 파일을 기반으로 생성되었는지 확인합니다.
bool packed_database_cache_is_current(const OfflineDataset& dataset) {
    namespace fs = std::filesystem;
    if (!fs::exists(kPackedDatabaseCachePath)) {
        return false;
    }

    try {
        const auto cache_time = fs::last_write_time(kPackedDatabaseCachePath);
        const auto movie_time = fs::last_write_time(dataset.movie_vectors_path);
        const auto profile_time = fs::last_write_time(dataset.synthetic_profiles_path);
        const auto rating_time = fs::last_write_time(dataset.synthetic_ratings_path);
        if (cache_time < movie_time || cache_time < profile_time || cache_time < rating_time) {
            return false;
        }
    } catch (...) {
        return false;
    }
    return true;
}

// CKKS 동형암호 사용을 위한 SEAL context를 생성합니다.
shared_ptr<SEALContext> create_ckks_context() {
    EncryptionParameters parms(scheme_type::ckks);
    parms.set_poly_modulus_degree(8192);
    parms.set_coeff_modulus(CoeffModulus::Create(8192, {60, 40, 40, 60}));
    return make_shared<SEALContext>(parms);
}

// 바이너리 캐시 파일에서 prepacked database를 로드합니다.
bool load_packed_offline_database(
    const SEALContext& context,
    const OfflineDataset& dataset,
    PackedOfflineDatabase& packed_db
) {
    if (!packed_database_cache_is_current(dataset)) {
        return false;
    }

    ifstream in(kPackedDatabaseCachePath, ios::binary);
    if (!in.is_open()) {
        return false;
    }

    char magic[8];
    in.read(magic, 8);
    if (string(magic, 8) != string(kPackedDatabaseMagic, 8)) {
        return false;
    }

    // 캐시의 평문은 특정 scale로 인코딩되어 있다. 지금 쓰는 scale과 다르면 그대로 쓸 수 없다.
    // (파일 시각만 보면 이 불일치를 잡지 못한다.)
    if (read_double(in) != kScale) {
        return false;
    }

    packed_db = {};
    packed_db.users_per_batch = static_cast<size_t>(read_u64(in));
    const size_t batch_count = static_cast<size_t>(read_u64(in));
    const size_t movie_count = static_cast<size_t>(read_u64(in));

    if (movie_count != dataset.movies.size()) {
        return false;
    }

    packed_db.profile_batches.resize(batch_count);
    for (size_t batch_index = 0; batch_index < batch_count; ++batch_index) {
        PackedUserBatch& batch = packed_db.profile_batches[batch_index];
        batch.active_user_count = static_cast<size_t>(read_u64(in));
        const size_t user_index_count = static_cast<size_t>(read_u64(in));
        batch.user_indices.resize(user_index_count);
        for (size_t i = 0; i < user_index_count; ++i) {
            batch.user_indices[i] = static_cast<size_t>(read_u64(in));
        }

        const size_t profile_plain_count = static_cast<size_t>(read_u64(in));
        if (!dataset.synthetic_users.empty() &&
            profile_plain_count != dataset.synthetic_users.front().profile_vector.size()) {
            return false;
        }

        batch.profile_dimension_plains.resize(profile_plain_count);
        for (size_t plain_index = 0; plain_index < profile_plain_count; ++plain_index) {
            batch.profile_dimension_plains[plain_index].load(context, in);
        }
    }

    packed_db.movie_rating_blocks.resize(movie_count);
    for (size_t movie_index = 0; movie_index < movie_count; ++movie_index) {
        const size_t block_count = static_cast<size_t>(read_u64(in));
        if (block_count != batch_count) {
            return false;
        }

        packed_db.movie_rating_blocks[movie_index].resize(block_count);
        for (size_t block_index = 0; block_index < block_count; ++block_index) {
            packed_db.movie_rating_blocks[movie_index][block_index].load(context, in);
        }
    }

    return static_cast<bool>(in);
}

// 벡터의 L2 norm을 계산합니다.
double vector_norm(const vector<double>& values) {
    double accum = 0.0;
    for (double value : values) {
        accum += value * value;
    }
    return std::sqrt(accum);
}

// 벡터를 L2 norm으로 정규화합니다.
vector<double> normalize_vector(const vector<double>& values) {
    const double norm = vector_norm(values);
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
    if (lhs.size() != rhs.size() || lhs.empty()) {
        return 0.0;
    }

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
    return dot / (std::sqrt(lhs_norm) * std::sqrt(rhs_norm));
}

// 주어진 값 이상의 가장 작은 2의 거듭제곱을 반환합니다.
size_t next_power_of_two(size_t value) {
    size_t power = 1;
    while (power < value) {
        power <<= 1;
    }
    return power;
}

// 사용자가 평가한 영화의 인덱스 목록을 찾습니다.
vector<size_t> find_rated_movie_indices(const vector<Movie>& movies) {
    vector<size_t> indices;
    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating >= 0.0) {
            indices.push_back(i);
        }
    }
    return indices;
}

// 사용자의 평가 기반으로 활성 사용자 프로필 벡터를 구축합니다.
vector<double> build_active_user_profile(const vector<Movie>& movies) {
    const vector<size_t> rated_indices = find_rated_movie_indices(movies);
    if (rated_indices.empty()) {
        return {};
    }

    const size_t dim = movies[rated_indices.front()].v_dense.size();
    vector<double> profile(dim, 0.0);
    double total_weight = 0.0;

    for (size_t movie_index : rated_indices) {
        const Movie& movie = movies[movie_index];
        const double weight = std::max(movie.user_rating / 10.0, 0.0);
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

class UserClient {
public:
    UserClient(shared_ptr<SEALContext> context, const PublicKey& public_key)
        : encoder_(*context), encryptor_(*context, public_key), slot_count_(encoder_.slot_count()) {}

    vector<Ciphertext> encrypt_query_profile(const vector<double>& profile, size_t batch_size) {
        vector<Ciphertext> encrypted_dimensions;
        encrypted_dimensions.reserve(profile.size());

        for (double value : profile) {
            vector<double> packed(slot_count_, 0.0);
            for (size_t i = 0; i < batch_size && i < slot_count_; ++i) {
                packed[i] = value;
            }

            Plaintext plaintext;
            encoder_.encode(packed, kScale, plaintext);
            Ciphertext ciphertext;
            encryptor_.encrypt(plaintext, ciphertext);
            encrypted_dimensions.emplace_back(std::move(ciphertext));
        }
        return encrypted_dimensions;
    }

private:
    CKKSEncoder encoder_;
    Encryptor encryptor_;
    size_t slot_count_;
};

class ServiceProvider {
public:
    explicit ServiceProvider(shared_ptr<SEALContext> context)
        : context_(std::move(context)),
          evaluator_(*context_),
          encoder_(*context_),
          slot_count_(encoder_.slot_count()) {}

    size_t slot_count() const {
        return slot_count_;
    }

    size_t batch_size(size_t synthetic_user_count) const {
        return std::min(slot_count_, synthetic_user_count);
    }

    PackedOfflineDatabase pack_offline_database(const OfflineDataset& dataset) {
        PackedOfflineDatabase packed_db;
        packed_db.users_per_batch = batch_size(dataset.synthetic_users.size());
        packed_db.profile_batches = build_profile_batches(dataset, packed_db.users_per_batch);
        packed_db.movie_rating_blocks = build_movie_rating_blocks(dataset, packed_db.profile_batches);
        return packed_db;
    }

    vector<Ciphertext> compute_encrypted_similarities(
        const vector<Ciphertext>& encrypted_query_dimensions,
        const PackedOfflineDatabase& packed_db
    ) {
        vector<Ciphertext> similarity_batches;
        similarity_batches.reserve(packed_db.profile_batches.size());

        for (const PackedUserBatch& batch : packed_db.profile_batches) {
            Ciphertext batch_scores;
            bool initialized = false;

            for (size_t dim_index = 0; dim_index < encrypted_query_dimensions.size(); ++dim_index) {
                Ciphertext term;
                evaluator_.multiply_plain(
                    encrypted_query_dimensions[dim_index],
                    batch.profile_dimension_plains[dim_index],
                    term
                );
                evaluator_.rescale_to_next_inplace(term);

                if (!initialized) {
                    batch_scores = std::move(term);
                    initialized = true;
                } else {
                    if (batch_scores.parms_id() != term.parms_id()) {
                        evaluator_.mod_switch_to_inplace(batch_scores, term.parms_id());
                    }
                    batch_scores.scale() = term.scale();
                    evaluator_.add_inplace(batch_scores, term);
                }
            }

            similarity_batches.emplace_back(std::move(batch_scores));
        }

        return similarity_batches;
    }

    Ciphertext compute_encrypted_candidate_score(
        size_t movie_index,
        const PackedOfflineDatabase& packed_db,
        const vector<Ciphertext>& encrypted_selection_masks,
        const GaloisKeys& galois_keys
    ) {
        Ciphertext total_score;
        bool initialized = false;

        for (size_t batch_index = 0; batch_index < packed_db.profile_batches.size(); ++batch_index) {
            const PackedUserBatch& batch = packed_db.profile_batches[batch_index];
            const Plaintext& rating_plaintext = packed_db.movie_rating_blocks[movie_index][batch_index];

            Ciphertext selected_ratings;
            evaluator_.multiply_plain(
                encrypted_selection_masks[batch_index],
                rating_plaintext,
                selected_ratings
            );
            evaluator_.rescale_to_next_inplace(selected_ratings);
            sum_slots_inplace(selected_ratings, batch.active_user_count, galois_keys);

            if (!initialized) {
                total_score = std::move(selected_ratings);
                initialized = true;
            } else {
                if (total_score.parms_id() != selected_ratings.parms_id()) {
                    evaluator_.mod_switch_to_inplace(total_score, selected_ratings.parms_id());
                }
                total_score.scale() = selected_ratings.scale();
                evaluator_.add_inplace(total_score, selected_ratings);
            }
        }

        return total_score;
    }

private:
    vector<PackedUserBatch> build_profile_batches(
        const OfflineDataset& dataset,
        size_t users_per_batch
    ) {
        if (dataset.synthetic_users.empty()) {
            return {};
        }

        const size_t dim = dataset.synthetic_users.front().profile_vector.size();
        vector<PackedUserBatch> batches;

        for (size_t start = 0; start < dataset.synthetic_users.size(); start += users_per_batch) {
            const size_t active_count = min(users_per_batch, dataset.synthetic_users.size() - start);
            PackedUserBatch batch;
            batch.active_user_count = active_count;
            batch.user_indices.reserve(active_count);
            batch.profile_dimension_plains.reserve(dim);

            for (size_t i = 0; i < active_count; ++i) {
                batch.user_indices.push_back(start + i);
            }

            for (size_t dim_index = 0; dim_index < dim; ++dim_index) {
                vector<double> packed(slot_count_, 0.0);
                for (size_t local_index = 0; local_index < active_count; ++local_index) {
                    const SyntheticUserProfile& profile = dataset.synthetic_users[start + local_index];
                    packed[local_index] = profile.profile_vector[dim_index];
                }

                Plaintext plaintext;
                encoder_.encode(packed, kScale, plaintext);
                batch.profile_dimension_plains.emplace_back(std::move(plaintext));
            }

            batches.emplace_back(std::move(batch));
        }

        return batches;
    }

    vector<vector<Plaintext>> build_movie_rating_blocks(
        const OfflineDataset& dataset,
        const vector<PackedUserBatch>& batches
    ) {
        vector<vector<Plaintext>> movie_rating_blocks(dataset.movies.size());
        for (size_t movie_index = 0; movie_index < dataset.movies.size(); ++movie_index) {
            movie_rating_blocks[movie_index].reserve(batches.size());
            for (const PackedUserBatch& batch : batches) {
                vector<double> packed_ratings(slot_count_, 0.0);
                for (size_t local_index = 0; local_index < batch.active_user_count; ++local_index) {
                    const size_t user_index = batch.user_indices[local_index];
                    packed_ratings[local_index] = dataset.user_movie_ratings[user_index][movie_index];
                }

                Plaintext rating_plaintext;
                encoder_.encode(packed_ratings, kScale, rating_plaintext);
                movie_rating_blocks[movie_index].emplace_back(std::move(rating_plaintext));
            }
        }
        return movie_rating_blocks;
    }

    void sum_slots_inplace(Ciphertext& ciphertext, size_t active_slots, const GaloisKeys& galois_keys) {
        const size_t padded_slots = next_power_of_two(active_slots);
        for (size_t step = 1; step < padded_slots; step <<= 1) {
            Ciphertext rotated;
            evaluator_.rotate_vector(ciphertext, static_cast<int>(step), galois_keys, rotated);
            evaluator_.add_inplace(ciphertext, rotated);
        }
    }

    shared_ptr<SEALContext> context_;
    Evaluator evaluator_;
    CKKSEncoder encoder_;
    size_t slot_count_;
};

class PrivacyServiceProvider {
public:
    PrivacyServiceProvider(
        shared_ptr<SEALContext> context,
        const SecretKey& secret_key,
        const PublicKey& public_key
    )
        : decryptor_(*context, secret_key),
          encryptor_(*context, public_key),
          encoder_(*context),
          slot_count_(encoder_.slot_count()) {}

    NeighborSelection select_top_neighbors(
        const vector<Ciphertext>& encrypted_similarity_batches,
        const PackedOfflineDatabase& packed_db,
        size_t top_l
    ) {
        vector<pair<size_t, double>> scored_users;

        for (size_t batch_index = 0; batch_index < encrypted_similarity_batches.size(); ++batch_index) {
            Plaintext plaintext;
            decryptor_.decrypt(encrypted_similarity_batches[batch_index], plaintext);

            vector<double> decoded;
            encoder_.decode(plaintext, decoded);

            const PackedUserBatch& batch = packed_db.profile_batches[batch_index];
            for (size_t local_index = 0; local_index < batch.active_user_count; ++local_index) {
                scored_users.emplace_back(batch.user_indices[local_index], decoded[local_index]);
            }
        }

        vector<pair<size_t, double>> positive_users;
        copy_if(
            scored_users.begin(),
            scored_users.end(),
            back_inserter(positive_users),
            [](const pair<size_t, double>& entry) { return entry.second > 0.0; }
        );

        vector<pair<size_t, double>>& ranking_source =
            positive_users.empty() ? scored_users : positive_users;
        sort(ranking_source.begin(), ranking_source.end(), [](const auto& lhs, const auto& rhs) {
            return lhs.second > rhs.second;
        });

        if (ranking_source.size() > top_l) {
            ranking_source.resize(top_l);
        }

        unordered_set<size_t> selected_set;
        vector<size_t> selected_user_indices;
        selected_user_indices.reserve(ranking_source.size());
        for (const auto& entry : ranking_source) {
            selected_set.insert(entry.first);
            selected_user_indices.push_back(entry.first);
        }

        vector<Ciphertext> encrypted_masks;
        encrypted_masks.reserve(packed_db.profile_batches.size());
        for (const PackedUserBatch& batch : packed_db.profile_batches) {
            vector<double> mask(slot_count_, 0.0);
            for (size_t local_index = 0; local_index < batch.active_user_count; ++local_index) {
                if (selected_set.find(batch.user_indices[local_index]) != selected_set.end()) {
                    mask[local_index] = 1.0;
                }
            }

            Plaintext plaintext;
            encoder_.encode(mask, kScale, plaintext);
            Ciphertext ciphertext;
            encryptor_.encrypt(plaintext, ciphertext);
            encrypted_masks.emplace_back(std::move(ciphertext));
        }

        return NeighborSelection{std::move(selected_user_indices), std::move(encrypted_masks)};
    }

    double decrypt_first_slot(const Ciphertext& ciphertext) {
        Plaintext plaintext;
        decryptor_.decrypt(ciphertext, plaintext);
        vector<double> decoded;
        encoder_.decode(plaintext, decoded);
        if (decoded.empty()) {
            return 0.0;
        }
        return decoded.front();
    }

private:
    Decryptor decryptor_;
    Encryptor encryptor_;
    CKKSEncoder encoder_;
    size_t slot_count_;
};

vector<size_t> build_candidate_movie_indices(
    const OfflineDataset& dataset,
    const vector<size_t>& selected_user_indices,
    const unordered_set<size_t>& rated_movie_set,
    size_t limit
) {
    unordered_map<size_t, double> candidate_scores;

    for (size_t user_index : selected_user_indices) {
        for (size_t movie_index : dataset.rated_movie_indices_by_user[user_index]) {
            if (rated_movie_set.find(movie_index) != rated_movie_set.end()) {
                continue;
            }
            candidate_scores[movie_index] += dataset.user_movie_ratings[user_index][movie_index];
        }
    }

    vector<pair<size_t, double>> scored_candidates(candidate_scores.begin(), candidate_scores.end());
    sort(scored_candidates.begin(), scored_candidates.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.second > rhs.second;
    });

    if (scored_candidates.size() > limit) {
        scored_candidates.resize(limit);
    }

    vector<size_t> candidate_indices;
    candidate_indices.reserve(scored_candidates.size());
    for (const auto& entry : scored_candidates) {
        candidate_indices.push_back(entry.first);
    }
    return candidate_indices;
}

void print_recommendations(
    const OfflineDataset& dataset,
    const vector<size_t>& ranked_movie_indices
) {
    cout << "\n[Recommendation] 상위 추천 결과\n";
    for (size_t rank = 0; rank < ranked_movie_indices.size() &&
                          rank < kPrintedRecommendationCount; ++rank) {
        const Movie& movie = dataset.movies[ranked_movie_indices[rank]];
        cout << rank + 1 << ". " << movie.title
             << " | final=" << movie.final_score
             << " | cf=" << movie.cf_score
             << " | rerank=" << movie.rerank_score << '\n';
        cout << "   release_date: " << movie.release_date
             << " | vote_average: " << movie.vote_average << '\n';
        if (!movie.overview.empty()) {
            const string summary = movie.overview.size() > 180
                ? movie.overview.substr(0, 180) + "..."
                : movie.overview;
            cout << "   overview: " << summary << "\n";
        }
        cout << '\n';
    }
}

}  // namespace

PrepackStatus build_prepacked_database(const OfflineDataset& dataset, bool force_rebuild) {
    const auto context = create_ckks_context();
    PackedOfflineDatabase packed_db;
    if (!force_rebuild && load_packed_offline_database(*context, dataset, packed_db)) {
        return PrepackStatus::kUpToDate;
    }

    ServiceProvider sp(context);
    packed_db = sp.pack_offline_database(dataset);
    if (!save_packed_offline_database(packed_db)) {
        throw runtime_error("Failed to save prepacked offline database cache.");
    }
    return PrepackStatus::kBuilt;
}

void warmup_recommendation_runtime(const OfflineDataset& dataset) {
    auto runtime = make_unique<RecommendationRuntime>();
    runtime->context = create_ckks_context();

    KeyGenerator keygen(*runtime->context);
    keygen.create_public_key(runtime->public_key);
    runtime->secret_key = keygen.secret_key();
    keygen.create_galois_keys(runtime->galois_keys);

    if (!load_packed_offline_database(*runtime->context, dataset, runtime->packed_db)) {
        cout << "[Load] prepacked offline DB가 없거나 오래되어 다시 생성합니다.\n";
        build_prepacked_database(dataset, true);
        if (!load_packed_offline_database(*runtime->context, dataset, runtime->packed_db)) {
            throw runtime_error("Failed to rebuild prepacked offline database cache.");
        }
    }

    g_runtime = std::move(runtime);
}

void run_recommendation(OfflineDataset& dataset) {
    cout << "\n[Online] synthetic user 기반 추천을 시작합니다.\n";
    const RecommendationTuning tuning{};

    const vector<double> active_profile = build_active_user_profile(dataset.movies);
    if (active_profile.empty()) {
        cout << "[warn] 사용자 평점이 부족하여 profile을 만들 수 없습니다.\n";
        return;
    }

    auto total_start = chrono::high_resolution_clock::now();

    if (!g_runtime) {
        warmup_recommendation_runtime(dataset);
    }

    RecommendationRuntime& runtime = *g_runtime;
    UserClient user(runtime.context, runtime.public_key);
    ServiceProvider sp(runtime.context);
    PrivacyServiceProvider psp(runtime.context, runtime.secret_key, runtime.public_key);
    const PackedOfflineDatabase& packed_db = runtime.packed_db;

    auto t_similarity_start = chrono::high_resolution_clock::now();
    const vector<Ciphertext> encrypted_query =
        user.encrypt_query_profile(active_profile, packed_db.users_per_batch);
    const vector<Ciphertext> encrypted_similarities =
        sp.compute_encrypted_similarities(encrypted_query, packed_db);
    auto t_similarity_end = chrono::high_resolution_clock::now();

    auto t_selection_start = chrono::high_resolution_clock::now();
    NeighborSelection selection =
        psp.select_top_neighbors(encrypted_similarities, packed_db, tuning.top_neighbor_count);
    auto t_selection_end = chrono::high_resolution_clock::now();

    if (selection.selected_user_indices.empty()) {
        cout << "[warn] 선택된 synthetic neighbor가 없습니다.\n";
        return;
    }

    unordered_set<size_t> rated_movie_set;
    for (size_t movie_index : find_rated_movie_indices(dataset.movies)) {
        rated_movie_set.insert(movie_index);
    }

    const vector<size_t> candidate_movie_indices = build_candidate_movie_indices(
        dataset,
        selection.selected_user_indices,
        rated_movie_set,
        tuning.encrypted_candidate_limit
    );
    if (candidate_movie_indices.empty()) {
        cout << "[warn] 추천 후보 영화가 없습니다.\n";
        return;
    }

    auto t_aggregation_start = chrono::high_resolution_clock::now();
    vector<size_t> ranked_movie_indices = candidate_movie_indices;
    for (size_t movie_index : ranked_movie_indices) {
        Ciphertext encrypted_score = sp.compute_encrypted_candidate_score(
            movie_index,
            packed_db,
            selection.encrypted_selection_masks,
            runtime.galois_keys
        );

        const double score_sum = psp.decrypt_first_slot(encrypted_score);
        const double cf_score = score_sum / static_cast<double>(selection.selected_user_indices.size());
        const double rerank_cosine = cosine_similarity(active_profile, dataset.movies[movie_index].v_dense);
        const double rerank_score = std::max(0.0, 0.5 * (rerank_cosine + 1.0));

        dataset.movies[movie_index].cf_score = cf_score;
        dataset.movies[movie_index].rerank_score = rerank_score;
        dataset.movies[movie_index].final_score =
            tuning.cf_weight * cf_score + tuning.rerank_weight * rerank_score;
    }
    auto t_aggregation_end = chrono::high_resolution_clock::now();

    sort(ranked_movie_indices.begin(), ranked_movie_indices.end(), [&](size_t lhs, size_t rhs) {
        return dataset.movies[lhs].final_score > dataset.movies[rhs].final_score;
    });

    auto total_end = chrono::high_resolution_clock::now();

    cout << "[Info] active profile dim: " << active_profile.size() << '\n';
    cout << "[Info] synthetic users: " << dataset.synthetic_users.size()
         << " | selected neighbors: " << selection.selected_user_indices.size() << '\n';
    cout << "[Info] users per packed batch: " << packed_db.users_per_batch << '\n';
    cout << "[Info] packed DB cache: preloaded\n";
    cout << "[Info] encrypted candidates: " << ranked_movie_indices.size() << '\n';
    cout << "[Info] tuning: top_l=" << tuning.top_neighbor_count
         << ", candidate_limit=" << tuning.encrypted_candidate_limit
         << ", cf_weight=" << tuning.cf_weight
         << ", rerank_weight=" << tuning.rerank_weight << '\n';

    print_recommendations(dataset, ranked_movie_indices);

    const chrono::duration<double> similarity_time = t_similarity_end - t_similarity_start;
    const chrono::duration<double> selection_time = t_selection_end - t_selection_start;
    const chrono::duration<double> aggregation_time = t_aggregation_end - t_aggregation_start;
    const chrono::duration<double> total_time = total_end - total_start;

    cout << "[Timing] similarity: " << similarity_time.count() << "s\n";
    cout << "[Timing] selection: " << selection_time.count() << "s\n";
    cout << "[Timing] aggregation: " << aggregation_time.count() << "s\n";
    cout << "[Timing] total online latency: " << total_time.count() << "s\n";
}
