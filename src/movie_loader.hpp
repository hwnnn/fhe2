#pragma once
#include <string>
#include <vector>

// 영화 정보를 저장하는 구조체
struct Movie {
    std::string title;
    std::string original_language;
    std::string overview;
    std::string release_date;
    double popularity;
    double vote_average;
    double user_rating = 0.0; // 사용자가 입력한 평점
    double predicted_score = 0.0; // 예측된 평점 (추천 점수)
    std::vector<double> v_dense; // 전처리된 dense vector
};

// 함수 선언
std::vector<Movie> load_movies_with_dense_vector(const std::string& filename);
void update_user_rating(std::vector<Movie>& movies);
void print_rated_movies(const std::vector<Movie>& movies);