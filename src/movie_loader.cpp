/*
 * File: movie_loader.cpp
 * Description:
 *     CSV 파일에서 영화 벡터, Synthetic user 프로필, 평점 데이터를 파싱하고 로드합니다.
 *     따옴표를 포함한 CSV 파싱, 벡터 읽기, 데이터 통합을 담당합니다.
 */
#include "movie_loader.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace std;

namespace {

// CSV 라인을 따옴표를 고려하여 파싱합니다.
vector<string> parse_quoted_csv_line(const string& line) {
    vector<string> tokens;
    string current;
    bool in_quotes = false;

    for (size_t i = 0; i < line.size(); ++i) {
        char ch = line[i];
        if (ch == '"') {
            if (in_quotes && i + 1 < line.size() && line[i + 1] == '"') {
                current += '"';
                ++i;
            } else {
                in_quotes = !in_quotes;
            }
        } else if (ch == ',' && !in_quotes) {
            tokens.push_back(current);
            current.clear();
        } else {
            current += ch;
        }
    }
    tokens.push_back(current);
    return tokens;
}

// 따옴표로 감싼 문자열에서 따옴표를 제거합니다.
string strip_quotes(const string& value) {
    size_t start = 0;
    size_t end = value.size();
    while (start < end && value[start] == '"') {
        ++start;
    }
    while (end > start && value[end - 1] == '"') {
        --end;
    }
    return value.substr(start, end - start);
}

// CSV 헤더 라인을 파싱하여 컬럼명 배열을 반환합니다.
vector<string> parse_header(ifstream& file, const string& filename) {
    string header_line;
    if (!getline(file, header_line)) {
        throw runtime_error("CSV header not found: " + filename);
    }

    vector<string> header = parse_quoted_csv_line(header_line);
    for (string& token : header) {
        token = strip_quotes(token);
    }
    return header;
}

// 컬럼명 배열에서 컬럼명-索引 맵을 생성합니다.
unordered_map<string, size_t> build_column_index(const vector<string>& header) {
    unordered_map<string, size_t> index;
    for (size_t i = 0; i < header.size(); ++i) {
        index.emplace(header[i], i);
    }
    return index;
}

// 컬럼명이 지정된 접두사+숫자 형식인지 확인합니다.
bool is_numbered_vector_column(const string& column_name, const string& prefix) {
    if (column_name.rfind(prefix, 0) != 0) {
        return false;
    }
    if (column_name.size() <= prefix.size()) {
        return false;
    }
    return all_of(
        column_name.begin() + static_cast<long>(prefix.size()),
        column_name.end(),
        [](unsigned char ch) { return std::isdigit(ch) != 0; }
    );
}

// 특정 접두사로 시작하는 모든 벡터 컬럼의 인덱스를 찾습니다.
vector<size_t> find_vector_columns(const vector<string>& header, const string& prefix) {
    vector<size_t> indices;
    for (size_t i = 0; i < header.size(); ++i) {
        if (is_numbered_vector_column(header[i], prefix)) {
            indices.push_back(i);
        }
    }
    return indices;
}

// 문자열을 double로 파닱하며, 죤늤 시 기본값을 반환합니다.
double parse_double_or_default(const string& raw_value, double default_value = 0.0) {
    if (raw_value.empty()) {
        return default_value;
    }
    try {
        return stod(raw_value);
    } catch (...) {
        return default_value;
    }
}

// 문자열을 size_t로 파닱하며, 죤늤 시 기본값을 반환합니다.
size_t parse_size_or_default(const string& raw_value, size_t default_value = 0) {
    if (raw_value.empty()) {
        return default_value;
    }
    try {
        return static_cast<size_t>(stoul(raw_value));
    } catch (...) {
        return default_value;
    }
}

// 영화 벡터 CSV 파일을 로드하여 Movie 리스트로 반환합니다.
vector<Movie> load_movie_vectors_csv(
    const string& filename,
    unordered_map<string, size_t>& movie_id_to_index
) {
    ifstream file(filename);
    if (!file.is_open()) {
        throw runtime_error("Cannot open movie vectors CSV: " + filename);
    }

    const vector<string> header = parse_header(file, filename);
    const unordered_map<string, size_t> columns = build_column_index(header);
    const vector<size_t> vector_columns = find_vector_columns(header, "v");

    const vector<string> required = {
        "id",
        "title",
        "original_language",
        "overview",
        "release_date",
        "popularity",
        "vote_average",
    };
    for (const string& column : required) {
        if (columns.find(column) == columns.end()) {
            throw runtime_error("Missing required column in movie vectors CSV: " + column);
        }
    }
    if (vector_columns.empty()) {
        throw runtime_error("No dense vector columns found in movie vectors CSV.");
    }

    vector<Movie> movies;
    string line;
    size_t line_number = 1;
    while (getline(file, line)) {
        ++line_number;
        vector<string> tokens = parse_quoted_csv_line(line);
        for (string& token : tokens) {
            token = strip_quotes(token);
        }
        if (tokens.size() < header.size()) {
            tokens.resize(header.size());
        }

        Movie movie;
        movie.id = tokens[columns.at("id")];
        movie.title = tokens[columns.at("title")];
        movie.original_language = tokens[columns.at("original_language")];
        movie.overview = tokens[columns.at("overview")];
        movie.release_date = tokens[columns.at("release_date")];
        movie.popularity = parse_double_or_default(tokens[columns.at("popularity")]);
        movie.vote_average = parse_double_or_default(tokens[columns.at("vote_average")]);

        movie.v_dense.reserve(vector_columns.size());
        for (size_t column_index : vector_columns) {
            movie.v_dense.push_back(parse_double_or_default(tokens[column_index]));
        }

        if (movie.id.empty()) {
            cerr << "[warn] movie id missing at line " << line_number << ", skipping.\n";
            continue;
        }

        movie_id_to_index.emplace(movie.id, movies.size());
        movies.emplace_back(std::move(movie));
    }
    return movies;
}

// Synthetic user 프로필 CSV 파일을 로드합니다.
vector<SyntheticUserProfile> load_synthetic_profiles_csv(
    const string& filename,
    unordered_map<string, size_t>& synthetic_user_id_to_index
) {
    ifstream file(filename);
    if (!file.is_open()) {
        throw runtime_error("Cannot open synthetic profiles CSV: " + filename);
    }

    const vector<string> header = parse_header(file, filename);
    const unordered_map<string, size_t> columns = build_column_index(header);
    const vector<size_t> vector_columns = find_vector_columns(header, "profile_v");

    const vector<string> required = {"user_id", "dominant_prototype", "num_ratings"};
    for (const string& column : required) {
        if (columns.find(column) == columns.end()) {
            throw runtime_error("Missing required column in synthetic profiles CSV: " + column);
        }
    }
    if (vector_columns.empty()) {
        throw runtime_error("No profile vector columns found in synthetic profiles CSV.");
    }

    vector<SyntheticUserProfile> profiles;
    string line;
    while (getline(file, line)) {
        vector<string> tokens = parse_quoted_csv_line(line);
        for (string& token : tokens) {
            token = strip_quotes(token);
        }
        if (tokens.size() < header.size()) {
            tokens.resize(header.size());
        }

        SyntheticUserProfile profile;
        profile.user_id = tokens[columns.at("user_id")];
        profile.dominant_prototype = parse_size_or_default(tokens[columns.at("dominant_prototype")]);
        profile.num_ratings = parse_size_or_default(tokens[columns.at("num_ratings")]);
        profile.profile_vector.reserve(vector_columns.size());
        for (size_t column_index : vector_columns) {
            profile.profile_vector.push_back(parse_double_or_default(tokens[column_index]));
        }

        if (profile.user_id.empty()) {
            continue;
        }

        synthetic_user_id_to_index.emplace(profile.user_id, profiles.size());
        profiles.emplace_back(std::move(profile));
    }
    return profiles;
}

void load_synthetic_ratings_csv(
    const string& filename,
    OfflineDataset& dataset
) {
    ifstream file(filename);
    if (!file.is_open()) {
        throw runtime_error("Cannot open synthetic ratings CSV: " + filename);
    }

    const vector<string> header = parse_header(file, filename);
    const unordered_map<string, size_t> columns = build_column_index(header);
    const vector<string> required = {"user_id", "movie_id", "rating"};
    for (const string& column : required) {
        if (columns.find(column) == columns.end()) {
            throw runtime_error("Missing required column in synthetic ratings CSV: " + column);
        }
    }

    dataset.user_movie_ratings.assign(
        dataset.synthetic_users.size(),
        vector<double>(dataset.movies.size(), 0.0)
    );
    dataset.rated_movie_indices_by_user.assign(dataset.synthetic_users.size(), {});

    string line;
    size_t skipped_rows = 0;
    while (getline(file, line)) {
        vector<string> tokens = parse_quoted_csv_line(line);
        for (string& token : tokens) {
            token = strip_quotes(token);
        }
        if (tokens.size() < header.size()) {
            tokens.resize(header.size());
        }

        const string& user_id = tokens[columns.at("user_id")];
        const string& movie_id = tokens[columns.at("movie_id")];

        auto user_it = dataset.synthetic_user_id_to_index.find(user_id);
        auto movie_it = dataset.movie_id_to_index.find(movie_id);
        if (user_it == dataset.synthetic_user_id_to_index.end() ||
            movie_it == dataset.movie_id_to_index.end()) {
            ++skipped_rows;
            continue;
        }

        const size_t user_index = user_it->second;
        const size_t movie_index = movie_it->second;
        const double rating = parse_double_or_default(tokens[columns.at("rating")]);

        if (dataset.user_movie_ratings[user_index][movie_index] <= 0.0 && rating > 0.0) {
            dataset.rated_movie_indices_by_user[user_index].push_back(movie_index);
        }
        dataset.user_movie_ratings[user_index][movie_index] = rating;
    }

    if (skipped_rows > 0) {
        cerr << "[warn] skipped synthetic rating rows: " << skipped_rows << '\n';
    }
}

string to_lower_copy(string value) {
    transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

vector<size_t> find_matching_movie_indices(
    const vector<Movie>& movies,
    const string& title_query
) {
    vector<size_t> exact_matches;
    vector<size_t> partial_matches;
    const string lowered_query = to_lower_copy(title_query);

    for (size_t i = 0; i < movies.size(); ++i) {
        const string lowered_title = to_lower_copy(movies[i].title);
        if (lowered_title == lowered_query) {
            exact_matches.push_back(i);
        } else if (lowered_title.find(lowered_query) != string::npos) {
            partial_matches.push_back(i);
        }
    }

    if (!exact_matches.empty()) {
        return exact_matches;
    }
    return partial_matches;
}

}  // namespace

OfflineDataset load_offline_dataset(
    const string& movie_vectors_path,
    const string& synthetic_profiles_path,
    const string& synthetic_ratings_path
) {
    OfflineDataset dataset;
    dataset.movie_vectors_path = movie_vectors_path;
    dataset.synthetic_profiles_path = synthetic_profiles_path;
    dataset.synthetic_ratings_path = synthetic_ratings_path;
    dataset.movies = load_movie_vectors_csv(movie_vectors_path, dataset.movie_id_to_index);
    dataset.synthetic_users = load_synthetic_profiles_csv(
        synthetic_profiles_path,
        dataset.synthetic_user_id_to_index
    );
    load_synthetic_ratings_csv(synthetic_ratings_path, dataset);
    return dataset;
}

void update_user_rating(vector<Movie>& movies) {
    cout << "\n[User] 시청한 영화 평점을 입력합니다.\n";
    while (true) {
        string title;
        cout << "평가할 영화 제목 입력 (종료:q): ";
        getline(cin, title);
        if (title == "q") {
            break;
        }
        if (title.empty()) {
            continue;
        }

        vector<size_t> matches = find_matching_movie_indices(movies, title);
        if (matches.empty()) {
            cout << "제목을 찾을 수 없습니다.\n";
            continue;
        }

        size_t selected_index = matches.front();
        if (matches.size() > 1) {
            cout << "여러 영화가 검색되었습니다.\n";
            const size_t show_count = min<size_t>(5, matches.size());
            for (size_t i = 0; i < show_count; ++i) {
                const Movie& movie = movies[matches[i]];
                cout << "  [" << (i + 1) << "] " << movie.title
                     << " (" << movie.release_date << ")\n";
            }
            cout << "번호 선택 (기본 1): ";
            string selection;
            getline(cin, selection);
            if (!selection.empty()) {
                try {
                    const size_t one_based = static_cast<size_t>(stoul(selection));
                    if (one_based >= 1 && one_based <= show_count) {
                        selected_index = matches[one_based - 1];
                    }
                } catch (...) {
                }
            }
        }

        double rating = -1.0;
        cout << "평점(0~10): ";
        cin >> rating;
        cin.ignore(numeric_limits<streamsize>::max(), '\n');

        if (rating < 0.0 || rating > 10.0) {
            cout << "범위 오류: 0~10 사이 값을 입력하세요.\n";
            continue;
        }

        movies[selected_index].user_rating = rating;
        cout << "입력 완료: " << movies[selected_index].title
             << " -> " << rating << '\n';
    }
}

void print_rated_movies(const vector<Movie>& movies) {
    cout << "\n===== 사용자가 평가한 영화 =====\n";
    bool has_rated_movie = false;
    for (const Movie& movie : movies) {
        if (movie.user_rating >= 0.0) {
            cout << "- " << movie.title << " (평점 " << movie.user_rating << ")\n";
            has_rated_movie = true;
        }
    }
    if (!has_rated_movie) {
        cout << "(입력된 평점 없음)\n";
    }
}
