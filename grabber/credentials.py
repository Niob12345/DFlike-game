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
    """Return the non-empty credential dict for a site (safe for any thread).

    Convenience: if the API-key field actually holds a pasted query snippet like
    ``&api_key=ABC&user_id=123`` (which is exactly what rule34/gelbooru show on
    their *API access credentials* page), split it into the real api_key/user_id.
    """
    from urllib.parse import parse_qs

    d = {k: v for k, v in (creds.get(site) or {}).items() if k in FIELDS and v}
    ak = d.get("api_key", "")
    if ak and ("api_key=" in ak or "user_id=" in ak):
        q = parse_qs(ak.lstrip("?& "))
        key = (q.get("api_key") or [""])[0].strip()
        uid = (q.get("user_id") or [""])[0].strip()
        if key:
            d["api_key"] = key
        else:
            d.pop("api_key", None)   # snippet had an empty key -> treat as missing
        if uid and not d.get("user_id"):
            d["user_id"] = uid
    return d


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
    "sankaku":   ("API key = Bearer-токен. F12 → вкладка Network → ОБНОВИ страницу (F5) → "
                  "фильтр Fetch/XHR → клик по запросу к sankakuapi.com → Headers → "
                  "Request Headers → строка 'authorization: Bearer XXXX' (или Application → "
                  "Local Storage). Токен живёт недолго — может скоро протухнуть."),
    "pixiv":     "Жми «Pixiv login» — заполнит refresh-токен автоматически.",
    "safebooru": "Обычно работает без ключа.",
    "tbib":      "Обычно работает без ключа.",
    "xbooru":    "Обычно работает без ключа.",
    "realbooru": "Обычно работает без ключа.",
}
