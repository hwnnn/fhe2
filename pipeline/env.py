"""
Module: env
Description:
    .env 파일에서 환경 변수를 로드합니다.
    HuggingFace API 토큰 등의 설정값을 관리합니다.
"""
from __future__ import annotations

import os
from pathlib import Path

try:
    from dotenv import load_dotenv
except ImportError:  # pragma: no cover - fallback for environments before dependency install
    load_dotenv = None

ENV_ALIASES = {
    "HF_TOKEN": ("HUGGINGFACEHUB_API_TOKEN",),
    "HUGGINGFACEHUB_API_TOKEN": ("HF_TOKEN",),
}


# .env 파일이 없을 때 수동으로 환경 변수를 파싱합니다.
def _load_project_env_fallback(env_path: Path) -> bool:
    loaded = False
    for raw_line in env_path.read_text(encoding="utf-8").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue

        key, value = line.split("=", 1)
        key = key.strip()
        value = value.strip().strip("'").strip('"')
        if not key:
            continue

        os.environ.setdefault(key, value)
        loaded = True
    return loaded


# .env 파일에서 환경 변수를 로드하고 alias를 설정합니다.
def load_project_env() -> bool:
    env_path = Path(__file__).resolve().parents[1] / ".env"
    if not env_path.exists():
        return False

    if load_dotenv is not None:
        loaded = load_dotenv(dotenv_path=env_path, override=False)
    else:
        loaded = _load_project_env_fallback(env_path)

    for key, aliases in ENV_ALIASES.items():
        value = os.environ.get(key)
        if not value:
            continue
        for alias in aliases:
            os.environ.setdefault(alias, value)

    return loaded
