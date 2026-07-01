#!/usr/bin/env python3
"""Локальный «сервер OGame» на stdlib для обкатки бота на клоне интерфейса.

Отдаёт ui/ogame_clone.html по адресам вида
    /game/index.php?page=ingame&component=supplies
то есть точно так, как ходит настоящий OGame. Запуск:

    python tools/mock_server.py           # http://localhost:8080

Затем в config.yaml:
    mode: live
    headless: false
    account:
      server_url: "http://localhost:8080"
и запустить бота:  python run.py run --config config.yaml
Бот будет строить на клоне — безопасно, без реального аккаунта и без риска бана.
"""
from __future__ import annotations

import argparse
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLONE = os.path.join(ROOT, "ui", "ogame_clone.html")


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):  # noqa: N802
        with open(CLONE, "rb") as fh:
            body = fh.read()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, fmt, *args):  # тише в консоли
        return


def main() -> int:
    parser = argparse.ArgumentParser(description="Mock OGame server (клон)")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8080)
    args = parser.parse_args()
    if not os.path.exists(CLONE):
        raise SystemExit(f"Нет файла клона: {CLONE}")
    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    print(f"Клон OGame: http://{args.host}:{args.port}/game/index.php?page=ingame&component=supplies")
    print("Ctrl+C для остановки.")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\nОстановлено.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
