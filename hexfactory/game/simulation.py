"""
Simulation core: buildings, logistics and the global conveyor budget.

Logistics model (Factorio-belt-like but hex based):
  * Every hex has a shared item BUFFER (a small dict resource->qty).  A machine
    reads its inputs from, and writes its outputs to, the buffer of the hex it
    sits on.  A hex with only conveyors passing through is a pure junction whose
    buffer just relays items.
  * A CONVEYOR is a directed segment between two adjacent hexes filtered to one
    resource.  Many conveyors may share/cross a hex "in any direction", exactly
    as the design requires.
  * WAREHOUSES raise their hex's buffer capacity hugely and continuously ship
    their contents into the global STOCK (the bank you build from).

Global conveyor budget:
  Each active segment costs  flow_rate * price(resource)  "conveyor units".
  The sum across the whole network may not exceed `budget_cap` (1,000,000 by
  default, upgradeable).  If demand exceeds the cap, every flow is throttled by
  the same factor so the network degrades gracefully instead of dead-locking.
"""

from . import resources as R
from . import recipes as RC
from . import buildings as B
from . import hexgrid as H


BASE_EXTRACT_RATE = 4.0     # items/sec at richness 1.0, tier-1 extractor
BASE_CONVEYOR_RATE = 20.0   # items/sec a single conveyor segment can move


class Machine:
    __slots__ = ("kind", "tier", "level", "recipe", "progress", "active", "catalyst_load")

    def __init__(self, kind, tier=1, recipe=None, level=1):
        self.kind = kind
        self.tier = tier            # 1..5 for tiered production buildings
        self.level = level          # storage level for warehouses
        self.recipe = recipe        # recipe id or None
        self.progress = 0.0
        self.active = False
        self.catalyst_load = {}     # catalyst reserves loaded into the machine


class Conveyor:
    __slots__ = ("a", "b", "resource", "last_flow")

    def __init__(self, a, b, resource):
        self.a = a                  # (q,r) source hex
        self.b = b                  # (q,r) dest hex (must be adjacent)
        self.resource = resource
        self.last_flow = 0.0

    @property
    def is_pipe(self):
        # fluids (oil, gas, acids...) travel by pipeline rather than belt
        return R.get(self.resource).fluid


class Simulation:
    def __init__(self, world):
        self.world = world
        self.machines = {}                      # (q,r) -> Machine
        self.buffers = {}                       # (q,r) -> {res: qty}
        self.conveyors = []                     # list[Conveyor]
        self.stock = {"iron": 60, "copper": 30, "steel": 0}  # starting bank
        self.budget_cap = 1_000_000.0
        self.budget_used = 0.0
        self.budget_util = 0.0
        self.time = 0.0
        self.stats = {"crafts": 0}

    # -- buffer helpers -----------------------------------------------------
    def buf(self, hx):
        b = self.buffers.get(hx)
        if b is None:
            b = {}
            self.buffers[hx] = b
        return b

    def buf_capacity(self, hx):
        m = self.machines.get(hx)
        if m and m.kind == "warehouse":
            return B.warehouse_capacity(m.level)
        return B.MACHINE_BUFFER

    def buf_total(self, hx):
        return sum(self.buffers.get(hx, {}).values())

    # -- construction -------------------------------------------------------
    def can_afford(self, cost):
        return all(self.stock.get(k, 0) >= v for k, v in cost.items())

    def pay(self, cost):
        for k, v in cost.items():
            self.stock[k] = self.stock.get(k, 0) - v

    def place_building(self, hx, kind, tier=1, free=False):
        if hx in self.machines:
            return False, "Гекс занят"
        if self.world.water_at(*hx):
            return False, "Нельзя строить на воде"
        cost = B.build_cost(kind)
        if not free and not self.can_afford(cost):
            return False, "Недостаточно ресурсов на складе"
        if not free:
            self.pay(cost)
        self.machines[hx] = Machine(kind, tier)
        return True, "OK"

    def upgrade_building(self, hx, free=False):
        """Raise a building's tier (production) or level (storage)."""
        m = self.machines.get(hx)
        if not m:
            return False, "Пусто"
        cur = m.level if m.kind == "warehouse" else m.tier
        mx = B.max_level(m.kind)
        if cur >= mx:
            return False, "Максимальный уровень"
        target = cur + 1
        cost = B.upgrade_cost(m.kind, target)
        if not cost:
            return False, "Не улучшается"
        if not free and not self.can_afford(cost):
            return False, "Недостаточно ресурсов на складе"
        if not free:
            self.pay(cost)
        if m.kind == "warehouse":
            m.level = target
        else:
            m.tier = target
        return True, f"Уровень {target}"

    def remove_building(self, hx):
        self.machines.pop(hx, None)

    def place_conveyor(self, a, b, resource):
        if H.direction_between(a, b) is None:
            return False, "Гексы не соседние"
        self.conveyors.append(Conveyor(a, b, resource))
        return True, "OK"

    def set_recipe(self, hx, recipe_id):
        m = self.machines.get(hx)
        if not m:
            return
        m.recipe = recipe_id
        m.progress = 0.0
        m.active = False

    # -- simulation tick ----------------------------------------------------
    def tick(self, dt):
        self.time += dt
        self._produce(dt)
        self._auto_feed(dt)
        self._transport(dt)
        self._warehouse_shipping(dt)

    def _auto_feed(self, dt):
        """Rule: an extractor sitting next to a processor (or warehouse) feeds
        its raw output straight in — no conveyor, no budget cost.  This makes
        compact mine+smelter clusters "just work"."""
        rate = BASE_CONVEYOR_RATE * dt
        for hx, m in self.machines.items():
            if m.kind != "extractor":
                continue
            src = self.buffers.get(hx)
            if not src:
                continue
            # what raw resource does this extractor produce?
            res = max(src, key=src.get) if src else None
            if not res or src.get(res, 0.0) <= 0:
                continue
            targets = []
            for nb in H.neighbors(*hx):
                nm = self.machines.get(nb)
                if nm and nm.kind in ("furnace", "refinery", "chemplant",
                                      "assembler", "warehouse"):
                    room = self.buf_capacity(nb) - self.buf_total(nb)
                    if room > 0:
                        targets.append((nb, room))
            if not targets:
                continue
            budget = min(rate, src.get(res, 0.0))
            for nb, room in targets:
                if budget <= 0:
                    break
                move = min(budget / len(targets) + 1e-9, room, src.get(res, 0.0))
                if move <= 0:
                    continue
                dst = self.buf(nb)
                dst[res] = dst.get(res, 0.0) + move
                src[res] -= move
                budget -= move

    def _produce(self, dt):
        for hx, m in self.machines.items():
            if m.kind == "extractor":
                self._run_extractor(hx, m, dt)
            elif m.kind in ("furnace", "refinery", "chemplant", "assembler"):
                self._run_factory(hx, m, dt)

    def _run_extractor(self, hx, m, dt):
        dep = self.world.deposit_at(*hx)
        if dep is None:
            m.active = False
            return
        t = B.tier(m.tier)
        rate = BASE_EXTRACT_RATE * dep.richness * t.speed
        amt = rate * dt
        buf = self.buf(hx)
        cap = self.buf_capacity(hx)
        room = cap - self.buf_total(hx)
        amt = min(amt, room)
        if amt > 0:
            buf[dep.resource] = buf.get(dep.resource, 0.0) + amt
            m.active = True
        else:
            m.active = False

    def _run_factory(self, hx, m, dt):
        if not m.recipe:
            m.active = False
            return
        rec = RC.get(m.recipe)
        if rec.building != m.kind or m.tier < rec.unlock_tier:
            m.active = False
            return
        t = B.tier(m.tier)
        buf = self.buf(hx)

        if m.progress <= 0.0:
            # try to start a craft: need inputs (scaled by efficiency) + catalysts
            need = {k: v * t.efficiency for k, v in rec.inputs.items()}
            if all(buf.get(k, 0.0) >= q for k, q in need.items()) and \
               all(m.catalyst_load.get(c, 0.0) >= q for c, q in rec.catalysts.items()):
                for k, q in need.items():
                    buf[k] -= q
                m.progress = 1e-6
                m.active = True
            else:
                m.active = False
                return

        # advance
        m.progress += (t.speed / rec.time) * dt
        if m.progress >= 1.0:
            m.progress = 0.0
            cap = self.buf_capacity(hx)
            room = cap - self.buf_total(hx)
            # primary gets out_bonus; byproducts as-is
            prod = dict(rec.outputs)
            primary = rec.primary_output()
            prod[primary] = prod[primary] * (1.0 + t.out_bonus)
            need_room = sum(prod.values())
            if need_room <= room:
                for k, q in prod.items():
                    buf[k] = buf.get(k, 0.0) + q
                for c, q in rec.catalysts.items():
                    m.catalyst_load[c] = max(0.0, m.catalyst_load.get(c, 0.0)
                                             - q * rec.catalyst_wear)
                self.stats["crafts"] += 1
            else:
                # output blocked -> hold finished craft
                m.progress = 1.0

    def _transport(self, dt):
        # 1) compute desired flow per conveyor
        desired = []
        for c in self.conveyors:
            src = self.buffers.get(c.a)
            have = src.get(c.resource, 0.0) if src else 0.0
            dst_total = self.buf_total(c.b)
            dst_room = self.buf_capacity(c.b) - dst_total
            flow = min(BASE_CONVEYOR_RATE * dt, have, max(0.0, dst_room))
            desired.append(flow)

        # 2) global budget: cost is instantaneous rate * price
        raw_cost = 0.0
        for c, flow in zip(self.conveyors, desired):
            rate = flow / dt if dt > 0 else 0.0
            raw_cost += rate * R.get(c.resource).price
        self.budget_used = raw_cost
        throttle = 1.0
        if raw_cost > self.budget_cap and raw_cost > 0:
            throttle = self.budget_cap / raw_cost
        self.budget_util = min(1.0, raw_cost / self.budget_cap) if self.budget_cap else 0.0

        # 3) apply flows (throttled)
        for c, flow in zip(self.conveyors, desired):
            f = flow * throttle
            if f <= 0:
                c.last_flow = 0.0
                continue
            src = self.buf(c.a)
            dst = self.buf(c.b)
            src[c.resource] = src.get(c.resource, 0.0) - f
            dst[c.resource] = dst.get(c.resource, 0.0) + f
            c.last_flow = f / dt if dt > 0 else 0.0

    def _warehouse_shipping(self, dt):
        # warehouses drain their hex buffer into the global stock (the bank)
        for hx, m in self.machines.items():
            if m.kind != "warehouse":
                continue
            buf = self.buffers.get(hx)
            if not buf:
                continue
            for k in list(buf.keys()):
                q = buf[k]
                if q <= 0:
                    continue
                self.stock[k] = self.stock.get(k, 0.0) + q
                buf[k] = 0.0

    # -- catalyst loading (manual, from stock) ------------------------------
    def load_catalyst(self, hx, catalyst, qty):
        m = self.machines.get(hx)
        if not m:
            return False
        if self.stock.get(catalyst, 0) < qty:
            return False
        self.stock[catalyst] -= qty
        m.catalyst_load[catalyst] = m.catalyst_load.get(catalyst, 0.0) + qty
        return True

    # -- valuation ----------------------------------------------------------
    def stock_value(self):
        return sum(q * R.get(k).price for k, q in self.stock.items() if k in R.RESOURCES)
