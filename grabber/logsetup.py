"""File logging to ~/.grabber.log (rotating) for diagnostics."""
from __future__ import annotations

import logging
import os
from logging.handlers import RotatingFileHandler


def path() -> str:
    return os.path.join(os.path.expanduser("~"), ".grabber.log")


def setup(level=logging.INFO) -> logging.Logger:
    logger = logging.getLogger("grabber")
    if getattr(logger, "_configured", False):
        return logger
    logger.setLevel(level)
    try:
        h = RotatingFileHandler(path(), maxBytes=1_000_000, backupCount=3,
                                encoding="utf-8")
        h.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(name)s: %(message)s"))
        logger.addHandler(h)
    except OSError:
        pass
    logger._configured = True  # type: ignore[attr-defined]
    return logger


def get() -> logging.Logger:
    return logging.getLogger("grabber")
