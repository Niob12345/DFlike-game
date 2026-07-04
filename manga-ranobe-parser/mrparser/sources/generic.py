"""Универсальный источник «по ссылке»: любой сайт/блог переводчика.

Пользователь даёт ссылку на страницу оглавления произведения (или на
Blogspot-блог / его ярлык-label) — программа собирает ссылки на главы и
вытаскивает основной текст каждой страницы эвристиками.

Покрывает WordPress-блоги (soafp.com, zetrotranslation.com,
ariestranslation.com и т.п.), Blogspot (yukikitsuneko, zeustranslations),
и большинство самодельных сайтов переводчиков.
"""

from __future__ import annotations

import re
import time
from urllib.parse import urljoin, urlparse

from ..utils import get_html, get_json, html_to_text, make_session
from .base import ChapterInfo, SearchResult, Source

REQUEST_DELAY = 0.8

# Селекторы основного контента, от специфичных к общим.
CONTENT_SELECTORS = [
    ".reading-content",
    ".text-left",
    ".entry-content",
    ".post-body",
    ".epcontent",
    ".chapter-content",
    "#chapter-content",
    ".post-content",
    ".td-post-content",
    "article",
    "#content",
    "main",
]

# Ссылки, которые заведомо не являются главами.
_SKIP_HREF = re.compile(
    r"(#|mailto:|javascript:|/tag/|/category/|/label/|/author/|/feed|"
    r"wp-login|/comments?|respond|share|\.jpe?g$|\.png$|\.gif$|\.pdf$|"
    r"/privacy|/about|/contact|/donate|patreon\.com|ko-fi\.com|discord)",
    re.IGNORECASE,
)

_CHAPTER_HINT = re.compile(
    r"(\d|chapter|episode|prologue|epilogue|interlude|глава|пролог|эпилог|"
    r"том|part|volume|side story|ss\b|extra|第|話|章)",
    re.IGNORECASE,
)


def extract_main_html(html: str):
    """Возвращает BeautifulSoup-узел с основным контентом страницы."""
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    for tag in soup(["script", "style", "nav", "header", "footer", "aside", "form"]):
        tag.decompose()

    best = None
    best_len = 0
    for selector in CONTENT_SELECTORS:
        node = soup.select_one(selector)
        if node:
            length = len(node.get_text(strip=True))
            if length > best_len:
                best, best_len = node, length
        if best_len > 500:
            break
    if best is None:
        # Запасной вариант: div с наибольшим объёмом текста в абзацах.
        for div in soup.find_all("div"):
            length = sum(len(p.get_text(strip=True)) for p in div.find_all("p", recursive=False))
            if length > best_len:
                best, best_len = div, length
    return best or soup.body or soup


def extract_main_text(html: str) -> str:
    """Основной текст страницы (для главы)."""
    node = extract_main_html(html)
    return html_to_text(str(node))


def collect_chapter_links(html: str, page_url: str) -> list[tuple[str, str]]:
    """Собирает со страницы оглавления ссылки на главы: [(url, текст), ...]."""
    node = extract_main_html(html)
    base_host = urlparse(page_url).netloc

    seen: set[str] = set()
    links: list[tuple[str, str]] = []
    for a in node.find_all("a", href=True):
        href = urljoin(page_url, a["href"].strip())
        text = re.sub(r"\s+", " ", a.get_text()).strip()
        parsed = urlparse(href)
        if parsed.scheme not in ("http", "https"):
            continue
        if parsed.netloc != base_host:
            continue
        if _SKIP_HREF.search(href):
            continue
        clean = href.split("#")[0]
        if clean in seen or clean.rstrip("/") == page_url.rstrip("/"):
            continue
        seen.add(clean)
        links.append((clean, text))

    # Оставляем только «похожие на главы» ссылки; если после фильтра почти
    # ничего не осталось — значит эвристика не подошла, берём всё.
    filtered = [(u, t) for u, t in links if _CHAPTER_HINT.search(t or u)]
    if len(filtered) >= 3:
        return filtered
    return links


def page_title(html: str) -> str:
    from bs4 import BeautifulSoup

    soup = BeautifulSoup(html, "html.parser")
    og = soup.find("meta", property="og:title")
    if og and og.get("content"):
        return og["content"].strip()
    if soup.title and soup.title.string:
        # Отрезаем хвост вида " – Site Name"
        return re.split(r"\s+[–|—-]\s+", soup.title.string.strip())[0]
    h1 = soup.find("h1")
    if h1:
        return h1.get_text(strip=True)
    return "untitled"


# ------------------------------------------------------------------ Blogspot


def is_blogspot(url: str) -> bool:
    return ".blogspot." in urlparse(url).netloc


def blogspot_feed_posts(session, base: str, label: str | None = None) -> list[dict]:
    """Все посты Blogspot-блога через JSON-фид (по 150 за запрос)."""
    path = "/feeds/posts/default"
    if label:
        path += f"/-/{label}"
    posts: list[dict] = []
    start = 1
    while True:
        data = get_json(
            session,
            base.rstrip("/") + path,
            params={"alt": "json", "max-results": 150, "start-index": start},
        )
        entries = data.get("feed", {}).get("entry", [])
        if not entries:
            break
        posts.extend(entries)
        if len(entries) < 150:
            break
        start += 150
        time.sleep(REQUEST_DELAY)
    posts.sort(key=lambda e: e.get("published", {}).get("$t", ""))
    return posts


def blogspot_entry_to_chapter(index: int, entry: dict) -> ChapterInfo:
    title = entry.get("title", {}).get("$t", f"Пост {index}")
    url = ""
    for link in entry.get("link", []):
        if link.get("rel") == "alternate":
            url = link.get("href", "")
    content = entry.get("content", {}).get("$t", "")
    return ChapterInfo(
        volume="", number=str(index), name=title, url=url, extra={"html": content}
    )


def blogspot_labels(session, base: str) -> list[str]:
    """Список ярлыков (labels) блога — обычно это названия произведений."""
    data = get_json(
        session,
        base.rstrip("/") + "/feeds/posts/summary",
        params={"alt": "json", "max-results": 1},
    )
    categories = data.get("feed", {}).get("category", [])
    return [c.get("term", "") for c in categories if c.get("term")]


# ----------------------------------------------------------------- источники


class GenericTocSource(Source):
    """Произведение по прямой ссылке на оглавление (любой сайт)."""

    name = "url"
    kind = "ranobe"

    def __init__(self, url: str) -> None:
        self.url = url
        self.session = make_session()

    def resolve(self) -> SearchResult:
        """Определяет название произведения по странице."""
        if is_blogspot(self.url):
            label = self._blogspot_label()
            title = label or urlparse(self.url).netloc.split(".")[0]
            return SearchResult(slug=self.url, title=title)
        html = get_html(self.session, self.url)
        return SearchResult(slug=self.url, title=page_title(html), raw={"html": html})

    def _blogspot_label(self) -> str | None:
        # https://blog.blogspot.com/search/label/My%20Novel → "My Novel"
        match = re.search(r"/search/label/([^/?#]+)", self.url)
        if match:
            from urllib.parse import unquote

            return unquote(match.group(1))
        return None

    def search(self, query: str) -> list[SearchResult]:
        return [self.resolve()]

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        if is_blogspot(self.url):
            base = f"https://{urlparse(self.url).netloc}"
            posts = blogspot_feed_posts(self.session, base, self._blogspot_label())
            return [blogspot_entry_to_chapter(i, e) for i, e in enumerate(posts, 1)]
        html = item.raw.get("html") or get_html(self.session, self.url)
        links = collect_chapter_links(html, self.url)
        chapters = []
        for i, (url, text) in enumerate(links, 1):
            chapters.append(ChapterInfo(volume="", number=str(i), name=text, url=url))
        return chapters

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        if "html" in chapter.extra:
            return html_to_text(chapter.extra["html"])
        html = get_html(self.session, chapter.url)
        time.sleep(REQUEST_DELAY)
        return extract_main_text(html)

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        return []


class IndexPageSource(Source):
    """Сайт переводчика со страницей-каталогом произведений.

    Поиск = найти на странице каталога ссылку, чей текст содержит запрос;
    дальше работает как GenericTocSource.
    """

    name = "indexsite"
    kind = "ranobe"
    base = ""
    index_paths: list[str] = ["/"]

    def __init__(self, name: str = "", base: str = "", index_paths: list[str] | None = None):
        if name:
            self.name = name
        if base:
            self.base = base
        if index_paths:
            self.index_paths = index_paths
        self.session = make_session()

    def search(self, query: str) -> list[SearchResult]:
        words = [w for w in query.lower().split() if w]
        results: list[SearchResult] = []
        seen: set[str] = set()
        for path in self.index_paths:
            try:
                html = get_html(self.session, self.base.rstrip("/") + path)
            except ConnectionError:
                continue
            for url, text in collect_chapter_links(html, self.base.rstrip("/") + path):
                if url in seen or not text:
                    continue
                if all(w in text.lower() for w in words):
                    seen.add(url)
                    results.append(SearchResult(slug=url, title=text))
            time.sleep(REQUEST_DELAY)
            if results:
                break
        return results

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        html = get_html(self.session, item.slug)
        links = collect_chapter_links(html, item.slug)
        return [
            ChapterInfo(volume="", number=str(i), name=text, url=url)
            for i, (url, text) in enumerate(links, 1)
        ]

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        html = get_html(self.session, chapter.url)
        time.sleep(REQUEST_DELAY)
        return extract_main_text(html)

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        return []


class BlogspotSource(Source):
    """Blogspot-блог переводчика: произведения = ярлыки (labels) блога."""

    name = "blogspot"
    kind = "ranobe"

    def __init__(self, name: str, base: str) -> None:
        self.name = name
        self.base = base.rstrip("/")
        self.session = make_session()

    def search(self, query: str) -> list[SearchResult]:
        words = [w for w in query.lower().split() if w]
        try:
            labels = blogspot_labels(self.session, self.base)
        except ConnectionError:
            return []
        results = []
        for label in labels:
            if all(w in label.lower() for w in words):
                results.append(SearchResult(slug=label, title=label))
        return results

    def chapters(self, item: SearchResult) -> list[ChapterInfo]:
        posts = blogspot_feed_posts(self.session, self.base, item.slug)
        return [blogspot_entry_to_chapter(i, e) for i, e in enumerate(posts, 1)]

    def chapter_text(self, item: SearchResult, chapter: ChapterInfo) -> str:
        return html_to_text(chapter.extra.get("html", ""))

    def chapter_pages(self, item: SearchResult, chapter: ChapterInfo) -> list[str]:
        return []
