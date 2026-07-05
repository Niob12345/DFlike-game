"""Загрузка игровых данных и модов.

Базовые данные лежат в hexguard/data/. Моды — в каталоге mods/ рядом
с игрой: каждый мод — подкаталог с манифестом mod.json:

  {"id": "my_mod", "name": "Мой мод", "version": "1.0"}

Файлы данных мода (operators.json, enemies.json, skills.json,
maps/*.json) поверх-сливаются с базовыми: одинаковый id — переопределение,
новый id — добавление. Скрипт script.py с функцией setup(api) даёт доступ
к шине событий и реестру эффектов навыков (см. mods/README.md).
"""
from __future__ import annotations

import importlib.util
import json
from pathlib import Path

from ..core.grid import MapDef
from ..core.skills import SkillDef, register_skill_effect
from ..core.units import EnemyDef, OperatorDef

BASE_DATA = Path(__file__).resolve().parent.parent / "data"


class Content:
    def __init__(self) -> None:
        self.operators: dict[str, OperatorDef] = {}
        self.enemies: dict[str, EnemyDef] = {}
        self.skills: dict[str, SkillDef] = {}
        self.maps: dict[str, MapDef] = {}
        self.map_order: list[str] = []
        self.mods: list[dict] = []
        self.global_subs: list[tuple[str, object]] = []


class ModAPI:
    """Интерфейс, который получает setup(api) скрипта мода."""

    def __init__(self, content: Content, raw: dict) -> None:
        self.content = content
        self.raw = raw                       # сырые словари данных до парсинга

    def on(self, event: str, fn) -> None:
        """Подписка на событие для КАЖДОЙ создаваемой игры."""
        self.content.global_subs.append((event, fn))

    def register_skill_effect(self, name: str, fn) -> None:
        register_skill_effect(name, fn)


def _read_json(path: Path) -> dict:
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def _merge(base: dict, extra: dict) -> None:
    for k, v in extra.items():
        if isinstance(v, dict) and isinstance(base.get(k), dict):
            base[k] = {**base[k], **v}
        else:
            base[k] = v


def _load_dir(root: Path, raw: dict, map_files: dict[str, Path]) -> None:
    for name in ("operators", "enemies", "skills"):
        p = root / f"{name}.json"
        if p.exists():
            _merge(raw[name], _read_json(p))
    maps_dir = root / "maps"
    if maps_dir.is_dir():
        for mp in sorted(maps_dir.glob("*.json")):
            data = _read_json(mp)
            map_files[data["id"]] = mp


def load_content(mods_dir: Path | str | None = None) -> Content:
    content = Content()
    raw = {"operators": {}, "enemies": {}, "skills": {}}
    map_files: dict[str, Path] = {}
    _load_dir(BASE_DATA, raw, map_files)

    mod_scripts: list[Path] = []
    if mods_dir is not None:
        mods_dir = Path(mods_dir)
        if mods_dir.is_dir():
            for mod_root in sorted(mods_dir.iterdir()):
                manifest = mod_root / "mod.json"
                if not manifest.exists():
                    continue
                info = _read_json(manifest)
                content.mods.append(info)
                _load_dir(mod_root, raw, map_files)
                script = mod_root / "script.py"
                if script.exists():
                    mod_scripts.append(script)

    for sid, d in raw["skills"].items():
        content.skills[sid] = SkillDef.from_json(sid, d)
    for oid, d in raw["operators"].items():
        content.operators[oid] = OperatorDef.from_json(oid, d)
    for eid, d in raw["enemies"].items():
        content.enemies[eid] = EnemyDef.from_json(eid, d)
    for mid, path in sorted(map_files.items()):
        content.maps[mid] = MapDef.from_json(_read_json(path))
    content.map_order = sorted(content.maps)

    api = ModAPI(content, raw)
    for script in mod_scripts:
        spec = importlib.util.spec_from_file_location(
            f"hexguard_mod_{script.parent.name}", script)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        if hasattr(module, "setup"):
            module.setup(api)
    return content
