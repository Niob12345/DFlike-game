"""Persist the download queue so it survives restarts (resume support).

Stores the jobs (tag-query × site) with their per-image posts and statuses in
``~/.grabber_queue.json``. On startup the GUI offers to resume any unfinished
queue; already-done items keep their status and are skipped.
"""
from __future__ import annotations

import json
import os
from dataclasses import asdict, fields

from .models import Post

_POST_FIELDS = {f.name for f in fields(Post)}


def path() -> str:
    return os.path.join(os.path.expanduser("~"), ".grabber_queue.json")


def save(jobs: list) -> bool:
    data = []
    for job in jobs:
        data.append({
            "site": job["site"],
            "tags": job["tags"],
            "statuses": job["statuses"],
            "posts": [asdict(p) for p in job["posts"]],
        })
    tmp = path() + ".tmp"
    try:
        with open(tmp, "w", encoding="utf-8") as fh:
            json.dump(data, fh, ensure_ascii=False)
        os.replace(tmp, path())
        return True
    except OSError:
        return False


def load() -> list:
    try:
        with open(path(), "r", encoding="utf-8") as fh:
            raw = json.load(fh)
    except (OSError, ValueError):
        return []
    jobs = []
    for j in raw if isinstance(raw, list) else []:
        try:
            posts = [Post(**{k: v for k, v in d.items() if k in _POST_FIELDS})
                     for d in j.get("posts", [])]
            statuses = j.get("statuses") or ["queued"] * len(posts)
            done = sum(1 for s in statuses if s in ("done", "skip"))
            fail = sum(1 for s in statuses if s == "fail")
            jobs.append({"site": j.get("site", ""), "tags": j.get("tags", ""),
                         "posts": posts, "statuses": statuses,
                         "done": done, "fail": fail, "active": 0, "total": len(posts)})
        except Exception:  # noqa: BLE001 - skip a corrupt job
            continue
    return jobs


def clear() -> None:
    try:
        os.remove(path())
    except OSError:
        pass


def unfinished_count(jobs: list) -> int:
    return sum(1 for job in jobs for s in job["statuses"] if s not in ("done", "skip"))
