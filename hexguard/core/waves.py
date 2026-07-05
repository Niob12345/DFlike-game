"""Планировщик волн: превращает описание волн карты в события спавна.

Формат волны в JSON карты:
  {"delay": 5,                       # пауза после предыдущей волны, сек
   "spawns": [
     {"enemy": "slime", "count": 4, "interval": 2.0,
      "spawn": "1",                  # имя точки спавна (цифра в раскладке)
      "route": [[col,row], ...],     # промежуточные точки (offset), опционально
      "delay": 0}                    # сдвиг первой особи от начала волны
   ]}
"""
from __future__ import annotations

from dataclasses import dataclass

from .grid import MapDef
from .hexmath import Axial, hex_distance, offset_to_axial
from .pathfinding import build_route


@dataclass
class SpawnEvent:
    time: float
    enemy_id: str
    route: list[Axial]
    wave_index: int


class WaveScheduler:
    def __init__(self, mapdef: MapDef, flying_ids: set[str]) -> None:
        self.events: list[SpawnEvent] = []
        self.wave_starts: list[float] = []
        t = 0.0
        for wi, wave in enumerate(mapdef.waves):
            t += wave.get("delay", 5.0)
            self.wave_starts.append(t)
            wave_end = t
            for sp in wave.get("spawns", []):
                base_t = t + sp.get("delay", 0.0)
                route = self._make_route(mapdef, sp, sp["enemy"] in flying_ids)
                for i in range(sp.get("count", 1)):
                    ev_t = base_t + i * sp.get("interval", 1.5)
                    self.events.append(SpawnEvent(ev_t, sp["enemy"], route, wi))
                    wave_end = max(wave_end, ev_t)
            t = wave_end
        self.events.sort(key=lambda e: e.time)
        self.total_enemies = len(self.events)
        self._cursor = 0
        self._wave_cursor = 0

    @staticmethod
    def _make_route(mapdef: MapDef, sp: dict, flying: bool) -> list[Axial]:
        spawn = mapdef.spawns[str(sp["spawn"])]
        points: list[Axial] = [spawn]
        for col, row in sp.get("route", []):
            points.append(offset_to_axial(col, row))
        # цель — явно указанная база либо ближайшая достижимая
        if "base" in sp:
            bases = [offset_to_axial(*sp["base"])]
        else:
            bases = sorted(mapdef.bases,
                           key=lambda b: hex_distance(points[-1], b))
        if flying:
            return points + [bases[0]]     # летуны идут напрямую
        last_err: Exception | None = None
        for b in bases:
            try:
                return build_route(mapdef, points + [b])
            except ValueError as err:
                last_err = err
        raise last_err

    def pop_due(self, now: float) -> list[SpawnEvent]:
        due = []
        while self._cursor < len(self.events) and self.events[self._cursor].time <= now:
            due.append(self.events[self._cursor])
            self._cursor += 1
        return due

    def started_waves(self, now: float) -> list[int]:
        """Индексы волн, начавшихся к моменту now (для события wave_start)."""
        out = []
        while (self._wave_cursor < len(self.wave_starts)
               and self.wave_starts[self._wave_cursor] <= now):
            out.append(self._wave_cursor)
            self._wave_cursor += 1
        return out

    @property
    def all_spawned(self) -> bool:
        return self._cursor >= len(self.events)
