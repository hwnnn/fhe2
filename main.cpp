// he_movie_recommender.cpp
// Visual Studio 2022 / C++ / Microsoft SEAL 기반 - 암호화 영화 추천 시스템

#include <iostream>
#include <vector>
#include <fstream>
#include <string>
#include <sstream>
#include <cmath>
#include <seal/seal.h>
#include <direct.h> // _getcwd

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
};

// 큰따옴표로 감싸진 CSV 필드 파싱 함수
std::vector<std::string> parse_quoted_csv_line(const std::string& line) {
    std::vector<std::string> fields;
    size_t i = 0, n = line.size();
    while (i < n) {
        // 공백 및 구분자 건너뛰기
        while (i < n && (line[i] == ',' || isspace(line[i]))) ++i;
        if (i < n && line[i] == '"') {
            ++i; // 시작 "
            std::string field;
            while (i < n) {
                if (line[i] == '"') {
                    if (i + 1 < n && line[i + 1] == '"') {
                        // 이스케이프된 큰따옴표
                        field += '"';
                        i += 2;
                    } else {
                        ++i; // 끝 "
                        break;
                    }
                } else {
                    field += line[i++];
                }
            }
            fields.push_back(field);
        }
        // 다음 구분자(,)로 이동
        while (i < n && line[i] != ',') ++i;
        if (i < n && line[i] == ',') ++i;
    }
    return fields;
}

// 문자열 앞뒤 공백 제거 함수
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

// CSV 파일에서 영화 데이터 로드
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
    std::getline(file, header); // 헤더 무시

    std::string line;
    while (std::getline(file, line)) {
        auto fields = parse_quoted_csv_line(line);
        if (fields.size() != 6) {
            std::cerr << "필드 개수 오류: " << fields.size() << " (" << line << ")" << std::endl;
            continue;
        }
        // 모든 필드에서 앞뒤 큰따옴표 제거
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
        } catch (const std::exception& e) {
            std::cerr << "숫자 변환 오류: " << e.what() << " (" << line << ")" << std::endl;
            continue;
        }
        movies.push_back(movie);
    }
    return movies;
}

// ----- main ----- //
int main() {
    vector<Movie> movies = load_movies("output.csv");
	cout << "영화 수: " << movies.size() << endl;
}