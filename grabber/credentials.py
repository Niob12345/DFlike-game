"""Persistent per-site credentials.

Each site can have its own ``user`` (login), ``user_id`` and ``api_key`` (or
token). Stored as plain JSON in the user's home directory so logins survive
between runs. Engines pick whichever fields they need.

The file holds secrets in plaintext — it's a local convenience store, readable
only by the current user. Treat it like a password file.
"""
from __future__ import annotations

import json
import os

FIELDS = ("user", "user_id", "api_key")


def path() -> str:
    return os.path.join(os.path.expanduser("~"), ".grabber_credentials.json")


def load() -> dict:
    try:
        with open(path(), "r", encoding="utf-8") as fh:
            data = json.load(fh)
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError):
        return {}


def save(creds: dict) -> bool:
    # Drop empty entries so the file stays tidy.
    clean = {}
    for site, vals in creds.items():
        keep = {k: v for k, v in (vals or {}).items() if k in FIELDS and v}
        if keep:
            clean[site] = keep
    try:
        with open(path(), "w", encoding="utf-8") as fh:
            json.dump(clean, fh, ensure_ascii=False, indent=2)
        return True
    except OSError:
        return False


def for_site(creds: dict, site: str) -> dict:
    """Return the non-empty credential dict for a site (safe for any thread)."""
    return {k: v for k, v in (creds.get(site) or {}).items() if k in FIELDS and v}


# What each site actually needs, shown as a hint in the logins tab.
HINTS = {
    "rule34":    "API key + User ID (аккаунт → Options → API access credentials). Логин пустой.",
    "gelbooru":  "API key + User ID (аккаунт → Options → API access credentials). Логин пустой.",
    "danbooru":  "Логин = имя пользователя, API key из профиля. Гостю максимум 2 тега.",
    "e621":      "Логин = имя пользователя, API key (Account → Manage API Access).",
    "e926":      "Логин = имя пользователя, API key (Account → Manage API Access).",
    "yandere":   "Логин = имя пользователя, API key = password hash.",
    "konachan":  "Логин = имя пользователя, API key = password hash.",
    "derpibooru": "API key из настроек аккаунта (необязательно).",
    "furbooru":  "API key из настроек аккаунта (необязательно).",
    "sankaku":   "API key = Bearer-токен из браузера (F12 → Network → Authorization: Bearer …).",
    "pixiv":     "Жми «Pixiv login» — заполнит refresh-токен автоматически.",
    "safebooru": "Обычно работает без ключа.",
    "tbib":      "Обычно работает без ключа.",
    "xbooru":    "Обычно работает без ключа.",
    "realbooru": "Обычно работает без ключа.",
}
