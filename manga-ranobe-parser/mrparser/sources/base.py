"""Базовый интерфейс источника контента."""

from __future__ import annotations

from abc import ABC, abstractmethod
from dataclasses import dataclass, field


@dataclass
class SearchResult:
    """Найденное произведение."""

    slug: str
    title: str
    title_ru: str = ""
    year: str = ""
    status: str = ""
    raw: dict = field(default_factory=dict, repr=False)

    @property
    def display_title(self) -> str:
        return self.title_ru or self.title


@dataclass
class ChapterInfo:
    """Одна глава произведения."""

    volume: str
    number: str
    name: str = ""
    branch_id: int | None = None

    @property
    def label(self) -> str:
        base = f"Том {self.volume} Глава {self.number}"
        return f"{base} — {self.name}" if self.name else base


class Source(ABC):
    """Интерфейс сайта-источника. Реализации: sources/libsocial.py."""

    name: str = "source"
    kind: str = "manga"  # 'manga' или 'ranobe'

    @abstractmethod
    def search(self, query: str) -> list[SearchResult]:
        """Поиск произведений по названию."""

    @abstractmethod
    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        """Список глав произведения (в порядке чтения)."""

    @abstractmethod
    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        """Текст главы (для ранобэ)."""

    @abstractmethod
    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        """Список URL страниц-изображений главы (для манги)."""

    def image_headers(self) -> dict:
        """Заголовки для скачивания изображений (Referer и т.п.)."""
        return {}
