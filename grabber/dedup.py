"""Folder-level duplicate detection.

The downloader already skips re-downloading a file whose target path exists and
de-duplicates posts repeated across pages. This module adds a *content* check:
the same image can appear under different ids/sites/filenames, but its md5 is
stable, so we keep a small persistent index of md5 -> relative path inside the
output folder (``.grabber-index.json``).

Before downloading a post we ask the index whether that md5 already lives in the
folder (under any name); if so, we skip it as a duplicate. The index is rebuilt
from disk on startup by scanning ``.json`` sidecars and md5-looking filenames,
so it stays correct even across runs, manual edits, or different filename
templates.
"""
from __future__ import annotations

import json
import os
import re
import threading

INDEX_NAME = ".grabber-index.json"
# 32 hex chars not flanked by more hex (so we don't grab part of a longer hash);
# a leading underscore like "site_<md5>.jpg" is allowed.
_MD5_RE = re.compile(r"(?<![0-9a-fA-F])([0-9a-fA-F]{32})(?![0-9a-fA-F])")
_IMAGE_EXTS = {"jpg", "jpeg", "png", "gif", "webp", "bmp", "mp4", "webm", "zip"}


class DedupIndex:
    def __init__(self, root: str):
        self.root = root
        self._by_md5: dict[str, str] = {}
        self._lock = threading.Lock()

    # ---- persistence ------------------------------------------------------
    def load(self) -> "DedupIndex":
        path = os.path.join(self.root, INDEX_NAME)
        if os.path.exists(path):
            try:
                with open(path, "r", encoding="utf-8") as fh:
                    self._by_md5.update(json.load(fh))
            except (OSError, ValueError):
                pass
        return self

    def save(self) -> None:
        if not os.path.isdir(self.root):
            return
        path = os.path.join(self.root, INDEX_NAME)
        tmp = path + ".tmp"
        try:
            with self._lock:
                snapshot = dict(self._by_md5)
            with open(tmp, "w", encoding="utf-8") as fh:
                json.dump(snapshot, fh)
            os.replace(tmp, path)
        except OSError:
            pass

    # ---- disk scan --------------------------------------------------------
    def scan(self) -> "DedupIndex":
        """Rebuild knowledge of what's already in the folder."""
        if not os.path.isdir(self.root):
            return self
        for dirpath, _dirs, files in os.walk(self.root):
            for fn in files:
                if fn == INDEX_NAME:
                    continue
                rel = os.path.relpath(os.path.join(dirpath, fn), self.root)
                # md5 captured by a json sidecar takes priority (authoritative)
                if fn.endswith(".json"):
                    self._absorb_sidecar(os.path.join(dirpath, fn))
                    continue
                ext = fn.rsplit(".", 1)[-1].lower() if "." in fn else ""
                if ext in _IMAGE_EXTS:
                    m = _MD5_RE.search(fn)
                    if m:
                        self._by_md5.setdefault(m.group(1).lower(), rel)
        return self

    def _absorb_sidecar(self, path: str) -> None:
        try:
            with open(path, "r", encoding="utf-8") as fh:
                data = json.load(fh)
        except (OSError, ValueError):
            return
        md5 = (data.get("md5") or "").lower()
        if md5:
            # the image sits next to its .json (sidecar is "<image>.json")
            image = path[:-5] if path.endswith(".json") else path
            self._by_md5.setdefault(md5, os.path.relpath(image, self.root))

    # ---- queries ----------------------------------------------------------
    def contains(self, md5: str) -> bool:
        if not md5:
            return False
        md5 = md5.lower()
        with self._lock:
            rel = self._by_md5.get(md5)
        if rel is None:
            return False
        # Trust the record only if the file is still there.
        if os.path.exists(os.path.join(self.root, rel)):
            return True
        with self._lock:
            self._by_md5.pop(md5, None)
        return False

    def add(self, md5: str, abspath: str) -> None:
        if not md5:
            return
        with self._lock:
            self._by_md5[md5.lower()] = os.path.relpath(abspath, self.root)

    def __len__(self) -> int:
        return len(self._by_md5)
