"""Логика колонизации.

Стратегия экспансии:
  * первые N колоний — в дальней галактике (запасной плацдарм, безопасность);
  * остальные — рядом с родной планетой, на «крупных» позициях (4–12 дают
    больше всего полей под застройку).

Число колоний ограничено уровнем астрофизики.
"""
from __future__ import annotations

from dataclasses import dataclass
from typing import List, Optional

from . import economy
from .models import Coords, GameState

# Позиции 4–12 в среднем дают планеты с наибольшим числом полей.
# Чем выше в списке — тем предпочтительнее.
POSITION_PREFERENCE = [8, 9, 7, 10, 6, 11, 5, 12, 4, 13, 3, 14, 2, 15, 1]


@dataclass
class ColonizationConfig:
    far_colonies: int = 1        # сколько колоний завести в дальней галактике
    far_galaxy_offset: int = 3   # на сколько галактик «дальше» от родной
    max_colonies: int = 0        # 0 = ограничение только астрофизикой


def position_rank(position: int) -> int:
    try:
        return POSITION_PREFERENCE.index(position)
    except ValueError:
        return len(POSITION_PREFERENCE)


def allowed_colonies(state: GameState, cfg: ColonizationConfig) -> int:
    by_astro = economy.max_colonies(state.research_level("astrophysics"))
    if cfg.max_colonies > 0:
        return min(by_astro, cfg.max_colonies)
    return by_astro


def needs_more_colonies(state: GameState, cfg: ColonizationConfig) -> bool:
    return len(state.colonies()) < allowed_colonies(state, cfg)


def _want_far(state: GameState, cfg: ColonizationConfig) -> bool:
    """Заводим ли сейчас дальнюю колонию (пока их меньше far_colonies)."""
    far_done = sum(
        1 for c in state.colonies()
        if state.homeworld() and c.coords
        and Coords.parse(c.coords).galaxy != Coords.parse(state.homeworld().coords).galaxy
    )
    return far_done < cfg.far_colonies


def _score(slot: Coords, home: Coords, want_far: bool) -> float:
    """Меньше — лучше."""
    pos = position_rank(slot.position)
    if want_far:
        # Дальняя галактика: важна позиция, удалённость — плюс.
        far_bonus = 0 if slot.galaxy != home.galaxy else 50
        return pos + far_bonus
    # Рядом с домом: позиция + близость по системам в той же галактике.
    galaxy_penalty = 0 if slot.galaxy == home.galaxy else 100
    system_dist = abs(slot.system - home.system)
    return pos + galaxy_penalty + system_dist / 20.0


def pick_target(state: GameState, empty_slots: List[Coords],
                cfg: ColonizationConfig) -> Optional[Coords]:
    """Выбрать лучшую пустую координату под колонию."""
    home_planet = state.homeworld()
    if not home_planet or not home_planet.coords or not empty_slots:
        return None
    home = Coords.parse(home_planet.coords)
    occupied = {p.coords for p in state.planets}
    candidates = [s for s in empty_slots if str(s) not in occupied]
    if not candidates:
        return None
    want_far = _want_far(state, cfg)
    return min(candidates, key=lambda s: _score(s, home, want_far))


def preferred_far_region(home: Coords, cfg: ColonizationConfig) -> int:
    """Целевая галактика для дальней колонии."""
    return home.galaxy + cfg.far_galaxy_offset
