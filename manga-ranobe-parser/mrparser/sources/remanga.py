"""Remanga (remanga.org) — крупный русский агрегатор манги с открытым API."""

from __future__ import annotations

import time

from ..utils import get_json, make_session
from .base import ChapterInfo, SearchResult, Source

API = "https://api.remanga.org"
SITE = "https://remanga.org"
REQUEST_DELAY = 0.6


def flatten_pages(pages) -> list[str]:
    """content.pages бывает списком страниц или списком списков (склейки)."""
    urls: list[str] = []
    for page in pages or []:
        if isinstance(page, list):
            urls.extend(p.get("link", "") for p in page if isinstance(p, dict))
        elif isinstance(page, dict):
            urls.append(page.get("link", ""))
    return [u for u in urls if u]


class RemangaSource(Source):
    name = "remanga"
    kind = "manga"

    def __init__(self) -> None:
        self.session = make_session()

    def _headers(self) -> dict:
        return {"Referer": SITE + "/"}

    def _api(self, path: str, params: dict | None = None) -> dict:
        data = get_json(
            self.session, API + path, headers=self._headers(), params=params
        )
        time.sleep(REQUEST_DELAY)
        return data

    def search(self, query: str) -> list[SearchResult]:
        data = self._api("/api/search/", params={"query": query, "count": 15})
        results = []
        for item in data.get("content", []):
            results.append(
                SearchResult(
                    slug=item.get("dir", ""),
                    title=item.get("en_name") or item.get("dir", ""),
                    title_ru=item.get("rus_name", "") or "",
                    year=str(item.get("issue_year") or ""),
                    raw=item,
                )
            )
        return results

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        title_data = self._api(f"/api/titles/{item.slug}/").get("content", {})
        branches = title_data.get("branches") or []
        if not branches:
            return []
        # Берём ветку перевода с наибольшим числом глав.
        branch = max(branches, key=lambda b: b.get("count_chapters", 0))
        branch_id = branch.get("id")

        chapters: list[ChapterInfo] = []
        page = 1
        skipped_paid = 0
        while True:
            data = self._api(
                "/api/titles/chapters/",
                params={
                    "branch_id": branch_id,
                    "ordering": "index",
                    "user_data": 0,
                    "count": 100,
                    "page": page,
                },
            )
            items = data.get("content", [])
            if not items:
                break
            for ch in items:
                if ch.get("is_paid") and not ch.get("is_bought"):
                    skipped_paid += 1
                    continue
                chapters.append(
                    ChapterInfo(
                        volume=str(ch.get("tome", "1")),
                        number=str(ch.get("chapter", "")),
                        name=(ch.get("name") or "").strip(),
                        extra={"id": ch.get("id")},
                    )
                )
            if len(items) < 100:
                break
            page += 1
        if skipped_paid:
            print(f"    ! платных глав пропущено: {skipped_paid}")
        return chapters

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        return ""

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        data = self._api(f"/api/titles/chapters/{chapter.extra['id']}/")
        return flatten_pages(data.get("content", {}).get("pages"))

    def image_headers(self) -> dict:
        return {"Referer": SITE + "/"}
