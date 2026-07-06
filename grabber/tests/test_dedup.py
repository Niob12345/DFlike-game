"""Offline tests for the name field, subfolder resolution, and dedup index."""
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(__file__))))

from grabber.dedup import DedupIndex  # noqa: E402
from grabber.downloader import resolve_subfolder  # noqa: E402
from grabber.models import Post  # noqa: E402


def test_post_name_from_url_with_fallbacks():
    assert Post(site="s", id=1, url="http://x/a1b2.png").name == "a1b2"
    # no basename -> fall back to md5
    assert Post(site="s", id=1, url="http://x/", md5="deadbeef").name == "deadbeef"
    # no basename, no md5 -> fall back to id
    assert Post(site="s", id=42, url="http://x/").name == "42"


def test_default_template_uses_name():
    p = Post(site="danbooru", id=7, url="http://x/abc123.jpg")
    assert p.filename("{site}_{name}.{ext}") == "danbooru_abc123.jpg"


def test_resolve_subfolder_reuses_existing_case_insensitive():
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "ArtistFoo"))
        # tag "artistfoo" should reuse "ArtistFoo"
        assert resolve_subfolder(d, "artistfoo") == os.path.join(d, "ArtistFoo")
        # unknown tag -> new path with the given (sanitized) name
        assert resolve_subfolder(d, "newguy") == os.path.join(d, "newguy")
        # empty tag -> root unchanged
        assert resolve_subfolder(d, "") == d
        # illegal chars sanitized
        assert resolve_subfolder(d, "a/b:c") == os.path.join(d, "a_b_c")


def test_dedup_index_roundtrip_and_contains():
    with tempfile.TemporaryDirectory() as d:
        img = os.path.join(d, "danbooru_abc.png")
        open(img, "wb").write(b"img")
        idx = DedupIndex(d)
        assert not idx.contains("md5one")
        idx.add("MD5ONE", img)          # case-insensitive
        assert idx.contains("md5one")
        idx.save()
        # reload from disk
        idx2 = DedupIndex(d).load()
        assert idx2.contains("md5one")
        # record for a deleted file must not count
        os.remove(img)
        assert not idx2.contains("md5one")


def test_dedup_scan_picks_up_md5_filenames_and_sidecars():
    with tempfile.TemporaryDirectory() as d:
        # filename containing a 32-hex md5
        h = "0123456789abcdef0123456789abcdef"
        open(os.path.join(d, f"danbooru_{h}.jpg"), "wb").write(b"x")
        # a json sidecar pointing at another image by md5
        img2 = os.path.join(d, "weirdname.png")
        open(img2, "wb").write(b"y")
        open(img2 + ".json", "w").write('{"md5": "ffffffffffffffffffffffffffffffff"}')
        idx = DedupIndex(d).scan()
        assert idx.contains(h)
        assert idx.contains("ffffffffffffffffffffffffffffffff")


def test_blacklist_filters_posts():
    import grabber.downloader as dl
    from grabber.downloader import GrabOptions, _iter_posts
    from grabber.models import Post
    from grabber.sites import Site
    from grabber import engines

    class FakeEngine(engines.Engine):
        name = "fake"; page_start = 0; default_limit = 10
        def build_url(self, base, tags, page, limit, auth):
            return f"p{page}"
        def parse(self, body, site, base=""):
            if body == b"p0":
                return [Post(site=site, id=1, url="http://x/1.png", tags="cat cute"),
                        Post(site=site, id=2, url="http://x/2.png", tags="dog scary"),
                        Post(site=site, id=3, url="http://x/3.png", tags="cat scary")]
            return []
    engines.ENGINES["fake"] = FakeEngine()

    class FakeResp:
        content = b"p0"
    class FakeClient:
        def get(self, url, auth=None, stream=False, headers=None):
            return FakeResp() if url == "p0" else type("R", (), {"content": b""})()
    site = Site("fake", "fake", "http://x")
    import threading
    opts = GrabOptions(tags=["x"], blacklist=["scary"])
    got = list(_iter_posts(site, FakeClient(), opts, None, threading.Event()))
    ids = sorted(p.id for p in got)
    assert ids == ["1"]  # 2 and 3 have 'scary' -> filtered


def test_credentials_parse_pasted_snippet():
    from grabber.credentials import for_site
    creds = {"rule34": {"api_key": "&api_key=ABC123&user_id=250285"}}
    out = for_site(creds, "rule34")
    assert out["api_key"] == "ABC123" and out["user_id"] == "250285"
    # empty key in the snippet -> treated as missing (so we can warn)
    creds2 = {"rule34": {"api_key": "&api_key=&user_id=250285", "user_id": "250285"}}
    out2 = for_site(creds2, "rule34")
    assert "api_key" not in out2 and out2["user_id"] == "250285"


def test_scan_tag_folders_leaf_vs_immediate():
    from grabber.downloader import scan_tag_folders
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "A", "ArtistFoo"))
        os.makedirs(os.path.join(d, "B", "ArtistBar"))
        rec = scan_tag_folders(d, recursive=True)
        assert sorted(n for n, _ in rec) == ["ArtistBar", "ArtistFoo"]  # leaves only
        imm = scan_tag_folders(d, recursive=False)
        assert sorted(n for n, _ in imm) == ["A", "B"]  # letter buckets


def test_scan_content_recognizes_arbitrary_named_file():
    import hashlib
    from grabber.dedup import DedupIndex
    with tempfile.TemporaryDirectory() as d:
        data = b"hello-image-bytes"
        md5 = hashlib.md5(data).hexdigest()
        open(os.path.join(d, "whatever_name.jpg"), "wb").write(data)
        idx = DedupIndex(d).scan_content()
        assert idx.contains(md5)            # found by content, not filename
        idx.save()
        # reload uses the cache; still recognized
        assert DedupIndex(d).load().scan_content().contains(md5)


def test_route_letter():
    from grabber.downloader import route_letter
    assert route_letter("apple") == "A"
    assert route_letter("Zebra") == "Z"
    assert route_letter("123tag") == "#"
    assert route_letter("_foo") == "#"
    assert route_letter("  banana") == "B"


def test_find_and_delete_duplicates():
    from grabber import dupes
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "A"))
        os.makedirs(os.path.join(d, "B"))
        same = b"IDENTICAL-CONTENT"
        # same content in two folders under different names
        open(os.path.join(d, "A", "one.jpg"), "wb").write(same)
        open(os.path.join(d, "B", "copy_of_one.png"), "wb").write(same)
        # a unique file
        open(os.path.join(d, "A", "unique.jpg"), "wb").write(b"different")
        groups = dupes.find_duplicates(d)
        assert len(groups) == 1 and len(groups[0]) == 2
        deleted = dupes.delete_extras(groups)
        assert deleted == 1
        # exactly one of the two copies remains
        remaining = [p for p in groups[0] if os.path.exists(p)]
        assert len(remaining) == 1


def _run():
    fns = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    failed = 0
    for fn in fns:
        try:
            fn()
            print(f"PASS {fn.__name__}")
        except Exception as exc:  # noqa: BLE001
            failed += 1
            print(f"FAIL {fn.__name__}: {exc!r}")
    print(f"\n{len(fns) - failed}/{len(fns)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(_run())
