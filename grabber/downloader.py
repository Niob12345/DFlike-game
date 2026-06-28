"""Search + concurrent download orchestration."""
from __future__ import annotations

import os
import sys
import threading
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from typing import Callable, Iterable, List, Optional

from .client import HttpClient
from .models import Post
from .sites import Site
from .tagging import write_tags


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
    tag_mode: str = "none"    # none | txt | json | embed
    dry_run: bool = False
    verbose: bool = False
    auth: dict = field(default_factory=dict)


@dataclass
class GrabResult:
    found: int = 0
    downloaded: int = 0
    skipped: int = 0
    failed: int = 0


# A progress callback receives small event dicts:
#   {"type": "page",  "page": int, "url": str}
#   {"type": "item",  "status": "ok|skip|fail", "post": Post, "result": GrabResult}
#   {"type": "done",  "result": GrabResult}
ProgressCB = Callable[[dict], None]


def _iter_posts(site: Site, client: HttpClient, opts: GrabOptions,
                progress: Optional[ProgressCB], cancel: threading.Event) -> Iterable[Post]:
    """Yield posts page by page, applying score filtering and the global limit."""
    engine = site.engine
    limit = opts.per_page or engine.default_limit
    auth_basic = engine.basic_auth(opts.auth)
    page = engine.page_start
    pages_fetched = 0
    yielded = 0
    seen = set()

    while not cancel.is_set():
        if opts.max_pages and pages_fetched >= opts.max_pages:
            return
        url = engine.build_url(site.url, opts.tags, page, limit, opts.auth)
        if progress:
            progress({"type": "page", "page": pages_fetched + 1, "url": url})
        resp = client.get(url, auth=auth_basic)
        posts = engine.parse(resp.content, site.name)
        pages_fetched += 1
        if not posts:
            return  # exhausted

        for p in posts:
            if cancel.is_set():
                return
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


def _download_one(client: HttpClient, post: Post, opts: GrabOptions,
                  dl_headers: dict, cancel: threading.Event) -> str:
    """Return 'ok', 'skip', or 'fail' for a single post."""
    if cancel.is_set():
        return "skip"
    dest = os.path.join(opts.output, post.filename(opts.filename))
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        # Already have the image; still (re)write sidecar tags if requested.
        if opts.tag_mode in ("txt", "json") and not opts.dry_run:
            write_tags(dest, post, opts.tag_mode)
        return "skip"
    if opts.dry_run:
        print(f"  would download {post.url} -> {dest}")
        return "ok"

    os.makedirs(os.path.dirname(dest) or ".", exist_ok=True)
    tmp = dest + ".part"
    try:
        resp = client.get(post.url, stream=True, headers=dl_headers or None)
        with open(tmp, "wb") as fh:
            for chunk in resp.iter_content(chunk_size=64 * 1024):
                if cancel.is_set():
                    raise InterruptedError("cancelled")
                if chunk:
                    fh.write(chunk)
        os.replace(tmp, dest)
        write_tags(dest, post, opts.tag_mode)
        return "ok"
    except Exception as exc:  # noqa: BLE001 - report and continue
        if opts.verbose and not isinstance(exc, InterruptedError):
            print(f"  FAILED {post.url}: {exc}", file=sys.stderr)
        if os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
        return "skip" if isinstance(exc, InterruptedError) else "fail"


def grab(site: Site, opts: GrabOptions, *, progress: Optional[ProgressCB] = None,
         cancel: Optional[threading.Event] = None) -> GrabResult:
    cancel = cancel or threading.Event()
    engine = site.engine
    headers = engine.headers()
    client = HttpClient(headers, min_interval=opts.delay, retries=opts.retries,
                        verbose=opts.verbose)
    # Resolve auth (may do a network token exchange, e.g. Pixiv OAuth).
    extra = engine.auth_headers(opts.auth, client)
    if extra:
        client.session.headers.update(extra)
    dl_headers = engine.download_headers()

    result = GrabResult()
    lock = threading.Lock()

    def report(status: str, post: Post) -> None:
        with lock:
            if status == "ok":
                result.downloaded += 1
            elif status == "skip":
                result.skipped += 1
            else:
                result.failed += 1
        if progress:
            progress({"type": "item", "status": status, "post": post, "result": result})

    try:
        # Producer feeds the pool lazily so we never fetch more pages than the
        # --limit requires. Backpressure keeps the queue bounded.
        with ThreadPoolExecutor(max_workers=opts.concurrency) as pool:
            futures = {}
            for post in _iter_posts(site, client, opts, progress, cancel):
                with lock:
                    result.found += 1
                fut = pool.submit(_download_one, client, post, opts, dl_headers, cancel)
                futures[fut] = post
                if len(futures) >= opts.concurrency * 4:
                    for done in as_completed(list(futures)):
                        report(done.result(), futures.pop(done))
                        break
            for done in as_completed(futures):
                report(done.result(), futures[done])
    finally:
        client.close()
    if progress:
        progress({"type": "done", "result": result})
    return result
