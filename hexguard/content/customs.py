"""Сохранение пользовательского контента из встроенных редакторов.

Всё, что создано в редакторах, пишется в mods/custom/ — обычный мод,
который подхватывается загрузчиком. Его можно править руками и
распространять как любой другой мод.
"""
from __future__ import annotations

import json
import re
from pathlib import Path

MANIFEST = {
    "id": "custom",
    "name": "Мои юниты и карты",
    "version": "1.0",
    "description": "Создано во встроенных редакторах HexGuard.",
}


def custom_dir(mods_dir: Path) -> Path:
    d = Path(mods_dir) / "custom"
    d.mkdir(parents=True, exist_ok=True)
    manifest = d / "mod.json"
    if not manifest.exists():
        manifest.write_text(
            json.dumps(MANIFEST, ensure_ascii=False, indent=2),
            encoding="utf-8")
    return d


def _load(path: Path) -> dict:
    if path.exists():
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    return {}


def _dump(path: Path, data: dict) -> None:
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2),
                    encoding="utf-8")


def save_entry(mods_dir: Path, kind: str, entry_id: str, data: dict) -> None:
    """kind: 'operators' | 'enemies' | 'skills'."""
    path = custom_dir(mods_dir) / f"{kind}.json"
    all_data = _load(path)
    all_data[entry_id] = data
    _dump(path, all_data)


def delete_entry(mods_dir: Path, kind: str, entry_id: str) -> bool:
    path = custom_dir(mods_dir) / f"{kind}.json"
    all_data = _load(path)
    if entry_id in all_data:
        del all_data[entry_id]
        _dump(path, all_data)
        return True
    return False


def load_entries(mods_dir: Path, kind: str) -> dict:
    return _load(custom_dir(mods_dir) / f"{kind}.json")


def save_map(mods_dir: Path, map_data: dict) -> Path:
    maps_dir = custom_dir(mods_dir) / "maps"
    maps_dir.mkdir(exist_ok=True)
    path = maps_dir / f"{map_data['id']}.json"
    _dump(path, map_data)
    return path


def slugify(name: str, prefix: str) -> str:
    s = re.sub(r"[^a-z0-9а-яё]+", "_", name.lower()).strip("_") or "unit"
    translit = str.maketrans(
        "абвгдеёжзийклмнопрстуфхцчшщъыьэюя",
        "abvgdeejziyklmnoprstufhccss_y_eua")
    s = s.translate(translit)
    s = re.sub(r"[^a-z0-9_]", "", s) or "unit"
    return f"{prefix}_{s}"
