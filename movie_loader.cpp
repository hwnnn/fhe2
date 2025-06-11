#include "movie_loader.hpp"
#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cmath>

std::vector<Movie> load_movies_with_dense_vector(const std::string& filename) {
    std::vector<Movie> movies;
    std::ifstream file(filename);
    if (!file.is_open()) {
        std::cerr << "파일 열기 실패: " << filename << std::endl;
        return movies;
    }

    std::string header_line;
    std::getline(file, header_line);  // 첫 줄 (헤더) 스킵

    std::string line;
    while (std::getline(file, line)) {
        std::stringstream ss(line);
        std::string cell;

        Movie m;
        std::vector<std::string> tokens;

        // Todo: overview에 ',' 포함된 것 고려하기.
        while (std::getline(ss, cell, ',')) {
            tokens.push_back(cell);
        }

        if (tokens.size() < 6) {
            std::cerr << "잘못된 행 (열 부족): " << line << std::endl;
            continue;
        }

        m.title = tokens[0];
        m.original_language = tokens[1];
        m.overview = tokens[2];
        m.release_date = tokens[3];
        m.popularity = std::stod(tokens[4]);
        m.vote_average = std::stod(tokens[5]);

        // dense vector 파싱
        for (size_t i = 6; i < tokens.size(); ++i) {
            try {
                m.v_dense.push_back(std::stod(tokens[i]));
            }
            catch (...) {
                m.v_dense.push_back(0.0);  // 오류 시 기본값
            }
        }

        movies.push_back(m);
    }

    return movies;
}

// 사용자가 영화 제목을 입력하고, 해당 영화에 평점을 부여하는 함수
void update_user_rating(std::vector<Movie>& movies) {
    while (true) {
        std::string input_title;
        std::cout << "평가할 영화 제목을 입력하세요 (종료하려면 'q'): ";
        std::getline(std::cin, input_title);

        if (input_title == "q") break;

        bool found = false;
        for (auto& movie : movies) {
            if (movie.title == input_title) {
                std::cout << "평점 입력 (0~10): ";
                double rating;
                std::cin >> rating;
                std::cin.ignore(); // flush newline

                if (rating < 0 || rating > 10) {
                    std::cout << "유효한 평점 범위를 입력하세요 (0~10).\n";
                    break;
                }

                movie.user_rating = rating;
                std::cout << "'" << movie.title << "'에 " << rating << "점을 입력했습니다.\n";
                found = true;
                break;
            }
        }

        if (!found) {
            std::cout << "해당 제목의 영화를 찾을 수 없습니다.\n";
        }
    }
}

// 사용자가 평점을 입력한 영화들의 정보를 출력하는 함수
void print_rated_movies(const std::vector<Movie>& movies) {
    std::cout << "\n===== 사용자가 평가한 영화 목록 =====\n";
    for (const auto& movie : movies) {
        if (movie.user_rating > 0.0) {
            std::cout << "제목: " << movie.title << "\n"
                << "  언어: " << movie.original_language << "\n"
                << "  개봉일: " << movie.release_date << "\n"
                << "  인기: " << movie.popularity << "\n"
                << "  평균 평점: " << movie.vote_average << "\n"
                << "  사용자 평점: " << movie.user_rating << "\n"
                << "  줄거리: " << (movie.overview.size() > 100 ? movie.overview.substr(0, 100) + "..." : movie.overview) << "\n"
                << "-----------------------------------------\n";
        }
    }
}