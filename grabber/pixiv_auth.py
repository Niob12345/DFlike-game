"""Obtain a Pixiv **refresh token** via the OAuth2 PKCE login flow.

Pixiv disabled plain username/password logins for the app API, so a refresh
token is acquired once through a browser:

  1. Run this tool. It prints a login URL (and tries to open your browser).
  2. Log in to Pixiv. **Before** submitting, open your browser's developer
     tools -> Network tab and enable "Preserve log". After you log in, look for
     a blocked request to a URL starting with ``pixiv://account/login?code=...``
     and copy the value of the ``code`` parameter.
  3. Paste that code here. The tool exchanges it and prints your refresh token.

Then use it:  ``grabber -s pixiv --api-key <refresh_token> <tags>``

This implements the standard, documented Pixiv OAuth flow (the same one used by
pixivpy/gppt); it stores nothing and talks only to Pixiv's own endpoints.
"""
from __future__ import annotations

import base64
import datetime
import hashlib
import secrets
import sys
import webbrowser

import requests

from .engines import PixivEngine

LOGIN_URL = "https://app-api.pixiv.net/web/v1/login"
REDIRECT_URI = "https://app-api.pixiv.net/web/v1/users/auth/pixiv/callback"
USER_AGENT = "PixivAndroidApp/5.0.234 (Android 11; Pixel 5)"


def _b64url(raw: bytes) -> str:
    return base64.urlsafe_b64encode(raw).rstrip(b"=").decode("ascii")


def _client_headers() -> dict:
    now = datetime.datetime.now(datetime.timezone.utc).astimezone()
    t = now.strftime("%Y-%m-%dT%H:%M:%S%z")
    t = t[:-2] + ":" + t[-2:]  # RFC3339 colon in the offset
    h = hashlib.md5((t + PixivEngine.HASH_SECRET).encode()).hexdigest()
    return {"User-Agent": USER_AGENT, "X-Client-Time": t, "X-Client-Hash": h}


def build_login_url() -> tuple[str, str]:
    """Return (login_url, code_verifier). Keep the verifier for the exchange."""
    verifier = _b64url(secrets.token_bytes(32))
    challenge = _b64url(hashlib.sha256(verifier.encode("ascii")).digest())
    url = (f"{LOGIN_URL}?code_challenge={challenge}"
           f"&code_challenge_method=S256&client=pixiv-android")
    return url, verifier


def exchange_code(code: str, verifier: str, *, timeout: float = 30.0) -> str:
    """Exchange an authorization code for a refresh token."""
    resp = requests.post(
        PixivEngine.AUTH_URL,
        headers=_client_headers(),
        data={
            "client_id": PixivEngine.CLIENT_ID,
            "client_secret": PixivEngine.CLIENT_SECRET,
            "code": code.strip(),
            "code_verifier": verifier,
            "grant_type": "authorization_code",
            "include_policy": "true",
            "redirect_uri": REDIRECT_URI,
        },
        timeout=timeout,
    )
    if resp.status_code != 200:
        raise RuntimeError(f"token exchange failed (HTTP {resp.status_code}): "
                           f"{resp.text[:200]}")
    token = resp.json().get("refresh_token")
    if not token:
        raise RuntimeError("response did not contain a refresh_token")
    return token


def main(argv=None) -> int:
    url, verifier = build_login_url()
    print("Pixiv login")
    print("=" * 60)
    print("1) Open this URL and log in (opening your browser now):\n")
    print("   " + url + "\n")
    try:
        webbrowser.open(url)
    except Exception:
        pass
    print("2) With devtools Network tab open ('Preserve log' on), finish login")
    print("   and find the blocked request to:")
    print("       pixiv://account/login?code=XXXXXXXX")
    print("   Copy the value of 'code'.\n")
    try:
        code = input("3) Paste the code here: ").strip()
    except (EOFError, KeyboardInterrupt):
        print("\naborted.")
        return 130
    if not code:
        print("no code entered.", file=sys.stderr)
        return 2
    try:
        token = exchange_code(code, verifier)
    except Exception as exc:  # noqa: BLE001
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print("\n" + "=" * 60)
    print("Success! Your refresh token (store it somewhere safe):\n")
    print("   " + token + "\n")
    print("Use it with:")
    print("   grabber -s pixiv --api-key " + token + " <tags>")
    print("or set GRABBER_API_KEY to avoid putting it on the command line.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
