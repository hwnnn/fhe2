#include "cf.hpp"
#include "movie_loader.hpp"

#include <filesystem>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::string resolve_existing_path(const std::vector<std::string>& candidates) {
    namespace fs = std::filesystem;
    for (const auto& candidate : candidates) {
        if (fs::exists(candidate)) {
            return candidate;
        }
    }
    throw std::runtime_error("Required data file not found.");
}

}  // namespace

int main() {
    try {
        const std::string movie_vectors_path = resolve_existing_path({
            "data/movie_vectors.csv",
        });
        const std::string synthetic_profiles_path = resolve_existing_path({
            "data/synthetic_user_profiles.csv",
        });
        const std::string synthetic_ratings_path = resolve_existing_path({
            "data/synthetic_user_ratings.csv",
        });

        std::cout << "[Load] 오프라인 산출물을 읽는 중입니다.\n";
        OfflineDataset dataset = load_offline_dataset(
            movie_vectors_path,
            synthetic_profiles_path,
            synthetic_ratings_path
        );

        std::cout << "[Done] movie vectors: " << dataset.movies.size() << '\n';
        std::cout << "[Done] synthetic users: " << dataset.synthetic_users.size() << '\n';
        std::cout << "[Done] vector dim: " << dataset.vector_dim() << "\n\n";

        std::cout << "[Load] prepacked offline DB를 메모리에 올리는 중입니다.\n";
        const auto warmup_start = std::chrono::high_resolution_clock::now();
        warmup_recommendation_runtime(dataset);
        const auto warmup_end = std::chrono::high_resolution_clock::now();
        const std::chrono::duration<double> warmup_time = warmup_end - warmup_start;
        std::cout << "[Done] packed runtime warmup: " << warmup_time.count() << "s\n";

        update_user_rating(dataset.movies);
        print_rated_movies(dataset.movies);
        run_recommendation(dataset);
    } catch (const std::exception& ex) {
        std::cerr << "[error] " << ex.what() << '\n';
        return 1;
    }

    return 0;
}
