"""Data model for a single downloadable post."""
from __future__ import annotations

import os
import re
from dataclasses import dataclass, field
from urllib.parse import urlparse

_INVALID_FS = re.compile(r'[<>:"/\\|?*\x00-\x1f]')


def _ext_from_url(url: str) -> str:
    path = urlparse(url).path
    ext = os.path.splitext(path)[1].lstrip(".").lower()
    return ext or "bin"


@dataclass
class Post:
    """A normalized representation of one image across every supported engine."""

    site: str
    id: str
    url: str
    md5: str = ""
    ext: str = ""
    tags: str = ""
    rating: str = ""
    score: int = 0
    width: int = 0
    height: int = 0
    source: str = ""
    title: str = ""
    preview_url: str = ""   # small thumbnail used for the preview grid
    md5_is_file: bool = True  # True when md5 is the md5 of the file (booru) -> verifiable
    extra: dict = field(default_factory=dict)

    def __post_init__(self) -> None:
        if not self.ext and self.url:
            self.ext = _ext_from_url(self.url)
        self.id = str(self.id)

    @property
    def name(self) -> str:
        """The original picture name (the URL's filename stem).

        For most boorus this is the md5; for Pixiv it's ``<illust>_p<n>``.
        Falls back to md5, then id, so it is never empty. Keeping it in the
        saved filename preserves the source name and helps avoid duplicates.
        """
        import os
        stem = os.path.splitext(os.path.basename(urlparse(self.url).path))[0]
        return stem or self.md5 or self.id

    def filename(self, template: str) -> str:
        """Render an output filename from a `{field}` template.

        Available fields: site, id, name, title, md5, ext, rating, score,
        width, height.
        """
        rendered = template.format(
            site=self.site,
            id=self.id,
            name=self.name,
            title=self.title or self.name,
            md5=self.md5 or self.id,
            ext=self.ext,
            rating=self.rating or "unknown",
            score=self.score,
            width=self.width,
            height=self.height,
        )
        # Sanitize each path component but keep directory separators from the
        # template so users can do e.g. "{site}/{md5}.{ext}".
        parts = [_INVALID_FS.sub("_", p) for p in rendered.replace("\\", "/").split("/")]
        return "/".join(p for p in parts if p not in ("", ".", ".."))

    @property
    def dedup_key(self) -> str:
        """Stable identity used to skip duplicates across pages."""
        return self.md5 or f"{self.site}:{self.id}"
