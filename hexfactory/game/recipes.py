"""
Recipe registry.

A Recipe turns inputs into outputs inside a building over `time` seconds.
It supports every industrial pattern the design calls for:

  * one -> many      (fractional distillation of crude oil)
  * many -> one      (alloying: iron + carbon -> steel)
  * catalysts        (`catalysts` are required to run but only slowly consumed,
                      modelling wear rather than stoichiometric consumption)
  * multi-purify     (chained refine recipes, each step raising purity/tier)
  * byproducts       (extra outputs such as slag / waste that can be reprocessed)

Prices in resources.py are reconciled here: after all recipes are declared we
recompute each processed resource's price from the cheapest recipe that makes
it (sum of input prices + a per-tier processing premium). This keeps "more
complex = more expensive" true automatically, so the conveyor budget stays
meaningful.
"""

from dataclasses import dataclass, field
from . import resources as R


@dataclass(frozen=True)
class Recipe:
    id: str
    name: str
    building: str                       # building kind that can run it
    inputs: dict                        # {resource_id: qty}
    outputs: dict                       # {resource_id: qty}  (primary + byproducts)
    time: float                         # base seconds per craft at tier-1 speed
    catalysts: dict = field(default_factory=dict)   # {rid: qty} required, wear-consumed
    catalyst_wear: float = 0.02         # fraction of catalyst actually consumed per craft
    unlock_tier: int = 1                # min factory tier that can run it

    def primary_output(self):
        # first declared output is considered the "product"
        return next(iter(self.outputs))


RECIPES: dict[str, Recipe] = {}


def _add(rid, name, building, inputs, outputs, time, catalysts=None,
         catalyst_wear=0.02, unlock_tier=1):
    RECIPES[rid] = Recipe(rid, name, building, inputs, outputs, time,
                          catalysts or {}, catalyst_wear, unlock_tier)
    return rid


# --- Beneficiation: 1 ore -> many concentrates (+ waste) ------------------
_add("sort_poly", "Обогащение полиметаллов", "refinery",
     {"poly_ore": 5},
     {"conc_iron": 2, "conc_copper": 1, "conc_alum": 1, "conc_zinc": 1,
      "conc_lead": 1, "slag": 2},
     time=3.0)

# --- Coking: coal -> coke (fuel upgrade) -----------------------------------
_add("coke_bit", "Коксование угля", "furnace",
     {"coal_bitumin": 2}, {"coke": 2, "natural_gas": 1}, time=2.5)
_add("coke_anthra", "Коксование антрацита", "furnace",
     {"coal_anthra": 1}, {"coke": 2}, time=2.0)

# --- Smelting: concentrate + fuel -> metal (+ slag) ------------------------
for m, conc in [("iron", "conc_iron"), ("copper", "conc_copper"),
                ("aluminum", "conc_alum"), ("zinc", "conc_zinc"),
                ("lead", "conc_lead")]:
    _add(f"smelt_{m}", f"Выплавка: {R.get(m).name}", "furnace",
         {conc: 2, "coke": 1, "limestone": 1},
         {m: 2, "slag": 1}, time=3.0)

# --- Multi-stage purification (chained refine) -----------------------------
_add("refine_iron", "Рафинирование железа", "refinery",
     {"iron": 2, "sulf_acid": 1}, {"iron_pure": 2}, time=3.5, unlock_tier=2)
_add("refine_copper", "Электролиз меди", "refinery",
     {"copper": 2, "sulf_acid": 1}, {"copper_pure": 2}, time=3.5, unlock_tier=2)
_add("refine_alum", "Электролиз алюминия", "refinery",
     {"aluminum": 2, "sulf_acid": 1}, {"alum_pure": 2}, time=4.0, unlock_tier=3)

# --- Petrochemistry: crude oil -> many fractions (distillation) ------------
_add("distill_oil", "Перегонка нефти", "chemplant",
     {"crude_oil": 6},
     {"naphtha": 2, "diesel": 2, "fuel_oil": 1, "bitumen": 1}, time=4.0)
_add("reform_gas", "Паровой риформинг газа", "chemplant",
     {"natural_gas": 3}, {"hydrogen": 4, "fuel_oil": 1}, time=3.0)

# --- Catalytic chemistry (catalysts required, slowly consumed) -------------
_add("make_sulf_acid", "Контактный процесс (H2SO4)", "chemplant",
     {"sulfur": 2, "natural_gas": 1},
     {"sulf_acid": 3}, time=3.5,
     catalysts={"cat_vanadium": 1}, catalyst_wear=0.015, unlock_tier=2)
_add("make_ammonia", "Синтез аммиака (Габер)", "chemplant",
     {"hydrogen": 3, "natural_gas": 1},
     {"ammonia": 2}, time=4.0,
     catalysts={"cat_iron": 1}, catalyst_wear=0.02, unlock_tier=2)
_add("make_plastic", "Полимеризация", "chemplant",
     {"naphtha": 3, "hydrogen": 1}, {"plastic": 3}, time=4.0, unlock_tier=2)
_add("make_fertilizer", "Производство удобрений", "chemplant",
     {"ammonia": 2, "phosphate": 1, "saltpeter": 1},
     {"fertilizer": 3}, time=3.5, unlock_tier=2)

# --- Catalyst manufacturing ------------------------------------------------
_add("make_cat_iron", "Изготовление Fe-катализатора", "assembler",
     {"iron_pure": 2, "silica": 1}, {"cat_iron": 1}, time=5.0, unlock_tier=2)
_add("make_cat_vanadium", "Изготовление V-катализатора", "assembler",
     {"steel": 1, "silica": 2, "sulf_acid": 1}, {"cat_vanadium": 1},
     time=6.0, unlock_tier=3)

# --- Alloys: many -> one ---------------------------------------------------
_add("make_steel", "Производство стали", "furnace",
     {"iron_pure": 3, "coke": 1, "limestone": 1}, {"steel": 3, "slag": 1},
     time=4.0, unlock_tier=2)
_add("make_brass", "Производство латуни", "furnace",
     {"copper_pure": 2, "zinc": 1}, {"brass": 3}, time=4.0, unlock_tier=2)
_add("make_electrum", "Производство электрума", "furnace",
     {"copper_pure": 1, "alum_pure": 1, "silica": 1}, {"electrum": 2},
     time=5.0, unlock_tier=3)

# --- Components & advanced (deep many -> one) ------------------------------
_add("make_circuit", "Сборка электронных плат", "assembler",
     {"copper_pure": 2, "plastic": 1, "silica": 1}, {"circuit": 2},
     time=5.0, unlock_tier=3)
_add("make_machine_part", "Сборка деталей машин", "assembler",
     {"steel": 2, "brass": 1}, {"machine_part": 1}, time=5.5, unlock_tier=3)
_add("make_advanced", "Сборка продвинутого модуля", "assembler",
     {"circuit": 2, "machine_part": 1, "electrum": 1}, {"advanced_core": 1},
     time=7.0, unlock_tier=4)

# --- Waste reprocessing (closes the loop) ----------------------------------
_add("reproc_slag", "Переработка шлака", "refinery",
     {"slag": 4, "coke": 1}, {"conc_iron": 1, "silica": 1}, time=3.0)


# ---------------------------------------------------------------------------
# Price reconciliation: complexity -> cost
# ---------------------------------------------------------------------------

def reconcile_prices(passes: int = 6):
    """Recompute processed-resource prices from their recipes.

    price(product) = (sum(input_price*qty) + sum(catalyst_price*qty*wear)
                      + processing_premium(tier)) / product_qty

    Byproducts get a share proportional to their seed price so cost is split
    fairly.  Iterated a few times so deep chains converge.
    """
    from .resources import RESOURCES, Resource

    seed = {rid: r.price for rid, r in RESOURCES.items()}

    # map product -> cheapest recipe that outputs it
    makers: dict[str, list[Recipe]] = {}
    for rec in RECIPES.values():
        for out in rec.outputs:
            makers.setdefault(out, []).append(rec)

    for _ in range(passes):
        for rid, recs in makers.items():
            best = None
            for rec in recs:
                in_cost = sum(RESOURCES[i].price * q for i, q in rec.inputs.items())
                cat_cost = sum(RESOURCES[c].price * q * rec.catalyst_wear
                               for c, q in rec.catalysts.items())
                out_tier = max(RESOURCES[o].tier for o in rec.outputs)
                premium = 0.6 * out_tier + 0.4 * rec.time
                total = in_cost + cat_cost + premium
                # distribute across outputs weighted by seed price
                wsum = sum(seed[o] * q for o, q in rec.outputs.items()) or 1.0
                share = seed[rid] * rec.outputs[rid]
                unit = (total * (share / wsum)) / rec.outputs[rid]
                if best is None or unit < best:
                    best = unit
            if best is not None:
                old = RESOURCES[rid]
                RESOURCES[rid] = Resource(old.id, old.name, old.tier,
                                          round(best, 2), old.color,
                                          old.category, old.fluid)


reconcile_prices()


def get(rid): return RECIPES[rid]
def all_recipes(): return list(RECIPES.values())
def recipes_for(building): return [r for r in RECIPES.values() if r.building == building]
