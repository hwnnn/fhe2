"""
Module: eda
Description:
    원본 CSV 데이터에 대한 탐색적 데이터 분석(EDA)을 수행합니다.
    결측치, 텍스트 품질, 중복, 숫자형 이상치 등을 분석하고 개선 권고사항을 제시합니다.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

import pandas as pd

from pipeline.cleaning import (
    CONTROL_CHAR_RE,
    NON_LATIN_OR_GARBLED_RE,
    NULL_LIKE_VALUES,
    NUMERIC_ONLY_TITLE_RE,
    clean_dataframe,
)
from pipeline.config import PipelineConfig
from pipeline.env import load_project_env
from pipeline.loader import load_kaggle_dataset

load_project_env()

DEFAULT_CONFIG = PipelineConfig()
DEFAULT_KAGGLE_DATASET = DEFAULT_CONFIG.kaggle_dataset or ""
DEFAULT_KAGGLE_FILE_PATH = DEFAULT_CONFIG.kaggle_file_path
DEFAULT_OUTPUT_DIR = Path("data")
DEFAULT_OUTPUT_NAME = "eda_report"


# 비율을 백분율로 계산합니다.
def _pct(count: int, total: int) -> float:
    return round((count / total * 100.0), 2) if total > 0 else 0.0


# 값을 Python 기본 자료형으로 변환합니다 (JSON 직렬화용).
def _to_builtin(value: Any) -> Any:
    if hasattr(value, "item"):
        return value.item()
    if isinstance(value, dict):
        return {k: _to_builtin(v) for k, v in value.items()}
    if isinstance(value, list):
        return [_to_builtin(v) for v in value]
    return value


# 마스크를 만족하는 값들의 샘플을 추출합니다.
def _sample_values(series: pd.Series, mask: pd.Series, limit: int) -> list[str]:
    values = series.loc[mask].astype(str).drop_duplicates().head(limit).tolist()
    return [v[:160] for v in values]


# 컬럼별 결측치와 NULL-like 값들의 품질을 분석합니다.
def _analyze_column_quality(df: pd.DataFrame, columns: list[str]) -> dict[str, dict[str, Any]]:
    result: dict[str, dict[str, Any]] = {}
    total = len(df)

    for col in columns:
        if col not in df.columns:
            continue
        raw = df[col]
        text = raw.astype(str)
        null_mask = raw.isna()
        blank_mask = text.str.strip().eq("")
        null_like_mask = text.str.strip().str.lower().isin(NULL_LIKE_VALUES)
        invalid_mask = null_mask | blank_mask | null_like_mask

        result[col] = {
            "null_count": int(null_mask.sum()),
            "blank_count": int(blank_mask.sum()),
            "null_like_count": int(null_like_mask.sum()),
            "invalid_union_count": int(invalid_mask.sum()),
            "invalid_union_ratio_pct": _pct(int(invalid_mask.sum()), total),
        }
    return result


# 텍스트 컬럼의 제어문자와 garbled text 비율을 분석합니다.
def _analyze_text_quality(
    df: pd.DataFrame,
    text_columns: list[str],
    sample_size: int,
) -> dict[str, Any]:
    existing = [c for c in text_columns if c in df.columns]
    if not existing:
        return {
            "checked_columns": [],
            "row_level": {"control_char_rows": 0, "garbled_rows": 0},
            "by_column": {},
        }

    control_mask_df = pd.DataFrame(index=df.index)
    garbled_mask_df = pd.DataFrame(index=df.index)
    by_column: dict[str, dict[str, Any]] = {}

    for col in existing:
        text = df[col].astype(str)
        control_mask = text.str.contains(CONTROL_CHAR_RE, regex=True, na=False)
        garbled_mask = text.str.contains(NON_LATIN_OR_GARBLED_RE, regex=True, na=False)
        control_mask_df[col] = control_mask
        garbled_mask_df[col] = garbled_mask

        by_column[col] = {
            "control_char_count": int(control_mask.sum()),
            "garbled_char_count": int(garbled_mask.sum()),
            "control_char_samples": _sample_values(text, control_mask, sample_size),
            "garbled_char_samples": _sample_values(text, garbled_mask, sample_size),
        }

    control_any = control_mask_df.any(axis=1)
    garbled_any = garbled_mask_df.any(axis=1)
    return {
        "checked_columns": existing,
        "row_level": {
            "control_char_rows": int(control_any.sum()),
            "garbled_rows": int(garbled_any.sum()),
            "either_issue_rows": int((control_any | garbled_any).sum()),
        },
        "by_column": by_column,
    }


# Full-row 중복, id 중복, title 중복 등을 분석합니다.
def _analyze_duplicates(df: pd.DataFrame, id_column: str) -> dict[str, int]:
    report = {
        "full_row_duplicates": int(df.duplicated().sum()),
        "id_duplicates": 0,
        "title_duplicates": 0,
        "title_release_date_duplicates": 0,
    }
    if id_column in df.columns:
        ids = df[id_column].astype(str).str.strip()
        report["id_duplicates"] = int((ids.ne("") & ids.duplicated(keep="first")).sum())
    if "title" in df.columns:
        report["title_duplicates"] = int(df.duplicated(subset=["title"]).sum())
    if "title" in df.columns and "release_date" in df.columns:
        report["title_release_date_duplicates"] = int(
            df.duplicated(subset=["title", "release_date"]).sum()
        )
    return report


# 숫자로만 이루어진 제목들을 분석합니다.
def _analyze_numeric_only_titles(
    df: pd.DataFrame, title_column: str, sample_size: int
) -> dict[str, Any]:
    if title_column not in df.columns:
        return {"exists": False}

    title_series = df[title_column].astype(str).str.strip()
    mask = title_series.str.fullmatch(NUMERIC_ONLY_TITLE_RE, na=False)
    return {
        "exists": True,
        "numeric_only_count": int(mask.sum()),
        "numeric_only_ratio_pct": _pct(int(mask.sum()), int(len(df))),
        "numeric_only_samples": _sample_values(title_series, mask, sample_size),
    }


# 숫자형 컬럼의 변환 실패, 이상치를 분석합니다.
def _analyze_numeric_columns(df: pd.DataFrame, numeric_columns: list[str]) -> dict[str, Any]:
    total = len(df)
    report: dict[str, Any] = {}
    for col in numeric_columns:
        if col not in df.columns:
            continue
        raw = df[col].astype(str)
        stripped = raw.str.strip()
        numeric = pd.to_numeric(raw, errors="coerce")
        invalid_mask = (~stripped.eq("")) & numeric.isna()
        valid = numeric.dropna()

        stat: dict[str, Any] = {
            "conversion_fail_count": int(invalid_mask.sum()),
            "conversion_fail_ratio_pct": _pct(int(invalid_mask.sum()), total),
            "valid_count": int(valid.shape[0]),
            "iqr_outlier_count": 0,
            "describe": {},
        }
        if not valid.empty:
            q1 = float(valid.quantile(0.25))
            q3 = float(valid.quantile(0.75))
            iqr = q3 - q1
            low = q1 - 1.5 * iqr
            high = q3 + 1.5 * iqr
            outlier_mask = (valid < low) | (valid > high)
            stat["iqr_outlier_count"] = int(outlier_mask.sum())
            stat["iqr_outlier_ratio_pct"] = _pct(int(outlier_mask.sum()), int(valid.shape[0]))
            stat["describe"] = {
                "min": float(valid.min()),
                "q1": q1,
                "median": float(valid.median()),
                "q3": q3,
                "max": float(valid.max()),
                "mean": float(valid.mean()),
                "std": float(valid.std(ddof=0)),
            }
        report[col] = stat
    return report


# 릴리스 날짜 컬럼을 분석하고 invalid, future date를 확인합니다.
def _analyze_release_date(df: pd.DataFrame, release_date_column: str) -> dict[str, Any]:
    if release_date_column not in df.columns:
        return {"exists": False}

    total = len(df)
    raw = df[release_date_column].astype(str)
    parsed = pd.to_datetime(raw, errors="coerce")
    invalid = parsed.isna()
    future = parsed.notna() & (parsed > pd.Timestamp.now())

    return {
        "exists": True,
        "invalid_date_count": int(invalid.sum()),
        "invalid_date_ratio_pct": _pct(int(invalid.sum()), total),
        "future_date_count": int(future.sum()),
        "future_date_ratio_pct": _pct(int(future.sum()), total),
        "min_date": str(parsed.min().date()) if parsed.notna().any() else None,
        "max_date": str(parsed.max().date()) if parsed.notna().any() else None,
    }


# 언어 컬럼의 분포와 희귀 언어를 분석합니다.
def _analyze_language_distribution(df: pd.DataFrame, language_column: str) -> dict[str, Any]:
    if language_column not in df.columns:
        return {"exists": False}

    series = df[language_column].astype(str).str.strip()
    counts = series.value_counts(dropna=False)
    rare = counts[counts < 5]

    return {
        "exists": True,
        "unique_count": int(counts.shape[0]),
        "top_10": {str(k): int(v) for k, v in counts.head(10).items()},
        "rare_language_count_lt5": int(rare.shape[0]),
        "rare_language_rows_lt5": int(rare.sum()),
    }


# 텍스트 컬럼의 길이 분포를 분석합니다.
def _analyze_text_length(df: pd.DataFrame, column_name: str) -> dict[str, Any]:
    if column_name not in df.columns:
        return {"exists": False}

    lengths = df[column_name].astype(str).str.len()
    return {
        "exists": True,
        "mean_len": float(lengths.mean()),
        "median_len": float(lengths.median()),
        "p95_len": float(lengths.quantile(0.95)),
        "max_len": int(lengths.max()),
        "blank_count": int(lengths.eq(0).sum()),
    }


# EDA 분석 결과 기반 개선 권고사항을 생성합니다.
def _build_recommendations(report: dict[str, Any]) -> list[str]:
    recs: list[str] = []

    missing_required = report["missing_required_columns"]
    if missing_required:
        recs.append(
            "필수 컬럼 누락이 있어 파이프라인 실행 전에 스키마 검증/보정 단계를 추가하세요: "
            + ", ".join(missing_required)
        )

    clean = report["cleaning_simulation"]
    if clean["removed_rows"] > 0:
        recs.append(
            f"전처리에서는 필수값 누락, invalid `release_date`, `id` 중복, full-row 중복 "
            f"{clean['removed_rows']}행을 제거하세요."
        )
    if clean["control_char_rows"] > 0:
        recs.append(
            f"텍스트 제어문자 {clean['control_char_rows']}행은 삭제하지 말고 공백 정규화로 처리하세요."
        )

    dups = report["duplicate_analysis"]
    if dups["id_duplicates"] > 0:
        recs.append(
            f"`id` 기준 중복 {dups['id_duplicates']}행이 있어, 동일 id는 1건만 남기고 제거하세요."
        )
    if dups["title_release_date_duplicates"] > 0:
        recs.append(
            f"`title+release_date` 기준 중복 {dups['title_release_date_duplicates']}행이 있습니다. "
            "id가 다르면 별도 레코드 유지 여부를 정책으로 명시하세요."
        )
    elif dups["full_row_duplicates"] > 0:
        recs.append(
            f"full-row 중복 {dups['full_row_duplicates']}행이 있어 정확히 동일한 행은 제거하세요."
        )

    numeric = report["numeric_analysis"]
    for col, stat in numeric.items():
        if stat["conversion_fail_count"] > 0:
            recs.append(
                f"`{col}` 컬럼에 숫자 변환 실패가 {stat['conversion_fail_count']}건 있습니다. "
                "to_numeric(coerce) 후 결측 대체/행 제거 전략이 필요합니다."
            )
        if stat.get("iqr_outlier_count", 0) > 0:
            recs.append(
                f"`{col}` IQR 이상치 {stat['iqr_outlier_count']}건이 탐지되었습니다. "
                "행 제거보다 로그 변환 또는 스케일링으로 처리하세요."
            )

    release = report["release_date_analysis"]
    if release.get("exists") and release.get("invalid_date_count", 0) > 0:
        recs.append(
            f"`release_date` 파싱 실패 {release['invalid_date_count']}건은 제거 대상입니다."
        )

    numeric_title = report["numeric_title_analysis"]
    if numeric_title.get("exists") and numeric_title.get("numeric_only_count", 0) > 0:
        recs.append(
            f"`{report['config']['title_column']}` 숫자-only 행 "
            f"{numeric_title['numeric_only_count']}건이 있습니다. 실제 영화 제목 여부를 확인한 뒤 유지하세요."
        )

    text_quality = report["text_quality_analysis"]["row_level"]
    if text_quality.get("garbled_rows", 0) > 0:
        recs.append(
            "텍스트 인코딩 이상(garbled) 행이 있어 제거 또는 정규화 규칙 적용이 필요합니다."
        )

    if not recs:
        recs.append(
            "탐지된 이상치가 크지 않아 현재 규칙으로 충분합니다."
        )
    return recs


# DataFrame에 대한 전체 EDA 분석을 수행하여 종합 리포트를 생성합니다.
def analyze_dataset(df: pd.DataFrame, config: PipelineConfig, sample_size: int = 5) -> dict[str, Any]:
    required_columns = list(config.required_columns)
    text_columns = list(config.text_columns_for_quality_check)
    numeric_columns = list(config.numeric_columns)

    missing_required = [c for c in required_columns if c not in df.columns]
    column_quality = _analyze_column_quality(df, required_columns)
    text_quality = _analyze_text_quality(df, text_columns, sample_size)
    duplicate_analysis = _analyze_duplicates(df, config.id_column)
    numeric_title_analysis = _analyze_numeric_only_titles(df, config.title_column, sample_size)
    numeric_analysis = _analyze_numeric_columns(df, numeric_columns)
    release_date_analysis = _analyze_release_date(df, config.release_date_column)
    language_analysis = _analyze_language_distribution(df, config.language_column)
    overview_len_analysis = _analyze_text_length(df, config.embedding_column)

    cleaned_df, cleaning_report = clean_dataframe(
        df,
        required_columns=required_columns,
        text_columns_for_quality_check=text_columns,
        numeric_columns=numeric_columns,
        id_column=config.id_column,
        title_column=config.title_column,
        release_date_column=config.release_date_column,
    )

    report = {
        "shape": {"rows": int(df.shape[0]), "cols": int(df.shape[1])},
        "columns": list(map(str, df.columns.tolist())),
        "missing_required_columns": missing_required,
        "column_quality": column_quality,
        "text_quality_analysis": text_quality,
        "duplicate_analysis": duplicate_analysis,
        "numeric_title_analysis": numeric_title_analysis,
        "numeric_analysis": numeric_analysis,
        "release_date_analysis": release_date_analysis,
        "language_analysis": language_analysis,
        "text_length_analysis": {config.embedding_column: overview_len_analysis},
        "cleaning_simulation": cleaning_report,
        "post_clean_row_count": int(cleaned_df.shape[0]),
        "config": {
            "required_columns": required_columns,
            "numeric_columns": numeric_columns,
            "id_column": config.id_column,
            "title_column": config.title_column,
            "release_date_column": config.release_date_column,
            "language_column": config.language_column,
            "embedding_column": config.embedding_column,
        },
    }
    report["recommendations"] = _build_recommendations(report)
    return _to_builtin(report)


# EDA 리포트를 읽기 좋은 텍스트 형식으로 변환합니다.
def format_report(report: dict[str, Any]) -> str:
    lines: list[str] = []
    shape = report["shape"]
    columns = report.get("columns", [])
    lines.append("=== EDA Summary ===")
    lines.append(f"- Rows: {shape['rows']:,}")
    lines.append(f"- Columns: {shape['cols']:,}")
    lines.append(f"- Attributes: {', '.join(columns) if columns else 'None'}")
    lines.append(f"- Missing required columns: {report['missing_required_columns'] or 'None'}")

    clean = report["cleaning_simulation"]
    lines.append("")
    lines.append("=== Cleaning Simulation ===")
    lines.append(
        "- Removed rows: "
        f"{clean['removed_rows']:,} "
        f"(null={clean['null_rows']:,}, blank={clean['blank_rows']:,}, "
        f"null_like={clean['null_like_rows']:,}, invalid_date={clean['invalid_release_date_rows']:,}, "
        f"dup_id={clean['duplicate_id_rows']:,}, full_dup={clean.get('full_duplicate_rows', 0):,})"
    )
    lines.append(f"- Remaining rows after cleaning: {clean['remaining_rows']:,}")
    lines.append(f"- Control-char rows normalized: {clean['control_char_rows']:,}")

    dups = report["duplicate_analysis"]
    lines.append("")
    lines.append("=== Duplicate Analysis ===")
    lines.append(f"- Full-row duplicates: {dups['full_row_duplicates']:,}")
    lines.append(f"- ID duplicates: {dups['id_duplicates']:,}")
    lines.append(f"- Title duplicates: {dups['title_duplicates']:,}")
    lines.append(f"- Title + release_date duplicates: {dups['title_release_date_duplicates']:,}")

    numeric_title = report["numeric_title_analysis"]
    if numeric_title.get("exists"):
        lines.append("")
        lines.append("=== Title Anomaly ===")
        lines.append(
            f"- numeric-only title rows={numeric_title['numeric_only_count']:,} "
            f"({numeric_title['numeric_only_ratio_pct']}%)"
        )
        lines.append(f"- samples={numeric_title['numeric_only_samples']}")

    lines.append("")
    lines.append("=== Numeric Columns ===")
    for col, stat in report["numeric_analysis"].items():
        lines.append(
            f"- {col}: conversion_fail={stat['conversion_fail_count']:,}, "
            f"outlier={stat.get('iqr_outlier_count', 0):,}"
        )

    release = report["release_date_analysis"]
    if release.get("exists"):
        lines.append("")
        lines.append("=== Release Date ===")
        lines.append(
            f"- invalid={release['invalid_date_count']:,}, future={release['future_date_count']:,}, "
            f"range={release['min_date']} ~ {release['max_date']}"
        )

    lang = report["language_analysis"]
    if lang.get("exists"):
        lines.append("")
        lines.append("=== Language Distribution ===")
        lines.append(
            f"- unique={lang['unique_count']:,}, rare(<5) categories={lang['rare_language_count_lt5']:,}, "
            f"rows={lang['rare_language_rows_lt5']:,}"
        )
        lines.append(f"- top10={lang['top_10']}")

    lines.append("")
    lines.append("=== Recommended Preprocessing ===")
    for idx, rec in enumerate(report["recommendations"], start=1):
        lines.append(f"{idx}. {rec}")
    return "\n".join(lines)


# 커맨드라인 인자를 파싱합니다.
def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="EDA for the fixed TMDB Kaggle dataset.")
    parser.add_argument(
        "--sample-size",
        type=int,
        default=5,
        help="Number of sample values for text quality issues.",
    )
    parser.add_argument(
        "--output-name",
        default=DEFAULT_OUTPUT_NAME,
        help="Output JSON file name without extension. Saved under data/.",
    )
    return parser.parse_args()


# EDA를 실행하고 리포트를 생성하여 JSON 파일로 저장합니다.
def main() -> None:
    args = parse_args()
    config = PipelineConfig(
        kaggle_dataset=DEFAULT_KAGGLE_DATASET,
        kaggle_file_path=DEFAULT_KAGGLE_FILE_PATH,
    )

    print("[EDA] Loading dataset from kaggle ...")
    df = load_kaggle_dataset(DEFAULT_KAGGLE_DATASET, DEFAULT_KAGGLE_FILE_PATH)
    print(f"[EDA] Source: kaggle://{DEFAULT_KAGGLE_DATASET}/{DEFAULT_KAGGLE_FILE_PATH}")

    report = analyze_dataset(df, config=config, sample_size=args.sample_size)
    print(format_report(report))

    output_path = DEFAULT_OUTPUT_DIR / f"{args.output_name}.json"
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(
        json.dumps(report, ensure_ascii=False, indent=2),
        encoding="utf-8",
    )
    print(f"[EDA] JSON report saved to: {output_path}")


if __name__ == "__main__":
    main()
