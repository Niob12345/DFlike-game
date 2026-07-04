"""Реестр источников. Чтобы добавить новый сайт, реализуйте класс Source
из base.py (или используйте готовые обёртки MadaraSource / BlogspotSource /
IndexPageSource) и добавьте его в списки ниже."""

from __future__ import annotations

from .base import ChapterInfo, SearchResult, Source
from .generic import BlogspotSource, GenericTocSource, IndexPageSource
from .kakuyomu import KakuyomuSource
from .libsocial import MangaLibSource, RanobeLibSource
from .madara import MadaraSource
from .remanga import RemangaSource


def _manga_sources() -> list[Source]:
    return [
        MangaLibSource(),
        RemangaSource(),
    ]


def _ranobe_sources() -> list[Source]:
    return [
        RanobeLibSource(),
        KakuyomuSource(),
        # Сайты на теме Madara (WordPress):
        MadaraSource("dragonholic", "https://dragonholic.com"),
        MadaraSource("fanstranslations", "https://fanstranslations.com"),
        MadaraSource("zetrotranslation", "https://zetrotranslation.com"),
        # Сайты со страницей-каталогом произведений:
        IndexPageSource(
            "soafp", "https://soafp.com", ["/novel/", "/novels/", "/"]
        ),
        IndexPageSource(
            "ariestranslation",
            "https://ariestranslation.com",
            ["/novels/", "/novel/", "/"],
        ),
        # Blogspot-блоги переводчиков (произведения = ярлыки блога):
        BlogspotSource("yukikitsuneko", "https://yukikitsuneko.blogspot.com"),
        BlogspotSource("zeustranslations", "https://zeustranslations.blogspot.com"),
    ]


def get_sources(kind: str, only: str | None = None) -> list[Source]:
    """Источники для типа произведения ('manga' | 'ranobe').

    only — имя конкретного сайта (см. поле name), чтобы искать только на нём.
    """
    if kind == "manga":
        sources = _manga_sources()
    elif kind == "ranobe":
        sources = _ranobe_sources()
    else:
        raise ValueError(f"Неизвестный тип: {kind}")
    if only:
        sources = [s for s in sources if s.name == only]
        if not sources:
            raise ValueError(f"Источник «{only}» не найден для типа {kind}.")
    return sources


def source_names(kind: str) -> list[str]:
    return [s.name for s in get_sources(kind)]


__all__ = [
    "ChapterInfo",
    "SearchResult",
    "Source",
    "GenericTocSource",
    "get_sources",
    "source_names",
]
