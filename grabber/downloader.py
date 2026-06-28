"""Search + concurrent download orchestration."""
from __future__ import annotations

import os
import sys
import threading
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from typing import Iterable, List

from .client import HttpClient
from .models import Post
from .sites import Site


@dataclass
class GrabOptions:
    tags: List[str]
    output: str = "downloads"
    filename: str = "{site}_{id}.{ext}"
    limit: int = 0            # 0 == unlimited
    max_pages: int = 0        # 0 == until exhausted
    per_page: int = 0         # 0 == engine default
    concurrency: int = 4
    min_score: int = None     # None == no filter
    delay: float = 1.0
    retries: int = 4
    dry_run: bool = False
    verbose: bool = False
    auth: dict = field(default_factory=dict)


@dataclass
class GrabResult:
    found: int = 0
    downloaded: int = 0
    skipped: int = 0
    failed: int = 0


def _iter_posts(site: Site, client: HttpClient, opts: GrabOptions) -> Iterable[Post]:
    """Yield posts page by page, applying score filtering and the global limit."""
    engine = site.engine
    limit = opts.per_page or engine.default_limit
    auth_basic = engine.basic_auth(opts.auth)
    page = engine.page_start
    pages_fetched = 0
    yielded = 0
    seen = set()

    while True:
        if opts.max_pages and pages_fetched >= opts.max_pages:
            return
        url = engine.build_url(site.url, opts.tags, page, limit, opts.auth)
        if opts.verbose:
            print(f"[page {pages_fetched + 1}] GET {url}")
        resp = client.get(url, auth=auth_basic)
        posts = engine.parse(resp.content, site.name)
        pages_fetched += 1
        if not posts:
            return  # exhausted

        for p in posts:
            if p.dedup_key in seen:
                continue
            seen.add(p.dedup_key)
            if opts.min_score is not None and p.score < opts.min_score:
                continue
            yield p
            yielded += 1
            if opts.limit and yielded >= opts.limit:
                return
        page += 1


def _download_one(client: HttpClient, post: Post, opts: GrabOptions) -> str:
    """Return 'ok', 'skip', or 'fail' for a single post."""
    dest = os.path.join(opts.output, post.filename(opts.filename))
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        return "skip"
    if opts.dry_run:
        print(f"  would download {post.url} -> {dest}")
        return "ok"

    os.makedirs(os.path.dirname(dest) or ".", exist_ok=True)
    tmp = dest + ".part"
    try:
        resp = client.get(post.url, stream=True)
        with open(tmp, "wb") as fh:
            for chunk in resp.iter_content(chunk_size=64 * 1024):
                if chunk:
                    fh.write(chunk)
        os.replace(tmp, dest)
        return "ok"
    except Exception as exc:  # noqa: BLE001 - report and continue
        if opts.verbose:
            print(f"  FAILED {post.url}: {exc}", file=sys.stderr)
        if os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
        return "fail"


def grab(site: Site, opts: GrabOptions) -> GrabResult:
    headers = site.engine.headers()
    client = HttpClient(headers, min_interval=opts.delay, retries=opts.retries,
                        verbose=opts.verbose)
    result = GrabResult()
    lock = threading.Lock()

    def progress(kind: str, post: Post) -> None:
        with lock:
            if kind == "ok":
                result.downloaded += 1
            elif kind == "skip":
                result.skipped += 1
            else:
                result.failed += 1
            done = result.downloaded + result.skipped + result.failed
            label = {"ok": "✓", "skip": "·", "fail": "✗"}[kind]
            print(f"  [{done}/{result.found}] {label} {post.site}_{post.id}.{post.ext}")

    try:
        # Producer feeds the pool lazily so we never fetch more pages than the
        # --limit requires.
        with ThreadPoolExecutor(max_workers=opts.concurrency) as pool:
            futures = {}
            for post in _iter_posts(site, client, opts):
                result.found += 1
                fut = pool.submit(_download_one, client, post, opts)
                futures[fut] = post
                # Backpressure: keep the queue from growing unbounded.
                if len(futures) >= opts.concurrency * 4:
                    for done in as_completed(list(futures)):
                        progress(done.result(), futures.pop(done))
                        break
            for done in as_completed(futures):
                progress(done.result(), futures[done])
    finally:
        client.close()
    return result
