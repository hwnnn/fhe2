#include <iostream>
#include <vector>
#include <fstream>
#include <string>
#include <sstream>
#include <cmath>
#include <seal/seal.h>
#include <direct.h>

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

int main() {
    vector<Movie> movies = load_movies("output.csv");
    cout << "영화 수: " << movies.size() << endl;
    update_user_rating(movies);
    print_rated_movies(movies);
    return 0;
}