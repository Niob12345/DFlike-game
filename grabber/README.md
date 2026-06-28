# grabber

A small, multi-engine **booru image downloader** — a clean-room analog of the
classic "Grabber" tool. It searches public image aggregators by tag and
downloads the matching images concurrently.

It is pure Python with a single dependency (`requests`).

## How these sites work (the principle)

Booru aggregators are built on a handful of engines, and each exposes a tag
search API that returns image metadata as JSON (or XML):

```
GET https://<site>/<endpoint>?tags=<tag1>+<tag2>&page=<n>&limit=<n>
```

The response is a list of posts; each post carries a direct `file_url` plus
metadata (id, md5, tags, rating, score, dimensions). The downloader:

1. asks the engine to build the search URL for page *N*,
2. parses the response into normalized `Post` objects,
3. paginates until it has enough images (or pages run out),
4. downloads the files in a thread pool, politely rate-limited.

The only real complication is that engines differ in URL layout, pagination
base (0- vs 1-based), response shape, and auth — so each engine is a small
adapter in `engines.py`.

## Supported engines / sites

| Engine        | Example sites                                  | Auth |
|---------------|------------------------------------------------|------|
| `gelbooru`    | gelbooru, rule34, safebooru, realbooru, tbib   | `api_key` + `user_id` |
| `danbooru`    | danbooru.donmai.us                             | `login` + `api_key` |
| `moebooru`    | yande.re, konachan                             | `login` + `password_hash` |
| `e621`        | e621, e926                                     | HTTP basic (`user`/`api_key`) |
| `philomena`   | derpibooru, furbooru                           | `key` |
| `gelbooru-xml`| legacy XML-only Gelbooru/Shimmie boards        | as gelbooru |
| `sankaku`     | chan.sankakucomplex.com (capi-v2)              | bearer token via `--api-key` |
| `pixiv`       | pixiv.net (mobile app-API)                     | OAuth refresh token via `--api-key` |

Run `python -m grabber --list-sites` for the live list.

### Notes on Pixiv and Sankaku

These two are not booru engines and need authentication:

* **Sankaku** gates most content behind a login. Pass a logged-in bearer token
  with `--api-key`; without it you get only the limited anonymous feed. One
  illustration maps to one image.
* **Pixiv** has no anonymous API. You authenticate with a **refresh token**.
  Get one with the built-in helper — `grabber --pixiv-login` (or the
  **Pixiv login…** button in the GUI) — which walks you through the OAuth login
  and prints the token. Pass it as `--api-key <refresh_token>` or
  `GRABBER_API_KEY`. A single Pixiv work may contain multiple images — each
  becomes its own file (`<illust>_p<n>`).

## Install

```bash
pip install -r requirements.txt
```

## Usage

```bash
# 2 tags from danbooru into ./out
python -m grabber -s danbooru -o out landscape highres

# first 50 matches, 8 parallel downloads, skip low-scored posts
python -m grabber -s gelbooru -l 50 -c 8 --min-score 10 scenery

# authenticated (keys can also come from env: GRABBER_USER / GRABBER_API_KEY)
python -m grabber -s e621 --user me --api-key KEY -l 100 forest

# preview without downloading
python -m grabber -s yandere --dry-run -l 20 wallpaper

# write each image's tags into a .txt sidecar next to it
python -m grabber -s danbooru -t txt -l 30 scenery

# Sankaku / Pixiv with auth
python -m grabber -s sankaku --api-key BEARER_TOKEN -l 40 landscape
python -m grabber -s pixiv --api-key REFRESH_TOKEN -t json -l 60 風景

# launch the desktop GUI
python -m grabber --gui
```

## Tagging images

`--tag-mode` (`-t`) assigns each post's own tags to the downloaded image:

| Mode | Effect |
|------|--------|
| `none` | (default) don't write tags |
| `txt`  | `<image>.txt` sidecar, one tag per line — the Grabber/Hydrus convention |
| `json` | `<image>.json` sidecar with full post metadata + `tag_list` |
| `embed`| writes tags **into** the image metadata losslessly (PNG text chunks, JPEG EXIF `XPKeywords`/`ImageDescription`); falls back to `txt` for other formats or if the optional libs are missing |

`embed` needs the optional extras: `pip install Pillow piexif` (or
`pip install .[tags]`).

## Desktop app

A Tkinter GUI ships in the box — run `python -m grabber --gui`, or build a
standalone executable with PyInstaller. See [`../DESKTOP.md`](../DESKTOP.md).

### Key options

| Flag | Meaning |
|------|---------|
| `-s, --site` | site name (`--list-sites`) |
| `-o, --output` | output directory (default `downloads`) |
| `-l, --limit` | max images (0 = unlimited) |
| `-p, --max-pages` | cap API pages fetched |
| `-c, --concurrency` | parallel downloads (default 4) |
| `--min-score` | skip posts below this score |
| `-t, --tag-mode` | tag images: `none`/`txt`/`json`/`embed` |
| `--gui` | launch the desktop GUI |
| `--delay` | min seconds between requests (politeness) |
| `-f, --filename` | template, e.g. `{site}/{md5}.{ext}` |
| `--sites-file` | JSON file of extra sites |
| `--dry-run` | list, don't download |

## Adding your own site

Create `my_sites.json`:

```json
{ "mybooru": { "engine": "gelbooru", "url": "https://my.booru.example" } }
```

Then: `python -m grabber --sites-file my_sites.json -s mybooru sometag`

## Design notes

- **Resumable**: existing non-empty files are skipped, downloads write to a
  `.part` temp file and are atomically renamed on success.
- **Polite**: a single shared session enforces a minimum interval between
  requests and honors `Retry-After` on 429/5xx with exponential backoff.
- **Deduplicated**: posts repeated across pages (by md5) are only fetched once.
- **Lazy**: pages are only fetched as the `--limit` requires them.

## Testing

Offline tests cover URL building, response parsing for every engine, and the
tagging sidecar modes:

```bash
python grabber/tests/test_engines.py
python grabber/tests/test_tagging.py
```

## Scope / etiquette

Only for downloading **publicly available** images you are permitted to fetch.
Respect each site's Terms of Service, rate limits, and `robots.txt`. The
`--delay` default exists so you don't hammer anyone.
