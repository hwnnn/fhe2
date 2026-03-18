"""
Module: loader
Description:
    Kaggle 데이터셋 또는 로컬 CSV 파일에서 데이터를 로드합니다.
    문자열 타입 유지를 통해 형변환 오류를 방지합니다.
"""
from pathlib import Path

import pandas as pd


# 로컬 CSV 파일을 pandas DataFrame으로 로드합니다.
def load_csv_dataset(csv_path: Path | str) -> pd.DataFrame:
    path = Path(csv_path)
    if not path.exists():
        raise FileNotFoundError(f"CSV file not found: {path}")
    return pd.read_csv(path, dtype=str, keep_default_na=False)


# Kaggle 데이터셋을 pandas DataFrame으로 로드합니다.
def load_kaggle_dataset(dataset: str, file_path: str = "") -> pd.DataFrame:
    import kagglehub
    from kagglehub import KaggleDatasetAdapter

    loaded = kagglehub.load_dataset(
        KaggleDatasetAdapter.PANDAS,
        dataset,
        file_path,
    )
    if not isinstance(loaded, pd.DataFrame):
        raise TypeError("Kaggle dataset did not return a pandas DataFrame.")
    return loaded
