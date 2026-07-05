"""Статусные эффекты: баффы, дебаффы, DoT/HoT, стан, замедление.

Модификаторы статов складываются так:
  additive:  atk, def, res, block            -> прибавка к базе
  multiplicative: atk_mult, def_mult, speed_mult, aspd_mult -> перемножаются
Флаги: stun (юнит не действует), invisible (не выбирается врагами).
"""
from __future__ import annotations

from dataclasses import dataclass, field


ADDITIVE = {"atk", "def", "res", "block"}
MULTIPLICATIVE = {"atk_mult", "def_mult", "speed_mult", "aspd_mult"}
FLAGS = {"stun", "invisible"}


@dataclass
class StatusEffect:
    name: str
    duration: float                    # секунды; float('inf') — постоянный
    modifiers: dict = field(default_factory=dict)
    dot: float = 0.0                   # урона в секунду (true damage)
    hot: float = 0.0                   # лечения в секунду
    source_id: int = 0                 # id юнита-источника
    tag: str = ""                      # для стакинга: эффект с тем же tag заменяется

    def expired(self) -> bool:
        return self.duration <= 0.0


class EffectHost:
    """Примесь для юнитов: хранение и применение статусных эффектов."""

    def __init__(self) -> None:
        self.effects: list[StatusEffect] = []

    def add_effect(self, eff: StatusEffect) -> None:
        if eff.tag:
            self.effects = [e for e in self.effects if e.tag != eff.tag]
        self.effects.append(eff)

    def clear_effects(self, tag: str | None = None) -> None:
        if tag is None:
            self.effects = []
        else:
            self.effects = [e for e in self.effects if e.tag != tag]

    def has_flag(self, flag: str) -> bool:
        return any(e.modifiers.get(flag) for e in self.effects)

    def stat_add(self, stat: str) -> float:
        return sum(e.modifiers.get(stat, 0) for e in self.effects)

    def stat_mult(self, stat: str) -> float:
        m = 1.0
        for e in self.effects:
            m *= e.modifiers.get(stat, 1.0)
        return m

    def tick_effects(self, dt: float) -> tuple[float, float]:
        """Возвращает (суммарный DoT, суммарный HoT) за dt; убирает истёкшие."""
        dot = hot = 0.0
        for e in self.effects:
            dot += e.dot * dt
            hot += e.hot * dt
            e.duration -= dt
        self.effects = [e for e in self.effects if not e.expired()]
        return dot, hot
