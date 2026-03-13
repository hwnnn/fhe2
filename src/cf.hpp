#pragma once

#include "movie_loader.hpp"

enum class PrepackStatus {
    kBuilt,
    kUpToDate,
};

PrepackStatus build_prepacked_database(const OfflineDataset& dataset, bool force_rebuild = false);
void warmup_recommendation_runtime(const OfflineDataset& dataset);
void run_recommendation(OfflineDataset& dataset);
