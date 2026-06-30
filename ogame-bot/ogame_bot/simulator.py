"""Офлайн-симулятор экономики OGame.

Моделирует накопление ресурсов, очередь строительства и завершение построек
во времени. Используется для тестов и для демо-режима `run.py simulate`,
чтобы увидеть решения бота без реального аккаунта (и без риска бана).
"""
from __future__ import annotations

import time
from dataclasses import dataclass, field
from typing import Callable, List, Optional

from . import economy
from .client import GameClient
from .data import BUILDINGS
from .models import PlanetState, Resources


@dataclass
class _Construction:
    planet_id: str
    building_key: str
    target_level: int
    finish_at: float


class SimulatedGameClient(GameClient):
    """Детерминированная симуляция с собственными виртуальными часами."""

    def __init__(
        self,
        planets: List[PlanetState],
        universe_speed: int = 1,
        energy_tech: int = 0,
        clock: Optional[Callable[[], float]] = None,
    ):
        self._planets = planets
        self.universe_speed = universe_speed
        self.energy_tech = energy_tech
        self._queue: List[_Construction] = []
        self._now = 0.0
        # clock=None -> используем внутренние виртуальные часы (для тестов).
        self._external_clock = clock

    # --- Виртуальное время -------------------------------------------------
    def now(self) -> float:
        if self._external_clock is not None:
            return self._external_clock()
        return self._now

    def advance(self, seconds: float) -> None:
        """Промотать виртуальное время вперёд (только для внутренних часов)."""
        target = self._now + seconds
        # Обрабатываем завершение построек по ходу времени.
        while True:
            pending = [c for c in self._queue if c.finish_at <= target]
            if not pending:
                break
            nxt = min(pending, key=lambda c: c.finish_at)
            self._accrue_to(nxt.finish_at)
            self._complete(nxt)
        self._accrue_to(target)

    def _accrue_to(self, t: float) -> None:
        dt = t - self._now
        if dt <= 0:
            self._now = max(self._now, t)
            return
        for p in self._planets:
            self._accrue_planet(p, dt)
        self._now = t

    def _accrue_planet(self, planet: PlanetState, dt_seconds: float) -> None:
        prod = economy.compute_production(planet, self.energy_tech)
        cap = economy.planet_capacity(planet)
        hours = dt_seconds / 3600.0
        r = planet.resources
        r.metal = min(cap.metal, max(0.0, r.metal + prod.metal * hours))
        r.crystal = min(cap.crystal, max(0.0, r.crystal + prod.crystal * hours))
        # Дейтерий может уходить в минус из-за термояд. реактора — не даём <0.
        r.deuterium = min(cap.deuterium, max(0.0, r.deuterium + prod.deuterium * hours))

    def _complete(self, c: _Construction) -> None:
        planet = self._planet(c.planet_id)
        if planet is not None:
            planet.levels[c.building_key] = c.target_level
            planet.is_busy = False
            planet.busy_until = None
        self._queue.remove(c)

    def _planet(self, planet_id: str) -> Optional[PlanetState]:
        for p in self._planets:
            if p.id == planet_id:
                return p
        return None

    # --- Реализация GameClient --------------------------------------------
    def login(self) -> None:
        return None

    def get_planets(self) -> List[PlanetState]:
        return self._planets

    def refresh(self, planet: PlanetState) -> PlanetState:
        # В симуляции состояние всегда актуально (накопление в advance()).
        return planet

    def build(self, planet: PlanetState, building_key: str, tech_id: int) -> bool:
        if planet.is_busy:
            return False
        b = BUILDINGS[building_key]
        target = planet.level(building_key) + 1
        cost = b.cost(target)
        if not planet.resources.can_afford(cost):
            return False
        planet.resources.subtract(cost)
        bt = economy.build_time_seconds(
            cost,
            robotics_level=planet.level("robotics_factory"),
            nanite_level=planet.level("nanite_factory"),
            universe_speed=self.universe_speed,
        )
        finish = self.now() + bt
        planet.is_busy = True
        planet.busy_until = finish
        self._queue.append(_Construction(planet.id, building_key, target, finish))
        return True

    def close(self) -> None:
        return None


def make_starter_planet(planet_id: str = "p1", temperature: int = 30) -> PlanetState:
    """Стартовая планета как в начале игры в OGame."""
    return PlanetState(
        id=planet_id,
        name="Главная планета",
        coords="1:1:1",
        temperature=temperature,
        resources=Resources(metal=500, crystal=500, deuterium=0),
        levels={},
    )
