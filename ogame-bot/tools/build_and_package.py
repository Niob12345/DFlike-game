#!/usr/bin/env python3
"""Полный конвейер: собрать exe и разбить его на части по ~7 МБ.

    python tools/build_and_package.py

Шаги:
  1. pyinstaller ogame-bot.spec        -> dist/ogame-bot.exe
  2. упаковка exe в zip                 -> dist/ogame-bot.zip
  3. разбивка zip на части по ~7 МБ     -> dist/parts/ + reconstruct.py

Запускать из корня проекта (там, где ogame-bot.spec). На Linux соберётся
Linux-бинарник; для Windows-exe запускайте на Windows или через CI
(.github/workflows/build-windows.yml).
"""
from __future__ import annotations

import os
import subprocess
import sys
import zipfile

try:
    sys.stdout.reconfigure(encoding="utf-8")  # Windows cp1252 -> UTF-8
except Exception:
    pass

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run(cmd: list[str]) -> None:
    print("+", " ".join(cmd))
    subprocess.check_call(cmd, cwd=ROOT)


def main() -> int:
    # Собираем десктопное приложение (GUI). Для CLI-версии есть ogame-bot.spec.
    spec = "ogame-bot-gui.spec"
    run([sys.executable, "-m", "PyInstaller", spec, "--noconfirm"])

    exe_name = "OGame-Bot.exe" if os.name == "nt" else "OGame-Bot"
    exe_path = os.path.join(ROOT, "dist", exe_name)
    if not os.path.exists(exe_path):
        sys.exit(f"Не найден собранный файл: {exe_path}")

    zip_path = os.path.join(ROOT, "dist", "ogame-bot.zip")
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.write(exe_path, arcname=exe_name)
        zf.write(os.path.join(ROOT, "config.example.yaml"), "config.example.yaml")
        zf.write(os.path.join(ROOT, "README.md"), "README.md")
    print("zip:", zip_path)

    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import split_archive
    split_archive.split(zip_path, os.path.join(ROOT, "dist", "parts"),
                        split_archive.DEFAULT_PART_SIZE,
                        name="ogame-bot.zip", extract_dir="ogame-bot")
    return 0


if __name__ == "__main__":
    sys.exit(main())
