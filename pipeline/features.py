from collections.abc import Iterable
from contextlib import contextmanager
from dataclasses import dataclass

import numpy as np
import pandas as pd
from sentence_transformers import SentenceTransformer
from sklearn.preprocessing import MinMaxScaler, OneHotEncoder


@dataclass(frozen=True)
class FeatureStats:
    onehot_dim: int
    embedding_dim: int
    numeric_dim: int
    total_dim: int


def drop_unnecessary_columns(df: pd.DataFrame, drop_columns: Iterable[str]) -> pd.DataFrame:
    return df.drop(columns=list(drop_columns), errors="ignore").copy()


def move_column_to_front(df: pd.DataFrame, column_name: str) -> pd.DataFrame:
    if column_name not in df.columns:
        return df
    cols = df.columns.tolist()
    cols.insert(0, cols.pop(cols.index(column_name)))
    return df[cols]


def _build_onehot_encoder() -> OneHotEncoder:
    try:
        return OneHotEncoder(sparse_output=False, handle_unknown="ignore")
    except TypeError:
        return OneHotEncoder(sparse=False, handle_unknown="ignore")


def _build_embedding_text(
    df: pd.DataFrame,
    title_column: str,
    embedding_column: str,
) -> list[str]:
    title_text = df[title_column].fillna("").astype(str).str.strip()
    body_text = df[embedding_column].fillna("").astype(str).str.strip()
    combined = "Title: " + title_text + ". Overview: " + body_text
    return combined.tolist()


@contextmanager
def _quiet_transformers_model_load() -> None:
    try:
        from transformers import logging as transformers_logging
    except Exception:
        yield
        return

    previous_verbosity = transformers_logging.get_verbosity()
    transformers_logging.set_verbosity_error()
    try:
        yield
    finally:
        transformers_logging.set_verbosity(previous_verbosity)


def build_feature_matrix(
    df: pd.DataFrame,
    title_column: str,
    language_column: str,
    embedding_column: str,
    numeric_columns: Iterable[str],
    embedding_model_name: str,
) -> tuple[pd.DataFrame, np.ndarray, FeatureStats]:
    working = move_column_to_front(df.copy(), "title")

    encoder = _build_onehot_encoder()
    language_onehot = encoder.fit_transform(working[[language_column]].fillna(""))

    with _quiet_transformers_model_load():
        model = SentenceTransformer(embedding_model_name)
    text_values = _build_embedding_text(working, title_column, embedding_column)
    text_embeddings = model.encode(text_values, show_progress_bar=True, convert_to_numpy=True)

    numeric_cols = list(numeric_columns)
    for col in numeric_cols:
        working[col] = pd.to_numeric(working[col], errors="coerce").fillna(0.0)

    if "popularity" in numeric_cols and "popularity" in working.columns:
        working["popularity"] = np.log1p(working["popularity"].clip(lower=0.0))

    scaler = MinMaxScaler()
    normalized_numeric = scaler.fit_transform(working[numeric_cols])

    feature_matrix = np.hstack([language_onehot, text_embeddings, normalized_numeric])
    stats = FeatureStats(
        onehot_dim=int(language_onehot.shape[1]),
        embedding_dim=int(text_embeddings.shape[1]),
        numeric_dim=int(normalized_numeric.shape[1]),
        total_dim=int(feature_matrix.shape[1]),
    )
    return working, feature_matrix, stats
