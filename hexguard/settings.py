"""Пользовательские настройки, переживающие перезапуск.

Хранятся в домашнем каталоге пользователя (~/.hexguard_settings.json),
поэтому работают и для запуска из исходников, и для собранного EXE.
"""
from __future__ import annotations

import json
from pathlib import Path

SETTINGS_PATH = Path.home() / ".hexguard_settings.json"

DEFAULTS = {
    "tilt": True,          # наклонная 2.5D-камера
}


def load_settings() -> dict:
    try:
        with open(SETTINGS_PATH, encoding="utf-8") as f:
            data = json.load(f)
        return {**DEFAULTS, **data}
    except (OSError, ValueError):
        return dict(DEFAULTS)


def save_settings(settings: dict) -> None:
    try:
        SETTINGS_PATH.write_text(
            json.dumps(settings, ensure_ascii=False, indent=2),
            encoding="utf-8")
    except OSError:
        pass                     # диск только для чтения — не падаем
