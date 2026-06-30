"""Модели состояния планеты, общие для симулятора и реального клиента."""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict, Optional


@dataclass
class Resources:
    metal: float = 0.0
    crystal: float = 0.0
    deuterium: float = 0.0

    def can_afford(self, cost) -> bool:
        return (
            self.metal >= cost.metal
            and self.crystal >= cost.crystal
            and self.deuterium >= cost.deuterium
        )

    def subtract(self, cost) -> None:
        self.metal -= cost.metal
        self.crystal -= cost.crystal
        self.deuterium -= cost.deuterium


@dataclass
class PlanetState:
    """Снимок состояния одной планеты."""
    id: str
    name: str
    coords: str  # "1:234:5"
    temperature: int = 30  # макс. температура, влияет на дейтерий
    resources: Resources = field(default_factory=Resources)
    # Уровни всех построек: ключ из data.BUILDINGS -> уровень.
    levels: Dict[str, int] = field(default_factory=dict)
    # Идёт ли стройка прямо сейчас и до какого времени (epoch seconds).
    is_busy: bool = False
    busy_until: Optional[float] = None
    is_moon: bool = False

    def level(self, key: str) -> int:
        return self.levels.get(key, 0)


@dataclass
class BuildOrder:
    """Решение стратегии: что строить следующим."""
    building_key: str
    tech_id: int
    target_level: int
    cost: object  # data.Cost
    reason: str

    def __str__(self) -> str:
        return (
            f"{self.building_key} -> ур.{self.target_level} "
            f"(M:{self.cost.metal:.0f} C:{self.cost.crystal:.0f} "
            f"D:{self.cost.deuterium:.0f}) [{self.reason}]"
        )
