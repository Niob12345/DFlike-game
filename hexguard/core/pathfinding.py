"""A* по гексагональной сетке для наземных врагов."""
from __future__ import annotations

import heapq

from .grid import MapDef
from .hexmath import Axial, hex_distance, neighbors


def find_path(mapdef: MapDef, start: Axial, goal: Axial) -> list[Axial] | None:
    """Кратчайший путь по проходимым тайлам, включая start и goal."""
    if start == goal:
        return [start]
    if not (mapdef.is_walkable(start) and mapdef.is_walkable(goal)):
        return None
    open_heap: list[tuple[int, int, Axial]] = [(0, 0, start)]
    came: dict[Axial, Axial] = {}
    g: dict[Axial, int] = {start: 0}
    tie = 0
    while open_heap:
        _, _, cur = heapq.heappop(open_heap)
        if cur == goal:
            path = [cur]
            while cur in came:
                cur = came[cur]
                path.append(cur)
            path.reverse()
            return path
        for nb in neighbors(cur):
            if not mapdef.is_walkable(nb):
                continue
            ng = g[cur] + 1
            if ng < g.get(nb, 1 << 30):
                g[nb] = ng
                came[nb] = cur
                tie += 1
                heapq.heappush(open_heap, (ng + hex_distance(nb, goal), tie, nb))
    return None


def build_route(mapdef: MapDef, points: list[Axial]) -> list[Axial]:
    """Маршрут через список контрольных точек (склейка A*-отрезков)."""
    full: list[Axial] = []
    for i in range(len(points) - 1):
        seg = find_path(mapdef, points[i], points[i + 1])
        if seg is None:
            raise ValueError(f"Нет пути между {points[i]} и {points[i + 1]}")
        if full:
            seg = seg[1:]
        full.extend(seg)
    return full
