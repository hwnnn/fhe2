"""
Module: preprocessing
Description:
    CLI 인터페이스를 제공하여 전처리 파이프라인을 커맨드라인에서 실행 가능하게 합니다.
    커맨드라인 인자를 파싱하고 유효성을 검사한 후 파이프라인을 실행합니다.
"""
import argparse
from pathlib import Path

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from pipeline.env import load_project_env
from pipeline.config import PipelineConfig
from pipeline.pipeline import run_preprocessing

load_project_env()

DEFAULT_CONFIG = PipelineConfig()


# 커맨드라인 인자를 파싱합니다.
def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Offline preprocessing pipeline for the fixed TMDB Kaggle dataset."
    )
    parser.add_argument(
        "--dim",
        type=int,
        default=DEFAULT_CONFIG.reduced_dim,
        help="Target reduced dimension for movie vectors.",
    )
    parser.add_argument(
        "--synthetic-users",
        type=int,
        default=DEFAULT_CONFIG.num_synthetic_users,
        help="Number of structured synthetic users to generate.",
    )
    parser.add_argument(
        "--taste-prototypes",
        type=int,
        default=DEFAULT_CONFIG.num_taste_prototypes,
        help="Number of taste prototypes used to build synthetic users.",
    )
    parser.add_argument(
        "--min-ratings-per-user",
        type=int,
        default=DEFAULT_CONFIG.min_ratings_per_user,
        help="Minimum number of rated movies per synthetic user.",
    )
    parser.add_argument(
        "--max-ratings-per-user",
        type=int,
        default=DEFAULT_CONFIG.max_ratings_per_user,
        help="Maximum number of rated movies per synthetic user.",
    )
    return parser.parse_args()


# CLI 진입점으로 인자 검증 후 파이프라인을 실행합니다.
def main() -> None:
    args = parse_args()
    if args.dim <= 0:
        raise ValueError("--dim must be positive.")
    if args.synthetic_users <= 0:
        raise ValueError("--synthetic-users must be positive.")
    if args.taste_prototypes <= 0:
        raise ValueError("--taste-prototypes must be positive.")
    if args.min_ratings_per_user <= 0:
        raise ValueError("--min-ratings-per-user must be positive.")
    if args.max_ratings_per_user < args.min_ratings_per_user:
        raise ValueError("--max-ratings-per-user must be >= --min-ratings-per-user.")

    config = PipelineConfig(
        reduced_dim=args.dim,
        num_synthetic_users=args.synthetic_users,
        num_taste_prototypes=args.taste_prototypes,
        min_ratings_per_user=args.min_ratings_per_user,
        max_ratings_per_user=args.max_ratings_per_user,
    )
    run_preprocessing(config)


if __name__ == "__main__":
    main()
