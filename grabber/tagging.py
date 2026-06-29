"""Assign a post's tags to the downloaded image.

Four modes:
  * ``none``  – do nothing.
  * ``txt``   – write a ``<image>.txt`` sidecar, one tag per line. This is the
                convention used by the original Grabber, Hydrus, and most
                booru-tagging tools; it is lossless and format-agnostic.
  * ``json``  – write a ``<image>.json`` sidecar with the full post metadata.
  * ``embed`` – write the tags *into* the image's own metadata (PNG text
                chunks / JPEG EXIF) without re-compressing. Requires Pillow
                (PNG) and/or piexif (JPEG); falls back to ``txt`` when a format
                or library is unavailable.
"""
from __future__ import annotations

import json
import os
import re
from dataclasses import asdict

from .models import Post

_SPLIT = re.compile(r"[,\s]+")
_warned = set()


def split_tags(post: Post) -> list[str]:
    """Normalize a post's tag string into a clean, de-duplicated list."""
    seen, out = set(), []
    for tag in _SPLIT.split(post.tags or ""):
        tag = tag.strip()
        if tag and tag not in seen:
            seen.add(tag)
            out.append(tag)
    return out


def _write_txt(dest: str, tags: list[str]) -> None:
    with open(dest + ".txt", "w", encoding="utf-8") as fh:
        fh.write("\n".join(tags))


def _write_json(dest: str, post: Post) -> None:
    data = asdict(post)
    data["name"] = post.name  # property, not included by asdict
    data["tag_list"] = split_tags(post)
    with open(dest + ".json", "w", encoding="utf-8") as fh:
        json.dump(data, fh, ensure_ascii=False, indent=2)


def _embed(dest: str, tags: list[str]) -> bool:
    """Try to embed tags into the image metadata losslessly. Return success."""
    ext = os.path.splitext(dest)[1].lstrip(".").lower()
    joined = ", ".join(tags)
    try:
        if ext == "png":
            from PIL import Image, PngImagePlugin
            img = Image.open(dest)
            meta = PngImagePlugin.PngInfo()
            meta.add_text("Keywords", joined)
            meta.add_text("Description", joined)
            img.save(dest, pnginfo=meta)  # PNG is lossless
            return True
        if ext in ("jpg", "jpeg"):
            import piexif
            try:
                exif = piexif.load(dest)
            except Exception:
                exif = {"0th": {}, "Exif": {}, "1st": {}, "thumbnail": None, "GPS": {}}
            # XPKeywords is UTF-16LE; ImageDescription is ASCII/latin-1.
            exif["0th"][piexif.ImageIFD.XPKeywords] = joined.encode("utf-16-le")
            exif["0th"][piexif.ImageIFD.ImageDescription] = joined.encode("latin-1", "replace")
            piexif.insert(piexif.dump(exif), dest)  # in-place, no re-encode
            return True
    except ImportError:
        return False
    except Exception:
        return False
    return False  # unsupported format (gif/webp/...) -> caller falls back


def write_tags(dest: str, post: Post, mode: str) -> None:
    if mode == "none" or not os.path.exists(dest):
        return
    tags = split_tags(post)
    if not tags:
        return
    if mode == "txt":
        _write_txt(dest, tags)
    elif mode == "json":
        _write_json(dest, post)
    elif mode == "embed":
        if not _embed(dest, tags):
            if "embed" not in _warned:
                _warned.add("embed")
                print("  note: embed unavailable for this format/library; "
                      "writing .txt sidecars instead "
                      "(install Pillow + piexif for embedding)")
            _write_txt(dest, tags)
    else:
        raise ValueError(f"unknown tag mode '{mode}'")


TAG_MODES = ("none", "txt", "json", "embed")
