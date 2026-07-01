#!/usr/bin/env python3
"""ГОЛОВНОЙ ФАЙЛ сборки: собирает исходный файл из частей *.partNNN.

Из-за ограничений на размер загрузки проект/exe разбит на части по ~7 МБ.
Положите все части и этот скрипт (и manifest.json) в одну папку и запустите:

    python reconstruct.py            # собрать исходный файл
    python reconstruct.py --extract  # собрать и, если это .zip, распаковать

Скрипт проверяет наличие всех частей и сверяет SHA-256, чтобы гарантировать,
что файл собран без потерь. Зависимостей нет — нужен только Python 3.
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import json
import os
import sys
import zipfile


def _find_manifest(folder: str) -> str:
    matches = glob.glob(os.path.join(folder, "*.manifest.json"))
    if not matches:
        sys.exit("Не найден *.manifest.json рядом со скриптом.")
    return matches[0]


def _sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Сборка файла из частей")
    parser.add_argument("--extract", action="store_true",
                        help="распаковать, если собранный файл — .zip")
    parser.add_argument("--outdir", default=None, help="куда положить результат")
    args = parser.parse_args(argv)

    here = os.path.dirname(os.path.abspath(__file__))
    manifest_path = _find_manifest(here)
    with open(manifest_path, "r", encoding="utf-8") as fh:
        manifest = json.load(fh)

    parts = manifest["parts"]
    outdir = args.outdir or here
    os.makedirs(outdir, exist_ok=True)
    out_path = os.path.join(outdir, manifest["original_filename"])

    # Проверяем наличие всех частей.
    missing = [p for p in parts if not os.path.exists(os.path.join(here, p))]
    if missing:
        sys.exit(f"Отсутствуют части: {', '.join(missing)}")

    print(f"Собираю {manifest['original_filename']} из {len(parts)} частей...")
    with open(out_path, "wb") as out:
        for name in parts:
            with open(os.path.join(here, name), "rb") as pf:
                while True:
                    chunk = pf.read(1 << 20)
                    if not chunk:
                        break
                    out.write(chunk)

    digest = _sha256(out_path)
    if digest != manifest["sha256"]:
        sys.exit(f"ОШИБКА: контрольная сумма не совпала!\n"
                 f"  ожидалось {manifest['sha256']}\n  получено  {digest}")
    print(f"OK: SHA-256 совпадает. Файл собран: {out_path}")

    if args.extract and out_path.lower().endswith(".zip"):
        target = os.path.join(outdir, manifest.get("extract_dir", "extracted"))
        with zipfile.ZipFile(out_path) as zf:
            zf.extractall(target)
        print(f"Распаковано в: {target}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
