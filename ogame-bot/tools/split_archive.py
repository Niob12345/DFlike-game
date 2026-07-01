#!/usr/bin/env python3
"""Разбивает файл на части по ~7 МБ и кладёт рядом головной reconstruct.py.

Пример:
    python split_archive.py dist/ogame-bot.exe --outdir dist/parts
    python split_archive.py project.zip --outdir out --extract-dir ogame-bot

Результат в outdir: <name>.part001, .part002, ..., <name>.manifest.json,
reconstruct.py. Передайте всю папку — при наличии всех частей reconstruct.py
соберёт исходный файл и сверит SHA-256.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import sys

# На Windows консоль по умолчанию cp1252 — принудительно выводим в UTF-8.
try:
    sys.stdout.reconfigure(encoding="utf-8")
except Exception:
    pass

DEFAULT_PART_SIZE = 7_000_000  # ~7 МБ, с запасом под лимит загрузки


def _sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def split(input_path: str, outdir: str, part_size: int,
          name: str | None = None, extract_dir: str | None = None) -> list[str]:
    if not os.path.isfile(input_path):
        sys.exit(f"Нет файла: {input_path}")
    os.makedirs(outdir, exist_ok=True)
    name = name or os.path.basename(input_path)
    total = os.path.getsize(input_path)

    parts: list[str] = []
    with open(input_path, "rb") as src:
        idx = 1
        while True:
            chunk = src.read(part_size)
            if not chunk:
                break
            part_name = f"{name}.part{idx:03d}"
            with open(os.path.join(outdir, part_name), "wb") as pf:
                pf.write(chunk)
            parts.append(part_name)
            idx += 1

    manifest = {
        "original_filename": name,
        "size": total,
        "sha256": _sha256(input_path),
        "part_size": part_size,
        "parts": parts,
    }
    if extract_dir:
        manifest["extract_dir"] = extract_dir
    manifest_path = os.path.join(outdir, f"{name}.manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as fh:
        json.dump(manifest, fh, indent=2, ensure_ascii=False)

    # Кладём головной скрипт рядом с частями.
    here = os.path.dirname(os.path.abspath(__file__))
    shutil.copy(os.path.join(here, "reconstruct.py"),
                os.path.join(outdir, "reconstruct.py"))

    print(f"Готово: {len(parts)} частей по <= {part_size} байт в {outdir}")
    print(f"  всего {total} байт, sha256={manifest['sha256'][:16]}...")
    return parts


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="Разбить файл на части по ~7 МБ")
    parser.add_argument("input")
    parser.add_argument("--outdir", default="parts")
    parser.add_argument("--part-size", type=int, default=DEFAULT_PART_SIZE)
    parser.add_argument("--name", default=None)
    parser.add_argument("--extract-dir", default=None,
                        help="если input — zip, куда распаковывать при сборке")
    args = parser.parse_args(argv)
    split(args.input, args.outdir, args.part_size, args.name, args.extract_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
