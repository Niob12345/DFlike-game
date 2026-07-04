"""Источник для сайтов семейства lib.social: MangaLib и RanobeLib.

Оба сайта работают через общий JSON API. Домены API периодически меняются,
поэтому пробуем несколько известных зеркал по очереди.
"""

from __future__ import annotations

import time

from ..utils import get_json, make_session
from .base import ChapterInfo, SearchResult, Source

API_HOSTS = [
    "https://api.cdnlibs.org",
    "https://api2.mangalib.me",
    "https://api.lib.social",
    "https://api.mangalib.me",
]

# Запасной список серверов изображений на случай, если /constants недоступен.
FALLBACK_IMAGE_SERVERS = [
    "https://img33.imgslib.link",
    "https://img2.mixlib.me",
    "https://img4.imgslib.link",
]

# Пауза между запросами, чтобы не упираться в rate-limit сайта.
REQUEST_DELAY = 0.6


class LibSocialSource(Source):
    site_id: int = 1
    site_url: str = "https://mangalib.me"

    def __init__(self) -> None:
        self.session = make_session()
        self._image_servers: list[str] | None = None

    # ------------------------------------------------------------- служебное

    def _headers(self) -> dict:
        return {
            "Site-Id": str(self.site_id),
            "Referer": self.site_url + "/",
            "Origin": self.site_url,
        }

    def _api(self, path: str, params: dict | None = None) -> dict:
        last_error: Exception | None = None
        for host in API_HOSTS:
            try:
                data = get_json(
                    self.session,
                    host + path,
                    headers=self._headers(),
                    params=params,
                )
                time.sleep(REQUEST_DELAY)
                return data
            except ConnectionError as exc:
                last_error = exc
        raise ConnectionError(
            f"Ни одно зеркало API не ответило для {path}. "
            f"Последняя ошибка: {last_error}"
        )

    # ------------------------------------------------------------------- API

    def search(self, query: str) -> list[SearchResult]:
        data = self._api(
            "/api/manga",
            params={"q": query, "site_id[]": self.site_id},
        )
        results = []
        for item in data.get("data", []):
            results.append(
                SearchResult(
                    slug=item.get("slug_url") or item.get("slug", ""),
                    title=item.get("name") or item.get("eng_name", ""),
                    title_ru=item.get("rus_name", "") or "",
                    year=str(item.get("releaseDate") or item.get("year") or ""),
                    status=(item.get("status") or {}).get("label", "")
                    if isinstance(item.get("status"), dict)
                    else str(item.get("status") or ""),
                    raw=item,
                )
            )
        return results

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        data = self._api(f"/api/manga/{item.slug}/chapters")
        chapters = []
        for ch in data.get("data", []):
            branch_id = None
            branches = ch.get("branches") or []
            if branches:
                branch_id = branches[0].get("branch_id")
            chapters.append(
                ChapterInfo(
                    volume=str(ch.get("volume", "1")),
                    number=str(ch.get("number", "")),
                    name=(ch.get("name") or "").strip(),
                    branch_id=branch_id,
                )
            )
        return chapters

    def _chapter_data(self, item: SearchResult, chapter: ChapterInfo) -> dict:
        params = {"number": chapter.number, "volume": chapter.volume}
        if chapter.branch_id:
            params["branch_id"] = chapter.branch_id
        data = self._api(f"/api/manga/{item.slug}/chapter", params=params)
        return data.get("data", {})

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        data = self._chapter_data(item, chapter)
        content = data.get("content", "")
        if isinstance(content, dict):
            return _doc_to_text(content)
        if isinstance(content, str):
            return _html_to_text(content)
        return ""

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        data = self._chapter_data(item, chapter)
        pages = data.get("pages") or []
        servers = self._get_image_servers()
        urls = []
        for page in pages:
            rel = page.get("url", "")
            if rel.startswith("http"):
                urls.append(rel)
            else:
                urls.append(servers[0].rstrip("/") + "/" + rel.lstrip("/"))
        return urls

    def alternate_page_urls(self, url: str) -> list[str]:
        """Варианты того же изображения на других серверах (если первый не отвечает)."""
        servers = self._get_image_servers()
        for server in servers:
            server = server.rstrip("/")
            if url.startswith(server):
                rel = url[len(server) :]
                return [s.rstrip("/") + rel for s in servers if s.rstrip("/") != server]
        return []

    def _get_image_servers(self) -> list[str]:
        if self._image_servers is None:
            servers = []
            try:
                data = self._api("/api/constants", params={"fields[]": "imageServers"})
                for srv in data.get("data", {}).get("imageServers", []):
                    if self.site_id in (srv.get("site_ids") or []):
                        servers.append(srv["url"])
            except (ConnectionError, KeyError):
                pass
            self._image_servers = servers or list(FALLBACK_IMAGE_SERVERS)
        return self._image_servers

    def image_headers(self) -> dict:
        return {"Referer": self.site_url + "/"}


class MangaLibSource(LibSocialSource):
    name = "mangalib"
    kind = "manga"
    site_id = 1
    site_url = "https://mangalib.me"


class RanobeLibSource(LibSocialSource):
    name = "ranobelib"
    kind = "ranobe"
    site_id = 3
    site_url = "https://ranobelib.me"


# ------------------------------------------------------- преобразование текста


def _doc_to_text(doc: dict) -> str:
    """Преобразует ProseMirror-документ ({"type": "doc", ...}) в plain text."""
    paragraphs: list[str] = []

    def walk(node: dict) -> str:
        node_type = node.get("type", "")
        if node_type == "text":
            return node.get("text", "")
        if node_type == "hardBreak":
            return "\n"
        inner = "".join(walk(child) for child in node.get("content", []))
        return inner

    for block in doc.get("content", []):
        text = walk(block).strip()
        if text:
            paragraphs.append(text)
    return "\n\n".join(paragraphs)


def _html_to_text(html: str) -> str:
    """Преобразует HTML-контент главы в plain text с абзацами."""
    try:
        from bs4 import BeautifulSoup
    except ImportError:
        import re

        text = re.sub(r"<br\s*/?>", "\n", html)
        text = re.sub(r"</p>", "\n\n", text)
        text = re.sub(r"<[^>]+>", "", text)
        return text.strip()

    soup = BeautifulSoup(html, "html.parser")
    blocks = soup.find_all(["p", "h1", "h2", "h3", "h4", "li", "blockquote"])
    if not blocks:
        return soup.get_text("\n").strip()
    import re

    paragraphs = []
    for block in blocks:
        text = re.sub(r"\s+", " ", block.get_text()).strip()
        if text:
            paragraphs.append(text)
    return "\n\n".join(paragraphs)
