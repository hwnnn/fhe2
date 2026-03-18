"""
Module: writer
Description:
    전처리된 데이터프레임과 분석 결과를 CSV/JSON 파일로 저장합니다.
    출력 경로를 자동으로 생성하고 인코딩을 utf-8로 통일합니다.
"""
from collections.abc import Iterable
import json
from pathlib import Path
from typing import Any

import numpy as np
import pandas as pd


# 기본 컬럼과 축소된 벡터를 결합하여 출력 데이터프레임을 생성합니다.
def build_output_dataframe(
    base_df: pd.DataFrame,
    reduced_vectors: np.ndarray,
    base_columns: Iterable[str],
) -> pd.DataFrame:
    if len(base_df) != reduced_vectors.shape[0]:
        raise ValueError("Row count mismatch between dataframe and reduced vectors.")

    selected_columns = [col for col in base_columns if col in base_df.columns]
    output_df = base_df[selected_columns].copy()

    vector_cols = [f"v{i}" for i in range(reduced_vectors.shape[1])]
    vector_df = pd.DataFrame(reduced_vectors, columns=vector_cols, index=output_df.index)
    return pd.concat([output_df.reset_index(drop=True), vector_df.reset_index(drop=True)], axis=1)


# 전처리된 데이터프레임을 CSV 파일로 저장합니다.
def save_preprocessed_csv(output_df: pd.DataFrame, output_csv: Path | str) -> Path:
    output_path = Path(output_csv)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_df.to_csv(output_path, index=False, encoding="utf-8")
    return output_path


# 데이터프레임을 CSV 파일로 저장합니다.
def save_dataframe_csv(output_df: pd.DataFrame, output_csv: Path | str) -> Path:
    output_path = Path(output_csv)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_df.to_csv(output_path, index=False, encoding="utf-8")
    return output_path


# JSON 페이로드를 JSON 파일로 저장합니다.
def save_json(payload: dict[str, Any], output_path: Path | str) -> Path:
    path = Path(output_path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    return path
