"""Источники контента. Чтобы добавить новый сайт, реализуйте класс Source
из base.py и зарегистрируйте его в get_sources()."""

from __future__ import annotations

from .base import ChapterInfo, SearchResult, Source
from .libsocial import MangaLibSource, RanobeLibSource


def get_sources(kind: str) -> list[Source]:
    """Возвращает список источников для типа произведения ('manga' | 'ranobe')."""
    if kind == "manga":
        return [MangaLibSource()]
    if kind == "ranobe":
        return [RanobeLibSource()]
    raise ValueError(f"Неизвестный тип: {kind}")


__all__ = [
    "ChapterInfo",
    "SearchResult",
    "Source",
    "MangaLibSource",
    "RanobeLibSource",
    "get_sources",
]
