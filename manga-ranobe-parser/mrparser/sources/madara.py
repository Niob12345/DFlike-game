"""Сайты на WordPress-теме Madara (dragonholic.com, fanstranslations.com и др.).

Madara — самая распространённая тема для сайтов переводов новелл/манги.
Стандартные точки входа:
    поиск:   {base}/?s={query}&post_type=wp-manga
    главы:   POST {novel_url}ajax/chapters/  (или список прямо на странице)
    текст:   div.reading-content / div.text-left
"""

from __future__ import annotations

import re
import time

from ..utils import get_html, html_to_text, make_session
from .base import ChapterInfo, SearchResult, Source
from .generic import extract_main_text

REQUEST_DELAY = 0.8


def parse_search(html: str) -> list[tuple[str, str]]:
    """[(url, название), ...] из страницы результатов поиска Madara."""
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    results = []
    for node in soup.select(".post-title h3 a, .post-title h4 a, .item-summary .post-title a"):
        href = node.get("href", "")
        title = node.get_text(strip=True)
        if href and title:
            results.append((href, title))
    if not results:
        # Запасной вариант: обычные результаты поиска WordPress.
        for node in soup.select("h2.entry-title a, h1.entry-title a, article h2 a"):
            href = node.get("href", "")
            title = node.get_text(strip=True)
            if href and title:
                results.append((href, title))
    return results


def parse_chapter_list(html: str) -> list[tuple[str, str]]:
    """[(url, название главы), ...] в порядке чтения (Madara отдаёт новые сверху)."""
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    chapters = []
    for node in soup.select("li.wp-manga-chapter > a"):
        href = node.get("href", "")
        title = re.sub(r"\s+", " ", node.get_text()).strip()
        if href:
            chapters.append((href, title))
    chapters.reverse()
    return chapters


def parse_chapter_text(html: str) -> str:
    """Текст главы из страницы Madara."""
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    node = soup.select_one(".reading-content .text-left") or soup.select_one(
        ".reading-content"
    ) or soup.select_one(".text-left")
    if node:
        return html_to_text(str(node))
    return extract_main_text(html)


class MadaraSource(Source):
    kind = "ranobe"

    def __init__(self, name: str, base: str) -> None:
        self.name = name
        self.base = base.rstrip("/")
        self.session = make_session()

    def _headers(self) -> dict:
        return {"Referer": self.base + "/"}

    def search(self, query: str) -> list[SearchResult]:
        html = get_html(
            self.session,
            self.base + "/",
            params={"s": query, "post_type": "wp-manga"},
            headers=self._headers(),
        )
        time.sleep(REQUEST_DELAY)
        return [
            SearchResult(slug=url, title=title) for url, title in parse_search(html)
        ]

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        novel_url = item.slug.rstrip("/") + "/"
        pairs: list[tuple[str, str]] = []
        # Основной способ: ajax-эндпоинт со списком глав.
        try:
            resp = self.session.post(
                novel_url + "ajax/chapters/", headers=self._headers(), timeout=30
            )
            if resp.ok:
                pairs = parse_chapter_list(resp.text)
        except Exception:
            pass
        if not pairs:
            html = get_html(self.session, novel_url, headers=self._headers())
            pairs = parse_chapter_list(html)
        time.sleep(REQUEST_DELAY)
        return [
            ChapterInfo(volume="", number=str(i), name=title, url=url)
            for i, (url, title) in enumerate(pairs, 1)
        ]

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        html = get_html(self.session, chapter.url, headers=self._headers())
        time.sleep(REQUEST_DELAY)
        return parse_chapter_text(html)

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        return []
