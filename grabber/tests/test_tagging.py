"""Offline tests for tag assignment (sidecar modes)."""
import json
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(__file__))))

from grabber.models import Post  # noqa: E402
from grabber.tagging import split_tags, write_tags  # noqa: E402


def _post():
    return Post(site="danbooru", id=7, url="http://x/7.png", md5="abc",
                tags="sky  cloud, sky scenery")


def test_split_tags_dedups_and_splits_on_commas_and_space():
    assert split_tags(_post()) == ["sky", "cloud", "scenery"]


def test_txt_sidecar_written_next_to_image():
    with tempfile.TemporaryDirectory() as d:
        img = os.path.join(d, "7.png")
        open(img, "wb").write(b"\x89PNG fake")
        write_tags(img, _post(), "txt")
        with open(img + ".txt", encoding="utf-8") as fh:
            assert fh.read().splitlines() == ["sky", "cloud", "scenery"]


def test_json_sidecar_has_metadata_and_tag_list():
    with tempfile.TemporaryDirectory() as d:
        img = os.path.join(d, "7.png")
        open(img, "wb").write(b"data")
        write_tags(img, _post(), "json")
        meta = json.load(open(img + ".json", encoding="utf-8"))
        assert meta["md5"] == "abc"
        assert meta["tag_list"] == ["sky", "cloud", "scenery"]


def test_none_mode_and_missing_file_are_noops():
    with tempfile.TemporaryDirectory() as d:
        img = os.path.join(d, "7.png")
        open(img, "wb").write(b"data")
        write_tags(img, _post(), "none")
        assert not os.path.exists(img + ".txt")
        write_tags(os.path.join(d, "nope.png"), _post(), "txt")  # missing -> no error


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
