from .config import PipelineConfig

__all__ = ["PipelineConfig", "run_preprocessing"]


def run_preprocessing(*args, **kwargs):
    from .pipeline import run_preprocessing as _run_preprocessing

    return _run_preprocessing(*args, **kwargs)
