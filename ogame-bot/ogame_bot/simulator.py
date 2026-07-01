"""Офлайн-симулятор экономики и флота OGame.

Моделирует во времени: накопление ресурсов, очереди зданий/исследований/верфи,
полёты флота (транспорт, развёртывание, колонизация, fleetsave) и атаки.
Используется для тестов и демо-режима без реального аккаунта (и риска бана).
"""
from __future__ import annotations

import heapq
import itertools
import random
from dataclasses import dataclass, field
from typing import Callable, List, Optional, Tuple

from . import economy
from .client import GameClient
from .data import BUILDINGS, RESEARCH, SHIPS
from .fleet import FleetMission
from .models import Attack, Coords, GameState, PlanetState, Resources


@dataclass(order=True)
class _Event:
    time: float
    seq: int
    kind: str = field(compare=False)
    payload: dict = field(compare=False, default_factory=dict)


class SimulatedGameClient(GameClient):
    def __init__(
        self,
        state: GameState,
        universe_speed: int = 1,
        research_speed: int = 1,
        energy_tech: int = 0,
        clock: Optional[Callable[[], float]] = None,
        rng: Optional[random.Random] = None,
    ):
        self.state = state
        self.universe_speed = universe_speed
        self.research_speed = research_speed
        self.energy_tech = energy_tech
        self._events: List[_Event] = []
        self._seq = itertools.count()
        self._now = 0.0
        self._external_clock = clock
        self._rng = rng or random.Random(42)
        self._colony_counter = itertools.count(2)

    # --- Время -------------------------------------------------------------
    def now(self) -> float:
        if self._external_clock is not None:
            return self._external_clock()
        return self._now

    def _schedule(self, time: float, kind: str, **payload) -> None:
        heapq.heappush(self._events, _Event(time, next(self._seq), kind, payload))

    def advance(self, seconds: float) -> None:
        target = self._now + seconds
        while self._events and self._events[0].time <= target:
            ev = heapq.heappop(self._events)
            self._accrue_to(ev.time)
            self._handle(ev)
        self._accrue_to(target)

    def _accrue_to(self, t: float) -> None:
        dt = t - self._now
        if dt <= 0:
            self._now = max(self._now, t)
            return
        plasma = self.state.research_level("plasma")
        for p in self.state.planets:
            if p.is_moon:
                continue
            prod = economy.compute_production(p, self.energy_tech, plasma)
            cap = economy.planet_capacity(p)
            hours = dt / 3600.0
            r = p.resources
            r.metal = min(cap.metal, max(0.0, r.metal + prod.metal * hours))
            r.crystal = min(cap.crystal, max(0.0, r.crystal + prod.crystal * hours))
            r.deuterium = min(cap.deuterium, max(0.0, r.deuterium + prod.deuterium * hours))
        self._now = t

    # --- Обработка событий -------------------------------------------------
    def _handle(self, ev: _Event) -> None:
        getattr(self, f"_on_{ev.kind}")(ev.payload)

    def _on_building_done(self, pl):
        p = self._planet(pl["planet_id"])
        if p:
            p.levels[pl["key"]] = pl["level"]
            p.is_busy = False
            p.busy_until = None

    def _on_research_done(self, pl):
        self.state.research[pl["key"]] = pl["level"]
        self.state.research_busy = False
        self.state.research_busy_until = None

    def _on_ship_done(self, pl):
        p = self._planet(pl["planet_id"])
        if p:
            p.ships[pl["key"]] = p.ship_count(pl["key"]) + pl["amount"]

    def _on_fleet_arrive(self, pl):
        m: FleetMission = pl["mission"]
        if m.mission == "colonization":
            self._create_colony(m)
            self._return_ships(m, drop_colony_ship=True)
            return
        dest = self._planet_by_coords(m.target_coords)
        if dest is not None:
            dest.resources.add(m.resources)
            if m.mission == "deployment":
                for k, c in m.ships.items():
                    dest.ships[k] = dest.ship_count(k) + c
                return
        # transport / fleetsave -> корабли возвращаются на базу.
        self._schedule(self.now() + pl["flight"], "fleet_return",
                       mission=m, carry=Resources() if m.mission == "transport"
                       else m.resources)

    def _on_fleet_return(self, pl):
        m: FleetMission = pl["mission"]
        origin = self._planet(m.origin_id)
        if origin:
            for k, c in m.ships.items():
                origin.ships[k] = origin.ship_count(k) + c
            origin.resources.add(pl.get("carry", Resources()))

    def _on_attack_hit(self, pl):
        p = self._planet(pl["planet_id"])
        if p:
            # Незащищённые ресурсы частично разграблены.
            r = p.resources
            r.metal *= 0.5
            r.crystal *= 0.5
            r.deuterium *= 0.5
        self.state.attacks = [a for a in self.state.attacks
                              if not (a.planet_id == pl["planet_id"]
                                      and abs(a.arrival_time - pl["at"]) < 1)]

    # --- Колонизация -------------------------------------------------------
    def _create_colony(self, m: FleetMission) -> None:
        pid = f"colony{next(self._colony_counter)}"
        new = PlanetState(
            id=pid, name="Колония", coords=m.target_coords,
            temperature=self._rng.randint(-20, 60),
            resources=Resources(500, 500, 0), levels={}, ships={},
        )
        self.state.planets.append(new)

    def _return_ships(self, m: FleetMission, drop_colony_ship: bool) -> None:
        ships = dict(m.ships)
        if drop_colony_ship and "colony_ship" in ships:
            ships["colony_ship"] -= 1
            if ships["colony_ship"] <= 0:
                del ships["colony_ship"]
        if ships:
            ret = FleetMission(m.origin_id, m.target_coords, "transport", ships)
            self._schedule(self.now() + self._flight_for(m), "fleet_return",
                           mission=ret, carry=Resources())

    # --- Вспомогательное ---------------------------------------------------
    def _planet(self, pid: str) -> Optional[PlanetState]:
        return next((p for p in self.state.planets if p.id == pid), None)

    def _planet_by_coords(self, coords: str) -> Optional[PlanetState]:
        return next((p for p in self.state.planets if p.coords == coords), None)

    def _flight_for(self, m: FleetMission) -> float:
        origin = self._planet(m.origin_id)
        a = Coords.parse(origin.coords) if origin and origin.coords else Coords(1, 1, 1)
        b = Coords.parse(m.target_coords)
        speed = min(SHIPS[k].speed for k in m.ships) if m.ships else 5000
        dist = economy.fleet_distance(a, b)
        return economy.fleet_flight_seconds(dist, speed, m.speed_percent,
                                            self.universe_speed)

    # --- Реализация GameClient --------------------------------------------
    def login(self) -> None:
        return None

    def get_state(self) -> GameState:
        return self.state

    def refresh(self, planet: PlanetState) -> PlanetState:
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
            cost, planet.level("robotics_factory"),
            planet.level("nanite_factory"), self.universe_speed,
        )
        planet.is_busy = True
        planet.busy_until = self.now() + bt
        self._schedule(planet.busy_until, "building_done",
                       planet_id=planet.id, key=building_key, level=target)
        return True

    def research(self, key: str, tech_id: int) -> bool:
        if self.state.research_busy:
            return False
        home = self.state.homeworld()
        if home is None:
            return False
        r = RESEARCH[key]
        target = self.state.research_level(key) + 1
        cost = r.cost(target)
        if not home.resources.can_afford(cost):
            return False
        home.resources.subtract(cost)
        rt = economy.research_time_seconds(
            cost, home.level("research_lab"), self.research_speed)
        self.state.research_busy = True
        self.state.research_busy_until = self.now() + rt
        self._schedule(self.state.research_busy_until, "research_done",
                       key=key, level=target)
        return True

    def build_ship(self, planet, key, tech_id, amount=1) -> bool:
        s = SHIPS[key]
        total = s.cost.scaled(amount)
        if not planet.resources.can_afford(total):
            return False
        planet.resources.subtract(total)
        per = economy.ship_build_time_seconds(
            s.cost, planet.level("shipyard"),
            planet.level("nanite_factory"), self.universe_speed)
        self._schedule(self.now() + per * amount, "ship_done",
                       planet_id=planet.id, key=key, amount=amount)
        return True

    def send_fleet(self, mission: FleetMission) -> bool:
        origin = self._planet(mission.origin_id)
        if origin is None:
            return False
        for k, c in mission.ships.items():
            if origin.ship_count(k) < c:
                return False
        if not origin.resources.can_afford(mission.resources):
            return False
        for k, c in mission.ships.items():
            origin.ships[k] = origin.ship_count(k) - c
        origin.resources.subtract(mission.resources)
        flight = self._flight_for(mission)
        self._schedule(self.now() + flight, "fleet_arrive",
                       mission=mission, flight=flight)
        return True

    def scan_empty_slots(self, near: Coords, max_results: int = 20) -> List[Coords]:
        occupied = {p.coords for p in self.state.planets}
        out: List[Coords] = []
        for ds in range(0, 6):
            for system in {near.system - ds, near.system + ds}:
                if system < 1 or system > 499:
                    continue
                for pos in range(4, 13):
                    c = Coords(near.galaxy, system, pos)
                    if str(c) not in occupied:
                        out.append(c)
                        if len(out) >= max_results:
                            return out
        return out

    def inject_attack(self, planet_id: str, in_seconds: float) -> None:
        t = self.now() + in_seconds
        self.state.attacks.append(Attack(planet_id, t))
        self._schedule(t, "attack_hit", planet_id=planet_id, at=t)

    def close(self) -> None:
        return None


# --- Фабрики состояний для демо/тестов -------------------------------------

def make_starter_planet(planet_id: str = "home", temperature: int = 30,
                        coords: str = "1:200:8") -> PlanetState:
    return PlanetState(
        id=planet_id, name="Главная планета", coords=coords,
        temperature=temperature, resources=Resources(500, 500, 0),
        levels={}, ships={}, is_homeworld=True,
    )


def make_starter_state(temperature: int = 30) -> GameState:
    return GameState(planets=[make_starter_planet(temperature=temperature)], research={})
