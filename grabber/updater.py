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


def check(current: str, *, owner: str = OWNER, repo: str = REPO,
          token: str | None = None, timeout: float = 10.0) -> dict:
    """Return {'ok', 'latest', 'url', 'newer', 'error'}."""
    token = token or os.environ.get("GRABBER_GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    url = f"https://api.github.com/repos/{owner}/{repo}/releases/latest"
    headers = {"Accept": "application/vnd.github+json", "User-Agent": "grabber-updater"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    try:
        r = requests.get(url, headers=headers, timeout=timeout)
        if r.status_code == 404:
            return {"ok": False, "error": "релизы не найдены (приватный репозиторий — нужен токен)"}
        r.raise_for_status()
        data = r.json()
    except Exception as exc:  # noqa: BLE001
        return {"ok": False, "error": str(exc)}
    latest = data.get("tag_name", "")
    return {
        "ok": True,
        "latest": latest,
        "url": data.get("html_url", ""),
        "newer": _ver_tuple(latest) > _ver_tuple(current),
    }
