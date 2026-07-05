"""Модель тактической карты: типы тайлов, зоны развёртывания, спавны и выход."""
from __future__ import annotations

from dataclasses import dataclass, field

from .hexmath import Axial, offset_to_axial

# Типы тайлов (символы раскладки в JSON карты, offset odd-r)
TILE_VOID = "#"        # непроходимо, ничего нельзя
TILE_ROAD = "."        # путь врагов; сюда ставятся ближники
TILE_HIGH = "H"        # возвышенность; сюда ставятся дальники
TILE_PIT = "O"         # пропасть: враги не идут, ставить нельзя, стрелять можно
TILE_SPAWN = "S"       # точка появления врагов (дорога)
TILE_BASE = "B"        # база: сюда прорываются враги (дорога)

WALKABLE = {TILE_ROAD, TILE_SPAWN, TILE_BASE}
DEPLOY_MELEE = {TILE_ROAD}
DEPLOY_RANGED = {TILE_HIGH}


@dataclass
class MapDef:
    id: str
    name: str
    layout: list[str]
    spawns: dict[str, Axial]          # имя -> аксиальная координата
    bases: list[Axial]                # базы игрока (враги идут к ближайшей)
    waves: list[dict]
    initial_dp: int = 10
    dp_regen: float = 1.0             # DP в секунду
    life: int = 3
    max_deployed: int = 8
    description: str = ""
    tiles: dict[Axial, str] = field(default_factory=dict)

    @classmethod
    def from_json(cls, data: dict) -> "MapDef":
        tiles: dict[Axial, str] = {}
        spawns: dict[str, Axial] = {}
        bases: list[Axial] = []
        layout = data["layout"]
        for row, line in enumerate(layout):
            for col, ch in enumerate(line):
                if ch == " ":
                    continue
                h = offset_to_axial(col, row)
                if ch == TILE_BASE:
                    bases.append(h)
                    tiles[h] = TILE_BASE
                elif ch.isdigit():
                    # цифры — именованные точки спавна
                    spawns[ch] = h
                    tiles[h] = TILE_SPAWN
                elif ch in (TILE_VOID, TILE_ROAD, TILE_HIGH, TILE_PIT):
                    tiles[h] = ch
        if not bases:
            raise ValueError(f"Карта {data.get('id')}: нет базы 'B' в раскладке")
        return cls(
            id=data["id"],
            name=data.get("name", data["id"]),
            layout=layout,
            spawns=spawns,
            bases=bases,
            waves=data.get("waves", []),
            initial_dp=data.get("initial_dp", 10),
            dp_regen=data.get("dp_regen", 1.0),
            life=data.get("life", 3),
            max_deployed=data.get("max_deployed", 8),
            description=data.get("description", ""),
            tiles=tiles,
        )

    @property
    def base(self) -> Axial:
        return self.bases[0]

    def tile(self, h: Axial) -> str:
        return self.tiles.get(h, TILE_VOID)

    def is_walkable(self, h: Axial) -> bool:
        return self.tile(h) in WALKABLE

    def in_bounds(self, h: Axial) -> bool:
        return h in self.tiles

    def can_deploy(self, h: Axial, position: str) -> bool:
        t = self.tile(h)
        if position == "melee":
            return t in DEPLOY_MELEE
        return t in DEPLOY_RANGED
