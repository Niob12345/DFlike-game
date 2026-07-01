"""Модели состояния, общие для симулятора и реального клиента."""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict, List, Optional


@dataclass
class Resources:
    metal: float = 0.0
    crystal: float = 0.0
    deuterium: float = 0.0

    def can_afford(self, cost) -> bool:
        eps = 1e-6  # допуск на ошибки округления float
        return (
            self.metal >= cost.metal - eps
            and self.crystal >= cost.crystal - eps
            and self.deuterium >= cost.deuterium - eps
        )

    def subtract(self, cost) -> None:
        self.metal -= cost.metal
        self.crystal -= cost.crystal
        self.deuterium -= cost.deuterium

    def add(self, other: "Resources") -> None:
        self.metal += other.metal
        self.crystal += other.crystal
        self.deuterium += other.deuterium

    def total(self) -> float:
        return self.metal + self.crystal + self.deuterium


@dataclass
class Coords:
    galaxy: int
    system: int
    position: int

    def __str__(self) -> str:
        return f"{self.galaxy}:{self.system}:{self.position}"

    @staticmethod
    def parse(text: str) -> "Coords":
        g, s, p = (int(x) for x in text.replace("[", "").replace("]", "").split(":"))
        return Coords(g, s, p)


@dataclass
class Attack:
    """Входящая атака на планету."""
    planet_id: str
    arrival_time: float   # epoch seconds
    hostile: bool = True


@dataclass
class PlanetState:
    """Снимок состояния одной планеты."""
    id: str
    name: str
    coords: str  # "1:234:5"
    temperature: int = 30
    fields_max: int = 163          # макс. полей (зависит от позиции/размера)
    resources: Resources = field(default_factory=Resources)
    levels: Dict[str, int] = field(default_factory=dict)   # постройки
    ships: Dict[str, int] = field(default_factory=dict)     # флот на планете
    is_busy: bool = False                  # идёт стройка зданий
    busy_until: Optional[float] = None
    is_moon: bool = False
    is_homeworld: bool = False

    def level(self, key: str) -> int:
        return self.levels.get(key, 0)

    def ship_count(self, key: str) -> int:
        return self.ships.get(key, 0)


@dataclass
class GameState:
    """Состояние всего аккаунта (исследования — общие на аккаунт)."""
    planets: List[PlanetState] = field(default_factory=list)
    research: Dict[str, int] = field(default_factory=dict)
    research_busy: bool = False
    research_busy_until: Optional[float] = None
    attacks: List[Attack] = field(default_factory=list)

    def research_level(self, key: str) -> int:
        return self.research.get(key, 0)

    def homeworld(self) -> Optional[PlanetState]:
        for p in self.planets:
            if p.is_homeworld:
                return p
        return self.planets[0] if self.planets else None

    def colonies(self) -> List[PlanetState]:
        return [p for p in self.planets if not p.is_homeworld and not p.is_moon]


@dataclass
class BuildOrder:
    """Решение стратегии: что строить/исследовать следующим."""
    kind: str            # "building" | "research" | "ship"
    key: str
    tech_id: int
    target_level: int
    cost: object         # data.Cost
    reason: str
    amount: int = 1      # для кораблей

    def __str__(self) -> str:
        c = self.cost
        suffix = f"ур.{self.target_level}" if self.kind != "ship" else f"x{self.amount}"
        return (
            f"[{self.kind}] {self.key} -> {suffix} "
            f"(M:{c.metal:.0f} C:{c.crystal:.0f} D:{c.deuterium:.0f}) [{self.reason}]"
        )
