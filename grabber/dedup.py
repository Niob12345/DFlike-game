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


def _md5_file(path: str) -> str:
    import hashlib
    h = hashlib.md5()
    try:
        with open(path, "rb") as fh:
            for chunk in iter(lambda: fh.read(1 << 20), b""):
                h.update(chunk)
        return h.hexdigest()
    except OSError:
        return ""


class DedupIndex:
    def __init__(self, root: str):
        self.root = root
        self._by_md5: dict[str, str] = {}
        # cache for content hashing: relpath -> [size, mtime, md5]
        self._cache: dict[str, list] = {}
        self._lock = threading.Lock()

    # ---- persistence ------------------------------------------------------
    def load(self) -> "DedupIndex":
        path = os.path.join(self.root, INDEX_NAME)
        if os.path.exists(path):
            try:
                with open(path, "r", encoding="utf-8") as fh:
                    data = json.load(fh)
                if isinstance(data, dict) and "by_md5" in data:
                    self._by_md5.update(data.get("by_md5") or {})
                    self._cache.update(data.get("cache") or {})
                elif isinstance(data, dict):  # legacy flat {md5: path}
                    self._by_md5.update(data)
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
                snapshot = {"by_md5": dict(self._by_md5), "cache": dict(self._cache)}
            with open(tmp, "w", encoding="utf-8") as fh:
                json.dump(snapshot, fh)
            os.replace(tmp, path)
        except OSError:
            pass

    def scan_content(self, progress=None) -> "DedupIndex":
        """Index existing files by the **md5 of their content** (with a
        size+mtime cache so unchanged files are not re-hashed). This recognizes
        already-downloaded images even when they were saved under arbitrary
        names with no md5 in the filename — needed to "update" a hand-named
        archive without re-downloading what's already there."""
        if not os.path.isdir(self.root):
            return self
        new_cache: dict[str, list] = {}
        for dirpath, _dirs, files in os.walk(self.root):
            for fn in files:
                if fn == INDEX_NAME or fn.endswith((".json", ".txt", ".part", ".tmp")):
                    continue
                ext = fn.rsplit(".", 1)[-1].lower() if "." in fn else ""
                if ext not in _IMAGE_EXTS:
                    continue
                full = os.path.join(dirpath, fn)
                rel = os.path.relpath(full, self.root)
                try:
                    st = os.stat(full)
                except OSError:
                    continue
                ent = self._cache.get(rel)
                if ent and ent[0] == st.st_size and abs(ent[1] - st.st_mtime) < 1e-6:
                    md5 = ent[2]
                else:
                    md5 = _md5_file(full)
                    if not md5:
                        continue
                    if progress:
                        progress()
                new_cache[rel] = [st.st_size, st.st_mtime, md5]
                self._by_md5.setdefault(md5, rel)
        self._cache = new_cache
        return self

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
