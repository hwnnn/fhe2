"""
Module: pipeline
Description:
    전체 오프라인 전처리 파이프라인을 오케스트레이션합니다.
    데이터 로드부터 Synthetic user 생성, Prepack 실행까지 9단계를 관리합니다.
"""
from __future__ import annotations

import re
import subprocess
from pathlib import Path

import pandas as pd

from .cleaning import clean_dataframe
from .config import PipelineConfig
from .features import build_feature_matrix, drop_unnecessary_columns
from .loader import load_csv_dataset, load_kaggle_dataset
from .reduction import reduce_dimension_with_pca
from .synthetic import generate_synthetic_users
from .writer import (
    build_output_dataframe,
    save_dataframe_csv,
    save_json,
    save_preprocessed_csv,
)


# 시스템에서 fhe2_prepack 실행 파일의 경로를 찾습니다.
def _resolve_prepack_executable() -> Path | None:
    repo_root = Path(__file__).resolve().parents[1]
    candidates = (
        repo_root / "build" / "fhe2_prepack",
        repo_root / "build" / "Release" / "fhe2_prepack.exe",
        repo_root / "build" / "Debug" / "fhe2_prepack.exe",
    )
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return None


# fhe2_prepack 실행 파일을 실행하여 Packed offline cache를 생성합니다.
def _run_offline_prepack() -> dict[str, str | bool]:
    executable = _resolve_prepack_executable()
    if executable is None:
        return {
            "executed": False,
            "status": "skipped",
            "message": "fhe2_prepack executable not found. Build the C++ targets to generate prepacked_offline_db.bin automatically.",
        }

    repo_root = Path(__file__).resolve().parents[1]
    completed = subprocess.run(
        [str(executable)],
        cwd=repo_root,
        check=True,
        capture_output=True,
        text=True,
    )
    if completed.stdout.strip():
        print(completed.stdout.strip())
    if completed.stderr.strip():
        print(completed.stderr.strip())

    return {
        "executed": True,
        "status": "completed",
        "message": f"Prepacked offline DB generated via {executable}.",
    }


# 데이터 로드부터 Synthetic user 생성까지 전체 파이프라인을 실행합니다.
def run_preprocessing(config: PipelineConfig = PipelineConfig()) -> pd.DataFrame:
    print("[1/9] Loading dataset ...")
    if config.kaggle_dataset:
        raw_df = load_kaggle_dataset(config.kaggle_dataset, config.kaggle_file_path)
        print(f"[Info] Source: kaggle://{config.kaggle_dataset}/{config.kaggle_file_path}")
    else:
        raw_df = load_csv_dataset(config.input_csv)
        print(f"[Info] Source: {config.input_csv}")
    print(f"[Info] Raw rows: {len(raw_df)}")

    print("[2/9] Cleaning CSV rows ...")
    cleaned_df, report = clean_dataframe(
        raw_df,
        required_columns=config.required_columns,
        text_columns_for_quality_check=config.text_columns_for_quality_check,
        numeric_columns=config.numeric_columns,
        id_column=config.id_column,
        title_column=config.title_column,
        release_date_column=config.release_date_column,
    )
    print(
        "[Info] Removed rows: "
        f"{report['removed_rows']} "
        f"(null={report['null_rows']}, null_like={report['null_like_rows']}, "
        f"blank={report['blank_rows']}, control_normalized={report['control_char_rows']}, "
        f"invalid_date={report['invalid_release_date_rows']}, "
        f"dup_id={report['duplicate_id_rows']}, "
        f"full_dup={report['full_duplicate_rows']})"
    )
    print(f"[Info] Remaining rows: {report['remaining_rows']}")

    print("[3/9] Dropping unnecessary attributes ...")
    trimmed_df = drop_unnecessary_columns(cleaned_df, config.drop_columns)

    print("[4/9] Building embeddings/features ...")
    featured_df, feature_matrix, feature_stats = build_feature_matrix(
        trimmed_df,
        title_column=config.title_column,
        language_column=config.language_column,
        embedding_column=config.embedding_column,
        numeric_columns=config.numeric_columns,
        embedding_model_name=config.embedding_model_name,
    )
    print(
        "[Info] Feature matrix shape: "
        f"{feature_matrix.shape} "
        f"(one-hot={feature_stats.onehot_dim}, "
        f"embedding={feature_stats.embedding_dim}, numeric={feature_stats.numeric_dim})"
    )

    print("[5/9] Reducing dimensionality ...")
    reduced_vectors, effective_dim = reduce_dimension_with_pca(
        feature_matrix,
        target_dim=config.reduced_dim,
        random_seed=config.random_seed,
    )
    if effective_dim != config.reduced_dim:
        print(
            "[Warn] PCA component count adjusted to "
            f"{effective_dim} due to sample/feature limits."
        )
    print(f"[Info] Reduced vectors shape: {reduced_vectors.shape}")

    print("[6/9] Saving movie vectors ...")
    movie_vectors_df = build_output_dataframe(
        featured_df,
        reduced_vectors,
        base_columns=config.output_columns,
    )
    movie_output_path = save_preprocessed_csv(movie_vectors_df, config.output_csv)
    print(f"[Info] Saved {len(movie_vectors_df)} movie vectors to: {movie_output_path}")

    vector_columns = [
        column for column in movie_vectors_df.columns if re.fullmatch(r"v\d+", column)
    ]
    print("[7/9] Generating structured synthetic users ...")
    profiles_df, ratings_df, synthetic_summary = generate_synthetic_users(
        movie_df=movie_vectors_df,
        vector_columns=vector_columns,
        id_column=config.id_column,
        title_column=config.title_column,
        num_users=config.num_synthetic_users,
        num_prototypes=config.num_taste_prototypes,
        min_ratings_per_user=config.min_ratings_per_user,
        max_ratings_per_user=config.max_ratings_per_user,
        noise_std=config.synthetic_noise_std,
        top_ratio=config.synthetic_top_ratio,
        random_seed=config.random_seed,
    )
    print(
        "[Info] Synthetic users: "
        f"{len(profiles_df)} profiles, {len(ratings_df)} sparse ratings "
        f"(avg/user={synthetic_summary['ratings_per_user']['mean']:.2f})"
    )

    print("[8/9] Saving offline assets ...")
    profiles_output_path = save_dataframe_csv(profiles_df, config.synthetic_profiles_csv)
    ratings_output_path = save_dataframe_csv(ratings_df, config.synthetic_ratings_csv)
    summary_payload = {
        "source": f"kaggle://{config.kaggle_dataset}/{config.kaggle_file_path}"
        if config.kaggle_dataset
        else str(config.input_csv),
        "movie_vectors_path": str(movie_output_path),
        "synthetic_profiles_path": str(profiles_output_path),
        "synthetic_ratings_path": str(ratings_output_path),
        "cleaning_report": report,
        "feature_stats": {
            "onehot_dim": feature_stats.onehot_dim,
            "embedding_dim": feature_stats.embedding_dim,
            "numeric_dim": feature_stats.numeric_dim,
            "total_dim": feature_stats.total_dim,
        },
        "reduction": {
            "requested_dim": int(config.reduced_dim),
            "effective_dim": int(effective_dim),
        },
        "synthetic_generation": synthetic_summary,
    }
    print("[9/9] Building packed offline cache ...")
    prepack_status = _run_offline_prepack()
    if not prepack_status["executed"]:
        print(f"[Warn] {prepack_status['message']}")
    summary_payload["prepack"] = prepack_status
    summary_output_path = save_json(summary_payload, config.synthetic_summary_json)
    print(f"[Done] Synthetic profiles saved to: {profiles_output_path}")
    print(f"[Done] Synthetic ratings saved to: {ratings_output_path}")
    print(f"[Done] Summary saved to: {summary_output_path}")
    return movie_vectors_df
