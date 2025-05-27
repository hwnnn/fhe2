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

// User 구조체 정의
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

// PSP (Private Service Provider) 구조체 정의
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

// SP (Service Provider) 구조체 정의
struct SP {
    Evaluator evaluator;
    CKKSEncoder encoder;
    Encryptor encryptor;
    double scale;
    shared_ptr<SEALContext> context;

    SP(shared_ptr<SEALContext> context, const PublicKey& pk)
        : evaluator(*context), encoder(*context), encryptor(*context, pk), context(context), scale(pow(2.0, 40)) {
    }

    Ciphertext compute_encrypted_similarity(
        const Ciphertext& enc_v_dense,
        const vector<double>& target_dense,
        const RelinKeys& relin_keys) {

        Plaintext pt_item;
        encoder.encode(target_dense, scale, pt_item);

        Ciphertext enc_result;
        evaluator.multiply_plain(enc_v_dense, pt_item, enc_result);
        evaluator.relinearize_inplace(enc_result, relin_keys);
        evaluator.rescale_to_next_inplace(enc_result);

        return enc_result;
    }

    Ciphertext mask_and_send_to_psp(const Ciphertext& ct) {
        vector<double> mask;
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_real_distribution<> dis(-10.0, 10.0);
        for (size_t i = 0; i < encoder.slot_count(); ++i)
            mask.push_back(dis(gen));

        Plaintext pt_mask;
        encoder.encode(mask, ct.scale(), pt_mask);

        evaluator.mod_switch_to_inplace(pt_mask, ct.parms_id());

        Ciphertext masked_ct;
        evaluator.add_plain(ct, pt_mask, masked_ct);
        return masked_ct;
    }


    vector<size_t> filter_similar_users(const vector<double>& sims, double threshold) {
        vector<size_t> indices;
        for (size_t i = 0; i < sims.size(); ++i) {
            if (sims[i] >= threshold) indices.push_back(i);
        }
        return indices;
    }
};

// 큰따옴표로 감싸진 CSV 필드 파싱 함수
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

void update_user_rating(std::vector<Movie>& movies) {
    while (true) {
        std::string input_title;
        cout << "평가할 영화 제목을 입력하세요 (종료하려면 'q'): ";
        getline(cin, input_title);
        if (input_title == "q") break;

        bool found = false;
        for (auto& movie : movies) {
            if (movie.title == input_title) {
                cout << "평점 입력 (0~10): ";
                double rating;
                cin >> rating;
                cin.ignore(); // flush newline
                if (rating < 0 || rating > 10) {
                    cout << "유효한 범위를 입력하세요.\n";
                    break;
                }
                movie.user_rating = rating;
                cout << "'" << movie.title << "'에 " << rating << "점을 입력했습니다.\n";
                found = true;
                break;
            }
        }
        if (!found) {
            cout << "해당 제목의 영화를 찾을 수 없습니다.\n";
        }
    }
}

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

void recommend_packed_protocol(vector<Movie>& movies) {
    cout << "\n===== [Private Recommendation Protocol 시작] =====\n";

    EncryptionParameters parms(scheme_type::ckks);
    parms.set_poly_modulus_degree(8192);
    parms.set_coeff_modulus(CoeffModulus::Create(8192, { 60, 40, 40, 60 }));
    auto context = make_shared<SEALContext>(parms);

    KeyGenerator keygen(*context);
    PublicKey public_key;
    keygen.create_public_key(public_key);
    SecretKey secret_key = keygen.secret_key();
    RelinKeys relin_keys;
    keygen.create_relin_keys(relin_keys);

    SP sp(context, public_key);
    User user(context, public_key);
    PSP psp(context, secret_key);

    vector<size_t> dense_indices;
    vector<double> v_dense;
    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating > 0.0) {
            dense_indices.push_back(i);
            v_dense.push_back(movies[i].user_rating);
        }
    }
    if (v_dense.empty()) {
        cout << "사용자 평가 데이터가 없습니다.\n";
        return;
    }

    Ciphertext enc_v_dense = user.encrypt_dense_vector(v_dense);

    vector<double> similarity_vector(movies.size(), 0.0);

    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating > 0.0) continue;

        vector<double> item_vec;
        for (size_t j : dense_indices)
            item_vec.push_back(movies[j].vote_average);

        Ciphertext enc_sim = sp.compute_encrypted_similarity(enc_v_dense, item_vec, relin_keys);
        Ciphertext masked = sp.mask_and_send_to_psp(enc_sim);

        vector<double> sim_decrypted = psp.decrypt_result(masked);
        double sim_score = accumulate(sim_decrypted.begin(), sim_decrypted.end(), 0.0);
        similarity_vector[i] = sim_score;
    }

    double threshold = 10.0;
    vector<size_t> similar_indices = sp.filter_similar_users(similarity_vector, threshold);

    for (size_t i = 0; i < movies.size(); ++i) {
        if (movies[i].user_rating > 0.0) continue;
        if (find(similar_indices.begin(), similar_indices.end(), i) != similar_indices.end()) {
            movies[i].predicted_score = similarity_vector[i];
        }
        else {
            movies[i].predicted_score = 0.0;
        }
    }

    sort(movies.begin(), movies.end(), [](const Movie& a, const Movie& b) {
        return a.predicted_score > b.predicted_score;
        });

    cout << "\n===== 추천 영화 TOP 30 (암호 기반 계산 결과) =====\n";
    int count = 0;
    for (const auto& m : movies) {
        if (m.user_rating > 0.0 || m.predicted_score <= 0.0) continue;
        cout << m.title << " (예상 점수: " << m.predicted_score << ")\n";
        if (++count >= 30) break;
    }
}

int main() {
    vector<Movie> movies = load_movies("output1.csv");
    cout << "영화 수: " << movies.size() << endl;
    update_user_rating(movies);
    print_rated_movies(movies);
    recommend_packed_protocol(movies);
    return 0;
}