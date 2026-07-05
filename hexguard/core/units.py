"""Юниты: операторы (обороняющиеся) и враги (атакующие волнами)."""
from __future__ import annotations

import itertools
from dataclasses import dataclass, field

from .effects import EffectHost
from .hexmath import (Axial, axial_to_pixel, hex_add, hex_range,
                      pixel_to_axial, rotate_pattern)
from .skills import SkillDef, SkillState

_uid = itertools.count(1)

CLASSES = ("vanguard", "guard", "defender", "sniper",
           "caster", "medic", "supporter", "specialist")


@dataclass
class OperatorDef:
    id: str
    name: str
    cls: str
    cost: int
    block: int
    position: str                  # melee | ranged
    hp: int
    atk: int
    defense: int
    res: int
    attack_interval: float
    redeploy_time: float
    range: list = field(default_factory=lambda: [[0, 0], [1, 0]])
    skill: str = ""
    traits: dict = field(default_factory=dict)
    damage_type: str = "physical"
    rarity: int = 2
    summon_only: bool = False        # не попадает в отряд: только призыв
    description: str = ""

    @classmethod
    def from_json(cls, oid: str, d: dict) -> "OperatorDef":
        if "range_radius" in d:
            rng = [list(h) for h in hex_range((0, 0), d["range_radius"])]
        else:
            rng = d.get("range", [[0, 0], [1, 0]])
        return cls(
            id=oid, name=d.get("name", oid), cls=d["class"],
            cost=d["cost"], block=d.get("block", 1),
            position=d.get("position", "melee"),
            hp=d["hp"], atk=d["atk"], defense=d.get("def", 0),
            res=d.get("res", 0),
            attack_interval=d.get("attack_interval", 1.0),
            redeploy_time=d.get("redeploy_time", 40.0),
            range=rng,
            skill=d.get("skill", ""),
            traits=d.get("traits", {}),
            damage_type=d.get("damage_type", "physical"),
            rarity=d.get("rarity", 2),
            summon_only=d.get("summon_only", False),
            description=d.get("description", ""),
        )


class Unit(EffectHost):
    def __init__(self, hp: int) -> None:
        super().__init__()
        self.uid = next(_uid)
        self.max_hp = float(hp)
        self.hp = float(hp)
        self.alive = True

    @property
    def stunned(self) -> bool:
        return self.has_flag("stun")


class Operator(Unit):
    def __init__(self, odef: OperatorDef, skill_def: SkillDef | None,
                 tile: Axial, facing: int) -> None:
        super().__init__(odef.hp)
        self.odef = odef
        self.tile = tile
        self.facing = facing
        self.skill = SkillState(skill_def) if skill_def else None
        self.blocked: list["Enemy"] = []
        self.attack_cd = 0.0
        self.target: "Enemy | None" = None
        self.total_damage = 0.0          # нанесённый урон (агро врагов)
        self.deploy_seq = 0              # порядок развёртывания (агро)
        self.summoned = False            # призван навыком, а не с карточки
        self.expires_at = 0.0            # время исчезновения призыва (0 — нет)

    # эффективные статы с учётом баффов
    @property
    def atk(self) -> float:
        return max(0.0, (self.odef.atk + self.stat_add("atk")) * self.stat_mult("atk_mult"))

    @property
    def defense(self) -> float:
        return max(0.0, (self.odef.defense + self.stat_add("def")) * self.stat_mult("def_mult"))

    @property
    def res(self) -> float:
        return min(95.0, self.odef.res + self.stat_add("res"))

    @property
    def block(self) -> int:
        return max(0, int(self.odef.block + self.stat_add("block")))

    @property
    def attack_interval(self) -> float:
        return self.odef.attack_interval / max(0.1, self.stat_mult("aspd_mult"))

    def range_tiles(self) -> list[Axial]:
        return [hex_add(self.tile, off)
                for off in rotate_pattern(self.odef.range, self.facing)]

    def free_block_slots(self) -> int:
        return self.block - len(self.blocked)


@dataclass
class EnemyDef:
    id: str
    name: str
    hp: int
    atk: int
    defense: int
    res: int
    speed: float                   # тайлов в секунду
    attack_interval: float
    attack_range: int = 0          # 0 — только блокирующий; >0 — радиус в гексах
    damage_type: str = "physical"
    life_cost: int = 1
    flying: bool = False
    abilities: list[dict] = field(default_factory=list)
    reward_dp: int = 0             # DP за убийство (для «денежных» врагов)
    tier: int = 0                  # 1-5: уровень для автоволн, 0 — не включать
    wave_cost: int = 2             # цена в бюджете генератора волн
    description: str = ""

    @classmethod
    def from_json(cls, eid: str, d: dict) -> "EnemyDef":
        return cls(
            id=eid, name=d.get("name", eid), hp=d["hp"], atk=d["atk"],
            defense=d.get("def", 0), res=d.get("res", 0),
            speed=d.get("speed", 0.5),
            attack_interval=d.get("attack_interval", 1.5),
            attack_range=d.get("attack_range", 0),
            damage_type=d.get("damage_type", "physical"),
            life_cost=d.get("life_cost", 1),
            flying=d.get("flying", False),
            abilities=d.get("abilities", []),
            reward_dp=d.get("reward_dp", 0),
            tier=d.get("tier", 0),
            wave_cost=d.get("wave_cost", 2),
            description=d.get("description", ""),
        )


class Enemy(Unit):
    def __init__(self, edef: EnemyDef, route: list[Axial]) -> None:
        super().__init__(edef.hp)
        self.edef = edef
        self.route = route
        # особые способности
        self.shield_hp = 0.0
        self.max_shield = 0.0
        for ab in edef.abilities:
            if ab.get("type") == "shield":
                self.shield_hp = self.max_shield = float(ab.get("hp", 500))
            elif ab.get("type") == "invisible":
                from .effects import StatusEffect
                self.add_effect(StatusEffect(
                    name="Невидимость", duration=float("inf"),
                    modifiers={"invisible": True}, tag="innate_invis"))
        # позиция — в пиксельном пространстве с size=1 (для плавного движения)
        self.route_px = [axial_to_pixel(h, 1.0) for h in route]
        self.seg = 0                      # индекс текущего отрезка маршрута
        self.x, self.y = self.route_px[0]
        self.blocked_by: Operator | None = None
        self.attack_cd = 0.0

    @property
    def atk(self) -> float:
        return max(0.0, (self.edef.atk + self.stat_add("atk")) * self.stat_mult("atk_mult"))

    @property
    def defense(self) -> float:
        return max(0.0, (self.edef.defense + self.stat_add("def")) * self.stat_mult("def_mult"))

    @property
    def res(self) -> float:
        return min(95.0, self.edef.res + self.stat_add("res"))

    @property
    def speed(self) -> float:
        return max(0.0, self.edef.speed * self.stat_mult("speed_mult"))

    @property
    def tile(self) -> Axial:
        return pixel_to_axial(self.x, self.y, 1.0)

    @property
    def progress(self) -> float:
        """Доля пройденного маршрута (для приоритета целей)."""
        if len(self.route_px) < 2:
            return 1.0
        return self.seg / (len(self.route_px) - 1)

    def move(self, dist: float) -> bool:
        """Продвинуться на dist (в единицах гекса). True — достиг конца."""
        while dist > 1e-9:
            if self.seg >= len(self.route_px) - 1:
                return True
            tx, ty = self.route_px[self.seg + 1]
            dx, dy = tx - self.x, ty - self.y
            seg_len = (dx * dx + dy * dy) ** 0.5
            if seg_len <= 1e-9 or dist >= seg_len:
                self.x, self.y = tx, ty
                self.seg += 1
                dist -= seg_len
            else:
                self.x += dx / seg_len * dist
                self.y += dy / seg_len * dist
                dist = 0.0
        return self.seg >= len(self.route_px) - 1
