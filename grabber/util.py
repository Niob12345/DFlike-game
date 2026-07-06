"""Small tkinter-free helpers (so they're importable/testable without a GUI)."""
from __future__ import annotations


def human(n: float) -> str:
    """Human-readable byte size."""
    if n < 1024:
        return f"{int(n)} Б"
    for unit in ("КБ", "МБ", "ГБ"):
        n /= 1024
        if n < 1024 or unit == "ГБ":
            return f"{n:.1f} {unit}"
    return f"{n:.1f} ГБ"


def fmt_eta(secs: float) -> str:
    secs = int(secs)
    if secs <= 0:
        return "—"
    h, rem = divmod(secs, 3600)
    m, s = divmod(rem, 60)
    if h:
        return f"{h}ч {m}м"
    if m:
        return f"{m}м {s}с"
    return f"{s}с"


def friendly_err(exc) -> str:
    """Translate a raw request/engine error into a short Russian hint."""
    msg = str(exc)
    if "403" in msg or "401" in msg:
        return "доступ запрещён — нужен вход (API-ключ/User ID или токен)"
    if "2 tags" in msg or "more than" in msg:
        return "слишком много тегов для гостя (Danbooru: максимум 2)"
    if "refresh token" in msg:
        return "нужен вход в pixiv (кнопка «Pixiv login…»)"
    if "429" in msg:
        return "слишком много запросов (rate limit) — увеличь задержку"
    return msg[:120]
