"""Расчёт экономики OGame: добыча, энергия, ёмкость хранилищ, время стройки.

Формулы соответствуют классическому балансу OGame (universe speed = 1).
Всё чистые функции — легко тестировать без браузера.
"""
from __future__ import annotations

import math
from dataclasses import dataclass

from .data import BUILDINGS, Cost
from .models import PlanetState, Resources

# Базовая добыча планеты (уровень рудника 0).
BASE_METAL = 30.0
BASE_CRYSTAL = 15.0
BASE_DEUTERIUM = 0.0


@dataclass
class Production:
    """Добыча ресурсов в час с учётом дефицита энергии."""
    metal: float
    crystal: float
    deuterium: float
    energy_produced: float
    energy_consumed: float

    @property
    def energy_available(self) -> float:
        return self.energy_produced - self.energy_consumed

    @property
    def efficiency(self) -> float:
        """Доля выработки шахт при нехватке энергии (0..1)."""
        if self.energy_consumed <= 0:
            return 1.0
        return min(1.0, self.energy_produced / self.energy_consumed)


def _mine_raw(base: float, level: int) -> float:
    if level <= 0:
        return 0.0
    return base * level * (1.1 ** level)


def metal_production(level: int) -> float:
    return _mine_raw(30.0, level)


def crystal_production(level: int) -> float:
    return _mine_raw(20.0, level)


def deuterium_production(level: int, temperature: int) -> float:
    if level <= 0:
        return 0.0
    temp_factor = 1.44 - 0.004 * temperature
    return _mine_raw(10.0, level) * temp_factor


def solar_plant_energy(level: int) -> float:
    return _mine_raw(20.0, level)


def fusion_reactor_energy(level: int, energy_tech: int = 0) -> float:
    if level <= 0:
        return 0.0
    return 30.0 * level * ((1.05 + 0.01 * energy_tech) ** level)


def fusion_deuterium_consumption(level: int) -> float:
    if level <= 0:
        return 0.0
    return 10.0 * level * (1.1 ** level)


def _energy_consumption(level: int, base: float) -> float:
    if level <= 0:
        return 0.0
    return base * level * (1.1 ** level)


def compute_production(planet: PlanetState, energy_tech: int = 0) -> Production:
    """Полная добыча планеты в час с учётом дефицита энергии."""
    mm = planet.level("metal_mine")
    cm = planet.level("crystal_mine")
    dm = planet.level("deuterium_synthesizer")
    sp = planet.level("solar_plant")
    fr = planet.level("fusion_reactor")

    energy_produced = solar_plant_energy(sp) + fusion_reactor_energy(fr, energy_tech)
    energy_consumed = (
        _energy_consumption(mm, 10.0)
        + _energy_consumption(cm, 10.0)
        + _energy_consumption(dm, 20.0)
    )

    eff = min(1.0, energy_produced / energy_consumed) if energy_consumed > 0 else 1.0

    metal = BASE_METAL + metal_production(mm) * eff
    crystal = BASE_CRYSTAL + crystal_production(cm) * eff
    deuterium = (
        BASE_DEUTERIUM
        + deuterium_production(dm, planet.temperature) * eff
        - fusion_deuterium_consumption(fr)
    )

    return Production(metal, crystal, deuterium, energy_produced, energy_consumed)


def storage_capacity(level: int) -> float:
    """Ёмкость хранилища для заданного уровня."""
    return 5000.0 * math.floor(2.5 * math.exp(20.0 * level / 33.0))


def planet_capacity(planet: PlanetState) -> Resources:
    return Resources(
        metal=storage_capacity(planet.level("metal_storage")),
        crystal=storage_capacity(planet.level("crystal_storage")),
        deuterium=storage_capacity(planet.level("deuterium_tank")),
    )


def build_time_seconds(
    cost: Cost,
    robotics_level: int = 0,
    nanite_level: int = 0,
    universe_speed: int = 1,
) -> float:
    """Время постройки в секундах (классическая формула OGame)."""
    structural = cost.metal + cost.crystal
    divisor = 2500.0 * (1 + robotics_level) * (2 ** nanite_level) * universe_speed
    hours = structural / divisor
    return max(1.0, hours * 3600.0)


def time_to_afford(planet: PlanetState, cost: Cost, prod: Production) -> float:
    """Сколько секунд ждать, пока накопятся ресурсы на cost. inf если недостижимо."""
    needs = {
        "metal": cost.metal - planet.resources.metal,
        "crystal": cost.crystal - planet.resources.crystal,
        "deuterium": cost.deuterium - planet.resources.deuterium,
    }
    rates = {"metal": prod.metal, "crystal": prod.crystal, "deuterium": prod.deuterium}
    wait = 0.0
    for res, need in needs.items():
        if need <= 0:
            continue
        rate = rates[res]
        if rate <= 0:
            return math.inf
        wait = max(wait, need / rate * 3600.0)
    return wait
