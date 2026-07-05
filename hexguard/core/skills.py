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
    """Состояние навыка у конкретного развёрнутого оператора."""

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
    op.add_effect(StatusEffect(
        name=op.skill.sdef.name, duration=dur,
        modifiers={fx["stat"]: fx["amount"]}, tag=f"skill:{fx['stat']}",
    ))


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


register_skill_effect("buff_self", _fx_buff_self)
register_skill_effect("gain_dp", _fx_gain_dp)
register_skill_effect("heal_burst", _fx_heal_burst)
register_skill_effect("aoe_damage", _fx_aoe_damage)
register_skill_effect("stun_in_range", _fx_stun_in_range)
register_skill_effect("heal_self", _fx_heal_self)
