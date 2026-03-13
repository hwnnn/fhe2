from pathlib import Path

import pandas as pd


def load_csv_dataset(csv_path: Path | str) -> pd.DataFrame:
    path = Path(csv_path)
    if not path.exists():
        raise FileNotFoundError(f"CSV file not found: {path}")
    return pd.read_csv(path, dtype=str, keep_default_na=False)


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
