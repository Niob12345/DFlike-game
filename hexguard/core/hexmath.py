"""Аксиальные гекс-координаты (pointy-top) и операции над ними.

Соглашения:
 - Аксиальные координаты (q, r); куб: x=q, z=r, y=-x-z.
 - Хранение карт — offset-координаты "odd-r" (сдвиг нечётных рядов вправо).
 - 6 направлений разворота юнита, индекс 0 = восток, далее против часовой.
"""
from __future__ import annotations

import math
from typing import Iterable, Iterator

Axial = tuple[int, int]

# Соседи в аксиальных координатах: E, NE, NW, W, SW, SE
DIRECTIONS: list[Axial] = [(1, 0), (1, -1), (0, -1), (-1, 0), (-1, 1), (0, 1)]
DIRECTION_NAMES = ["E", "NE", "NW", "W", "SW", "SE"]

SQRT3 = math.sqrt(3.0)


def axial_to_cube(h: Axial) -> tuple[int, int, int]:
    q, r = h
    return q, -q - r, r


def cube_to_axial(c: tuple[int, int, int]) -> Axial:
    return c[0], c[2]


def hex_add(a: Axial, b: Axial) -> Axial:
    return a[0] + b[0], a[1] + b[1]


def hex_distance(a: Axial, b: Axial) -> int:
    aq, ar = a
    bq, br = b
    dq, dr = aq - bq, ar - br
    return (abs(dq) + abs(dr) + abs(dq + dr)) // 2


def neighbors(h: Axial) -> Iterator[Axial]:
    for d in DIRECTIONS:
        yield hex_add(h, d)


def rotate_once_ccw(h: Axial) -> Axial:
    """Поворот вектора вокруг (0,0) на 60° в порядке DIRECTIONS (E -> NE)."""
    x, y, z = axial_to_cube(h)
    return cube_to_axial((-y, -z, -x))


def rotate(h: Axial, steps: int) -> Axial:
    """Поворот на steps*60° против часовой (steps может быть любым)."""
    steps %= 6
    for _ in range(steps):
        h = rotate_once_ccw(h)
    return h


def rotate_pattern(offsets: Iterable[Axial], facing: int) -> list[Axial]:
    """Паттерн дальности юнита, заданный для facing=0 (восток), повернуть."""
    return [rotate(tuple(o), facing) for o in offsets]


def hex_ring(center: Axial, radius: int) -> list[Axial]:
    if radius == 0:
        return [center]
    results = []
    h = hex_add(center, (DIRECTIONS[4][0] * radius, DIRECTIONS[4][1] * radius))
    for i in range(6):
        for _ in range(radius):
            results.append(h)
            h = hex_add(h, DIRECTIONS[i])
    return results


def hex_range(center: Axial, radius: int) -> list[Axial]:
    """Все гексы на расстоянии <= radius."""
    out = []
    for dq in range(-radius, radius + 1):
        for dr in range(max(-radius, -dq - radius), min(radius, -dq + radius) + 1):
            out.append((center[0] + dq, center[1] + dr))
    return out


# --- offset (odd-r) <-> axial ---

def offset_to_axial(col: int, row: int) -> Axial:
    q = col - (row - (row & 1)) // 2
    return q, row


def axial_to_offset(h: Axial) -> tuple[int, int]:
    q, r = h
    col = q + (r - (r & 1)) // 2
    return col, r


# --- пиксельные координаты (pointy-top) ---

def axial_to_pixel(h: Axial, size: float) -> tuple[float, float]:
    q, r = h
    x = size * (SQRT3 * q + SQRT3 / 2.0 * r)
    y = size * (1.5 * r)
    return x, y


def pixel_to_axial(x: float, y: float, size: float) -> Axial:
    q = (SQRT3 / 3.0 * x - 1.0 / 3.0 * y) / size
    r = (2.0 / 3.0 * y) / size
    return axial_round(q, r)


def axial_round(q: float, r: float) -> Axial:
    x, y, z = q, -q - r, r
    rx, ry, rz = round(x), round(y), round(z)
    dx, dy, dz = abs(rx - x), abs(ry - y), abs(rz - z)
    if dx > dy and dx > dz:
        rx = -ry - rz
    elif dy > dz:
        ry = -rx - rz
    else:
        rz = -rx - ry
    return int(rx), int(rz)


def hex_corners(cx: float, cy: float, size: float) -> list[tuple[float, float]]:
    """Углы pointy-top гекса с центром в (cx, cy)."""
    pts = []
    for i in range(6):
        ang = math.radians(60 * i - 30)
        pts.append((cx + size * math.cos(ang), cy + size * math.sin(ang)))
    return pts


def facing_from_delta(src: Axial, dst: Axial) -> int:
    """Ближайшее из 6 направлений от src к dst (по углу в пикселях)."""
    sx, sy = axial_to_pixel(src, 1.0)
    dx, dy = axial_to_pixel(dst, 1.0)
    ang = math.atan2(-(dy - sy), dx - sx)  # экранная ось Y вниз
    best, best_diff = 0, 10.0
    for i in range(6):
        di = math.radians(60 * i)
        diff = abs(math.atan2(math.sin(ang - di), math.cos(ang - di)))
        if diff < best_diff:
            best, best_diff = i, diff
    return best
