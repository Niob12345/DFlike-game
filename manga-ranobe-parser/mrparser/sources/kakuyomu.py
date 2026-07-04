"""Kakuyomu (kakuyomu.jp) — официальная бесплатная платформа японских
веб-новелл от Kadokawa. Текст на японском; для чтения включайте --translate.
"""

from __future__ import annotations

import json
import re
import time

from ..utils import get_html, html_to_text, make_session
from .base import ChapterInfo, SearchResult, Source
from .generic import extract_main_text

BASE = "https://kakuyomu.jp"
REQUEST_DELAY = 0.8

_WORK_LINK = re.compile(r"^/works/(\d{10,25})/?$")
_EPISODE_LINK = re.compile(r"^/works/(\d{10,25})/episodes/(\d{10,25})/?$")


def parse_search(html: str) -> list[tuple[str, str]]:
    """[(work_id, название), ...] со страницы поиска."""
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    results = []
    seen = set()
    for a in soup.find_all("a", href=True):
        match = _WORK_LINK.match(a["href"])
        if not match:
            continue
        work_id = match.group(1)
        title = re.sub(r"\s+", " ", a.get_text()).strip()
        if work_id in seen or not title:
            continue
        seen.add(work_id)
        results.append((work_id, title))
    return results


def parse_episodes(html: str, work_id: str) -> list[tuple[str, str]]:
    """[(episode_id, название), ...] со страницы произведения.

    Сначала пытаемся вытащить полный список из __NEXT_DATA__ (Apollo-кэш),
    затем — из обычных ссылок на странице.
    """
    episodes: list[tuple[str, str]] = []

    match = re.search(
        r'<script id="__NEXT_DATA__"[^>]*>(.*?)</script>', html, re.DOTALL
    )
    if match:
        try:
            data = json.loads(match.group(1))
            state = data.get("props", {}).get("pageProps", {}).get(
                "__APOLLO_STATE__", {}
            )
            order: dict[str, tuple[str, str]] = {}
            for key, value in state.items():
                if not isinstance(value, dict):
                    continue
                if value.get("__typename") == "Episode" and value.get("id"):
                    order[value["id"]] = (value["id"], value.get("title") or "")
            # Порядок глав берём из TableOfContentsChapter → episodeUnions.
            ordered_ids: list[str] = []
            for key, value in state.items():
                if isinstance(value, dict) and value.get("__typename") in (
                    "TableOfContentsChapter",
                ):
                    for ref in value.get("episodeUnions", []):
                        ref_id = ref.get("__ref", "") if isinstance(ref, dict) else ""
                        ep_id = ref_id.split(":", 1)[-1] if ref_id else ""
                        if ep_id in order:
                            ordered_ids.append(ep_id)
            ids = ordered_ids or list(order)
            episodes = [order[i] for i in ids if i in order]
        except (ValueError, KeyError):
            episodes = []

    if not episodes:
        from bs4 import BeautifulSoup

        soup = BeautifulSoup(html, "html.parser")
        seen = set()
        for a in soup.find_all("a", href=True):
            m = _EPISODE_LINK.match(a["href"])
            if not m or m.group(1) != work_id:
                continue
            ep_id = m.group(2)
            if ep_id in seen:
                continue
            seen.add(ep_id)
            episodes.append((ep_id, re.sub(r"\s+", " ", a.get_text()).strip()))
    return episodes


def parse_episode_text(html: str) -> str:
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    node = (
        soup.select_one(".widget-episodeBody")
        or soup.select_one("#contentMain-inner")
        or soup.select_one(".js-episode-body")
    )
    if node:
        return html_to_text(str(node))
    return extract_main_text(html)


class KakuyomuSource(Source):
    name = "kakuyomu"
    kind = "ranobe"

    def __init__(self) -> None:
        self.session = make_session()

    def search(self, query: str) -> list[SearchResult]:
        html = get_html(self.session, BASE + "/search", params={"q": query})
        time.sleep(REQUEST_DELAY)
        return [
            SearchResult(slug=work_id, title=title)
            for work_id, title in parse_search(html)
        ]

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        html = get_html(self.session, f"{BASE}/works/{item.slug}")
        time.sleep(REQUEST_DELAY)
        episodes = parse_episodes(html, item.slug)
        return [
            ChapterInfo(
                volume="",
                number=str(i),
                name=title,
                url=f"{BASE}/works/{item.slug}/episodes/{ep_id}",
            )
            for i, (ep_id, title) in enumerate(episodes, 1)
        ]

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        html = get_html(self.session, chapter.url)
        time.sleep(REQUEST_DELAY)
        return parse_episode_text(html)

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        return []
