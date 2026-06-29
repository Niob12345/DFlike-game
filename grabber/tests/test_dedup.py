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
