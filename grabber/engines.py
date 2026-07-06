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

# Default to a realistic browser User-Agent. Several boorus (rule34, sankaku and
# others behind bot filters / Cloudflare) return 403 for obviously-scripted or
# fake UAs (a previous "example.invalid" UA was being rejected). e621 is the
# exception — it forbids browser-spoofing and needs a descriptive app UA, so it
# overrides headers() below.
USER_AGENT = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
              "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36")
# Descriptive, non-spoofed UA for sites that require identifying yourself.
APP_USER_AGENT = "Grabber/1.5 (booru image downloader)"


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

    def parse(self, body: bytes, site: str, base: str = "") -> List[Post]:  # pragma: no cover
        raise NotImplementedError

    # auth() returns (basic_auth_tuple_or_None) for engines using HTTP basic.
    def basic_auth(self, auth: dict):
        return None

    def auth_headers(self, auth: dict, client) -> dict:
        """Extra headers to attach to *search* requests.

        Called once before crawling. May use ``client`` to perform a token
        exchange (e.g. Pixiv's OAuth). Returns a dict merged into the session.
        """
        return {}

    def download_headers(self, base: str = "") -> dict:
        """Extra headers required to fetch the actual image bytes.

        Some hosts gate their CDN behind a ``Referer`` (Pixiv, Sankaku, and the
        Gelbooru image servers). ``base`` is the site's URL so a per-board
        Referer can be built.
        """
        return {}


def _load_json(body: bytes):
    text = body.decode("utf-8", "replace").strip()
    if not text:
        return None
    try:
        return json.loads(text)
    except ValueError:
        # Some hosts return HTML/plain-text error pages on rate limits or auth
        # failures; treat that as "no results" rather than crashing.
        return None


def _records(data, key: str | None = None):
    """Normalize a parsed JSON body to a list of dict records.

    Guards against the common cases that used to crash parsing: an error object
    instead of a list, a bare list of non-dicts, or a wrapper dict. Returns only
    dict items so callers can safely use ``.get``.
    """
    if key is not None and isinstance(data, dict):
        data = data.get(key, [])
    if isinstance(data, dict):
        # A wrapper dict without the expected key, or an error object.
        return []
    if not isinstance(data, list):
        return []
    return [p for p in data if isinstance(p, dict)]


def _api_error(data) -> str | None:
    """Detect a structured API error envelope and return its message.

    Many boorus answer a rejected query with HTTP 200 + an error object instead
    of a post list (e.g. Danbooru's ">2 tags" limit for anonymous users, or
    Gelbooru demanding an API key). Surfacing this beats silently showing zero
    results.
    """
    if isinstance(data, dict):
        if data.get("success") is False or "error" in data:
            return str(data.get("message") or data.get("reason")
                       or data.get("error") or "request rejected by site")
    return None


class GelbooruEngine(Engine):
    """gelbooru.com, rule34.xxx, safebooru.org, realbooru, ...

    These expose the classic ``page=dapi`` index. ``pid`` is the page index and
    is zero-based. JSON output is either a bare list or ``{"post": [...]}``.
    """

    name = "gelbooru"
    page_start = 0

    def download_headers(self, base=""):
        # Gelbooru image CDNs (img*.gelbooru.com etc.) 403 hotlinks without a
        # Referer pointing at the board. Derive it from the site base.
        ref = (base or "https://gelbooru.com").rstrip("/")
        # API host (api.rule34.xxx) -> strip the api. subdomain for the Referer.
        ref = ref.replace("//api.", "//")
        return {"Referer": ref + "/"}

    def build_url(self, base, tags, page, limit, auth):
        url = (f"{base}/index.php?page=dapi&s=post&q=index&json=1"
               f"&tags={quote_plus(self.join_tags(tags))}&pid={page}&limit={limit}")
        if auth.get("api_key") and auth.get("user_id"):
            url += f"&api_key={quote_plus(auth['api_key'])}&user_id={quote_plus(auth['user_id'])}"
        return url

    def parse(self, body, site, base=""):
        data = _load_json(body)
        err = _api_error(data)
        if err:
            raise ValueError(err)
        posts = []
        for p in _records(data, "post"):
            directory = p.get("directory")
            image = p.get("image")
            url = p.get("file_url")
            # safebooru / tbib / xbooru and other Gelbooru-0.2 boards omit
            # file_url and instead give directory + image; build the URL.
            if not url and directory is not None and image:
                url = f"{base}/images/{directory}/{image}"
            if not url:
                continue
            preview = p.get("preview_url")
            if not preview and directory is not None and image:
                preview = f"{base}/thumbnails/{directory}/thumbnail_{image}"
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=p.get("md5", ""), tags=p.get("tags", ""),
                rating=p.get("rating", ""), score=int(p.get("score") or 0),
                width=int(p.get("width") or 0), height=int(p.get("height") or 0),
                source=p.get("source", ""),
                preview_url=preview or p.get("sample_url") or "",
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

    def parse(self, body, site, base=""):
        data = _load_json(body)
        err = _api_error(data)
        if err:
            raise ValueError(err)
        # Danbooru returns a bare list, or {"posts": [...]} on some endpoints.
        records = _records(data, "posts") if isinstance(data, dict) else _records(data)
        posts = []
        for p in records:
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
                preview_url=p.get("preview_file_url") or p.get("large_file_url") or "",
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

    def parse(self, body, site, base=""):
        data = _load_json(body)
        err = _api_error(data)
        if err:
            raise ValueError(err)
        posts = []
        for p in _records(data):
            url = p.get("file_url")
            if not url:
                continue
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=p.get("md5", ""), tags=p.get("tags", ""),
                rating=p.get("rating", ""), score=int(p.get("score") or 0),
                width=int(p.get("width") or 0), height=int(p.get("height") or 0),
                source=p.get("source", ""),
                preview_url=p.get("preview_url") or p.get("sample_url") or "",
            ))
        return posts


class E621Engine(Engine):
    """e621.net / e926.net. One-based pages, nested ``file`` object, HTTP basic
    auth, and a mandatory descriptive User-Agent."""

    name = "e621"
    page_start = 1
    default_limit = 320

    def headers(self):
        # e621 REQUIRES a descriptive User-Agent and bans browser-spoofing;
        # using the default Chrome UA would get 403'd here.
        return {"User-Agent": APP_USER_AGENT, "Accept": "application/json"}

    def build_url(self, base, tags, page, limit, auth):
        return (f"{base}/posts.json?tags={quote_plus(self.join_tags(tags))}"
                f"&page={page}&limit={limit}")

    def basic_auth(self, auth):
        if auth.get("user") and auth.get("api_key"):
            return (auth["user"], auth["api_key"])
        return None

    def parse(self, body, site, base=""):
        posts = []
        for p in _records(_load_json(body), "posts"):
            f = p.get("file") or {}
            url = f.get("url")
            if not url:  # global blacklist hides the url for some posts
                continue
            tags = p.get("tags") or {}
            flat = " ".join(t for group in tags.values() if isinstance(group, list) for t in group)
            prev = (p.get("preview") or {}).get("url") or (p.get("sample") or {}).get("url") or ""
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=f.get("md5", ""), ext=f.get("ext", ""),
                tags=flat, rating=p.get("rating", ""),
                score=int((p.get("score") or {}).get("total") or 0),
                width=int(f.get("width") or 0), height=int(f.get("height") or 0),
                source=(p.get("sources") or [""])[0],
                preview_url=prev,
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

    def parse(self, body, site, base=""):
        posts = []
        for img in _records(_load_json(body), "images"):
            reps = img.get("representations") or {}
            url = reps.get("full") or img.get("view_url")
            if not url or img.get("hidden_from_users"):
                continue
            posts.append(Post(
                site=site, id=img.get("id"), url=url,
                md5=img.get("sha512_hash", "")[:32], ext=img.get("format", ""),
                md5_is_file=False,  # this is a sha512 prefix, not the file md5
                tags=", ".join(t for t in img.get("tags", []) if isinstance(t, str)),
                score=int(img.get("score") or 0),
                width=int(img.get("width") or 0), height=int(img.get("height") or 0),
                source=img.get("source_url", ""),
                preview_url=reps.get("thumb") or reps.get("small") or "",
            ))
        return posts


class GelbooruXMLEngine(GelbooruEngine):
    """Fallback for old Gelbooru-style boards that only emit XML (Shimmie,
    some legacy instances). Same URL scheme, ``json=1`` is ignored upstream."""

    name = "gelbooru-xml"

    def headers(self):
        return {"User-Agent": USER_AGENT, "Accept": "application/xml"}

    def parse(self, body, site, base=""):
        try:
            root = ET.fromstring(body)
        except ET.ParseError:
            return []
        posts = []
        for p in root.iter("post"):
            a = p.attrib
            url = a.get("file_url")
            if not url and a.get("directory") is not None and a.get("image"):
                url = f"{base}/images/{a['directory']}/{a['image']}"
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
                preview_url=a.get("preview_url") or a.get("sample_url") or "",
            ))
        return posts


class SankakuEngine(Engine):
    """chan.sankakucomplex.com via the modern ``capi-v2`` JSON API.

    Sankaku is heavily gated: anonymous access is rate-limited and many posts
    hide their ``file_url`` unless you pass a logged-in bearer token (supply it
    as ``--api-key``). Tags arrive as a list of objects, not a flat string.
    """

    name = "sankaku"
    page_start = 1
    default_limit = 40

    def headers(self):
        # Browser-like headers; the API 403s on obviously scripted clients and
        # requires a recognizable Origin/Referer pair.
        return {
            "User-Agent": ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
                           "AppleWebKit/537.36 (KHTML, like Gecko) "
                           "Chrome/124.0.0.0 Safari/537.36"),
            "Accept": "application/json, text/plain, */*",
            "Accept-Language": "en-US,en;q=0.9",
            "Origin": "https://www.sankakucomplex.com",
            "Referer": "https://www.sankakucomplex.com/",
            "Platform": "web-app",
            "Api-Version": "2",
        }

    def auth_headers(self, auth, client):
        if auth.get("api_key"):
            return {"Authorization": f"Bearer {auth['api_key']}"}
        # Without a token Sankaku usually answers 403 to datacenter/anonymous
        # clients; make that explicit instead of a cryptic error later.
        return {}

    def download_headers(self, base=""):
        return {"Referer": "https://www.sankakucomplex.com/"}

    def build_url(self, base, tags, page, limit, auth):
        # Sankaku rejects an empty tags= query with 403; default to a harmless
        # wildcard so "browse latest" still works.
        joined = self.join_tags(tags) or "recent"
        return (f"{base}/posts?lang=en&page={page}&limit={limit}"
                f"&tags={quote_plus(joined)}")

    @staticmethod
    def _tag_names(raw) -> str:
        names = []
        for t in raw or []:
            if isinstance(t, dict):
                names.append(t.get("name") or t.get("tagName") or t.get("name_en") or "")
            elif isinstance(t, str):
                names.append(t)
        return " ".join(n for n in names if n)

    def parse(self, body, site, base=""):
        data = _load_json(body)
        records = _records(data, "data") if isinstance(data, dict) else _records(data)
        posts = []
        for p in records:
            url = p.get("file_url") or p.get("sample_url")
            if not url:  # login-gated post
                continue
            posts.append(Post(
                site=site, id=p.get("id"), url=url,
                md5=p.get("md5", ""), tags=self._tag_names(p.get("tags")),
                rating=p.get("rating", ""),
                score=int(p.get("total_score") or p.get("score") or 0),
                width=int(p.get("width") or 0), height=int(p.get("height") or 0),
                source=p.get("source", ""),
                preview_url=p.get("preview_url") or p.get("sample_url") or "",
            ))
        return posts


class PixivEngine(Engine):
    """pixiv.net via the mobile app-API (``app-api.pixiv.net``).

    Pixiv has no anonymous API. Authentication is OAuth using a **refresh
    token** that you obtain once from a browser login; pass it as ``--api-key``
    (or ``GRABBER_API_KEY``). One illustration may contain several images, so a
    single illust expands into multiple posts (id ``<illust>_p<n>``). Image CDN
    requests require a ``Referer`` header.
    """

    name = "pixiv"
    page_start = 0
    default_limit = 30  # the app-API ignores limit; offset advances by 30

    AUTH_URL = "https://oauth.secure.pixiv.net/auth/token"
    API_BASE = "https://app-api.pixiv.net"
    CLIENT_ID = "MOBrBDS8blbauoSck0ZfDbtuzpyT"
    CLIENT_SECRET = "lsACyCD94FhDUtGTXi3QzcFE2uU1hqtDaKeqrdwj"
    HASH_SECRET = "28c1fdd170a5204386cb1313c7077b34f83e4aaf4aa829ce78c231e05b0bae2c"

    def headers(self):
        return {
            "User-Agent": "PixivAndroidApp/5.0.234 (Android 11; Pixel 5)",
            "Accept-Language": "en-us",
            "App-OS": "android",
            "App-OS-Version": "11",
            "App-Version": "5.0.234",
        }

    def download_headers(self, base=""):
        return {"Referer": "https://app-api.pixiv.net/"}

    def auth_headers(self, auth, client):
        import datetime
        import hashlib

        token = auth.get("api_key") or auth.get("refresh_token")
        if not token:
            raise ValueError(
                "pixiv requires a refresh token: pass --api-key <refresh_token> "
                "(see README for how to obtain one)")
        now = datetime.datetime.now(datetime.timezone.utc).astimezone()
        client_time = now.strftime("%Y-%m-%dT%H:%M:%S%z")
        client_time = client_time[:-2] + ":" + client_time[-2:]  # RFC3339 offset
        client_hash = hashlib.md5((client_time + self.HASH_SECRET).encode()).hexdigest()
        resp = client.session.post(
            self.AUTH_URL,
            headers={**self.headers(),
                     "X-Client-Time": client_time,
                     "X-Client-Hash": client_hash},
            data={
                "client_id": self.CLIENT_ID,
                "client_secret": self.CLIENT_SECRET,
                "grant_type": "refresh_token",
                "include_policy": "true",
                "refresh_token": token,
            },
            timeout=client.timeout,
        )
        if resp.status_code != 200:
            raise ValueError(f"pixiv auth failed (HTTP {resp.status_code}); "
                             "is the refresh token valid?")
        access = resp.json().get("access_token")
        if not access:
            raise ValueError("pixiv auth response missing access_token")
        return {"Authorization": f"Bearer {access}"}

    def build_url(self, base, tags, page, limit, auth):
        # ``base`` (site.url) is ignored; the app-API endpoint is fixed.
        offset = page * 30
        return (f"{self.API_BASE}/v1/search/illust"
                f"?word={quote_plus(self.join_tags(tags))}"
                f"&search_target=partial_match_for_tags&sort=date_desc"
                f"&filter=for_ios&offset={offset}")

    def parse(self, body, site, base=""):
        posts = []
        for il in _records(_load_json(body), "illusts"):
            il_tags = il.get("tags") if isinstance(il.get("tags"), list) else []
            tags = " ".join(t.get("name", "") for t in il_tags
                            if isinstance(t, dict) and t.get("name"))
            base = dict(
                site=site, tags=tags, rating="r18" if il.get("x_restrict") else "s",
                title=il.get("title", ""), md5_is_file=False,
                score=int(il.get("total_bookmarks") or 0),
                width=int(il.get("width") or 0), height=int(il.get("height") or 0),
                source=f"https://www.pixiv.net/artworks/{il.get('id')}",
            )
            illust_preview = (il.get("image_urls") or {}).get("square_medium") \
                or (il.get("image_urls") or {}).get("medium") or ""
            if il.get("page_count", 1) > 1:
                for idx, mp in enumerate(il.get("meta_pages", [])):
                    if not isinstance(mp, dict):
                        continue
                    iu = mp.get("image_urls") or {}
                    url = iu.get("original")
                    if url:
                        posts.append(Post(id=f"{il['id']}_p{idx}", url=url,
                                          preview_url=iu.get("square_medium") or illust_preview,
                                          **base))
            else:
                url = ((il.get("meta_single_page") or {}).get("original_image_url")
                       or (il.get("image_urls") or {}).get("large"))
                if url:
                    posts.append(Post(id=f"{il['id']}_p0", url=url,
                                      preview_url=illust_preview, **base))
        return posts


ENGINES = {
    e.name: e for e in (
        GelbooruEngine(), DanbooruEngine(), MoebooruEngine(),
        E621Engine(), PhilomenaEngine(), GelbooruXMLEngine(),
        SankakuEngine(), PixivEngine(),
    )
}


def filter_tokens(engine_name: str, *, rating: str = "", min_w: int = 0,
                  min_h: int = 0, sort: str = "") -> List[str]:
    """Translate GUI search filters into extra query tokens for an engine.

    Best-effort per engine dialect; unsupported combos yield no token (no filter)
    rather than a broken query. rating in {safe,questionable,explicit},
    sort in {new,score,random}.
    """
    e = engine_name
    toks: List[str] = []
    if rating:
        if e in ("e621", "moebooru"):
            toks.append("rating:" + rating[0])          # rating:s/q/e
        elif e in ("gelbooru", "gelbooru-xml", "danbooru"):
            toks.append("rating:" + rating)             # rating:safe/…
        elif e == "philomena":
            toks.append(rating)                          # it's a tag there
    if min_w and e in ("gelbooru", "gelbooru-xml", "danbooru", "moebooru", "e621"):
        toks.append(f"width:>={int(min_w)}")
    if min_h and e in ("gelbooru", "gelbooru-xml", "danbooru", "moebooru", "e621"):
        toks.append(f"height:>={int(min_h)}")
    if sort:
        if e in ("gelbooru", "gelbooru-xml"):
            toks.append({"score": "sort:score:desc", "new": "sort:id:desc",
                         "random": "sort:random"}.get(sort, ""))
        elif e in ("danbooru", "e621", "moebooru"):
            toks.append({"score": "order:score", "new": "order:id_desc",
                         "random": "order:random"}.get(sort, ""))
    return [t for t in toks if t]


def get_engine(name: str) -> Engine:
    try:
        return ENGINES[name]
    except KeyError:
        raise ValueError(f"unknown engine '{name}'. Known: {', '.join(sorted(ENGINES))}")
