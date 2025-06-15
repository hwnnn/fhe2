#include <iostream>
#include <vector>
#include "movie_loader.hpp"

// 외부 함수 (packed/unpacked 모드)
void run_packed_recommendation(std::vector<Movie>& movies);
void run_unpacked_recommendation(std::vector<Movie>& movies);

int main() {
    std::cout << "[📂 csv 파일을 읽어오고 있습니다...]\n";
    std::vector<Movie> movies = load_movies_with_dense_vector("dense_vectors.csv");
    std::cout << "\n[✅ CSV 파일 로딩 완료]\n";
    std::cout << "총 영화 수: " << movies.size() << "\n\n";

    update_user_rating(movies);
    print_rated_movies(movies);

    std::string mode;
    std::cout << "\n[🧩 모드 선택] packed / unpacked 중 입력: ";
    std::getline(std::cin, mode);

    if (mode == "packed") {
        run_packed_recommendation(movies);
    }
    else if (mode == "unpacked") {
        run_unpacked_recommendation(movies);
    }
    else {
        std::cout << "잘못된 모드입니다. 프로그램을 종료합니다.\n";
    }

    return 0;
}