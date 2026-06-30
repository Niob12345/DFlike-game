"""Persist GUI settings between sessions (~/.grabber_settings.json).

Plain JSON of simple values (strings, bools, lists). Credentials live separately
in credentials.py; this holds everything else: output folder, limit, blacklist,
selected sites, tagging mode, update options, etc.
"""
from __future__ import annotations

import json
import os


def path() -> str:
    return os.path.join(os.path.expanduser("~"), ".grabber_settings.json")


def load() -> dict:
    try:
        with open(path(), "r", encoding="utf-8") as fh:
            data = json.load(fh)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save(data: dict) -> bool:
    try:
        with open(path(), "w", encoding="utf-8") as fh:
            json.dump(data, fh, ensure_ascii=False, indent=2)
        return True
    except OSError:
        return False
