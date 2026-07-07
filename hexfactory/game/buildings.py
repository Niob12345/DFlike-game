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

# Machine internal buffer (input+output holding) so it can run without a
# warehouse right next door.
MACHINE_BUFFER = 200

# Warehouses are upgradeable storage.  Capacity grows x10 per level
# (100 -> 1000 -> 10000 ...), and — per the design — each level "costs as much
# as it holds": upgrading to a level costs that level's capacity in iron.
WAREHOUSE_MAX_LEVEL = 6


def warehouse_capacity(level: int) -> int:
    return 100 * (10 ** (level - 1))


# Extractor upgrades demand progressively more advanced materials (feature 10):
# each tier needs a *different* mix, forcing the player to build out real
# production chains before they can super-charge mining.
EXTRACTOR_UPGRADE = {
    2: {"iron": 20, "coal_bitumin": 10},
    3: {"steel": 8, "copper": 12, "silica": 6},
    4: {"steel": 20, "circuit": 4, "sulf_acid": 6},
    5: {"advanced_core": 2, "steel": 45, "plastic": 12},
}


def tier(level: int) -> Tier:
    return TIERS[level]


def build_cost(kind: str) -> dict:
    """Cost to place a fresh (tier/level 1) building."""
    k = KINDS[kind]
    if kind == "warehouse":
        return {"iron": 20}          # level-1 warehouse, capacity 100
    if k.tiered:
        return dict(TIERS[1].cost)
    return dict(k.base_cost)


def upgrade_cost(kind: str, target_level: int) -> dict:
    """Cost to raise a building to `target_level`."""
    if kind == "warehouse":
        return {"iron": warehouse_capacity(target_level)}
    if kind == "extractor":
        return dict(EXTRACTOR_UPGRADE.get(target_level, {}))
    if KINDS[kind].tiered:
        return dict(TIERS[target_level].cost)
    return {}


def max_level(kind: str) -> int:
    if kind == "warehouse":
        return WAREHOUSE_MAX_LEVEL
    if KINDS[kind].tiered:
        return 5
    return 1
