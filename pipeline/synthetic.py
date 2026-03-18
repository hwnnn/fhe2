"""
Module: synthetic
Description:
    Taste prototype 기반으로 구조적인 Synthetic user를 생성합니다.
    KMeans 클러스터링과 벡터 정규화를 통해 영화 선호도를 모델링합니다.
"""
from __future__ import annotations

from collections import Counter
from typing import Any

import numpy as np
import pandas as pd
from sklearn.cluster import KMeans


# 각 행을 L2 norm으로 정규화합니다.
def _normalize_rows(matrix: np.ndarray) -> np.ndarray:
    norms = np.linalg.norm(matrix, axis=1, keepdims=True)
    safe_norms = np.where(norms == 0.0, 1.0, norms)
    return matrix / safe_norms


# 벡터를 L2 norm으로 정규화합니다.
def _normalize_vector(vector: np.ndarray) -> np.ndarray:
    norm = float(np.linalg.norm(vector))
    if norm == 0.0:
        return vector
    return vector / norm


# KMeans를 이용하여 Taste prototype을 생성합니다.
def _build_taste_prototypes(
    movie_vectors: np.ndarray,
    num_prototypes: int,
    random_seed: int,
) -> tuple[np.ndarray, np.ndarray]:
    effective_count = min(num_prototypes, movie_vectors.shape[0])
    if effective_count <= 0:
        raise ValueError("At least one movie vector is required to build taste prototypes.")

    if effective_count == 1:
        center = _normalize_vector(movie_vectors.mean(axis=0, dtype=np.float64))
        return center.reshape(1, -1), np.zeros(movie_vectors.shape[0], dtype=int)

    model = KMeans(n_clusters=effective_count, n_init=10, random_state=random_seed)
    labels = model.fit_predict(movie_vectors)
    centers = _normalize_rows(model.cluster_centers_)
    return centers.astype(np.float64, copy=False), labels


# Prototype의 가중치를 샘플링합니다.
def _sample_prototype_weights(
    rng: np.random.Generator,
    prototype_count: int,
) -> np.ndarray:
    if prototype_count == 1:
        return np.array([1.0], dtype=np.float64)

    dominant_count = int(rng.integers(1, min(3, prototype_count) + 1))
    selected = rng.choice(prototype_count, size=dominant_count, replace=False)
    selected_weights = rng.dirichlet(np.full(dominant_count, 2.0))

    weights = np.zeros(prototype_count, dtype=np.float64)
    weights[selected] = selected_weights
    return weights


# Prototype 가중합과 노이즈를 통해 사용자 프로필을 생성합니다.
def _build_user_profile(
    prototypes: np.ndarray,
    weights: np.ndarray,
    noise_std: float,
    rng: np.random.Generator,
) -> np.ndarray:
    profile = weights @ prototypes
    if noise_std > 0.0:
        profile = profile + rng.normal(0.0, noise_std, size=prototypes.shape[1])

    normalized = _normalize_vector(profile.astype(np.float64, copy=False))
    if float(np.linalg.norm(normalized)) == 0.0:
        fallback_idx = int(np.argmax(weights))
        normalized = prototypes[fallback_idx].copy()
    return normalized


# 사용자의 선호도에 따라 평점을 부여할 영화 인덱스를 샘플링합니다.
def _sample_rated_movie_indices(
    preferences: np.ndarray,
    rating_count: int,
    top_ratio: float,
    rng: np.random.Generator,
) -> np.ndarray:
    total_movies = preferences.shape[0]
    if rating_count >= total_movies:
        order = np.argsort(preferences)[::-1]
        return order.astype(int, copy=False)

    ordered = np.argsort(preferences)[::-1]
    top_count = min(max(1, int(round(rating_count * top_ratio))), rating_count)
    top_indices = ordered[:top_count]

    remaining_needed = rating_count - top_indices.shape[0]
    if remaining_needed <= 0:
        return top_indices.astype(int, copy=False)

    remaining_pool = ordered[top_count:]
    if remaining_pool.shape[0] <= remaining_needed:
        selected = np.concatenate([top_indices, remaining_pool])
        return selected.astype(int, copy=False)

    remaining_weights = preferences[remaining_pool].copy()
    if float(remaining_weights.sum()) <= 0.0:
        sampled = rng.choice(remaining_pool, size=remaining_needed, replace=False)
    else:
        sampled = rng.choice(
            remaining_pool,
            size=remaining_needed,
            replace=False,
            p=remaining_weights / remaining_weights.sum(),
        )

    selected = np.concatenate([top_indices, sampled])
    selected = selected[np.argsort(preferences[selected])[::-1]]
    return selected.astype(int, copy=False)


# Synthetic user와 평점 데이터프레임을 생성합니다.
def generate_synthetic_users(
    movie_df: pd.DataFrame,
    vector_columns: list[str],
    id_column: str,
    title_column: str,
    num_users: int,
    num_prototypes: int,
    min_ratings_per_user: int,
    max_ratings_per_user: int,
    noise_std: float,
    top_ratio: float,
    random_seed: int,
) -> tuple[pd.DataFrame, pd.DataFrame, dict[str, Any]]:
    if not vector_columns:
        raise ValueError("vector_columns must contain at least one vector column.")
    if min_ratings_per_user <= 0:
        raise ValueError("min_ratings_per_user must be positive.")
    if max_ratings_per_user < min_ratings_per_user:
        raise ValueError("max_ratings_per_user must be greater than or equal to min_ratings_per_user.")
    if not 0.0 < top_ratio <= 1.0:
        raise ValueError("top_ratio must be in the range (0, 1].")

    required_columns = {id_column, title_column, *vector_columns}
    missing = [column for column in required_columns if column not in movie_df.columns]
    if missing:
        raise ValueError(f"Missing columns required for synthetic generation: {missing}")

    movie_vectors = movie_df[vector_columns].to_numpy(dtype=np.float64, copy=True)
    normalized_movies = _normalize_rows(movie_vectors)
    movie_ids = movie_df[id_column].astype(str).to_numpy(copy=False)
    movie_titles = movie_df[title_column].astype(str).to_numpy(copy=False)

    prototypes, prototype_labels = _build_taste_prototypes(
        normalized_movies,
        num_prototypes=num_prototypes,
        random_seed=random_seed,
    )
    effective_prototypes = int(prototypes.shape[0])

    rng = np.random.default_rng(random_seed)
    profile_rows: list[dict[str, Any]] = []
    rating_rows: list[dict[str, Any]] = []
    ratings_per_user: list[int] = []
    dominant_counter: Counter[int] = Counter()

    min_rating_count = min(min_ratings_per_user, normalized_movies.shape[0])
    max_rating_count = min(max_ratings_per_user, normalized_movies.shape[0])

    for user_idx in range(num_users):
        user_id = f"synthetic_user_{user_idx:04d}"
        prototype_weights = _sample_prototype_weights(rng, effective_prototypes)
        profile = _build_user_profile(
            prototypes=prototypes,
            weights=prototype_weights,
            noise_std=noise_std,
            rng=rng,
        )

        cosine_similarities = normalized_movies @ profile
        preference_scores = np.clip(cosine_similarities, 0.0, 1.0)

        rating_count = int(rng.integers(min_rating_count, max_rating_count + 1))
        selected_indices = _sample_rated_movie_indices(
            preferences=preference_scores,
            rating_count=rating_count,
            top_ratio=top_ratio,
            rng=rng,
        )
        ratings_per_user.append(int(selected_indices.shape[0]))

        dominant_prototype = int(np.argmax(prototype_weights))
        dominant_counter[dominant_prototype] += 1

        profile_row: dict[str, Any] = {
            "user_id": user_id,
            "dominant_prototype": dominant_prototype,
            "num_ratings": int(selected_indices.shape[0]),
        }
        for idx, value in enumerate(prototype_weights):
            profile_row[f"prototype_w{idx}"] = float(value)
        for column_name, value in zip(vector_columns, profile, strict=False):
            profile_row[f"profile_{column_name}"] = float(value)
        profile_rows.append(profile_row)

        for rank, movie_idx in enumerate(selected_indices, start=1):
            rating_rows.append(
                {
                    "user_id": user_id,
                    "movie_id": movie_ids[movie_idx],
                    "title": movie_titles[movie_idx],
                    "rating": float(preference_scores[movie_idx]),
                    "cosine_similarity": float(cosine_similarities[movie_idx]),
                    "preference_rank": rank,
                }
            )

    profiles_df = pd.DataFrame(profile_rows)
    ratings_df = pd.DataFrame(rating_rows)

    if ratings_df.empty:
        movie_coverage_count = 0
        rating_min = 0.0
        rating_max = 0.0
        rating_mean = 0.0
    else:
        movie_coverage_count = int(ratings_df["movie_id"].nunique())
        rating_min = float(ratings_df["rating"].min())
        rating_max = float(ratings_df["rating"].max())
        rating_mean = float(ratings_df["rating"].mean())

    summary = {
        "movie_count": int(movie_df.shape[0]),
        "movie_vector_dim": int(len(vector_columns)),
        "num_synthetic_users": int(num_users),
        "requested_num_taste_prototypes": int(num_prototypes),
        "effective_num_taste_prototypes": effective_prototypes,
        "ratings_per_user": {
            "min": int(min(ratings_per_user)) if ratings_per_user else 0,
            "max": int(max(ratings_per_user)) if ratings_per_user else 0,
            "mean": float(np.mean(ratings_per_user)) if ratings_per_user else 0.0,
        },
        "rating_range": {
            "min": rating_min,
            "max": rating_max,
            "mean": rating_mean,
        },
        "movie_coverage": {
            "unique_movies_rated": movie_coverage_count,
            "coverage_ratio_pct": round(
                movie_coverage_count / movie_df.shape[0] * 100.0, 2
            )
            if movie_df.shape[0] > 0
            else 0.0,
        },
        "dominant_prototype_distribution": {
            str(key): int(value) for key, value in sorted(dominant_counter.items())
        },
        "prototype_movie_cluster_sizes": {
            str(key): int(value)
            for key, value in sorted(Counter(prototype_labels.tolist()).items())
        },
    }
    return profiles_df, ratings_df, summary
