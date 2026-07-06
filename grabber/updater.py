"""Built-in update check against the project's GitHub releases.

Compares the running version to the latest release tag. For a *private* repo
the GitHub API needs a token (set ``GRABBER_GH_TOKEN`` or pass one); without it
the check simply reports that it couldn't reach the releases.
"""
from __future__ import annotations

import os
import re

import requests

OWNER = "Niob12345"
REPO = "DFlike-game"


def _ver_tuple(v: str):
    return tuple(int(x) for x in re.findall(r"\d+", v or ""))


def _result(current, latest, url):
    return {"ok": True, "latest": latest, "url": url,
            "newer": _ver_tuple(latest) > _ver_tuple(current)}


def check(current: str, *, owner: str = OWNER, repo: str = REPO,
          token: str | None = None, timeout: float = 10.0) -> dict:
    """Return {'ok', 'latest', 'url', 'newer'} or {'ok': False, 'error'}.

    Tries, in order: (1) a public ``version.json`` on the dist-build branch
    (works without any token if the repo is public), then (2) the GitHub
    releases API (needs a token for a private repo — GRABBER_GH_TOKEN).
    """
    ua = {"User-Agent": "grabber-updater"}
    raw = f"https://raw.githubusercontent.com/{owner}/{repo}/dist-build/version.json"
    try:
        r = requests.get(raw, headers=ua, timeout=timeout)
        if r.status_code == 200:
            data = r.json()
            return _result(current, data.get("version", ""), data.get("url", ""))
    except Exception:  # noqa: BLE001 - fall through to the API
        pass

    token = token or os.environ.get("GRABBER_GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    api = f"https://api.github.com/repos/{owner}/{repo}/releases/latest"
    headers = {"Accept": "application/vnd.github+json", **ua}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    try:
        r = requests.get(api, headers=headers, timeout=timeout)
        if r.status_code == 404:
            return {"ok": False,
                    "error": "не найдено (приватный репозиторий — задай GRABBER_GH_TOKEN "
                             "или сделай репозиторий публичным)"}
        r.raise_for_status()
        data = r.json()
    except Exception as exc:  # noqa: BLE001
        return {"ok": False, "error": str(exc)}
    return _result(current, data.get("tag_name", ""), data.get("html_url", ""))
