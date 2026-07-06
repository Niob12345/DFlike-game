"""Search + concurrent download orchestration."""
from __future__ import annotations

import os
import re
import sys
import threading
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass, field
from typing import Callable, Iterable, List, Optional

from .client import HttpClient
from .dedup import DedupIndex, _md5_file
from .models import _INVALID_FS, Post
from .sites import Site
from .tagging import write_tags

_HEX32 = re.compile(r"^[0-9a-fA-F]{32}$")


def _verify_ok(post: Post, path: str) -> bool:
    """True if integrity can't be checked or the file md5 matches the post md5."""
    if not (post.md5_is_file and post.md5 and _HEX32.match(post.md5)):
        return True  # not verifiable for this engine/post
    return _md5_file(path).lower() == post.md5.lower()


@dataclass
class GrabOptions:
    tags: List[str]
    output: str = "downloads"
    filename: str = "{site}_{name}.{ext}"
    limit: int = 0            # 0 == unlimited
    max_pages: int = 0        # 0 == until exhausted
    per_page: int = 0         # 0 == engine default
    concurrency: int = 4
    min_score: int = None     # None == no filter
    delay: float = 1.0
    retries: int = 4
    tag_mode: str = "none"    # none | txt | json | embed
    tag_subfolder: bool = False   # save into <output>/<tag>/
    subfolder_tag: str = ""       # which tag names the subfolder ("" = first tag)
    dedup: bool = True            # skip images already present in the folder (by md5)
    verify_md5: bool = False      # check downloaded file md5 against the API md5
    blacklist: List[str] = field(default_factory=list)  # skip posts having any of these tags
    # Update mode: stop paginating after this many consecutive already-present
    # posts (booru lists newest-first, so once we hit a run of known images the
    # rest are older and already downloaded). 0 disables early-stop.
    stop_after_known: int = 0
    filters: dict = field(default_factory=dict)  # rating/min_w/min_h/sort (GUI)
    dry_run: bool = False
    verbose: bool = False
    auth: dict = field(default_factory=dict)


@dataclass
class GrabResult:
    found: int = 0
    downloaded: int = 0
    skipped: int = 0
    failed: int = 0
    duplicates: int = 0
    output_dir: str = ""


def scan_tag_folders(root: str, recursive: bool = True) -> List[tuple]:
    """Find tag-named folders under ``root``. Returns [(tag_name, abs_path), …].

    recursive=True treats every *leaf* directory (one with no subdirectories) as
    a tag folder — so a ``Library/A/ArtistName`` layout yields the artist
    folders and ignores the ``A`` letter buckets. recursive=False uses the
    immediate subfolders of ``root``.
    """
    out = []
    if not os.path.isdir(root):
        return out
    if recursive:
        root_abs = os.path.abspath(root)
        for dirpath, dirs, _files in os.walk(root):
            if not dirs and os.path.abspath(dirpath) != root_abs:
                out.append((os.path.basename(dirpath), dirpath))
    else:
        for name in sorted(os.listdir(root)):
            p = os.path.join(root, name)
            if os.path.isdir(p):
                out.append((name, p))
    return sorted(out, key=lambda t: t[0].lower())


def resolve_subfolder(root: str, tag: str) -> str:
    """Return ``<root>/<tag>``, reusing an existing subfolder whose name matches
    the tag case-insensitively (so an artist folder "Foo" is reused for tag
    "foo"). Does not create anything."""
    clean = _INVALID_FS.sub("_", tag).strip()
    if not clean:
        return root
    if os.path.isdir(root):
        low = clean.lower()
        for entry in os.listdir(root):
            if entry.lower() == low and os.path.isdir(os.path.join(root, entry)):
                return os.path.join(root, entry)
    return os.path.join(root, clean)


# A progress callback receives small event dicts:
#   {"type": "page",  "page": int, "url": str}
#   {"type": "item",  "status": "ok|skip|fail", "post": Post, "result": GrabResult}
#   {"type": "done",  "result": GrabResult}
ProgressCB = Callable[[dict], None]


def _iter_posts(site: Site, client: HttpClient, opts: GrabOptions,
                progress: Optional[ProgressCB], cancel: threading.Event,
                index: "Optional[DedupIndex]" = None) -> Iterable[Post]:
    """Yield posts page by page, applying score filtering and the global limit."""
    engine = site.engine
    limit = opts.per_page or engine.default_limit
    auth_basic = engine.basic_auth(opts.auth)
    page = engine.page_start
    pages_fetched = 0
    yielded = 0
    seen = set()
    blacklist = {t.lower() for t in (opts.blacklist or []) if t}
    early_stop = opts.stop_after_known and index is not None
    consec_known = 0

    while not cancel.is_set():
        if opts.max_pages and pages_fetched >= opts.max_pages:
            return
        url = engine.build_url(site.url, opts.tags, page, limit, opts.auth)
        if progress:
            progress({"type": "page", "page": pages_fetched + 1, "url": url})
        resp = client.get(url, auth=auth_basic)
        posts = engine.parse(resp.content, site.name, site.url)
        pages_fetched += 1
        if not posts:
            return  # exhausted

        for p in posts:
            if cancel.is_set():
                return
            if p.dedup_key in seen:
                continue
            seen.add(p.dedup_key)
            # Update mode: skip already-present images and stop once we've seen a
            # long run of them (newest-first => the rest are older & already had).
            if early_stop and index.contains(p.md5):
                consec_known += 1
                if consec_known >= opts.stop_after_known:
                    return
                continue
            consec_known = 0
            if opts.min_score is not None and p.score < opts.min_score:
                continue
            if blacklist:
                tagset = {t.lower() for t in re.split(r"[,\s]+", p.tags or "") if t}
                if tagset & blacklist:
                    continue
            yield p
            yielded += 1
            if opts.limit and yielded >= opts.limit:
                return
        page += 1


def _download_one(client: HttpClient, post: Post, opts: GrabOptions,
                  output_dir: str, dl_headers: dict, index: Optional[DedupIndex],
                  cancel: threading.Event) -> str:
    """Return 'ok', 'skip', 'dupe', or 'fail' for a single post."""
    if cancel.is_set():
        return "skip"
    # Content-level duplicate already in the folder under a different name?
    if index is not None and index.contains(post.md5):
        return "dupe"
    dest = os.path.join(output_dir, post.filename(opts.filename))
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        # Already have this exact file; still (re)write sidecar tags if asked,
        # and make sure the dedup index knows about it.
        if opts.tag_mode in ("txt", "json") and not opts.dry_run:
            write_tags(dest, post, opts.tag_mode)
        if index is not None:
            index.add(post.md5, dest)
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
        if opts.verify_md5 and not _verify_ok(post, tmp):
            os.remove(tmp)
            raise ValueError("md5 mismatch")
        os.replace(tmp, dest)
        write_tags(dest, post, opts.tag_mode)
        if index is not None:
            index.add(post.md5, dest)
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
         cancel: Optional[threading.Event] = None,
         index: Optional[DedupIndex] = None) -> GrabResult:
    cancel = cancel or threading.Event()
    engine = site.engine
    headers = engine.headers()
    client = HttpClient(headers, min_interval=opts.delay, retries=opts.retries,
                        verbose=opts.verbose)
    # Resolve auth (may do a network token exchange, e.g. Pixiv OAuth).
    extra = engine.auth_headers(opts.auth, client)
    if extra:
        client.session.headers.update(extra)
    dl_headers = engine.download_headers(site.url)

    # Resolve the destination folder: optionally a per-tag subfolder (e.g. an
    # artist folder) created/reused under the chosen output directory.
    output_dir = opts.output
    if opts.tag_subfolder:
        tagname = opts.subfolder_tag or (opts.tags[0] if opts.tags else "")
        output_dir = resolve_subfolder(opts.output, tagname)
    if not opts.dry_run:
        os.makedirs(output_dir, exist_ok=True)

    # Build the folder duplicate index (md5 -> path), seeded from disk. A caller
    # (e.g. update_library) may pass a shared, content-hashed index, in which
    # case we use it as-is and let the caller persist it.
    manage_index = index is None and opts.dedup
    if manage_index:
        index = DedupIndex(output_dir).load().scan()

    result = GrabResult(output_dir=output_dir)
    lock = threading.Lock()

    def report(status: str, post: Post) -> None:
        with lock:
            if status == "ok":
                result.downloaded += 1
            elif status == "dupe":
                result.duplicates += 1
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
            for post in _iter_posts(site, client, opts, progress, cancel, index):
                with lock:
                    result.found += 1
                fut = pool.submit(_download_one, client, post, opts, output_dir,
                                  dl_headers, index, cancel)
                futures[fut] = post
                if len(futures) >= opts.concurrency * 4:
                    for done in as_completed(list(futures)):
                        report(done.result(), futures.pop(done))
                        break
            for done in as_completed(futures):
                report(done.result(), futures[done])
    finally:
        client.close()
        if manage_index and index is not None and not opts.dry_run:
            index.save()
    if progress:
        progress({"type": "done", "result": result})
    return result


# ---------------------------------------------------------------------------
# Helpers for the GUI: separate "search" (collect metadata + previews) from
# "download" (fetch bytes), with per-item byte progress.
# ---------------------------------------------------------------------------

def build_session(site: Site, opts: GrabOptions):
    """Return (HttpClient, download_headers) with auth already applied."""
    engine = site.engine
    client = HttpClient(engine.headers(), min_interval=opts.delay,
                        retries=opts.retries, verbose=opts.verbose)
    extra = engine.auth_headers(opts.auth, client)
    if extra:
        client.session.headers.update(extra)
    return client, engine.download_headers(site.url)


def search(site: Site, opts: GrabOptions, *, cancel: Optional[threading.Event] = None,
           on_page=None, index: Optional[DedupIndex] = None,
           client=None) -> List[Post]:
    """Collect posts (metadata only, no file download) up to the opts limit.

    Pass a shared ``index`` + ``opts.stop_after_known`` to stop paginating once a
    run of already-present images is hit (incremental update). Pass ``client`` to
    reuse an existing session instead of opening a new one.
    """
    cancel = cancel or threading.Event()
    own = client is None
    if own:
        client, _ = build_session(site, opts)
    progress = (lambda ev: on_page(ev["page"])) if on_page else None
    posts: List[Post] = []
    try:
        for post in _iter_posts(site, client, opts, progress, cancel, index):
            posts.append(post)
    finally:
        if own:
            client.close()
    return posts


def fetch_bytes(client: HttpClient, url: str, headers: Optional[dict] = None) -> bytes:
    """Fetch a (small) resource fully into memory, e.g. a preview thumbnail."""
    return client.get(url, headers=headers or None).content


def download_post(client: HttpClient, post: Post, dest_path: str, dl_headers: dict,
                  *, cancel: Optional[threading.Event] = None, on_progress=None,
                  tag_mode: str = "none", verify: bool = False) -> str:
    """Download one post to ``dest_path`` with byte-level progress.

    ``on_progress(done_bytes, total_bytes)`` is called as data arrives
    (total may be 0 if the server omits Content-Length). Returns
    'ok' | 'skip' | 'fail'.
    """
    cancel = cancel or threading.Event()
    if os.path.exists(dest_path) and os.path.getsize(dest_path) > 0:
        return "skip"
    os.makedirs(os.path.dirname(dest_path) or ".", exist_ok=True)
    tmp = dest_path + ".part"
    try:
        resp = client.get(post.url, stream=True, headers=dl_headers or None)
        total = int(resp.headers.get("Content-Length") or 0)
        done = 0
        with open(tmp, "wb") as fh:
            for chunk in resp.iter_content(chunk_size=64 * 1024):
                if cancel.is_set():
                    raise InterruptedError("cancelled")
                if chunk:
                    fh.write(chunk)
                    done += len(chunk)
                    if on_progress:
                        on_progress(done, total)
        if verify and not _verify_ok(post, tmp):
            os.remove(tmp)
            return "fail"
        os.replace(tmp, dest_path)
        if tag_mode != "none":
            write_tags(dest_path, post, tag_mode)
        return "ok"
    except Exception:  # noqa: BLE001
        if os.path.exists(tmp):
            try:
                os.remove(tmp)
            except OSError:
                pass
        return "skip" if cancel.is_set() else "fail"


def route_letter(tag: str) -> str:
    """The bucket letter for a tag: its first character upper-cased, or '#' for
    anything that isn't an ASCII/Unicode letter (digits, symbols)."""
    tag = tag.strip()
    if tag and tag[0].isalpha():
        return tag[0].upper()
    return "#"


def bulk_download(sites: List[Site], tags: List[str], letter_folders: dict,
                  opts: GrabOptions, *, default_base: str = "", full_check: bool = True,
                  progress=None, auth_for=None, tag_workers: int = 3, site_cfg: dict = None,
                  cancel: Optional[threading.Event] = None) -> GrabResult:
    """Download a list of tags, each routed into a folder by its first letter.

    For each tag: pick the base folder mapped to its first letter (or
    ``default_base/<letter>``), find/create the ``<base>/<tag>`` subfolder, index
    existing files by content md5, and download only what's missing. With
    ``full_check`` the whole listing is checked (no early-stop) for a thorough
    dedup; otherwise it stops after a run of known images.

    progress events: ``{"type":"bulk_start","total":n}``,
    ``{"type":"tag_start","tag","folder","count"}``,
    ``{"type":"tag_progress","tag","done","total","added"}`` (per-tag %),
    ``{"type":"tag_done","tag","folder","added","error"?}``.
    """
    from dataclasses import replace
    cancel = cancel or threading.Event()
    items = [t.strip() for t in tags if t.strip() and not t.strip().startswith("#")]
    if progress:
        progress({"type": "bulk_start", "total": len(items)})
    overall = GrabResult()
    ov_lock = threading.Lock()
    sess = {}                 # shared per-site sessions (avoid re-auth per tag)
    sess_lock = threading.Lock()

    def session_for(site):
        with sess_lock:
            if site.name not in sess:
                _, delay = _site_cfg(site_cfg, site.name)
                sopts = replace(opts, delay=delay,
                                auth=auth_for(site.name) if auth_for else {})
                sess[site.name] = build_session(site, sopts)
            return sess[site.name]

    def do_tag(tag):
        if cancel.is_set():
            return
        letter = route_letter(tag)
        base = (letter_folders or {}).get(letter) or \
               (os.path.join(default_base, letter) if default_base else "")
        if not base:
            if progress:
                progress({"type": "tag_done", "tag": tag, "added": 0,
                          "error": f"нет папки для буквы «{letter}»"})
            return
        try:
            os.makedirs(base, exist_ok=True)
            folder = resolve_subfolder(base, tag)  # reuse existing, else this path
            os.makedirs(folder, exist_ok=True)
        except OSError as exc:
            if progress:
                progress({"type": "tag_done", "tag": tag, "added": 0, "error": str(exc)})
            return
        idx = DedupIndex(folder).load().scan_content()
        stop = 0 if full_check else (opts.stop_after_known or 60)
        sopts = replace(opts, tags=[tag], stop_after_known=stop)

        # 1) gather the full list first so we know the total for a real percent
        pairs = []  # (site, dl_headers, post)
        for site in sites:
            if cancel.is_set():
                break
            if auth_for:
                sopts = replace(sopts, auth=auth_for(site.name))
            try:
                client, dl_headers = session_for(site)
                posts = search(site, sopts, cancel=cancel, index=idx, client=client)
                pairs += [(site, dl_headers, p) for p in posts]
            except Exception as exc:  # noqa: BLE001
                if progress:
                    progress({"type": "tag_error", "tag": tag, "error": str(exc)})
        total = len(pairs)
        if progress:
            progress({"type": "tag_start", "tag": tag, "folder": folder, "count": total})

        # 2) download missing, emitting per-tag percent
        added = [0]
        processed = [0]
        last_pct = [-1]
        tlock = threading.Lock()

        def one(item):
            site, dl_headers, post = item
            if cancel.is_set():
                return
            status = "skip"
            try:
                if not idx.contains(post.md5):
                    client, _ = session_for(site)
                    dest = os.path.join(folder, post.filename(opts.filename))
                    status = download_post(client, post, dest, dl_headers, cancel=cancel,
                                           tag_mode=opts.tag_mode, verify=opts.verify_md5)
                    if status == "ok":
                        idx.add(post.md5, dest)
            except Exception:  # noqa: BLE001 - one bad item shouldn't stop the tag
                status = "fail"
            with tlock:
                processed[0] += 1
                if status == "ok":
                    added[0] += 1
                pct = int(processed[0] / max(total, 1) * 100)
                emit = pct != last_pct[0] or processed[0] == total
                last_pct[0] = pct
            if emit and progress:
                progress({"type": "tag_progress", "tag": tag, "done": processed[0],
                          "total": total, "added": added[0]})

        tag_sites = {s.name for s, _, _ in pairs}
        pool_n = max((_site_cfg(site_cfg, n)[0] for n in tag_sites), default=opts.concurrency)
        dlpool = ThreadPoolExecutor(max_workers=max(pool_n, 1))
        try:
            list(dlpool.map(one, pairs))
        finally:
            dlpool.shutdown(wait=True)
        idx.save()
        with ov_lock:
            overall.downloaded += added[0]
        if progress:
            progress({"type": "tag_done", "tag": tag, "folder": folder, "added": added[0]})

    def do_tag_safe(tag):
        try:
            do_tag(tag)
        except Exception as exc:  # noqa: BLE001 - one bad tag shouldn't stop the rest
            if progress:
                progress({"type": "tag_done", "tag": tag, "added": 0, "error": str(exc)})

    workers = max(1, min(tag_workers, len(items))) if items else 1
    try:
        with ThreadPoolExecutor(max_workers=workers) as pool:
            list(pool.map(do_tag_safe, items))
    finally:
        for cl, _ in sess.values():
            try:
                cl.close()
            except Exception:
                pass
    return overall


def _site_cfg(site_cfg, name):
    return (site_cfg or {}).get(name, (4, 1.0))


def update_library(sites: List[Site], root: str, opts: GrabOptions, *,
                   recursive: bool = True, progress=None, auth_for=None,
                   folder_workers: int = 6, site_cfg: dict = None,
                   cancel: Optional[threading.Event] = None) -> GrabResult:
    """Update an existing archive of per-tag folders.

    Every tag-named folder under ``root`` (see :func:`scan_tag_folders`) is
    refreshed: its name is used as the search tag, existing files are recognized
    by **content md5** (so hand-named files count), and only images not already
    present are downloaded back into that same folder.

    ``progress`` receives the same dicts as :func:`grab` plus library events:
    ``{"type": "scan", "folders": n}``, ``{"type": "folder_start", "tag", "folder"}``
    and ``{"type": "folder_done", "tag", "folder", "added"}``.
    """
    from dataclasses import replace
    cancel = cancel or threading.Event()
    folders = scan_tag_folders(root, recursive)
    if progress:
        progress({"type": "scan", "folders": len(folders)})
    overall = GrabResult()
    lock = threading.Lock()

    def do_folder(tag_name, folder):
        if cancel.is_set():
            return
        tag = tag_name.strip().replace(" ", "_")
        if not tag:
            return
        if progress:
            progress({"type": "folder_start", "tag": tag, "folder": folder})
        # Hash existing files once per folder; share the index across all sites.
        idx = DedupIndex(folder).load().scan_content()
        # Early-stop pagination: once we hit a run of already-present images we
        # stop — incremental updates then only fetch the newest page(s).
        fopts = replace(opts, tags=[tag], output=folder, tag_subfolder=False,
                        dedup=True, stop_after_known=opts.stop_after_known or 60)
        added = 0
        for site in sites:
            if cancel.is_set():
                break
            conc, delay = _site_cfg(site_cfg, site.name)
            sopts = replace(fopts, delay=delay, concurrency=conc,
                            auth=auth_for(site.name) if auth_for else {})
            try:
                r = grab(site, sopts, progress=progress, cancel=cancel, index=idx)
                added += r.downloaded
                with lock:
                    overall.downloaded += r.downloaded
                    overall.skipped += r.skipped
                    overall.duplicates += r.duplicates
                    overall.failed += r.failed
            except Exception as exc:  # noqa: BLE001
                if progress:
                    progress({"type": "folder_error", "tag": tag, "error": str(exc)})
        idx.save()
        if progress:
            progress({"type": "folder_done", "tag": tag, "folder": folder, "added": added})

    def do_folder_safe(n, f):
        try:
            do_folder(n, f)
        except Exception as exc:  # noqa: BLE001 - isolate a bad folder
            if progress:
                progress({"type": "folder_done", "tag": n, "folder": f,
                          "added": 0, "error": str(exc)})

    # Process folders in parallel — most do a single request thanks to
    # early-stop, so this turns a long sequential crawl into a quick sweep.
    workers = max(1, min(folder_workers, len(folders))) if folders else 1
    with ThreadPoolExecutor(max_workers=workers) as pool:
        list(pool.map(lambda nf: do_folder_safe(*nf), folders))
    return overall
