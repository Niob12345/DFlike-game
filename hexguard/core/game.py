"""Симуляция боя. Полностью независима от рендера — её можно гонять
в тестах, в headless-балансировщике и в модах.

Формулы урона:
  physical: max(atk - def, atk * 0.05)
  arts:     atk * max(0.05, 1 - res/100)
  true:     atk
"""
from __future__ import annotations

import math

from .effects import StatusEffect
from .events import EventBus
from .grid import MapDef
from .hexmath import SQRT3, Axial, hex_distance
from .skills import SKILL_EFFECTS
from .units import Enemy, Operator
from .waves import WaveScheduler


class Card:
    """Слот оператора на панели развёртывания."""

    def __init__(self, key: str) -> None:
        self.key = key
        self.cooldown = 0.0

    @property
    def ready(self) -> bool:
        return self.cooldown <= 0.0


class Game:
    def __init__(self, content, mapdef: MapDef,
                 roster: list[str] | None = None,
                 sandbox: bool = False) -> None:
        self.content = content
        self.map = mapdef
        self.sandbox = sandbox            # полигон: без победы/поражения
        self.events = EventBus()
        for name, fn in getattr(content, "global_subs", []):
            self.events.subscribe(name, fn)

        self.time = 0.0
        self.dp = float(mapdef.initial_dp)
        self.life = mapdef.life
        self.operators: list[Operator] = []
        self.enemies: list[Enemy] = []
        default_roster = [k for k, o in content.operators.items()
                          if not o.summon_only]
        self.cards = [Card(k) for k in (roster or default_roster)]
        flying = {eid for eid, e in content.enemies.items() if e.flying}
        self.scheduler = WaveScheduler(mapdef, flying)
        self.killed = 0
        self.leaked = 0
        self.finished = False
        self.victory = False
        self.log: list[str] = []
        self.events.emit("game_start", self)

    # ---------- API для интерфейса ----------

    def card_for(self, key: str) -> Card | None:
        return next((c for c in self.cards if c.key == key), None)

    def operator_at(self, tile: Axial) -> Operator | None:
        return next((o for o in self.operators if o.tile == tile), None)

    def can_deploy(self, key: str, tile: Axial) -> bool:
        odef = self.content.operators[key]
        card = self.card_for(key)
        limit = 99 if self.sandbox else self.map.max_deployed
        deployed = sum(1 for o in self.operators if not o.summoned)
        return (card is not None and card.ready
                and not self.finished
                and self.dp >= odef.cost
                and deployed < limit
                and self.map.can_deploy(tile, odef.position)
                and self.operator_at(tile) is None)

    def spawn_enemy(self, enemy_id: str, spawn: str | None = None):
        """Ручной спавн (полигон/моды): маршрут от точки спавна к базе."""
        from .waves import WaveScheduler
        edef = self.content.enemies[enemy_id]
        key = spawn or next(iter(self.map.spawns))
        route = WaveScheduler._make_route(
            self.map, {"spawn": key}, edef.flying)
        e = Enemy(edef, route)
        self.enemies.append(e)
        self.events.emit("enemy_spawned", self, e)
        return e

    def deploy(self, key: str, tile: Axial, facing: int) -> Operator | None:
        if not self.can_deploy(key, tile):
            return None
        odef = self.content.operators[key]
        sdef = self.content.skills.get(odef.skill)
        op = Operator(odef, sdef, tile, facing)
        self._deploy_counter = getattr(self, "_deploy_counter", 0) + 1
        op.deploy_seq = self._deploy_counter
        self.dp -= odef.cost
        self.operators.append(op)
        self._say(f"{odef.name} встал на позицию")
        self.events.emit("operator_deployed", self, op)
        return op

    def summon(self, key: str, tile: Axial, facing: int,
               duration: float = 0.0) -> Operator | None:
        """Призыв временного юнита навыком (мимо карточек и DP)."""
        odef = self.content.operators.get(key)
        if (odef is None or not self.map.can_deploy(tile, odef.position)
                or self.operator_at(tile) is not None):
            return None
        op = Operator(odef, self.content.skills.get(odef.skill), tile, facing)
        op.summoned = True
        self._deploy_counter = getattr(self, "_deploy_counter", 0) + 1
        op.deploy_seq = self._deploy_counter
        if duration > 0:
            op.expires_at = self.time + duration
        self.operators.append(op)
        self.events.emit("operator_deployed", self, op)
        return op

    def retreat(self, op: Operator) -> None:
        if op not in self.operators:
            return
        if not op.summoned:
            self.gain_dp(math.floor(op.odef.cost * 0.5))
        self._remove_operator(op, died=False)
        self._say(f"{op.odef.name} отозван")
        self.events.emit("operator_retreated", self, op)

    def activate_skill(self, op: Operator) -> bool:
        if op.skill is None or not op.skill.ready or op.stunned:
            return False
        sdef = op.skill.sdef
        op.skill.sp = 0.0
        op.skill.active_left = (float("inf") if sdef.duration < 0
                                else sdef.duration)
        for fx in sdef.effects:
            handler = SKILL_EFFECTS.get(fx["type"])
            if handler:
                handler(self, op, fx)
        self._say(f"{op.odef.name}: «{sdef.name}»")
        self.events.emit("skill_used", self, op, sdef)
        return True

    # ---------- урон и лечение ----------

    def deal_damage(self, source, target, amount: float, dtype: str) -> float:
        if dtype == "physical":
            dmg = max(amount - target.defense, amount * 0.05)
        elif dtype == "arts":
            dmg = amount * max(0.05, 1.0 - target.res / 100.0)
        else:
            dmg = amount
        # щит врага поглощает урон до пробития
        shield = getattr(target, "shield_hp", 0.0)
        if shield > 0:
            absorbed = min(shield, dmg)
            target.shield_hp = shield - absorbed
            dmg -= absorbed
        target.hp -= dmg
        if isinstance(source, Operator):
            source.total_damage += dmg
        self.events.emit("damage_dealt", self, source, target, dmg, dtype)
        if target.hp <= 0 and target.alive:
            target.alive = False
            if isinstance(target, Enemy):
                self._on_enemy_killed(target, source)
            else:
                self._on_operator_died(target)
        return dmg

    def heal(self, source, target, amount: float) -> None:
        target.hp = min(target.max_hp, target.hp + amount)

    def gain_dp(self, amount: float) -> None:
        self.dp += amount

    # ---------- основной цикл ----------

    def update(self, dt: float) -> None:
        if self.finished:
            return
        self.time += dt
        self.dp = min(99.0, self.dp + self.map.dp_regen * dt)

        for wi in self.scheduler.started_waves(self.time):
            self._say(f"Волна {wi + 1}!")
            self.events.emit("wave_start", self, wi)
        for ev in self.scheduler.pop_due(self.time):
            e = Enemy(self.content.enemies[ev.enemy_id], ev.route)
            self.enemies.append(e)
            self.events.emit("enemy_spawned", self, e)

        for op in list(self.operators):
            self._update_operator(op, dt)
        for e in list(self.enemies):
            self._update_enemy(e, dt)

        self.enemies = [e for e in self.enemies if e.alive]
        self.operators = [o for o in self.operators if o.alive]
        for c in self.cards:
            c.cooldown = max(0.0, c.cooldown - dt)

        self.events.emit("tick", self, dt)
        if self.sandbox:
            return
        if self.life <= 0:
            self._finish(False)
        elif self.scheduler.all_spawned and not self.enemies:
            self._finish(True)

    # ---------- операторы ----------

    def _update_operator(self, op: Operator, dt: float) -> None:
        if op.summoned and op.expires_at and self.time >= op.expires_at:
            self._remove_operator(op, died=False)
            return
        dot, hot = op.tick_effects(dt)
        if dot:
            self.deal_damage(None, op, dot, "true")
        if hot:
            self.heal(None, op, hot)
        if not op.alive:
            return
        if op.skill:
            if op.skill.sdef.sp_regen == "time":
                op.skill.gain_sp(dt)
            op.skill.active_left = max(0.0, op.skill.active_left - dt)
            if op.skill.sdef.trigger == "auto" and op.skill.ready:
                self.activate_skill(op)
        if op.stunned:
            return
        op.attack_cd -= dt
        if op.attack_cd > 0:
            return

        traits = op.odef.traits
        if traits.get("heal_ally"):
            tiles = set(op.range_tiles())
            allies = [o for o in self.operators
                      if o.tile in tiles and o.alive and o.hp < o.max_hp]
            if allies:
                target = min(allies, key=lambda o: o.hp / o.max_hp)
                self.heal(op, target, op.atk)
                self._after_attack(op)
            return

        target = self._pick_target(op)
        if target is None:
            return
        self.deal_damage(op, target, op.atk, op.odef.damage_type)
        slow = traits.get("slow_on_hit")
        if slow and target.alive:
            target.add_effect(StatusEffect(
                name="Замедление", duration=slow.get("duration", 1.0),
                modifiers={"speed_mult": slow.get("mult", 0.6)}, tag="slow",
            ))
        self._after_attack(op)

    def _after_attack(self, op: Operator) -> None:
        op.attack_cd = op.attack_interval
        if op.skill and op.skill.sdef.sp_regen == "attack":
            op.skill.gain_sp(1.0)

    def _pick_target(self, op: Operator) -> Enemy | None:
        tiles = set(op.range_tiles())
        # невидимку видит только тот, кто её блокирует
        cands = [e for e in self.enemies
                 if e.alive and e.tile in tiles
                 and (not e.has_flag("invisible") or e.blocked_by is op)]
        if not cands:
            return None
        anti_air = op.odef.traits.get("anti_air_priority", False)

        def prio(e: Enemy):
            return (0 if e.blocked_by is op else 1,
                    0 if (anti_air and e.edef.flying) else 1,
                    -e.progress)
        return min(cands, key=prio)

    def _on_operator_died(self, op: Operator) -> None:
        self._say(f"{op.odef.name} выбыл из боя!")
        self._remove_operator(op, died=True)
        self.events.emit("operator_died", self, op)

    def _remove_operator(self, op: Operator, died: bool) -> None:
        op.alive = False
        for e in op.blocked:
            e.blocked_by = None
        op.blocked = []
        if op in self.operators:
            self.operators.remove(op)
        card = self.card_for(op.odef.id)
        if card:
            card.cooldown = op.odef.redeploy_time * (1.0 if died else 0.8)

    # ---------- враги ----------

    def _update_enemy(self, e: Enemy, dt: float) -> None:
        dot, hot = e.tick_effects(dt)
        if dot:
            self.deal_damage(None, e, dot, "true")
        if not e.alive:
            return
        if hot:
            self.heal(None, e, hot)
        for ab in e.edef.abilities:
            if ab.get("type") == "regen":
                self.heal(None, e, ab.get("hps", 10) * dt)
            elif ab.get("type") == "aura":
                self._apply_aura(e, ab)
        if e.stunned:
            return
        e.attack_cd -= dt

        # блокировка держит на месте — бьём блокирующего
        if e.blocked_by is not None:
            if e.attack_cd <= 0:
                self.deal_damage(e, e.blocked_by, e.atk, e.edef.damage_type)
                e.attack_cd = e.edef.attack_interval
            return

        # дальнобойные враги останавливаются и стреляют по операторам:
        # приоритет — самый опасный (нанёс больше урона), при равенстве —
        # выставленный последним
        if e.edef.attack_range > 0:
            in_range = [o for o in self.operators
                        if hex_distance(e.tile, o.tile) <= e.edef.attack_range]
            if in_range:
                if e.attack_cd <= 0:
                    target = max(in_range,
                                 key=lambda o: (o.total_damage, o.deploy_seq))
                    self.deal_damage(e, target, e.atk, e.edef.damage_type)
                    e.attack_cd = e.edef.attack_interval
                return

        # центры соседних гексов при size=1 разнесены на sqrt(3):
        # speed задаётся в «тайлах в секунду»
        reached = e.move(e.speed * dt * SQRT3)
        if reached:
            self._on_enemy_leaked(e)
            return
        if not e.edef.flying:
            op = self.operator_at(e.tile)
            if op and op.free_block_slots() > 0:
                e.blocked_by = op
                op.blocked.append(e)

    def _on_enemy_killed(self, e: Enemy, killer) -> None:
        self.killed += 1
        for ab in e.edef.abilities:
            if ab.get("type") == "death_spawn":
                self._death_spawn(e, ab)
        if e.blocked_by:
            if e in e.blocked_by.blocked:
                e.blocked_by.blocked.remove(e)
            e.blocked_by = None
        if e.edef.reward_dp:
            self.gain_dp(e.edef.reward_dp)
        if isinstance(killer, Operator):
            bonus = killer.odef.traits.get("dp_on_kill")
            if bonus:
                self.gain_dp(bonus if isinstance(bonus, (int, float)) else 1)
        self.events.emit("enemy_killed", self, e, killer)

    def _apply_aura(self, carrier: Enemy, ab: dict) -> None:
        """Аура: усиливает других врагов в радиусе, пока носитель жив.

        Эффект короткоживущий и обновляется каждый тик — выходя из радиуса
        (или после смерти носителя) враг быстро теряет бафф.
        """
        radius = int(ab.get("radius", 2))
        stat = ab.get("stat", "atk_mult")
        amount = ab.get("amount", 1.3)
        tag = f"aura:{carrier.uid}:{stat}"
        for other in self.enemies:
            if other is carrier or not other.alive:
                continue
            if hex_distance(carrier.tile, other.tile) <= radius:
                other.add_effect(StatusEffect(
                    name="Аура", duration=0.35, modifiers={stat: amount},
                    tag=tag, source_id=carrier.uid))

    def _death_spawn(self, parent: Enemy, ab: dict) -> None:
        """Особая способность: при смерти выпускает других врагов
        с места гибели, продолжающих путь родителя."""
        edef = self.content.enemies.get(ab.get("enemy", ""))
        if edef is None:
            return
        for _ in range(max(1, int(ab.get("count", 1)))):
            child = Enemy(edef, parent.route)
            child.seg = parent.seg
            child.x, child.y = parent.x, parent.y
            self.enemies.append(child)
            self.scheduler.total_enemies += 1
            self.events.emit("enemy_spawned", self, child)

    def _on_enemy_leaked(self, e: Enemy) -> None:
        e.alive = False
        self.life -= e.edef.life_cost
        self.leaked += 1
        self._say(f"{e.edef.name} прорвался к базе!")
        self.events.emit("enemy_leaked", self, e)

    # ---------- завершение ----------

    def _finish(self, victory: bool) -> None:
        self.finished = True
        self.victory = victory
        self._say("Победа!" if victory else "Поражение…")
        self.events.emit("game_end", self, victory)

    def _say(self, msg: str) -> None:
        self.log.append(msg)
        if len(self.log) > 60:
            self.log = self.log[-60:]
