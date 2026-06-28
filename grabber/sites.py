"""Registry of known sites and their engine.

A *site* is just a friendly name bound to a base URL and an engine. Users can
extend this at runtime with ``--sites-file my_sites.json`` whose entries look
like::

    {
      "mybooru": {"engine": "gelbooru", "url": "https://my.booru.example"}
    }
"""
from __future__ import annotations

import json
from dataclasses import dataclass

from .engines import get_engine, Engine


@dataclass
class Site:
    name: str
    engine_name: str
    url: str

    @property
    def engine(self) -> Engine:
        return get_engine(self.engine_name)


# Defaults cover the most common public aggregators. URLs are normalized
# (no trailing slash). Only the API base is needed.
_DEFAULT = {
    "danbooru":   ("danbooru",      "https://danbooru.donmai.us"),
    "safebooru":  ("gelbooru",      "https://safebooru.org"),
    "gelbooru":   ("gelbooru",      "https://gelbooru.com"),
    "rule34":     ("gelbooru",      "https://api.rule34.xxx"),
    "realbooru":  ("gelbooru",      "https://realbooru.com"),
    "tbib":       ("gelbooru",      "https://tbib.org"),
    "xbooru":     ("gelbooru",      "https://xbooru.com"),
    "yandere":    ("moebooru",      "https://yande.re"),
    "konachan":   ("moebooru",      "https://konachan.com"),
    "e621":       ("e621",          "https://e621.net"),
    "e926":       ("e621",          "https://e926.net"),
    "derpibooru": ("philomena",     "https://derpibooru.org"),
    "furbooru":   ("philomena",     "https://furbooru.org"),
    "sankaku":    ("sankaku",       "https://capi-v2.sankakucomplex.com"),
    "pixiv":      ("pixiv",         "https://app-api.pixiv.net"),
}


def load_sites(extra_path: str | None = None) -> dict[str, Site]:
    sites = {name: Site(name, eng, url) for name, (eng, url) in _DEFAULT.items()}
    if extra_path:
        with open(extra_path, "r", encoding="utf-8") as fh:
            for name, cfg in json.load(fh).items():
                sites[name] = Site(name, cfg["engine"], cfg["url"].rstrip("/"))
    return sites
