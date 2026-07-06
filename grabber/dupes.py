"""Find duplicate images across a whole library by content md5.

Walks every folder under a root, hashes each image, and groups files that share
the same md5 (i.e. identical content) even if they live in different folders and
have different names. Optionally deletes all but one file per group.
"""
from __future__ import annotations

import os
import threading

from .dedup import _IMAGE_EXTS, _md5_file


def find_duplicates(root: str, *, progress=None,
                    cancel: "threading.Event | None" = None) -> list:
    """Return groups (lists of paths) of files that share the same content.

    ``progress(scanned:int, dup_files:int)`` is called periodically.
    """
    cancel = cancel or threading.Event()
    by_md5: dict[str, list] = {}
    scanned = 0
    for dirpath, _dirs, files in os.walk(root):
        for fn in files:
            if cancel.is_set():
                break
            ext = fn.rsplit(".", 1)[-1].lower() if "." in fn else ""
            if ext not in _IMAGE_EXTS:
                continue
            full = os.path.join(dirpath, fn)
            md5 = _md5_file(full)
            if not md5:
                continue
            by_md5.setdefault(md5, []).append(full)
            scanned += 1
            if progress and scanned % 50 == 0:
                dups = sum(len(v) - 1 for v in by_md5.values() if len(v) > 1)
                progress(scanned, dups)
    groups = [sorted(paths) for paths in by_md5.values() if len(paths) > 1]
    groups.sort(key=lambda g: -len(g))
    return groups


def delete_extras(groups: list, keep: str = "first") -> int:
    """Delete all but one file in each group. keep='first' keeps the
    alphabetically first (usually the shortest path/original). Returns the
    number of files deleted."""
    deleted = 0
    for group in groups:
        survivors = sorted(group, key=lambda p: (len(p), p))
        keeper = survivors[0]
        for path in group:
            if path == keeper:
                continue
            try:
                os.remove(path)
                deleted += 1
            except OSError:
                pass
    return deleted
