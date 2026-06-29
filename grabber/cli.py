"""Command-line interface."""
from __future__ import annotations

import argparse
import os
import sys

from .downloader import GrabOptions, grab
from .engines import ENGINES
from .sites import load_sites
from .tagging import TAG_MODES


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="grabber",
        description="Download images from booru-style aggregators by tag.",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "examples:\n"
            "  grabber -s danbooru landscape highres -o out\n"
            "  grabber -s e621 --user me --api-key KEY canine -l 50\n"
            "  grabber --list-sites\n"
        ),
    )
    p.add_argument("tags", nargs="*", help="tags to search for")
    p.add_argument("-s", "--site", default="danbooru", help="site name (see --list-sites)")
    p.add_argument("-o", "--output", default="downloads", help="output directory")
    p.add_argument("-f", "--filename", default="{site}_{name}.{ext}",
                   help="filename template; fields: site,id,name,title,md5,ext,rating,score,width,height")
    p.add_argument("-l", "--limit", type=int, default=0, help="max images (0 = unlimited)")
    p.add_argument("-p", "--max-pages", type=int, default=0, help="max API pages (0 = until empty)")
    p.add_argument("--per-page", type=int, default=0, help="posts per API request (0 = engine default)")
    p.add_argument("-c", "--concurrency", type=int, default=4, help="parallel downloads")
    p.add_argument("--min-score", type=int, default=None, help="skip posts below this score")
    p.add_argument("-t", "--tag-mode", choices=TAG_MODES, default="none",
                   help="assign the post's tags to each image: txt/json sidecar or embed")
    p.add_argument("--subfolder", action="store_true",
                   help="save into <output>/<tag>/ (reuses an existing folder named "
                        "after the tag, case-insensitive; else creates it)")
    p.add_argument("--subfolder-tag", default="",
                   help="which tag names the subfolder (default: the first search tag)")
    p.add_argument("--no-dedup", action="store_true",
                   help="do not skip images already present in the folder (by md5)")
    p.add_argument("-x", "--blacklist", nargs="*", default=[], metavar="TAG",
                   help="skip posts that have any of these tags")
    p.add_argument("--update", metavar="DIR",
                   help="update mode: use each tag-named folder under DIR as a tag and "
                        "download only files not already there (matched by content md5)")
    p.add_argument("--no-recursive", action="store_true",
                   help="with --update, only the immediate subfolders of DIR (not leaf folders)")
    p.add_argument("--delay", type=float, default=1.0, help="min seconds between requests")
    p.add_argument("--retries", type=int, default=4, help="retries per request")
    p.add_argument("--user", default=None, help="account username (for auth)")
    p.add_argument("--api-key", default=None, help="API key / password hash (for auth)")
    p.add_argument("--user-id", default=None, help="numeric user id (gelbooru auth)")
    p.add_argument("--sites-file", default=None, help="JSON file of extra sites")
    p.add_argument("--dry-run", action="store_true", help="list what would download, fetch nothing")
    p.add_argument("-v", "--verbose", action="store_true", help="verbose output")
    p.add_argument("--list-sites", action="store_true", help="print known sites and exit")
    p.add_argument("--gui", action="store_true", help="launch the desktop GUI")
    p.add_argument("--pixiv-login", action="store_true",
                   help="run the Pixiv login flow to obtain a refresh token, then exit")
    return p


def _auth_from_args(args) -> dict:
    auth = {}
    # CLI flags first, then environment variables as a fallback so keys need not
    # appear in shell history.
    auth["user"] = args.user or os.environ.get("GRABBER_USER")
    auth["api_key"] = args.api_key or os.environ.get("GRABBER_API_KEY")
    auth["user_id"] = args.user_id or os.environ.get("GRABBER_USER_ID")
    return {k: v for k, v in auth.items() if v}


def _cli_progress(event: dict) -> None:
    if event["type"] == "page":
        # Only noisy in verbose; keep the normal run clean.
        return
    if event["type"] == "item":
        r = event["result"]
        post = event["post"]
        done = r.downloaded + r.skipped + r.failed + r.duplicates
        label = {"ok": "✓", "skip": "·", "dupe": "=", "fail": "✗"}[event["status"]]
        print(f"  [{done}/{r.found}] {label} {post.site}_{post.id}.{post.ext}")


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)

    if args.pixiv_login:
        from .pixiv_auth import main as pixiv_login
        return pixiv_login()

    if args.gui:
        from .gui import run as run_gui
        return run_gui()

    sites = load_sites(args.sites_file)

    if args.list_sites:
        width = max(len(n) for n in sites)
        print("Known sites:")
        for name in sorted(sites):
            s = sites[name]
            print(f"  {name.ljust(width)}  [{s.engine_name}]  {s.url}")
        print("\nKnown engines:", ", ".join(sorted(ENGINES)))
        return 0

    if args.site not in sites:
        print(f"error: unknown site '{args.site}'. Try --list-sites.", file=sys.stderr)
        return 2

    site = sites[args.site]
    opts = GrabOptions(
        tags=args.tags, output=args.output, filename=args.filename,
        limit=args.limit, max_pages=args.max_pages, per_page=args.per_page,
        concurrency=args.concurrency, min_score=args.min_score, delay=args.delay,
        retries=args.retries, tag_mode=args.tag_mode, tag_subfolder=args.subfolder,
        subfolder_tag=args.subfolder_tag, dedup=not args.no_dedup,
        blacklist=args.blacklist, dry_run=args.dry_run, verbose=args.verbose,
        auth=_auth_from_args(args),
    )

    # Library-update mode: derive tags from existing folder names under DIR.
    if args.update:
        from .downloader import update_library

        def upd_progress(ev):
            if ev.get("type") == "scan":
                print(f"folders: {ev['folders']}")
            elif ev.get("type") == "folder_done" and ev["added"]:
                print(f"  {ev['tag']}: +{ev['added']} new")
            elif ev.get("type") == "folder_error":
                print(f"  {ev['tag']}: error {ev['error']}", file=sys.stderr)

        print(f"Updating library: {args.update} [{site.name}]")
        try:
            res = update_library([site], args.update, opts,
                                  recursive=not args.no_recursive, progress=upd_progress)
        except KeyboardInterrupt:
            print("\ninterrupted.", file=sys.stderr)
            return 130
        print(f"\nDone. added={res.downloaded} duplicates={res.duplicates} failed={res.failed}")
        return 0 if res.failed == 0 else 1

    if not args.tags:
        print("error: no tags given. See --help.", file=sys.stderr)
        return 2

    print(f"Site: {site.name} [{site.engine_name}]  tags: {' '.join(args.tags)}")
    try:
        result = grab(site, opts, progress=_cli_progress)
    except KeyboardInterrupt:
        print("\ninterrupted.", file=sys.stderr)
        return 130
    except Exception as exc:  # noqa: BLE001
        print(f"error: {exc}", file=sys.stderr)
        return 1

    print(f"\nDone -> {result.output_dir}\n"
          f"found={result.found} downloaded={result.downloaded} "
          f"skipped={result.skipped} duplicates={result.duplicates} "
          f"failed={result.failed}")
    return 0 if result.failed == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
