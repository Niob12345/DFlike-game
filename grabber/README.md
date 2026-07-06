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

### Login / API keys

Several sites need credentials. In the GUI open the **«Логины / ключи»** tab —
every site has its own Login / User ID / API-key row with a hint; press
**Сохранить** and they persist to `~/.grabber_credentials.json` and are applied
per-site automatically. On the CLI use `--user`, `--user-id`, `--api-key` (or
env `GRABBER_USER` / `GRABBER_USER_ID` / `GRABBER_API_KEY`).

| Site | What to enter |
|------|---------------|
| **rule34 / gelbooru** | **User ID + API key** (Account → Options → *API access credentials*). **Required** — since Aug 2025 rule34's API returns nothing without them. Leave Login empty. You can paste the whole `&api_key=…&user_id=…` snippet into the API-key field — it's parsed automatically. |
| danbooru | Login = username, API key (from profile). Anonymous users are limited to **2 tags**. |
| e621 | Login = username, API key (Account → Manage API Access). Works anonymously too. |
| yande.re / konachan | Login = username, API key = password hash. |
| sankaku | API key = a **Bearer token** copied from the browser after login (DevTools → Network → any API request → `Authorization: Bearer …`). Anonymous access is usually 403. |
| pixiv | Use the **Pixiv login…** button (OAuth refresh token). |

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

## Filenames & avoiding duplicates

The default template is `{site}_{name}.{ext}`, where `{name}` is the **original
picture name** (the URL's filename stem — usually the md5 on boorus,
`<illust>_p<n>` on Pixiv). Keeping the source name in the file makes repeated
downloads land on the same path, so the same image is never saved twice.

On top of that, the grabber keeps a small `.grabber-index.json` in the output
folder mapping each image's **md5** to its path. Before downloading, it checks
this index (rebuilt from disk each run by scanning md5-named files and `.json`
sidecars), so the *same image* is skipped even if it appears under a different
id, site, or filename. Disable with `--no-dedup`.

Template fields: `site, id, name, title, md5, ext, rating, score, width, height`.

## Save into a per-tag (artist) subfolder

`--subfolder` saves into `<output>/<tag>/`. It **reuses an existing subfolder**
whose name matches the tag (case-insensitive), otherwise it creates one. So you
can point `--output` at your "A" folder, search the artist tag, and the images
land in (or create) that artist's folder automatically:

```bash
# -> A/artist_name/...   (reuses "A/Artist_Name" if it already exists)
python -m grabber -s danbooru --subfolder -o "/art/A" artist_name
```

Use `--subfolder-tag <tag>` to pick which tag names the folder (default: the
first search tag). In the GUI it's the **"Subfolder per tag (artist)"** checkbox.

## Bulk download (many tags → letter folders)

The **«Массовая загрузка»** tab takes a big list of tags (one per line) and
processes them one by one. Each tag is routed into a folder by its **first
letter** (map each letter A–Z/# to a folder, or set a base folder and
auto-fill `base/<Letter>`). Inside the letter folder it finds or **creates** a
subfolder named after the tag, does a **full content-md5 dedup**, and downloads
only what's missing. A per-tag list shows a **live per-tag percent** (done/total)
and `+N new`, with an overall `done / total (%)` bar. Letter mapping, base
folder, and the tag list are saved between sessions.

## Updating an existing archive (library update)

If you keep images in per-tag folders (e.g. `Library/A/ArtistName/…`), the
**«Обновление»** tab (CLI: `--update DIR`) refreshes them automatically: it uses
each folder's **name as the tag**, recognizes what you already have by **content
md5** (so hand-named files count — no re-downloads), and pulls only the missing
images back into that same folder. No need to type hundreds of tags.

```bash
# update every artist folder under /art for rule34 (recursive: leaf folders)
python -m grabber --update /art -s rule34 --user-id 250285 --api-key KEY
# only the immediate subfolders of /art/A:
python -m grabber --update /art/A -s danbooru --no-recursive
```

The md5 index is cached per folder (size+mtime), so repeated updates don't
re-hash unchanged files.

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

Settings (output folder, limit, blacklist, selected sites, tagging mode, update
options, …) are **saved between sessions** in `~/.grabber_settings.json`;
logins/keys persist in `~/.grabber_credentials.json`.

The GUI has these tabs:

* **Поиск (Search)** — type tags, tick one or more **sites**, and hit *Найти /
  превью*. It loads each selected site and shows **preview thumbnails** of the
  matches (so you can confirm before downloading), then *Добавить в загрузки*
  pushes them into the queue. Preview thumbnails need Pillow (bundled in the
  built .exe). A **filters** row narrows the search: **rating**
  (safe/questionable/explicit), min **width/height**, and **sort** (newest /
  score / random) — each is translated into the right query token per engine.
* **Загрузки (Downloads)** — grouped into **jobs** (one row per tag-query ×
  site, e.g. "rule34 · masami_chie — 320/812"), so the view stays fast even with
  tens of thousands of images. Click a job to see its images below (capped).
  *Скачать всё* starts everything; a big live **скачано X / N** counter and bar
  show overall progress.
* **Дубли (Duplicates)** — scan a whole library folder for files that share the
  same content (md5) and delete the extras, keeping one copy per group.

Other niceties: larger fonts, a working **right-click menu** (cut/copy/paste/
select-all) in every text field, and a **Pixiv login…** button that runs the
OAuth flow and fills in the refresh token.

The header bar adds: **version + update check** (compares to the latest
release), a **light/dark theme** toggle, and **font scale** (A− / A+). The
Downloads tab adds **Pause/Resume**, **Retry errors**, an **errors-only**
filter, a live **speed + ETA** readout, and a **resumable queue** — the queue
is saved to `~/.grabber_queue.json` and you're offered to continue it on the
next launch (the queue is saved on a **debounced background writer**, so a 50k+
queue never stalls the UI). Per-site **threads/delay** can be set on the Logins
tab (avoids bans/429) and now also apply to **Bulk** and **Update** runs, and
`Проверка целостности (md5)` re-verifies each file against the API md5. A
rotating **log file** is written to `~/.grabber.log` for troubleshooting.

### Key options

| Flag | Meaning |
|------|---------|
| `-s, --site` | site name (`--list-sites`) |
| `-o, --output` | output directory (default `downloads`) |
| `-l, --limit` | max images (0 = unlimited) |
| `-p, --max-pages` | cap API pages fetched |
| `-c, --concurrency` | parallel downloads (default 4) |
| `--min-score` | skip posts below this score |
| `-x, --blacklist` | skip posts that have any of these tags |
| `-t, --tag-mode` | tag images: `none`/`txt`/`json`/`embed` |
| `--subfolder` | save into `<output>/<tag>/` (reuse or create) |
| `--subfolder-tag` | which tag names the subfolder |
| `--no-dedup` | don't skip images already in the folder (by md5) |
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
