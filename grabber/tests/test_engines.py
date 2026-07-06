"""Offline tests for the engine adapters and the Post model.

These exercise URL construction and response parsing against captured/synthetic
payloads, so they run without any network access.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(__file__))))

from grabber.engines import (  # noqa: E402
    DanbooruEngine, E621Engine, GelbooruEngine, GelbooruXMLEngine,
    MoebooruEngine, PhilomenaEngine, PixivEngine, SankakuEngine,
)
from grabber.models import Post  # noqa: E402


def test_post_filename_sanitizes_and_templates():
    p = Post(site="danbooru", id=42, url="http://x/y/z.png", md5="abc")
    assert p.filename("{site}_{id}.{ext}") == "danbooru_42.png"
    assert p.filename("{md5}.{ext}") == "abc.png"
    assert p.filename("{site}/{id}.{ext}") == "danbooru/42.png"
    # invalid chars in a rendered component get scrubbed
    weird = Post(site="a:b", id="c/d", url="http://x/z.jpg")
    assert ":" not in weird.filename("{site}_{id}.{ext}")


def test_post_ext_inferred_from_url():
    assert Post(site="s", id=1, url="http://x/a.JPEG?download=1").ext == "jpeg"
    assert Post(site="s", id=1, url="http://x/noext").ext == "bin"


def test_gelbooru_parses_wrapped_and_bare():
    wrapped = json.dumps({"post": [
        {"id": 1, "file_url": "http://x/1.jpg", "md5": "m1", "tags": "a b",
         "rating": "s", "score": 5, "width": 10, "height": 20}]}).encode()
    bare = json.dumps([
        {"id": 2, "file_url": "http://x/2.png", "md5": "m2"}]).encode()
    eng = GelbooruEngine()
    assert eng.parse(wrapped, "gelbooru")[0].md5 == "m1"
    assert eng.parse(bare, "rule34")[0].id == "2"
    assert eng.parse(b"", "x") == []
    # pid is zero-based and tags are url-encoded
    url = eng.build_url("https://g", ["a", "b"], 0, 100, {})
    assert "pid=0" in url and "tags=a+b" in url


def test_gelbooru_auth_appended():
    url = GelbooruEngine().build_url("https://g", ["a"], 0, 40,
                                    {"api_key": "K", "user_id": "7"})
    assert "api_key=K" in url and "user_id=7" in url


def test_danbooru_skips_urlless_posts():
    body = json.dumps([
        {"id": 1, "file_url": "http://x/1.jpg", "md5": "m", "file_ext": "jpg",
         "tag_string": "a", "rating": "s", "score": 3},
        {"id": 2, "tag_string": "banned"},  # no file_url -> dropped
    ]).encode()
    posts = DanbooruEngine().parse(body, "danbooru")
    assert len(posts) == 1 and posts[0].ext == "jpg"


def test_moebooru_password_hash_auth():
    url = MoebooruEngine().build_url("https://y", ["a"], 1, 100,
                                     {"user": "u", "api_key": "h"})
    assert "login=u" in url and "password_hash=h" in url


def test_e621_nested_file_and_basic_auth():
    body = json.dumps({"posts": [
        {"id": 9, "file": {"url": "http://x/9.png", "md5": "z", "ext": "png",
                           "width": 1, "height": 2},
         "tags": {"general": ["a", "b"], "artist": ["c"]},
         "score": {"total": 7}, "rating": "s", "sources": ["http://src"]},
        {"id": 10, "file": {"url": None}},  # blacklisted -> dropped
    ]}).encode()
    eng = E621Engine()
    posts = eng.parse(body, "e621")
    assert len(posts) == 1
    assert set(posts[0].tags.split()) == {"a", "b", "c"}
    assert posts[0].score == 7
    assert eng.basic_auth({"user": "u", "api_key": "k"}) == ("u", "k")
    assert eng.basic_auth({}) is None


def test_philomena_comma_tags_and_representations():
    body = json.dumps({"images": [
        {"id": 5, "representations": {"full": "http://x/5.png"},
         "format": "png", "tags": ["safe", "pony"], "score": 100,
         "width": 3, "height": 4, "sha512_hash": "deadbeef" * 8},
        {"id": 6, "hidden_from_users": True, "view_url": "http://x/6.png"},
    ]}).encode()
    eng = PhilomenaEngine()
    posts = eng.parse(body, "derpibooru")
    assert len(posts) == 1 and posts[0].ext == "png"
    url = eng.build_url("https://d", ["safe", "pony"], 1, 50, {"api_key": "K"})
    assert "q=safe%2Cpony" in url and "key=K" in url


def test_gelbooru_xml_parses_attributes_and_fixes_scheme():
    body = (b'<posts><post id="1" file_url="//x/1.jpg" md5="m" tags="a" '
            b'rating="s" score="2" width="1" height="1"/></posts>')
    posts = GelbooruXMLEngine().parse(body, "legacy")
    assert posts[0].url == "https://x/1.jpg"


def test_sankaku_parses_tag_objects_and_auth():
    body = json.dumps([
        {"id": 1, "file_url": "http://x/1.jpg", "md5": "m",
         "tags": [{"name": "scenery"}, {"name_en": "sky"}, {"tagName": "cloud"}],
         "rating": "s", "total_score": 12, "width": 5, "height": 6},
        {"id": 2, "sample_url": "http://x/2s.jpg", "tags": [], "md5": "n"},
        {"id": 3, "tags": []},  # no usable url -> dropped
    ]).encode()
    eng = SankakuEngine()
    posts = eng.parse(body, "sankaku")
    assert len(posts) == 2
    assert set(posts[0].tags.split()) == {"scenery", "sky", "cloud"}
    assert posts[0].score == 12
    assert eng.auth_headers({"api_key": "TOK"}, None) == {"Authorization": "Bearer TOK"}
    assert eng.auth_headers({}, None) == {}
    assert "Referer" in eng.download_headers()
    url = eng.build_url("https://capi", ["a", "b"], 1, 40, {})
    assert "page=1" in url and "tags=a+b" in url


def test_pixiv_expands_multipage_illusts():
    body = json.dumps({"illusts": [
        {"id": 100, "page_count": 1, "width": 9, "height": 9,
         "tags": [{"name": "landscape"}, {"name": "sky"}],
         "total_bookmarks": 50, "x_restrict": 0,
         "meta_single_page": {"original_image_url": "http://i/100.png"},
         "meta_pages": []},
        {"id": 200, "page_count": 2, "tags": [{"name": "city"}],
         "total_bookmarks": 5, "x_restrict": 1, "meta_single_page": {},
         "meta_pages": [
             {"image_urls": {"original": "http://i/200_0.jpg"}},
             {"image_urls": {"original": "http://i/200_1.jpg"}}]},
    ]}).encode()
    posts = PixivEngine().parse(body, "pixiv")
    ids = [p.id for p in posts]
    assert ids == ["100_p0", "200_p0", "200_p1"]
    assert posts[0].ext == "png" and posts[1].ext == "jpg"
    assert posts[1].rating == "r18"
    assert posts[0].source == "https://www.pixiv.net/artworks/100"


def test_pixiv_requires_refresh_token():
    eng = PixivEngine()
    try:
        eng.auth_headers({}, None)
    except ValueError as exc:
        assert "refresh token" in str(exc)
    else:
        raise AssertionError("expected ValueError without token")
    # build_url ignores site.url and targets the app-API, offset = page*30
    url = eng.build_url("ignored", ["a"], 2, 30, {})
    assert url.startswith("https://app-api.pixiv.net") and "offset=60" in url


def test_pixiv_login_url_has_valid_pkce_challenge():
    import base64
    import hashlib
    from urllib.parse import parse_qs, urlparse

    from grabber.pixiv_auth import build_login_url

    url, verifier = build_login_url()
    q = parse_qs(urlparse(url).query)
    assert q["code_challenge_method"] == ["S256"]
    expected = base64.urlsafe_b64encode(
        hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
    assert q["code_challenge"] == [expected]


def test_engines_survive_malformed_payloads():
    # Regression for "'str' object has no attribute 'get'": junk payloads must
    # never crash with an attribute error; they yield [] (or a clear ValueError
    # for a structured API-error envelope, which the GUI surfaces per-site).
    from grabber.engines import ENGINES
    bad = [b'["a","b"]', b'"x"', b'<html>403</html>', b'', b'null', b'{"foo":1}']
    for name, eng in ENGINES.items():
        if name == "gelbooru-xml":
            continue
        for body in bad:
            out = eng.parse(body, name, "https://x")
            assert isinstance(out, list) and out == []


def test_api_error_envelope_is_surfaced():
    # Danbooru's >2-tag rejection and gelbooru's key requirement come back as
    # HTTP 200 error objects; these should raise with the message, not show 0.
    body = json.dumps({"success": False,
                       "message": "You cannot search for more than 2 tags"}).encode()
    for eng in (DanbooruEngine(), GelbooruEngine()):
        try:
            eng.parse(body, "site", "https://x")
        except ValueError as exc:
            assert "2 tags" in str(exc)
        else:
            raise AssertionError("expected ValueError for error envelope")


def test_gelbooru_builds_file_url_from_directory_image():
    # safebooru/tbib/xbooru style: no file_url, has directory + image.
    body = json.dumps([{"id": 9, "directory": "12/34", "image": "abc.jpg",
                        "md5": "abc", "tags": "x"}]).encode()
    posts = GelbooruEngine().parse(body, "safebooru", "https://safebooru.org")
    assert posts[0].url == "https://safebooru.org/images/12/34/abc.jpg"
    assert posts[0].preview_url == "https://safebooru.org/thumbnails/12/34/thumbnail_abc.jpg"


def test_preview_urls_populated():
    body = json.dumps([{"id": 1, "file_url": "http://x/a.png",
                        "preview_url": "http://x/thumb.png", "md5": "m"}]).encode()
    assert MoebooruEngine().parse(body, "yandere")[0].preview_url == "http://x/thumb.png"


def test_sankaku_defaults_empty_tags_and_uses_browser_headers():
    eng = SankakuEngine()
    url = eng.build_url("https://sankakuapi.com", [], 1, 40, {})
    assert "tags=recent" in url  # empty tags -> harmless default (avoids 403)
    h = eng.headers()
    assert "Mozilla" in h["User-Agent"] and "Referer" in h


def test_gelbooru_download_referer_per_board():
    eng = GelbooruEngine()
    assert eng.download_headers("https://gelbooru.com")["Referer"] == "https://gelbooru.com/"
    assert eng.download_headers("https://safebooru.org")["Referer"] == "https://safebooru.org/"
    # api. subdomain stripped so the CDN sees the main board as referer
    assert eng.download_headers("https://api.rule34.xxx")["Referer"] == "https://rule34.xxx/"


def test_filter_tokens_per_engine():
    from grabber.engines import filter_tokens
    assert filter_tokens("danbooru", rating="safe") == ["rating:safe"]
    assert filter_tokens("e621", rating="explicit") == ["rating:e"]
    assert filter_tokens("gelbooru", min_w=1000, sort="score") == \
        ["width:>=1000", "sort:score:desc"]
    assert filter_tokens("danbooru", sort="new") == ["order:id_desc"]
    # unsupported engine/filter -> no token (no broken query)
    assert filter_tokens("pixiv", rating="safe", sort="score") == []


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
