#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

struct Movie {
    std::string id;
    std::string title;
    std::string original_language;
    std::string overview;
    std::string release_date;
    double popularity = 0.0;
    double vote_average = 0.0;
    double user_rating = -1.0;
    double cf_score = 0.0;
    double rerank_score = 0.0;
    double final_score = 0.0;
    std::vector<double> v_dense;
};

struct SyntheticUserProfile {
    std::string user_id;
    std::size_t dominant_prototype = 0;
    std::size_t num_ratings = 0;
    std::vector<double> profile_vector;
};

struct OfflineDataset {
    std::string movie_vectors_path;
    std::string synthetic_profiles_path;
    std::string synthetic_ratings_path;
    std::vector<Movie> movies;
    std::vector<SyntheticUserProfile> synthetic_users;
    std::vector<std::vector<double>> user_movie_ratings;
    std::vector<std::vector<std::size_t>> rated_movie_indices_by_user;
    std::unordered_map<std::string, std::size_t> movie_id_to_index;
    std::unordered_map<std::string, std::size_t> synthetic_user_id_to_index;

    std::size_t vector_dim() const {
        return movies.empty() ? 0 : movies.front().v_dense.size();
    }
};

OfflineDataset load_offline_dataset(
    const std::string& movie_vectors_path,
    const std::string& synthetic_profiles_path,
    const std::string& synthetic_ratings_path
);

void update_user_rating(std::vector<Movie>& movies);
void print_rated_movies(const std::vector<Movie>& movies);
