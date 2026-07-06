"""
Building definitions.

Production buildings come in 5 tiers.  Higher tiers are faster (more crafts
per second) AND more efficient (they waste less input / squeeze out a small
output bonus), but cost more to build.  This is the "base factories of five
levels with different efficiency and speed" from the design.

Building kinds:
  extractor  -> pulls raw resources out of a deposit hex
  furnace    -> smelting / coking / alloying
  refinery   -> beneficiation / purification / waste reprocessing
  chemplant  -> petrochemistry / catalytic chemistry
  assembler  -> components & advanced modules
  warehouse  -> bulk storage buffer
  conveyor   -> transports items between hexes (spends the global budget)
"""

from dataclasses import dataclass, field


@dataclass(frozen=True)
class Tier:
    level: int
    speed: float        # craft-speed multiplier (crafts/sec scaling)
    efficiency: float   # input multiplier; <1 means less input needed
    out_bonus: float    # extra fraction of primary output
    cost: dict          # build cost {resource: qty}
    color: tuple


# Five tiers, escalating speed & efficiency.
TIERS = {
    1: Tier(1, 1.00, 1.00, 0.00, {"iron": 5},                         (120, 120, 130)),
    2: Tier(2, 1.60, 0.92, 0.05, {"iron": 10, "copper": 5},           (130, 145, 160)),
    3: Tier(3, 2.40, 0.85, 0.10, {"steel": 8, "copper_pure": 6},      (140, 165, 190)),
    4: Tier(4, 3.60, 0.78, 0.18, {"steel": 16, "circuit": 6},         (150, 190, 220)),
    5: Tier(5, 5.50, 0.70, 0.28, {"steel": 30, "advanced_core": 4},   (170, 215, 255)),
}


@dataclass(frozen=True)
class BuildingKind:
    id: str
    name: str
    tiered: bool         # does it come in 5 tiers?
    color: tuple
    base_cost: dict = field(default_factory=dict)   # for non-tiered kinds


KINDS = {
    "extractor": BuildingKind("extractor", "Добытчик", True, (200, 170, 90)),
    "furnace":   BuildingKind("furnace",   "Плавильня", True, (210, 120, 80)),
    "refinery":  BuildingKind("refinery",  "Обогатитель", True, (120, 170, 200)),
    "chemplant": BuildingKind("chemplant", "Химзавод", True, (160, 130, 200)),
    "assembler": BuildingKind("assembler", "Сборочный цех", True, (120, 200, 150)),
    "warehouse": BuildingKind("warehouse", "Склад", False, (180, 180, 185),
                              {"iron": 8}),
    "conveyor":  BuildingKind("conveyor",  "Конвейер", False, (150, 150, 155),
                              {"iron": 1}),
}

# Warehouse storage capacity per building (items, shared across resource types).
WAREHOUSE_CAP = 5000
# Machine internal buffer (input+output holding) so it can run without a
# warehouse right next door.
MACHINE_BUFFER = 200


def tier(level: int) -> Tier:
    return TIERS[level]


def build_cost(kind: str, level: int = 1) -> dict:
    k = KINDS[kind]
    if k.tiered:
        return TIERS[level].cost
    return dict(k.base_cost)
