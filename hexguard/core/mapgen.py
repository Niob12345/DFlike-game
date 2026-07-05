"""Процедурный генератор карт: дороги случайным блужданием к базе,
возвышенности вдоль дорог, ямы, автоволны по бюджету сложности."""
from __future__ import annotations

import random

from .grid import MapDef
from .hexmath import hex_distance, neighbors, offset_to_axial

# запасной пул врагов по уровням: (id, стоимость в бюджете волн)
ENEMY_TIERS = [
    [("slime", 1), ("hound", 1)],
    [("soldier", 2), ("courier", 1)],
    [("shieldman", 4), ("imp_caster", 3), ("drone", 3)],
    [("berserker", 6), ("heavy_drone", 5)],
    [("boss_golem", 20)],
]


def build_tiers(enemies: dict | None) -> list[list[tuple[str, int]]]:
    """Пулы автоволн из данных врагов (поля tier / wave_cost).

    Работает и для врагов из редактора/модов: любой враг с tier 1-5
    автоматически попадает в генерируемые волны. tier 0 — не включать.
    """
    if not enemies:
        return ENEMY_TIERS
    tiers: list[list[tuple[str, int]]] = [[] for _ in range(5)]
    for eid, e in enemies.items():
        t = getattr(e, "tier", 0)
        if 1 <= t <= 5:
            tiers[t - 1].append((eid, max(1, getattr(e, "wave_cost", 2))))
    if not any(tiers[:2]):          # без «рядовых» волны не собрать
        return ENEMY_TIERS
    for i in range(5):
        if not tiers[i]:
            tiers[i] = list(ENEMY_TIERS[i])
    return tiers


def generate_map(width: int = 15, height: int = 9, lanes: int = 2,
                 difficulty: int = 2, seed: int | None = None,
                 map_id: str | None = None, enemies: dict | None = None) -> dict:
    """Возвращает словарь карты в формате JSON (годится для MapDef.from_json)."""
    rng = random.Random(seed)
    width = max(9, min(26, width))
    height = max(6, min(15, height))
    lanes = max(1, min(3, lanes))
    difficulty = max(1, min(5, difficulty))

    for _attempt in range(60):
        grid = [["#"] * width for _ in range(height)]
        base_col = width - 3
        base_row = height // 2
        base_ax = offset_to_axial(base_col, base_row)
        rows_used = _spread_rows(height, lanes, rng)
        spawn_cells = [(1, r) for r in rows_used]
        ok = True
        road_cells: set[tuple[int, int]] = set()
        for col, row in spawn_cells:
            path = _carve_lane(grid, (col, row), (base_col, base_row),
                               width, height, rng, base_ax)
            if path is None:
                ok = False
                break
            road_cells.update(path)
        if not ok:
            continue

        for i, (c, r) in enumerate(spawn_cells):
            grid[r][c] = str(i + 1)
        grid[base_row][base_col] = "B"

        _add_high_ground(grid, road_cells, width, height, rng)
        _add_pits(grid, road_cells, width, height, rng)

        data = {
            "id": map_id or f"gen_{rng.randrange(16**6):06x}",
            "name": f"Сектор {rng.randrange(10, 100)}-{rng.choice('АБВГДК')}",
            "description": "Процедурно сгенерированная карта.",
            "layout": ["".join(row) for row in grid],
            "initial_dp": 12 + lanes * 2,
            "dp_regen": 1.0,
            "life": max(3, 6 - difficulty),
            "max_deployed": 5 + lanes + difficulty,
            "waves": _make_waves(len(spawn_cells), difficulty, rng,
                                 build_tiers(enemies)),
        }
        # финальная проверка: все маршруты собираются
        try:
            from .waves import WaveScheduler
            m = MapDef.from_json(data)
            flying = ({eid for eid, e in enemies.items() if e.flying}
                      if enemies else {"drone", "heavy_drone"})
            WaveScheduler(m, flying)
        except (ValueError, KeyError):
            continue
        return data
    raise RuntimeError("Не удалось сгенерировать проходимую карту")


def _spread_rows(height: int, lanes: int, rng: random.Random) -> list[int]:
    usable = list(range(1, height - 1))
    if lanes == 1:
        return [rng.choice(usable)]
    step = len(usable) // lanes
    return sorted(rng.choice(usable[i * step:(i + 1) * step])
                  for i in range(lanes))


def _carve_lane(grid, start, goal, width, height, rng,
                base_ax) -> set[tuple[int, int]] | None:
    """Случайное блуждание к базе с уклоном в её сторону; режет дорогу."""
    cells = set()
    col, row = start
    cur = offset_to_axial(col, row)
    cells.add((col, row))
    grid[row][col] = "."
    for _ in range(width * height * 4):
        if cur == base_ax:
            return cells
        options = []
        for nb in neighbors(cur):
            from .hexmath import axial_to_offset
            c, r = axial_to_offset(nb)
            if 1 <= c < width - 1 and 1 <= r < height - 1 or nb == base_ax:
                d_now = hex_distance(cur, base_ax)
                d_nb = hex_distance(nb, base_ax)
                weight = 6 if d_nb < d_now else (2 if d_nb == d_now else 1)
                options.append((nb, (c, r), weight))
        if not options:
            return None
        total = sum(w for _, _, w in options)
        pick = rng.uniform(0, total)
        acc = 0.0
        for nb, cell, w in options:
            acc += w
            if pick <= acc:
                cur = nb
                cells.add(cell)
                grid[cell[1]][cell[0]] = "."
                break
    return None


def _add_high_ground(grid, road_cells, width, height, rng):
    placed = 0
    limit = max(3, len(road_cells) // 6)
    coords = [(c, r) for r in range(height) for c in range(width)
              if grid[r][c] == "#"]
    rng.shuffle(coords)
    for c, r in coords:
        if placed >= limit:
            break
        h = offset_to_axial(c, r)
        from .hexmath import axial_to_offset
        near_road = sum(
            1 for nb in neighbors(h)
            if axial_to_offset(nb) in road_cells)
        if near_road >= 2 and rng.random() < 0.75:
            grid[r][c] = "H"
            placed += 1


def _add_pits(grid, road_cells, width, height, rng):
    for r in range(1, height - 1):
        for c in range(1, width - 1):
            if grid[r][c] == "#" and rng.random() < 0.08:
                grid[r][c] = "O"


def _make_waves(n_spawns: int, difficulty: int, rng: random.Random,
                tiers: list | None = None) -> list:
    tiers = tiers or ENEMY_TIERS
    waves = []
    n_waves = 3 + difficulty
    for wi in range(n_waves):
        budget = (wi + 1) * (3 + difficulty * 2)
        tier_cap = min(len(tiers) - 1,
                       (wi * len(tiers)) // n_waves + difficulty // 3)
        pool = [ec for t in tiers[:tier_cap + 1] for ec in t]
        spawns = []
        # босс (5-й уровень) только в финале на высокой сложности
        if wi == n_waves - 1 and difficulty >= 4 and tiers[4]:
            boss, boss_cost = rng.choice(tiers[4])
            spawns.append({"enemy": boss, "count": 1,
                           "spawn": "1", "delay": 8})
            budget -= boss_cost
        delay_acc = 0.0
        while budget > 0 and len(spawns) < 5:
            eid, cost = rng.choice(pool)
            count = max(1, min(5, budget // cost, rng.randint(1, 4)))
            spawns.append({
                "enemy": eid, "count": count,
                "interval": round(rng.uniform(1.5, 3.0), 1),
                "spawn": str(rng.randint(1, n_spawns)),
                "delay": round(delay_acc, 1),
            })
            budget -= cost * count
            delay_acc += rng.uniform(3, 7)
        waves.append({"delay": 8 if wi else 4, "spawns": spawns})
    return waves
