"""Навыки операторов: накопление SP, активация, реестр эффектов.

Реестр SKILL_EFFECTS расширяется модами: обработчик получает
(game, operator, effect_dict) и вызывается в момент активации навыка.
Эффекты длительности вешаются на оператора как StatusEffect с tag='skill'.
"""
from __future__ import annotations

from dataclasses import dataclass, field
from typing import Callable

from .effects import StatusEffect


@dataclass
class SkillDef:
    id: str
    name: str
    sp_cost: int
    trigger: str = "manual"        # manual | auto
    sp_regen: str = "time"         # time (1 SP/сек) | attack (1 SP/атаку)
    initial_sp: int = 0
    duration: float = 0.0          # 0 — мгновенный
    effects: list[dict] = field(default_factory=list)
    description: str = ""

    @classmethod
    def from_json(cls, sid: str, d: dict) -> "SkillDef":
        return cls(
            id=sid,
            name=d.get("name", sid),
            sp_cost=d.get("sp_cost", 10),
            trigger=d.get("trigger", "manual"),
            sp_regen=d.get("sp_regen", "time"),
            initial_sp=d.get("initial_sp", 0),
            duration=d.get("duration", 0.0),
            effects=d.get("effects", []),
            description=d.get("description", ""),
        )


class SkillState:
    """Состояние навыка у конкретного развёрнутого оператора.

    duration в SkillDef: 0 — мгновенный, > 0 — на время,
    -1 — бесконечный (после активации не выключается и не перезаряжается).
    """

    def __init__(self, sdef: SkillDef) -> None:
        self.sdef = sdef
        self.sp: float = float(sdef.initial_sp)
        self.active_left: float = 0.0

    @property
    def ready(self) -> bool:
        return self.sp >= self.sdef.sp_cost and self.active_left <= 0.0

    @property
    def active(self) -> bool:
        return self.active_left > 0.0

    def gain_sp(self, amount: float) -> None:
        if not self.active:
            self.sp = min(float(self.sdef.sp_cost), self.sp + amount)


# --- Реестр эффектов навыков ---

SkillEffectFn = Callable[["object", "object", dict], None]
SKILL_EFFECTS: dict[str, SkillEffectFn] = {}


def register_skill_effect(name: str, fn: SkillEffectFn) -> None:
    SKILL_EFFECTS[name] = fn


def _fx_buff_self(game, op, fx) -> None:
    dur = fx.get("duration") or op.skill.sdef.duration or 1.0
    if dur < 0:
        dur = float("inf")           # бесконечный навык
    op.add_effect(StatusEffect(
        name=op.skill.sdef.name, duration=dur,
        modifiers={fx["stat"]: fx["amount"]}, tag=f"skill:{fx['stat']}",
    ))


def _fx_summon(game, op, fx) -> None:
    """Призыв юнитов в свободные подходящие гексы зоны tiles."""
    unit = fx.get("unit", "")
    count = max(1, int(fx.get("count", 1)))
    duration = fx.get("duration", 0.0)
    tiles = fx.get("tiles")
    if tiles:
        from .hexmath import hex_add, rotate_pattern
        cand = [hex_add(op.tile, t)
                for t in rotate_pattern([tuple(t) for t in tiles], op.facing)]
    else:
        cand = op.range_tiles()
    placed = 0
    for t in cand:
        if placed >= count:
            break
        if game.summon(unit, t, op.facing, duration):
            placed += 1


def _fx_gain_dp(game, op, fx) -> None:
    game.gain_dp(fx.get("amount", 5))


def _fx_heal_burst(game, op, fx) -> None:
    """Разово лечит самого раненого союзника в радиусе действия."""
    tiles = set(op.range_tiles())
    allies = [o for o in game.operators if o.tile in tiles and o.hp < o.max_hp]
    if allies:
        target = min(allies, key=lambda o: o.hp / o.max_hp)
        game.heal(op, target, op.atk * fx.get("mult", 2.0))


def _fx_aoe_damage(game, op, fx) -> None:
    tiles = set(op.range_tiles())
    for e in list(game.enemies):
        if e.tile in tiles:
            game.deal_damage(op, e, op.atk * fx.get("mult", 1.5),
                             fx.get("dtype", "physical"))


def _fx_stun_in_range(game, op, fx) -> None:
    tiles = set(op.range_tiles())
    for e in game.enemies:
        if e.tile in tiles:
            e.add_effect(StatusEffect(
                name="Оглушение", duration=fx.get("duration", 2.0),
                modifiers={"stun": True}, tag="stun",
            ))


def _fx_heal_self(game, op, fx) -> None:
    game.heal(op, op, op.max_hp * fx.get("fraction", 0.3))


# --- Зональные эффекты (используются редактором навыков) ---
# fx["tiles"] — список смещений (q, r) для разворота на восток; при активации
# они поворачиваются по направлению оператора. Без tiles берётся зона атаки.

def _resolve_tiles(op, fx) -> set:
    from .hexmath import hex_add, rotate_pattern
    tiles = fx.get("tiles")
    if tiles:
        return {hex_add(op.tile, t)
                for t in rotate_pattern([tuple(t) for t in tiles], op.facing)}
    return set(op.range_tiles())


def _fx_zone_damage(game, op, fx) -> None:
    tiles = _resolve_tiles(op, fx)
    cands = sorted((e for e in game.enemies if e.alive and e.tile in tiles),
                   key=lambda e: -e.progress)
    for e in cands[:fx.get("max_targets", 99)]:
        for _ in range(max(1, int(fx.get("hits", 1)))):
            if not e.alive:
                break
            game.deal_damage(op, e, op.atk * fx.get("mult", 1.0),
                             fx.get("dtype", op.odef.damage_type))


def _fx_zone_heal(game, op, fx) -> None:
    tiles = _resolve_tiles(op, fx)
    allies = sorted((o for o in game.operators
                     if o.alive and o.tile in tiles and o.hp < o.max_hp),
                    key=lambda o: o.hp / o.max_hp)
    for o in allies[:fx.get("max_targets", 99)]:
        game.heal(op, o, op.atk * fx.get("mult", 1.0))


def _fx_zone_stun(game, op, fx) -> None:
    tiles = _resolve_tiles(op, fx)
    for e in game.enemies:
        if e.alive and e.tile in tiles:
            e.add_effect(StatusEffect(
                name="Оглушение", duration=fx.get("duration", 2.0),
                modifiers={"stun": True}, tag="stun"))


def _fx_zone_slow(game, op, fx) -> None:
    tiles = _resolve_tiles(op, fx)
    for e in game.enemies:
        if e.alive and e.tile in tiles:
            e.add_effect(StatusEffect(
                name="Замедление", duration=fx.get("duration", 2.0),
                modifiers={"speed_mult": fx.get("mult", 0.5)}, tag="slow"))


def _fx_zone_debuff(game, op, fx) -> None:
    """Дебафф врагов в зоне: fx: stat, amount, duration."""
    tiles = _resolve_tiles(op, fx)
    for e in game.enemies:
        if e.alive and e.tile in tiles:
            e.add_effect(StatusEffect(
                name="Дебафф", duration=fx.get("duration", 5.0),
                modifiers={fx.get("stat", "atk_mult"): fx.get("amount", 0.7)},
                tag=f"debuff:{fx.get('stat', 'atk_mult')}"))


def _fx_zone_buff_allies(game, op, fx) -> None:
    tiles = _resolve_tiles(op, fx)
    for o in game.operators:
        if o.alive and o.tile in tiles:
            o.add_effect(StatusEffect(
                name=op.skill.sdef.name if op.skill else "Бафф",
                duration=fx.get("duration", 10.0),
                modifiers={fx.get("stat", "atk_mult"): fx.get("amount", 1.3)},
                tag=f"allybuff:{fx.get('stat', 'atk_mult')}"))


register_skill_effect("summon", _fx_summon)
register_skill_effect("zone_damage", _fx_zone_damage)
register_skill_effect("zone_heal", _fx_zone_heal)
register_skill_effect("zone_stun", _fx_zone_stun)
register_skill_effect("zone_slow", _fx_zone_slow)
register_skill_effect("zone_debuff", _fx_zone_debuff)
register_skill_effect("zone_buff_allies", _fx_zone_buff_allies)

register_skill_effect("buff_self", _fx_buff_self)
register_skill_effect("gain_dp", _fx_gain_dp)
register_skill_effect("heal_burst", _fx_heal_burst)
register_skill_effect("aoe_damage", _fx_aoe_damage)
register_skill_effect("stun_in_range", _fx_stun_in_range)
register_skill_effect("heal_self", _fx_heal_self)
