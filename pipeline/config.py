"""
Module: config
Description:
    전처리 파이프라인의 모든 설정값을 정의합니다.
    입출력 경로, 필수 컬럼, 모델 선택, 파라미터 등을 한 곳에서 관리합니다.
"""
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class PipelineConfig:
    input_csv: Path = Path("tmdb_top_rated_movies.csv")
    output_csv: Path = Path("data/movie_vectors.csv")
    synthetic_profiles_csv: Path = Path("data/synthetic_user_profiles.csv")
    synthetic_ratings_csv: Path = Path("data/synthetic_user_ratings.csv")
    synthetic_summary_json: Path = Path("data/synthetic_user_summary.json")
    kaggle_dataset: str | None = "arijit5122/tmdb-top-rated-movie-dataset"
    kaggle_file_path: str = "tmdb_top_rated_movies.csv"

    required_columns: tuple[str, ...] = (
        "title",
        "original_language",
        "overview",
        "release_date",
        "popularity",
        "vote_average",
    )
    drop_columns: tuple[str, ...] = ("vote_count",)
    output_columns: tuple[str, ...] = (
        "id",
        "title",
        "original_language",
        "overview",
        "release_date",
        "popularity",
        "vote_average",
    )
    text_columns_for_quality_check: tuple[str, ...] = ("title", "overview")

    id_column: str = "id"
    title_column: str = "title"
    release_date_column: str = "release_date"
    language_column: str = "original_language"
    embedding_column: str = "overview"
    numeric_columns: tuple[str, ...] = ("popularity", "vote_average")

    embedding_model_name: str = "sentence-transformers/all-mpnet-base-v2"
    reduced_dim: int = 32
    num_synthetic_users: int = 512
    num_taste_prototypes: int = 10
    min_ratings_per_user: int = 80
    max_ratings_per_user: int = 150
    synthetic_noise_std: float = 0.05
    synthetic_top_ratio: float = 0.7
    random_seed: int = 42
