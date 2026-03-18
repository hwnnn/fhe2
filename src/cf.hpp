/*
 * File: cf.hpp
 * Description:
 *     협력 필터링 기반 영화 추천 시스템의 주요 기능을 정의합니다.
 *     Prepacked database 구축, runtime 초기화, 암호화된 추천 연산을 관리합니다.
 */
#pragma once

#include "movie_loader.hpp"

enum class PrepackStatus {
    kBuilt,
    kUpToDate,
};

// Offline dataset을 기반으로 prepacked database를 구축합니다.
PrepackStatus build_prepacked_database(const OfflineDataset& dataset, bool force_rebuild = false);

// 추천 시스템 runtime을 메모리에 로드하고 초기화합니다.
void warmup_recommendation_runtime(const OfflineDataset& dataset);

// 사용자 입력을 받아 암호화된 상태에서 추천을 수행합니다.
void run_recommendation(OfflineDataset& dataset);
