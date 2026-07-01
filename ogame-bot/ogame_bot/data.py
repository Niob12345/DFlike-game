"""Игровые данные OGame: список построек, их стоимости и technology-id.

Все значения соответствуют классическому балансу OGame (universe speed = 1).
Стоимость уровня L считается как base * factor**(L-1).
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict


@dataclass(frozen=True)
class Cost:
    """Стоимость в ресурсах."""
    metal: float = 0.0
    crystal: float = 0.0
    deuterium: float = 0.0

    def scaled(self, factor: float) -> "Cost":
        return Cost(self.metal * factor, self.crystal * factor, self.deuterium * factor)

    def total(self, weights: "ResourceWeights | None" = None) -> float:
        if weights is None:
            weights = ResourceWeights()
        return (
            self.metal * weights.metal
            + self.crystal * weights.crystal
            + self.deuterium * weights.deuterium
        )

    def as_dict(self) -> Dict[str, float]:
        return {"metal": self.metal, "crystal": self.crystal, "deuterium": self.deuterium}


@dataclass(frozen=True)
class ResourceWeights:
    """Относительная ценность ресурсов (deuterium ценнее всего)."""
    metal: float = 1.0
    crystal: float = 1.5
    deuterium: float = 3.0


@dataclass(frozen=True)
class Building:
    key: str
    name: str
    tech_id: int
    category: str  # "supply" | "facility"
    base_cost: Cost
    factor: float

    def cost(self, target_level: int) -> Cost:
        """Стоимость постройки уровня target_level (1 = первый уровень)."""
        if target_level < 1:
            return Cost()
        return self.base_cost.scaled(self.factor ** (target_level - 1))


# --- Реестр построек -------------------------------------------------------
# tech_id соответствуют реальным id в DOM OGame (используются в browser.py).

BUILDINGS: Dict[str, Building] = {
    # Шахты и энергетика (вкладка "Сооружения")
    "metal_mine": Building(
        "metal_mine", "Рудник металла", 1, "supply", Cost(60, 15, 0), 1.5
    ),
    "crystal_mine": Building(
        "crystal_mine", "Рудник кристалла", 2, "supply", Cost(48, 24, 0), 1.6
    ),
    "deuterium_synthesizer": Building(
        "deuterium_synthesizer", "Синтезатор дейтерия", 3, "supply", Cost(225, 75, 0), 1.5
    ),
    "solar_plant": Building(
        "solar_plant", "Солнечная электростанция", 4, "supply", Cost(75, 30, 0), 1.5
    ),
    "fusion_reactor": Building(
        "fusion_reactor", "Термоядерная электростанция", 12, "supply", Cost(900, 360, 180), 1.8
    ),
    "metal_storage": Building(
        "metal_storage", "Хранилище металла", 22, "supply", Cost(1000, 0, 0), 2.0
    ),
    "crystal_storage": Building(
        "crystal_storage", "Хранилище кристалла", 23, "supply", Cost(1000, 500, 0), 2.0
    ),
    "deuterium_tank": Building(
        "deuterium_tank", "Ёмкость дейтерия", 24, "supply", Cost(1000, 1000, 0), 2.0
    ),
    # Сооружения (вкладка "Постройки")
    "robotics_factory": Building(
        "robotics_factory", "Фабрика роботов", 14, "facility", Cost(400, 120, 200), 2.0
    ),
    "nanite_factory": Building(
        "nanite_factory", "Фабрика нанитов", 15, "facility", Cost(1_000_000, 500_000, 100_000), 2.0
    ),
    "shipyard": Building(
        "shipyard", "Верфь", 21, "facility", Cost(400, 200, 100), 2.0
    ),
    "research_lab": Building(
        "research_lab", "Исследовательская лаборатория", 31, "facility", Cost(200, 400, 200), 2.0
    ),
}

@dataclass(frozen=True)
class Ship:
    key: str
    name: str
    tech_id: int
    cost: Cost
    cargo: int          # грузовместимость
    speed: int          # базовая скорость
    fuel: int           # расход дейтерия (база)


@dataclass(frozen=True)
class Research:
    key: str
    name: str
    tech_id: int
    base_cost: Cost
    factor: float

    def cost(self, target_level: int) -> Cost:
        if target_level < 1:
            return Cost()
        return self.base_cost.scaled(self.factor ** (target_level - 1))


# --- Корабли (нужны для флота и колонизации) -------------------------------
SHIPS: Dict[str, Ship] = {
    "small_cargo": Ship("small_cargo", "Малый транспорт", 202, Cost(2000, 2000, 0), 5000, 5000, 10),
    "large_cargo": Ship("large_cargo", "Большой транспорт", 203, Cost(6000, 6000, 0), 25000, 7500, 50),
    "colony_ship": Ship("colony_ship", "Колонизатор", 208, Cost(10000, 20000, 10000), 7500, 2500, 1000),
    "recycler": Ship("recycler", "Переработчик", 209, Cost(10000, 6000, 2000), 20000, 2000, 300),
    "espionage_probe": Ship("espionage_probe", "Шпионский зонд", 210, Cost(0, 1000, 0), 0, 100_000_000, 1),
}

# --- Исследования ----------------------------------------------------------
RESEARCH: Dict[str, Research] = {
    "energy": Research("energy", "Энергетическая технология", 113, Cost(0, 800, 400), 2.0),
    "laser": Research("laser", "Лазерная технология", 120, Cost(200, 100, 0), 2.0),
    "ion": Research("ion", "Ионная технология", 121, Cost(1000, 300, 100), 2.0),
    "hyperspace": Research("hyperspace", "Гиперпространственная технология", 114, Cost(0, 4000, 2000), 2.0),
    "plasma": Research("plasma", "Плазменная технология", 122, Cost(2000, 4000, 1000), 2.0),
    "combustion_drive": Research("combustion_drive", "Реактивный двигатель", 115, Cost(400, 0, 600), 2.0),
    "impulse_drive": Research("impulse_drive", "Импульсный двигатель", 117, Cost(2000, 4000, 600), 2.0),
    "hyperspace_drive": Research("hyperspace_drive", "Гиперпространственный двигатель", 118, Cost(10000, 20000, 6000), 2.0),
    "espionage": Research("espionage", "Шпионаж", 106, Cost(200, 1000, 200), 2.0),
    "computer": Research("computer", "Компьютерная технология", 108, Cost(0, 400, 600), 2.0),
    "astrophysics": Research("astrophysics", "Астрофизика", 124, Cost(4000, 8000, 4000), 1.75),
    "intergalactic_research_network": Research(
        "intergalactic_research_network", "Межгалактическая исследовательская сеть",
        123, Cost(240000, 400000, 160000), 2.0),
    "weapons": Research("weapons", "Оружейная технология", 109, Cost(800, 200, 0), 2.0),
    "shielding": Research("shielding", "Щитовая технология", 110, Cost(200, 600, 0), 2.0),
    "armor": Research("armor", "Броневая технология", 111, Cost(1000, 0, 0), 2.0),
}


def ship_by_tech_id(tech_id: int) -> Ship | None:
    for s in SHIPS.values():
        if s.tech_id == tech_id:
            return s
    return None


def research_by_tech_id(tech_id: int) -> Research | None:
    for r in RESEARCH.values():
        if r.tech_id == tech_id:
            return r
    return None


# Ключи шахт в порядке приоритета по умолчанию.
MINES = ["metal_mine", "crystal_mine", "deuterium_synthesizer"]
STORAGES = {
    "metal": "metal_storage",
    "crystal": "crystal_storage",
    "deuterium": "deuterium_tank",
}


def building_by_tech_id(tech_id: int) -> Building | None:
    for b in BUILDINGS.values():
        if b.tech_id == tech_id:
            return b
    return None
