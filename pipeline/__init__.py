from .env import load_project_env
from .config import PipelineConfig

load_project_env()

__all__ = ["PipelineConfig", "run_preprocessing"]


def run_preprocessing(*args, **kwargs):
    from .pipeline import run_preprocessing as _run_preprocessing

    return _run_preprocessing(*args, **kwargs)
