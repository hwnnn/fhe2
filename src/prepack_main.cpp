/*
 * File: prepack_main.cpp
 * Description:
 *     Offline dataset을 기반으로 prepacked offline database를 생성합니다.
 *     Synthetic profile과 rating을 SEAL packed plaintext로 변환하여 캐시합니다.
 */
#include "cf.hpp"
#include "movie_loader.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

// 후보 경로 목록 중 존재하는 경로를 찾습니다.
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

// Prepacked offline database를 구축하는 prepack 프로세스입니다.
int main(int argc, char* argv[]) {
    try {
        bool force_rebuild = false;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--force") {
                force_rebuild = true;
            } else {
                throw std::runtime_error("Unsupported argument. Only --force is supported.");
            }
        }

        const std::string movie_vectors_path = resolve_existing_path({
            "data/movie_vectors.csv",
        });
        const std::string synthetic_profiles_path = resolve_existing_path({
            "data/synthetic_user_profiles.csv",
        });
        const std::string synthetic_ratings_path = resolve_existing_path({
            "data/synthetic_user_ratings.csv",
        });

        std::cout << "[Prepack] 오프라인 산출물을 읽는 중입니다.\n";
        OfflineDataset dataset = load_offline_dataset(
            movie_vectors_path,
            synthetic_profiles_path,
            synthetic_ratings_path
        );

        const auto start = std::chrono::high_resolution_clock::now();
        const PrepackStatus status = build_prepacked_database(dataset, force_rebuild);
        const auto end = std::chrono::high_resolution_clock::now();
        const std::chrono::duration<double> elapsed = end - start;

        std::cout << "[Done] movie vectors: " << dataset.movies.size() << '\n';
        std::cout << "[Done] synthetic users: " << dataset.synthetic_users.size() << '\n';
        std::cout << "[Done] vector dim: " << dataset.vector_dim() << '\n';
        std::cout << "[Done] packed DB cache: "
                  << (status == PrepackStatus::kBuilt ? "built" : "up-to-date") << '\n';
        std::cout << "[Timing] offline prepack: " << elapsed.count() << "s\n";
    } catch (const std::exception& ex) {
        std::cerr << "[error] " << ex.what() << '\n';
        return 1;
    }

    return 0;
}
