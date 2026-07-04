"""Вспомогательные функции: безопасные имена файлов, HTTP-сессия с повторами."""

from __future__ import annotations

import re
import time

import requests

USER_AGENT = (
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36"
)

_FORBIDDEN = re.compile(r'[<>:"/\\|?*\x00-\x1f]')


def safe_filename(name: str, max_len: int = 120) -> str:
    """Превращает произвольную строку в допустимое имя файла/папки."""
    name = _FORBIDDEN.sub(" ", name)
    name = re.sub(r"\s+", " ", name).strip(" .")
    if not name:
        name = "untitled"
    return name[:max_len].rstrip(" .")


def make_session() -> requests.Session:
    session = requests.Session()
    session.headers.update(
        {
            "User-Agent": USER_AGENT,
            "Accept": "application/json",
        }
    )
    return session


def get_json(
    session: requests.Session,
    url: str,
    *,
    headers: dict | None = None,
    params: dict | None = None,
    retries: int = 4,
    timeout: int = 30,
) -> dict:
    """GET с повторами и уважением к rate-limit (HTTP 429)."""
    last_exc: Exception | None = None
    for attempt in range(retries):
        try:
            resp = session.get(url, headers=headers, params=params, timeout=timeout)
            if resp.status_code == 429:
                wait = int(resp.headers.get("Retry-After", 0)) or 2 ** (attempt + 1)
                print(f"    ...сервер просит подождать {wait} с (429), ждём")
                time.sleep(wait)
                continue
            resp.raise_for_status()
            return resp.json()
        except (requests.RequestException, ValueError) as exc:
            last_exc = exc
            if attempt < retries - 1:
                time.sleep(2**attempt)
    raise ConnectionError(f"Не удалось получить {url}: {last_exc}")


def download_file(
    session: requests.Session,
    url: str,
    path,
    *,
    headers: dict | None = None,
    retries: int = 3,
    timeout: int = 60,
) -> bool:
    """Скачивает бинарный файл (страницу манги). Возвращает True при успехе."""
    for attempt in range(retries):
        try:
            resp = session.get(url, headers=headers, timeout=timeout)
            if resp.status_code == 429:
                time.sleep(2 ** (attempt + 1))
                continue
            resp.raise_for_status()
            path.write_bytes(resp.content)
            return True
        except requests.RequestException:
            if attempt < retries - 1:
                time.sleep(2**attempt)
    return False
