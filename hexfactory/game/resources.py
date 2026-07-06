"""
Resource registry for the hexagonal factory game.

Every substance that can flow through the world is a Resource. Each has:
  - a stable id (used in recipes / saves)
  - a display name and colour
  - a `tier` (0 = raw, higher = more processed)
  - a `price` in "conveyor units" (UU). Price grows with complexity: raw ores
    are cheap, refined metals cost more, fine chemicals and alloys the most.
    The conveyor network's global throughput budget is spent in these same
    units, so moving expensive goods is proportionally more demanding.

The price of a processed good is not hand-tuned in isolation: it is derived
from its recipe (sum of input prices + a processing premium) in recipes.py,
then written back here.  The base numbers below are the raw / seed values.
"""

from dataclasses import dataclass, field


@dataclass(frozen=True)
class Resource:
    id: str
    name: str
    tier: int
    price: float           # conveyor units per item
    color: tuple           # RGB for UI
    category: str          # ore | metal | fuel | chemical | mineral | fluid | alloy | component | waste
    fluid: bool = False    # fluids travel in pipes but share the same budget

    def __repr__(self):
        return f"<{self.id} T{self.tier} {self.price:.1f}UU>"


# ---------------------------------------------------------------------------
# Registry
# ---------------------------------------------------------------------------

RESOURCES: dict[str, Resource] = {}


def _add(rid, name, tier, price, color, category, fluid=False):
    RESOURCES[rid] = Resource(rid, name, tier, price, color, category, fluid)
    return rid


# --- Tier 0: raw extracted materials --------------------------------------
# Polymetallic ore (comes in purity grades from the world generator).
_add("poly_ore",      "Полиметаллическая руда", 0, 1.0,  (150, 140, 120), "ore")
# Five most common metals appear as ore concentrates after first sorting.
_add("coal_lignite",  "Бурый уголь",            0, 0.8,  (90, 70, 50),   "fuel")
_add("coal_bitumin",  "Каменный уголь",         0, 1.4,  (55, 50, 55),   "fuel")
_add("coal_anthra",   "Антрацит",               0, 2.4,  (25, 25, 30),   "fuel")

# Mineral-vein auxiliaries (fluxes, reagents).
_add("sulfur",        "Сера",                   0, 1.6,  (220, 200, 60),  "mineral")
_add("limestone",     "Известняк",              0, 0.6,  (210, 205, 190), "mineral")
_add("silica",        "Кварц / кремнезём",      0, 0.9,  (200, 220, 235), "mineral")
_add("phosphate",     "Фосфаты",                0, 1.8,  (180, 150, 200), "mineral")
_add("saltpeter",     "Селитра",                0, 2.0,  (230, 230, 210), "mineral")

# Hydrocarbons.
_add("crude_oil",     "Сырая нефть",            0, 2.0,  (30, 25, 35),    "fluid", fluid=True)
_add("natural_gas",   "Природный газ",          0, 1.6,  (170, 200, 210), "fluid", fluid=True)

# --- Tier 1: primary sorting / beneficiation ------------------------------
_add("conc_iron",     "Железный концентрат",    1, 2.2,  (140, 90, 70),   "ore")
_add("conc_copper",   "Медный концентрат",      1, 2.8,  (190, 110, 60),  "ore")
_add("conc_alum",     "Глинозём (Al)",          1, 3.0,  (200, 205, 210), "ore")
_add("conc_zinc",     "Цинковый концентрат",    1, 3.2,  (160, 160, 175), "ore")
_add("conc_lead",     "Свинцовый концентрат",   1, 3.4,  (90, 95, 110),   "ore")
_add("slag",          "Шлак",                   1, 0.2,  (70, 70, 75),    "waste")
_add("coke",          "Кокс",                   1, 2.6,  (40, 40, 45),    "fuel")

# --- Tier 2: smelted metals -----------------------------------------------
_add("iron",          "Железо",                 2, 5.0,  (200, 120, 100), "metal")
_add("copper",        "Медь",                   2, 6.5,  (220, 130, 70),  "metal")
_add("aluminum",      "Алюминий",               2, 7.5,  (225, 228, 232), "metal")
_add("zinc",          "Цинк",                   2, 7.0,  (180, 185, 200), "metal")
_add("lead",          "Свинец",                 2, 6.8,  (120, 125, 140), "metal")

# --- Tier 3: refined / ultra-pure metals (multi-stage purification) -------
_add("iron_pure",     "Рафинированное железо",  3, 9.0,  (225, 150, 130), "metal")
_add("copper_pure",   "Рафинированная медь",    3, 11.0, (240, 160, 100), "metal")
_add("alum_pure",     "Чистый алюминий",        3, 12.5, (240, 244, 248), "metal")

# --- Chemicals (from hydrocarbons + minerals) -----------------------------
_add("naphtha",       "Нафта",                  2, 4.0,  (200, 180, 90),  "chemical", fluid=True)
_add("diesel",        "Дизель",                 2, 4.5,  (150, 130, 60),  "chemical", fluid=True)
_add("fuel_oil",      "Мазут",                  2, 3.6,  (60, 55, 45),    "chemical", fluid=True)
_add("bitumen",       "Битум",                  2, 3.0,  (35, 30, 30),    "chemical")
_add("hydrogen",      "Водород",                2, 3.8,  (210, 235, 255), "chemical", fluid=True)
_add("sulf_acid",     "Серная кислота",         3, 6.0,  (200, 210, 120), "chemical", fluid=True)
_add("ammonia",       "Аммиак",                 3, 6.4,  (170, 210, 230), "chemical", fluid=True)
_add("plastic",       "Пластик",                3, 8.0,  (230, 120, 180), "chemical")
_add("fertilizer",    "Удобрения",              3, 7.2,  (140, 200, 120), "chemical")

# --- Catalysts (used but not fully consumed) ------------------------------
_add("cat_iron",      "Железный катализатор",   3, 10.0, (180, 100, 90),  "component")
_add("cat_vanadium",  "Ванадиевый катализатор", 4, 18.0, (150, 170, 130), "component")

# --- Tier 4+: alloys & components (many -> one) ---------------------------
_add("steel",         "Сталь",                  4, 14.0, (170, 180, 195), "alloy")
_add("brass",         "Латунь",                 4, 15.0, (215, 185, 90),  "alloy")
_add("electrum",      "Электрум",               5, 26.0, (235, 220, 150), "alloy")
_add("circuit",       "Электронная плата",      5, 30.0, (90, 200, 140),  "component")
_add("machine_part",  "Деталь машины",          5, 34.0, (150, 160, 175), "component")
_add("advanced_core", "Продвинутый модуль",     6, 60.0, (120, 220, 255), "component")


def get(rid: str) -> Resource:
    return RESOURCES[rid]


def all_resources():
    return list(RESOURCES.values())
