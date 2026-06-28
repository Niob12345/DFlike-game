"""Per-engine adapters.

Booru aggregators are built on a handful of common engines. Each engine speaks
a slightly different API dialect (URL layout, pagination base, response shape,
auth parameters). An ``Engine`` knows how to:

  * build the search URL for a given page of tags, and
  * parse the raw response body into a list of :class:`Post`.

Adding a new engine is just subclassing :class:`Engine`.
"""
from __future__ import annotations

import json
import xml.etree.ElementTree as ET
from typing import List
from urllib.parse import quote_plus

from .models import Post

# A generic, honest User-Agent. Several sites (notably e621) hard-require a
# descriptive UA and will return 403 without one.
USER_AGENT = "grabber-clone/1.0 (image downloader; +https://example.invalid)"


class Engine:
    name = "base"
    page_start = 1          # index of the first page in the API
    default_limit = 100     # max posts per request the engine tolerates
    tag_join = " "          # how multiple tags are concatenated

    def headers(self) -> dict:
        return {"User-Agent": USER_AGENT, "Accept": "application/json"}

    def join_tags(self, tags: List[str]) -> str:
        return self.tag_join.join(tags)

    def build_url(self, base: str, tags: List[str], page: int, limit: int,
                  auth: dict) -> str:  # pragma: no cover - abstract
        raise NotImplementedError

    def parse(self, body: bytes, site: str) -> List[Post]:  # pragma: no cover
        raise NotImplementedError

    # auth() returns (basic_auth_tuple_or_None) for engines using HTTP basic.
    def basic_auth(self, auth: dict):
        return None


def _load_json(body: bytes):
    text = body.decode("utf-8", "replace").strip()
    if not text:
        return None
    return json.loads(text)


class GelbooruEngine(Engine):
    """gelbooru.com, rule34.xxx, safebooru.org, realbooru, ...

    These expose the classic ``page=dapi`` index. ``pid`` is the page index and
    is zero-based. JSON output is either a bare list or ``{"post": [...]}``.
    """

    name = "gelbooru"
    page_start = 0

    def build_url(self, base, tags, page, limit, auth):
        url = (f"{base}/index.php?page=dapi&s=post&q=index&json=1"
               f"&tags={quote_plus(self.join_tags(tags))}&pid={page}&limit={limit}")
        if auth.get("api_key") and auth.get("user_id"):
            url += f"&api_key={quote_plus(auth['api_key'])}&user_id={quote_plus(auth['user_id'])}"
        return url

    def parse(self, body, site):
        data = _load_json(body)
        if data is None:
            return []
        if isinstance(data, dict):
            data = data.get("post", [])
        posts = []
        for p in data:
            url = p.get("file_url") or p.get("file_url".upper())
            if not url:
                continue
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=p.get("md5", ""), tags=p.get("tags", ""),
                rating=p.get("rating", ""), score=int(p.get("score") or 0),
                width=int(p.get("width") or 0), height=int(p.get("height") or 0),
                source=p.get("source", ""),
            ))
        return posts


class DanbooruEngine(Engine):
    """danbooru.donmai.us and clones. Page index is one-based."""

    name = "danbooru"
    page_start = 1
    default_limit = 200

    def build_url(self, base, tags, page, limit, auth):
        url = (f"{base}/posts.json?tags={quote_plus(self.join_tags(tags))}"
               f"&page={page}&limit={limit}")
        if auth.get("user") and auth.get("api_key"):
            url += f"&login={quote_plus(auth['user'])}&api_key={quote_plus(auth['api_key'])}"
        return url

    def parse(self, body, site):
        data = _load_json(body)
        if isinstance(data, dict):  # error payloads come back as objects
            data = data.get("posts", []) if "posts" in data else []
        posts = []
        for p in data or []:
            url = p.get("file_url")
            if not url:  # banned/paywalled posts omit the url
                continue
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=p.get("md5", ""), ext=p.get("file_ext", ""),
                tags=p.get("tag_string", ""), rating=p.get("rating", ""),
                score=int(p.get("score") or 0),
                width=int(p.get("image_width") or 0),
                height=int(p.get("image_height") or 0),
                source=p.get("source", ""),
            ))
        return posts


class MoebooruEngine(Engine):
    """yande.re, konachan.com — the Moebooru engine. One-based pages."""

    name = "moebooru"
    page_start = 1

    def build_url(self, base, tags, page, limit, auth):
        url = (f"{base}/post.json?tags={quote_plus(self.join_tags(tags))}"
               f"&page={page}&limit={limit}")
        if auth.get("user") and auth.get("api_key"):
            url += f"&login={quote_plus(auth['user'])}&password_hash={quote_plus(auth['api_key'])}"
        return url

    def parse(self, body, site):
        data = _load_json(body) or []
        posts = []
        for p in data:
            url = p.get("file_url")
            if not url:
                continue
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=p.get("md5", ""), tags=p.get("tags", ""),
                rating=p.get("rating", ""), score=int(p.get("score") or 0),
                width=int(p.get("width") or 0), height=int(p.get("height") or 0),
                source=p.get("source", ""),
            ))
        return posts


class E621Engine(Engine):
    """e621.net / e926.net. One-based pages, nested ``file`` object, HTTP basic
    auth, and a mandatory descriptive User-Agent."""

    name = "e621"
    page_start = 1
    default_limit = 320

    def build_url(self, base, tags, page, limit, auth):
        return (f"{base}/posts.json?tags={quote_plus(self.join_tags(tags))}"
                f"&page={page}&limit={limit}")

    def basic_auth(self, auth):
        if auth.get("user") and auth.get("api_key"):
            return (auth["user"], auth["api_key"])
        return None

    def parse(self, body, site):
        data = _load_json(body) or {}
        posts = []
        for p in data.get("posts", []):
            f = p.get("file") or {}
            url = f.get("url")
            if not url:  # global blacklist hides the url for some posts
                continue
            tags = p.get("tags") or {}
            flat = " ".join(t for group in tags.values() if isinstance(group, list) for t in group)
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=f.get("md5", ""), ext=f.get("ext", ""),
                tags=flat, rating=p.get("rating", ""),
                score=int((p.get("score") or {}).get("total") or 0),
                width=int(f.get("width") or 0), height=int(f.get("height") or 0),
                source=(p.get("sources") or [""])[0],
            ))
        return posts


class PhilomenaEngine(Engine):
    """derpibooru.org, furbooru.org, ... Tags are comma-separated, pages are
    one-based, and the API key rides in a query parameter."""

    name = "philomena"
    page_start = 1
    default_limit = 50
    tag_join = ","

    def build_url(self, base, tags, page, limit, auth):
        url = (f"{base}/api/v1/json/search/images?q={quote_plus(self.join_tags(tags))}"
               f"&page={page}&per_page={limit}")
        if auth.get("api_key"):
            url += f"&key={quote_plus(auth['api_key'])}"
        return url

    def parse(self, body, site):
        data = _load_json(body) or {}
        posts = []
        for img in data.get("images", []):
            reps = img.get("representations") or {}
            url = reps.get("full") or img.get("view_url")
            if not url or img.get("hidden_from_users"):
                continue
            posts.append(Post(
                site=site, id=img.get("id"), url=url,
                md5=img.get("sha512_hash", "")[:32], ext=img.get("format", ""),
                tags=", ".join(img.get("tags", [])),
                score=int(img.get("score") or 0),
                width=int(img.get("width") or 0), height=int(img.get("height") or 0),
                source=img.get("source_url", ""),
            ))
        return posts


class GelbooruXMLEngine(GelbooruEngine):
    """Fallback for old Gelbooru-style boards that only emit XML (Shimmie,
    some legacy instances). Same URL scheme, ``json=1`` is ignored upstream."""

    name = "gelbooru-xml"

    def headers(self):
        return {"User-Agent": USER_AGENT, "Accept": "application/xml"}

    def parse(self, body, site):
        try:
            root = ET.fromstring(body)
        except ET.ParseError:
            return []
        posts = []
        for p in root.iter("post"):
            a = p.attrib
            url = a.get("file_url")
            if not url:
                continue
            if url.startswith("//"):
                url = "https:" + url
            posts.append(Post(
                site=site, id=a.get("id"), url=url,
                md5=a.get("md5", ""), tags=a.get("tags", ""),
                rating=a.get("rating", ""), score=int(a.get("score") or 0),
                width=int(a.get("width") or 0), height=int(a.get("height") or 0),
                source=a.get("source", ""),
            ))
        return posts


ENGINES = {
    e.name: e for e in (
        GelbooruEngine(), DanbooruEngine(), MoebooruEngine(),
        E621Engine(), PhilomenaEngine(), GelbooruXMLEngine(),
    )
}


def get_engine(name: str) -> Engine:
    try:
        return ENGINES[name]
    except KeyError:
        raise ValueError(f"unknown engine '{name}'. Known: {', '.join(sorted(ENGINES))}")
