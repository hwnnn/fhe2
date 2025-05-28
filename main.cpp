#include <iostream>
#include <vector>
#include <fstream>
#include <string>
#include <sstream>
#include <cmath>
#include <seal/seal.h>
#include <direct.h>
#include <algorithm>
#include <random>

using namespace std;
using namespace seal;

// Movie 구조체 정의
struct Movie {
    std::string title;
    std::string original_language;
    std::string overview;
    std::string release_date;
    double popularity;
    double vote_average;
    double user_rating = 0.0; // 사용자가 평가한 점수, 기본값은 0 (평가 안 함)
    double predicted_score = 0.0; // 예측된 점수, 기본값은 0
};

// User 구조체 정의 (복수 사용자 지원)
struct User {
    shared_ptr<CKKSEncoder> encoder;
    shared_ptr<Encryptor> encryptor;
    double scale;
    vector<double> rated_movies;
    Ciphertext enc_rated;

    User() = default;

    User(shared_ptr<SEALContext> context, const PublicKey& pk, const vector<double>& ratings)
        : encoder(make_shared<CKKSEncoder>(*context)),
        encryptor(make_shared<Encryptor>(*context, pk)),
        scale(pow(2.0, 30)), rated_movies(ratings) {
        Plaintext pt;
        encoder->encode(rated_movies, scale, pt);
        encryptor->encrypt(pt, enc_rated);
    }
};

// PSP 정의
struct PSP {
    Decryptor decryptor;
    CKKSEncoder encoder;

    PSP(shared_ptr<SEALContext> context, const SecretKey& sk)
        : decryptor(*context, sk), encoder(*context) {
    }

    vector<double> decrypt_result(const Ciphertext& ct) {
        Plaintext pt;
        decryptor.decrypt(ct, pt);
        vector<double> decoded;
        encoder.decode(pt, decoded);
        return decoded;
    }
};

// SP 정의
struct SP {
    Evaluator evaluator;
    CKKSEncoder encoder;
    Encryptor encryptor;
    shared_ptr<SEALContext> context;
    double scale;

    SP(shared_ptr<SEALContext> context, const PublicKey& pk)
        : evaluator(*context), encoder(*context), encryptor(*context, pk), context(context), scale(pow(2.0, 30)) {
    }

    Ciphertext compute_encrypted_similarity(const Ciphertext& enc_v_dense, const vector<double>& target_dense, const RelinKeys& relin_keys) {
        Plaintext pt_item;
        encoder.encode(target_dense, scale, pt_item);
        Ciphertext enc_result;
        evaluator.multiply_plain(enc_v_dense, pt_item, enc_result);
        evaluator.relinearize_inplace(enc_result, relin_keys);
        evaluator.rescale_to_next_inplace(enc_result);
        return enc_result;
    }

    Ciphertext mask_encrypted_value(const Ciphertext& ct) {
        vector<double> mask(encoder.slot_count(), 0.0);
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_real_distribution<> dis(-10.0, 10.0);
        for (size_t i = 0; i < mask.size(); ++i) {
            mask[i] = dis(gen);
        }
        Plaintext pt_mask;
        encoder.encode(mask, ct.scale(), pt_mask);
        evaluator.mod_switch_to_inplace(pt_mask, ct.parms_id());
        Ciphertext masked;
        evaluator.add_plain(ct, pt_mask, masked);
        return masked;
    }

    Ciphertext approx_compare_threshold(const Ciphertext& encrypted_value, double threshold, const RelinKeys& relin_keys) {
        Plaintext pt_threshold;
        encoder.encode(-threshold, encrypted_value.scale(), pt_threshold);
        evaluator.mod_switch_to_inplace(pt_threshold, encrypted_value.parms_id());

        Ciphertext diff;
        evaluator.add_plain(encrypted_value, pt_threshold, diff);

        Ciphertext squared;
        evaluator.square(diff, squared);
        evaluator.relinearize_inplace(squared, relin_keys);
        evaluator.rescale_to_next_inplace(squared);

        Plaintext pt_one;
        encoder.encode(1.0, squared.scale(), pt_one);
        evaluator.mod_switch_to_inplace(pt_one, squared.parms_id());

        Ciphertext denominator;
        evaluator.add_plain(squared, pt_one, denominator);

            // scale 및 modulus level 맞추기
        if (!util::are_close(squared.scale(), denominator.scale()))
            denominator.scale() = squared.scale();
        if (squared.parms_id() != denominator.parms_id())
            evaluator.mod_switch_to_inplace(denominator, squared.parms_id());

        Ciphertext result;
        evaluator.multiply(squared, denominator, result);
        evaluator.relinearize_inplace(result, relin_keys);
        
            // ✅ rescale 조건부 수행 (필수!)
        if (result.parms_id() != context->last_parms_id()) {
            evaluator.rescale_to_next_inplace(result);
        }
        else {
            std::cerr << "[info] rescale 생략됨: modulus chain 끝\n";
        }

        return result;
    }

};


std::vector<std::string> parse_quoted_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    size_t i = 0, n = line.size();
    while (i < n) {
        while (i < n && (line[i] == ',' || isspace(line[i]))) ++i;
        if (i < n && line[i] == '"') {
            ++i;
            std::string field;
            while (i < n) {
                if (line[i] == '"') {
                    if (i + 1 < n && line[i + 1] == '"') {
                        field += '"';
                        i += 2;
                    }
                    else {
                        ++i;
                        break;
                    }
                }
                else {
                    field += line[i++];
                }
            }
            fields.push_back(field);
        }
        while (i < n && line[i] != ',') ++i;
        if (i < n && line[i] == ',') ++i;
    }
    return fields;
}

std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    size_t end = s.find_last_not_of(" \t\r\n");
    return (start == std::string::npos) ? "" : s.substr(start, end - start + 1);
}

std::string remove_surrounding_quotes(const std::string& s) {
    size_t start = 0, end = s.size();
    while (start < end && s[start] == '"') ++start;
    while (end > start && s[end - 1] == '"') --end;
    return s.substr(start, end - start);
}

std::vector<Movie> load_movies(const std::string& filename) {
    std::vector<Movie> movies;
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "파일을 열 수 없습니다: " << filename << std::endl;
        char cwd[1024];
        _getcwd(cwd, sizeof(cwd));
        std::cerr << "현재 작업 디렉토리: " << cwd << std::endl;
        return movies;
    }

    std::string header;
    std::getline(file, header);

    std::string line;
    while (std::getline(file, line)) {
        auto fields = parse_quoted_csv_line(line);
        if (fields.size() != 6) {
            std::cerr << "필드 개수 오류: " << fields.size() << " (" << line << ")" << std::endl;
            continue;
        }
        for (auto& f : fields) f = remove_surrounding_quotes(trim(f));
        Movie movie;
        movie.title = fields[0];
        movie.original_language = fields[1];
        movie.overview = fields[2];
        movie.release_date = fields[3];
        try {
            if (fields[4].empty() || fields[5].empty()) {
                std::cerr << "빈 숫자 필드: " << line << std::endl;
                continue;
            }
            movie.popularity = std::stod(fields[4]);
            movie.vote_average = std::stod(fields[5]);
            movie.user_rating = 0.0;
        }
        catch (const std::exception& e) {
            std::cerr << "숫자 변환 오류: " << e.what() << " (" << line << ")" << std::endl;
            continue;
        }
        movies.push_back(movie);
    }
    return movies;
}

// 사용자 평가 수집
void collect_user_ratings(vector<User>& users, const shared_ptr<SEALContext>& context, const PublicKey& pk, int user_count, const vector<Movie>& movies) {
    for (int u = 0; u < user_count; ++u) {
        cout << "\n==== 사용자 " << u << "의 평가 입력을 시작합니다 ====" << endl;
        vector<double> ratings(movies.size(), 0.0);
        while (true) {
            cout << "평가할 영화 제목을 입력하세요 (종료하려면 'q'): ";
            string title;
            getline(cin, title);
            if (title == "q") break;
            bool found = false;
            for (size_t i = 0; i < movies.size(); ++i) {
                if (movies[i].title == title) {
                    cout << "평점 입력 (0~10): ";
                    double r; cin >> r; cin.ignore();
                    if (r < 0 || r > 10) break;
                    ratings[i] = r; found = true;
                    cout << "'" << title << "'에 " << r << "점을 입력했습니다.\n"; break;
                }
            }
            if (!found) cout << "해당 제목의 영화를 찾을 수 없습니다.\n";
        }
        users.emplace_back(context, pk, ratings);
    }
}

//void update_user_rating(std::vector<Movie>& movies) {
//    while (true) {
//        std::string input_title;
//        cout << "평가할 영화 제목을 입력하세요 (종료하려면 'q'): ";
//        getline(cin, input_title);
//        if (input_title == "q") break;
//
//        bool found = false;
//        for (auto& movie : movies) {
//            if (movie.title == input_title) {
//                cout << "평점 입력 (0~10): ";
//                double rating;
//                cin >> rating;
//                cin.ignore();
//                if (rating < 0 || rating > 10) {
//                    cout << "유효한 범위를 입력하세요.\n";
//                    break;
//                }
//                movie.user_rating = rating;
//                cout << "'" << movie.title << "'에 " << rating << "점을 입력했습니다.\n";
//                found = true;
//                break;
//            }
//        }
//        if (!found) {
//            cout << "해당 제목의 영화를 찾을 수 없습니다.\n";
//        }
//    }
//}

void print_rated_movies(const std::vector<Movie>& movies) {
    cout << "\n===== 사용자가 평가한 영화 목록 =====\n";
    for (const auto& movie : movies) {
        if (movie.user_rating > 0.0) {
            cout << "제목: " << movie.title << "\n"
                << "  언어: " << movie.original_language << "\n"
                << "  개봉일: " << movie.release_date << "\n"
                << "  인기: " << movie.popularity << "\n"
                << "  평균 평점: " << movie.vote_average << "\n"
                << "  사용자 평점: " << movie.user_rating << "\n"
                << "  줄거리: " << movie.overview.substr(0, 100) << (movie.overview.size() > 100 ? "..." : "") << "\n"
                << "-----------------------------------------\n";
        }
    }
}

Ciphertext compute_cosine_similarity(const Ciphertext& enc_a, const vector<double>& b_ratings, SP& sp, const RelinKeys& relin_keys) {
    Ciphertext numerator = sp.compute_encrypted_similarity(enc_a, b_ratings, relin_keys);
    double b_norm_sq = 0.0;
    for (double val : b_ratings) b_norm_sq += val * val;
    double b_norm = sqrt(b_norm_sq);
    if (b_norm == 0) b_norm = 1e-6;
    Plaintext pt_bnorm;
    sp.encoder.encode(1.0 / b_norm, numerator.scale(), pt_bnorm);
    sp.evaluator.mod_switch_to_inplace(pt_bnorm, numerator.parms_id());
    Ciphertext sim;
    sp.evaluator.multiply_plain(numerator, pt_bnorm, sim);
    return sim;
}

void recommend_all_users(vector<User>& users, vector<Movie>& movies, SP& sp, PSP& psp, RelinKeys& relin_keys) {
    for (size_t u = 0; u < users.size(); ++u) {
        vector<double> predicted_scores(movies.size(), 0.0);
        vector<int> counts(movies.size(), 0);
        for (size_t v = 0; v < users.size(); ++v) {
            if (u == v) continue;
            Ciphertext sim_enc = compute_cosine_similarity(users[u].enc_rated, users[v].rated_movies, sp, relin_keys);
            vector<double> sim_scores = psp.decrypt_result(sim_enc);
            for (size_t i = 0; i < movies.size(); ++i) {
                if (users[u].rated_movies[i] == 0.0 && users[v].rated_movies[i] > 0.0) {
                    predicted_scores[i] += users[v].rated_movies[i] * sim_scores[i];
                    counts[i]++;
                }
            }
        }
        vector<pair<double, Movie>> scored;
        for (size_t i = 0; i < movies.size(); ++i) {
            if (counts[i] > 0) {
                Movie m = movies[i];
                m.predicted_score = predicted_scores[i] / counts[i];
                scored.emplace_back(m.predicted_score, m);
            }
        }
        sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) {
            return a.first > b.first;
            });
        cout << "\n\n================ 사용자 " << u << "에 대한 상위 10개 추천 영화 ================\n";
        for (size_t i = 0; i < min(size_t(10), scored.size()); ++i) {
            const Movie& movie = scored[i].second;
            cout << "\n제목           : " << movie.title
                << "\n언어           : " << movie.original_language
                << "\n개봉일         : " << movie.release_date
                << "\n인기           : " << movie.popularity
                << "\n평균 평점      : " << movie.vote_average
                << "\n예측 평점      : " << movie.predicted_score
                << "\n줄거리         : " << (movie.overview.size() > 200 ? movie.overview.substr(0, 200) + "..." : movie.overview)
                << "\n--------------------------------------------------------------------------------";
        }
    }
}

//// 추가: 전체 추천 수행 (모든 사용자)
//void recommend_all_users(vector<User>& users, vector<Movie>& movies, SP& sp, PSP& psp, RelinKeys& relin_keys) {
//    double threshold = 10.0;
//
//    for (size_t u = 0; u < users.size(); ++u) {
//        vector<double> predicted_scores(movies.size(), 0.0);
//        vector<int> counts(movies.size(), 0);
//
//        for (size_t v = 0; v < users.size(); ++v) {
//            if (u == v) continue;
//
//            Ciphertext sim_enc = sp.compute_encrypted_similarity(users[u].enc_rated, users[v].rated_movies, relin_keys);
//            Ciphertext masked_sim = sp.mask_encrypted_value(sim_enc);
//            Ciphertext comp_result = sp.approx_compare_threshold(masked_sim, threshold, relin_keys);
//
//            vector<double> comp_flags = psp.decrypt_result(comp_result);
//
//            for (size_t i = 0; i < movies.size(); ++i) {
//                if (users[u].rated_movies[i] == 0.0 && users[v].rated_movies[i] > 0.0 && comp_flags[i] > 0.5) {
//                    predicted_scores[i] += users[v].rated_movies[i];
//                    counts[i]++;
//                }
//            }
//        }
//
//             // 평균 예측 점수 계산
//        for (size_t i = 0; i < movies.size(); ++i) {
//            if (counts[i] > 0) {
//                movies[i].predicted_score = predicted_scores[i] / counts[i];
//            }
//            else {
//                movies[i].predicted_score = 0.0;
//            }
//        }
//
//             // 정렬 (예측 점수 기준 내림차순)
//        vector<Movie> sorted_movies = movies;
//        sort(sorted_movies.begin(), sorted_movies.end(), [](const Movie& a, const Movie& b) {
//            return a.predicted_score > b.predicted_score;
//            });
//
//        cout << "\n\n=========================== 사용자 " << u << "에 대한 상위 30개 추천 결과 ===========================\n\n";
//
//        int shown = 0;
//        for (const auto& movie : sorted_movies) {
//            if (movie.predicted_score > 0.0) {
//                cout << "제목           : " << movie.title << "\n"
//                    << "언어           : " << movie.original_language << "\n"
//                    << "개봉일         : " << movie.release_date << "\n"
//                    << "인기           : " << movie.popularity << "\n"
//                    << "평균 평점      : " << movie.vote_average << "\n"
//                    << "예측된 평점    : " << movie.predicted_score << "\n"
//                    << "줄거리         : " << (movie.overview.length() > 200 ? movie.overview.substr(0, 200) + "..." : movie.overview) << "\n"
//                    << "--------------------------------------------------------------------------------\n";
//
//                if (++shown >= 30) break;
//            }
//        }
//
//        if (shown == 0) {
//            cout << "추천할 영화가 없습니다.\n";
//        }
//    }
//}


int main() {
    auto movies = load_movies("output1.csv");
    //update_user_rating(movies);
    //print_rated_movies(movies);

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

    PSP psp(context, sk);
    SP sp(context, pk);
    CKKSEncoder encoder(*context);
    Encryptor encryptor(*context, pk);

    double scale = pow(2.0, 30);
    vector<User> users;

    //vector<double> ratings1(movies.size(), 0.0);
    //vector<double> ratings2(movies.size(), 0.0);
    //vector<double> ratings3(movies.size(), 0.0);

    //for (size_t i = 0; i < movies.size(); ++i) {
    //    if (i % 3 == 0) ratings1[i] = movies[i].vote_average;
    //    if (i % 3 == 1) ratings2[i] = movies[i].vote_average;
    //    if (i % 3 == 2) ratings3[i] = movies[i].vote_average;
    //}

    //users.emplace_back(context, pk, ratings1);
    //users.emplace_back(context, pk, ratings2);
    //users.emplace_back(context, pk, ratings3);

    //recommend_all_users(users, movies, sp, psp, relin_keys);
    collect_user_ratings(users, context, pk, 5, movies);
    recommend_all_users(users, movies, sp, psp, relin_keys);

    return 0;
}
