"""Механики флота: грузовые расчёты, балансировка колоний, эвакуация ресурсов.

Бот видит ресурсы и флот на всех планетах и может:
  * равномерно развивать колонии, перевозя излишки богатых планет к отстающим;
  * при обнаружении входящей атаки эвакуировать ресурсы (вывезти на свою
    планету) или сделать fleetsave — классический приём «спасения флота».
"""
from __future__ import annotations

import math
from dataclasses import dataclass, field
from typing import Dict, List, Optional

from . import economy
from .data import SHIPS
from .models import Attack, Coords, GameState, PlanetState, Resources

# Грузовые корабли в порядке предпочтения для перевозок.
CARGO_SHIPS = ["large_cargo", "small_cargo"]


@dataclass
class FleetMission:
    origin_id: str
    target_coords: str
    mission: str               # "transport" | "deployment" | "colonization" | "fleetsave"
    ships: Dict[str, int]
    resources: Resources = field(default_factory=Resources)
    speed_percent: int = 100
    reason: str = ""

    def __str__(self) -> str:
        r = self.resources
        return (
            f"{self.mission} {self.origin_id}->{self.target_coords} "
            f"ships={self.ships} res(M:{r.metal:.0f} C:{r.crystal:.0f} D:{r.deuterium:.0f}) "
            f"[{self.reason}]"
        )


def total_cargo_capacity(ships: Dict[str, int], hyperspace_tech: int = 0) -> int:
    """Суммарная грузовместимость набора кораблей (с учётом гиперпростр. тех.)."""
    bonus = 1.0 + 0.05 * hyperspace_tech
    cap = 0.0
    for key, count in ships.items():
        ship = SHIPS.get(key)
        if ship:
            cap += ship.cargo * count * bonus
    return int(cap)


def ships_for_amount(amount: float, available: Dict[str, int],
                     hyperspace_tech: int = 0) -> Dict[str, int]:
    """Подобрать минимальный набор грузовиков под объём amount из имеющихся."""
    bonus = 1.0 + 0.05 * hyperspace_tech
    chosen: Dict[str, int] = {}
    remaining = amount
    for key in CARGO_SHIPS:
        if remaining <= 0:
            break
        have = available.get(key, 0)
        if have <= 0:
            continue
        cap = SHIPS[key].cargo * bonus
        need = min(have, math.ceil(remaining / cap))
        if need > 0:
            chosen[key] = need
            remaining -= need * cap
    return chosen


def _loadable(resources: Resources, capacity: int) -> Resources:
    """Сколько ресурсов влезет в capacity (приоритет: дейтерий, кристалл, металл)."""
    out = Resources()
    cap = float(capacity)
    for attr in ("deuterium", "crystal", "metal"):
        have = getattr(resources, attr)
        take = min(have, cap)
        setattr(out, attr, take)
        cap -= take
        if cap <= 0:
            break
    return out


# --- Эвакуация / fleetsave -------------------------------------------------

def nearest_own_planet(state: GameState, planet: PlanetState) -> Optional[PlanetState]:
    others = [p for p in state.planets if p.id != planet.id and not p.is_moon]
    if not others:
        return None
    origin = Coords.parse(planet.coords) if planet.coords else Coords(1, 1, 1)
    return min(
        others,
        key=lambda p: economy.fleet_distance(origin, Coords.parse(p.coords))
        if p.coords else 1_000_000,
    )


def evacuation_mission(state: GameState, planet: PlanetState,
                       hyperspace_tech: int = 0) -> Optional[FleetMission]:
    """План эвакуации ресурсов с атакуемой планеты.

    Грузим максимум ресурсов на имеющиеся транспорты и отправляем на ближайшую
    свою планету (deployment). Если своих планет нет — fleetsave «в космос».
    """
    cargo_ships = {k: planet.ship_count(k) for k in CARGO_SHIPS if planet.ship_count(k) > 0}
    if not cargo_ships:
        return None  # нечем вывозить
    capacity = total_cargo_capacity(cargo_ships, hyperspace_tech)
    if capacity <= 0:
        return None
    cargo = _loadable(planet.resources, capacity)
    used = ships_for_amount(cargo.total(), cargo_ships, hyperspace_tech)

    dest = nearest_own_planet(state, planet)
    if dest is not None:
        return FleetMission(
            planet.id, dest.coords, "deployment", used, cargo,
            speed_percent=100, reason="эвакуация: атака",
        )
    # Нет своих планет — fleetsave на дальние координаты с возвратом.
    origin = Coords.parse(planet.coords) if planet.coords else Coords(1, 1, 1)
    far = Coords(origin.galaxy, origin.system, 16 if origin.position != 16 else 15)
    return FleetMission(
        planet.id, str(far), "fleetsave", used, cargo,
        speed_percent=10, reason="fleetsave: атака",
    )


def planets_under_attack(state: GameState, now: float,
                         lead_seconds: float = 0.0) -> List[PlanetState]:
    """Планеты с входящей враждебной атакой (учитывая запас времени)."""
    ids = {
        a.planet_id for a in state.attacks
        if a.hostile and a.arrival_time - now <= max(0.0, lead_seconds) + 0.0
        and a.arrival_time >= now
    }
    return [p for p in state.planets if p.id in ids]


def estimate_loot(planet: PlanetState) -> float:
    """Ожидаемый грабёж при атаке: захватчик уносит до ~50% ресурсов."""
    return 0.5 * planet.resources.total()


def worth_reacting(planet: PlanetState, min_loot: float) -> bool:
    """Стоит ли вообще реагировать на атаку по этой планете.

    Если потенциальный грабёж меньше порога — ущерб невелик, будить бота и
    гонять флот нет смысла (ресурсы всё равно почти пусты).
    """
    return estimate_loot(planet) >= min_loot


def next_hostile_attack(state: GameState, now: float, min_loot: float):
    """Ближайшая враждебная атака, ради которой стоит реагировать, или None."""
    upcoming = []
    for a in state.attacks:
        if not a.hostile or a.arrival_time < now:
            continue
        planet = next((p for p in state.planets if p.id == a.planet_id), None)
        if planet is not None and worth_reacting(planet, min_loot):
            upcoming.append(a)
    return min(upcoming, key=lambda a: a.arrival_time) if upcoming else None


# --- Балансировка для равномерного развития колоний ------------------------

def _spare(planet: PlanetState) -> float:
    """Свободные ресурсы планеты (грубо: металл + кристалл)."""
    return planet.resources.metal + planet.resources.crystal


def balance_mission(state: GameState, min_transfer: float = 50_000,
                    hyperspace_tech: int = 0) -> Optional[FleetMission]:
    """Перевозка излишков с самой богатой планеты на самую бедную колонию.

    Помогает развивать колонии равномерно. Возвращает None, если разрыв мал
    или у богатой планеты нет транспортов.
    """
    if len(state.planets) < 2:
        return None
    real = [p for p in state.planets if not p.is_moon]
    richest = max(real, key=_spare)
    poorest = min(real, key=_spare)
    if richest.id == poorest.id:
        return None
    gap = _spare(richest) - _spare(poorest)
    if gap < min_transfer:
        return None

    cargo_ships = {k: richest.ship_count(k) for k in CARGO_SHIPS if richest.ship_count(k) > 0}
    if not cargo_ships:
        return None
    capacity = total_cargo_capacity(cargo_ships, hyperspace_tech)
    # Перевозим половину разрыва, но не больше вместимости и наличия.
    amount = min(gap / 2.0, capacity, _spare(richest))
    if amount < min_transfer:
        return None
    cargo = _loadable(richest.resources, int(amount))
    used = ships_for_amount(cargo.total(), cargo_ships, hyperspace_tech)
    return FleetMission(
        richest.id, poorest.coords, "transport", used, cargo,
        reason="балансировка колоний",
    )
