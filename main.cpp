#include <iostream>
#include <vector>
#include "movie_loader.hpp"

void run_recommendation(std::vector<Movie>& movies);

int main() {
    std::cout << "[📂 csv 파일을 읽어오고 있습니다...]\n";
    std::vector<Movie> movies = load_movies_with_dense_vector("dense_vectors.csv");
    std::cout << "\n[✅ CSV 파일 로딩 완료]\n";
    std::cout << "총 영화 수: " << movies.size() << "\n\n";

    update_user_rating(movies);
    print_rated_movies(movies);

    run_recommendation(movies);

    return 0;
}