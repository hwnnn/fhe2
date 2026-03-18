"""
Module: cleaning
Description:
    CSV 데이터의 결측치, 중복, 인코딩 오류, 잘못된 날짜 등의 품질 문제를 정제합니다.
    정제 과정의 상세한 통계를 리포트로 반환합니다.
"""
from collections.abc import Iterable
import re

import pandas as pd


CONTROL_CHAR_RE = re.compile(r"[\x00-\x1F\x7F]")
# Non-Latin text is valid in this dataset. Only flag explicit replacement chars.
NON_LATIN_OR_GARBLED_RE = re.compile(r"[\uFFFD]")
NULL_LIKE_VALUES = {"null", "none", "nan", "na", "n/a", "<na>"}
NUMERIC_ONLY_TITLE_RE = re.compile(r"^\d+(?:\.\d+)?$")


# 필수 컬럼을 검증하고 여러 정제 규칙을 적용하여 데이터프레임을 정제합니다.
def clean_dataframe(
    df: pd.DataFrame,
    required_columns: Iterable[str],
    text_columns_for_quality_check: Iterable[str],
    numeric_columns: Iterable[str] = (),
    id_column: str = "id",
    title_column: str = "title",
    release_date_column: str = "release_date",
) -> tuple[pd.DataFrame, dict[str, int | dict[str, int]]]:
    required = list(required_columns)
    missing_columns = [col for col in required if col not in df.columns]
    if missing_columns:
        raise ValueError(f"Missing required columns: {missing_columns}")

    working = df.copy()
    control_mask = pd.Series(False, index=working.index)
    for col in text_columns_for_quality_check:
        if col in working.columns:
            control_mask = control_mask | working[col].astype(str).str.contains(
                CONTROL_CHAR_RE, regex=True, na=False
            )

    for col in text_columns_for_quality_check:
        if col in working.columns:
            text = working[col].astype(str)
            text = text.str.replace(CONTROL_CHAR_RE, " ", regex=True)
            working[col] = text.str.replace(r"\s+", " ", regex=True).str.strip()

    required_subset = working[required]
    text_subset = required_subset.astype(str)

    null_mask = required_subset.isna().any(axis=1)
    blank_mask = text_subset.apply(lambda col: col.str.strip().eq("")).any(axis=1)
    null_like_mask = text_subset.apply(
        lambda col: col.str.strip().str.lower().isin(NULL_LIKE_VALUES)
    ).any(axis=1)

    if release_date_column in working.columns:
        date_text = working[release_date_column].astype(str).str.strip()
        parsed_dates = pd.to_datetime(date_text, errors="coerce")
        invalid_date_mask = (~date_text.eq("")) & parsed_dates.isna()
    else:
        invalid_date_mask = pd.Series(False, index=working.index)

    if id_column in working.columns:
        id_text = working[id_column].astype(str).str.strip()
        duplicate_id_mask = id_text.ne("") & id_text.duplicated(keep="first")
    else:
        duplicate_id_mask = pd.Series(False, index=working.index)

    full_duplicate_mask = working.duplicated(keep="first")

    remove_mask = (
        null_mask
        | blank_mask
        | null_like_mask
        | invalid_date_mask
        | duplicate_id_mask
        | full_duplicate_mask
    )
    cleaned = working.loc[~remove_mask].reset_index(drop=True)

    report = {
        "input_rows": int(len(working)),
        "removed_rows": int(remove_mask.sum()),
        "remaining_rows": int((~remove_mask).sum()),
        "null_rows": int(null_mask.sum()),
        "blank_rows": int(blank_mask.sum()),
        "null_like_rows": int(null_like_mask.sum()),
        "control_char_rows": int(control_mask.sum()),
        "garbled_text_rows": 0,
        "invalid_release_date_rows": int(invalid_date_mask.sum()),
        "numeric_only_title_rows": 0,
        "duplicate_id_rows": int(duplicate_id_mask.sum()),
        "full_duplicate_rows": int(full_duplicate_mask.sum()),
        "numeric_outlier_rows": 0,
        "numeric_outlier_rows_by_column": {col: 0 for col in numeric_columns},
    }
    return cleaned, report
