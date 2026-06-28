"""HTTP client: a thin, polite wrapper around requests.Session.

Responsibilities:
  * one shared connection-pooled session,
  * a minimum delay between requests (rate limiting / good citizenship),
  * bounded retries with exponential backoff that honors ``Retry-After``.
"""
from __future__ import annotations

import threading
import time

import requests


class HttpClient:
    def __init__(self, headers: dict, *, min_interval: float = 1.0,
                 retries: int = 4, timeout: float = 30.0, verbose: bool = False):
        self.session = requests.Session()
        self.session.headers.update(headers)
        self.min_interval = min_interval
        self.retries = retries
        self.timeout = timeout
        self.verbose = verbose
        self._lock = threading.Lock()
        self._last = 0.0

    def _throttle(self) -> None:
        # Serialize the spacing so concurrent download threads stay polite.
        with self._lock:
            wait = self.min_interval - (time.monotonic() - self._last)
            if wait > 0:
                time.sleep(wait)
            self._last = time.monotonic()

    def get(self, url, *, auth=None, stream=False, headers=None) -> requests.Response:
        last_exc = None
        for attempt in range(self.retries + 1):
            self._throttle()
            try:
                resp = self.session.get(url, auth=auth, stream=stream,
                                        headers=headers, timeout=self.timeout)
            except requests.RequestException as exc:
                last_exc = exc
                self._backoff(attempt, reason=str(exc))
                continue

            if resp.status_code == 429 or resp.status_code >= 500:
                retry_after = resp.headers.get("Retry-After")
                self._backoff(attempt, reason=f"HTTP {resp.status_code}",
                              retry_after=retry_after)
                last_exc = requests.HTTPError(f"HTTP {resp.status_code}", response=resp)
                continue

            resp.raise_for_status()
            return resp

        raise last_exc or RuntimeError(f"failed to GET {url}")

    def _backoff(self, attempt: int, *, reason: str, retry_after=None) -> None:
        if attempt >= self.retries:
            return
        if retry_after:
            try:
                delay = float(retry_after)
            except ValueError:
                delay = 2.0 ** attempt
        else:
            delay = 2.0 ** attempt
        if self.verbose:
            print(f"  retry {attempt + 1}/{self.retries} in {delay:.1f}s ({reason})")
        time.sleep(delay)

    def close(self) -> None:
        self.session.close()
