"""Шина событий — основной канал расширения игры модами.

События ядра:
  game_start(game), game_end(game, victory),
  wave_start(game, index), enemy_spawned(game, enemy),
  enemy_killed(game, enemy, killer), enemy_leaked(game, enemy),
  operator_deployed(game, op), operator_retreated(game, op),
  operator_died(game, op), skill_used(game, op, skill),
  damage_dealt(game, source, target, amount, dtype), tick(game, dt)
"""
from __future__ import annotations

from collections import defaultdict
from typing import Callable


class EventBus:
    def __init__(self) -> None:
        self._subs: dict[str, list[Callable]] = defaultdict(list)

    def subscribe(self, name: str, fn: Callable) -> None:
        self._subs[name].append(fn)

    def unsubscribe(self, name: str, fn: Callable) -> None:
        if fn in self._subs.get(name, []):
            self._subs[name].remove(fn)

    def emit(self, name: str, *args, **kwargs) -> None:
        for fn in list(self._subs.get(name, [])):
            fn(*args, **kwargs)
