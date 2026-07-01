"""Схема исследований: что изучать и до какого уровня, с учётом зависимостей.

Приоритеты подобраны под экономико-экспансионную стратегию:
  * астрофизика — для колонизации (каждый нечётный уровень = +1 колония);
  * плазма — мощный буст добычи (+1% M / +0.66% C / +0.33% D за уровень);
  * двигатели/шпионаж/компьютер — для флота, разведки и слотов флота.

Планировщик автоматически достраивает зависимости (prerequisites).
"""
from __future__ import annotations

from typing import Dict, List, Optional, Tuple

from . import economy
from .data import RESEARCH
from .models import GameState

# Требования технологий (OGame): key -> [(требуемая_технология, уровень)].
PREREQS: Dict[str, List[Tuple[str, int]]] = {
    "combustion_drive": [("energy", 1)],
    "impulse_drive": [("energy", 1)],
    "hyperspace_drive": [("hyperspace", 3)],
    "laser": [("energy", 2)],
    "ion": [("energy", 4), ("laser", 5)],
    "plasma": [("energy", 8), ("laser", 10), ("ion", 5)],
    "hyperspace": [("energy", 5), ("shielding", 5)],
    "shielding": [("energy", 3)],
    "astrophysics": [("espionage", 4), ("impulse_drive", 3)],
    "intergalactic_research_network": [("computer", 8), ("hyperspace", 8)],
}


def default_plan(target_astrophysics: int) -> List[Tuple[str, int]]:
    """Упорядоченный план (technology, целевой уровень) по приоритету."""
    return [
        ("energy", 3),
        ("combustion_drive", 2),
        ("espionage", 4),
        ("computer", 2),
        ("impulse_drive", 3),
        # Колонизация — высокий приоритет.
        ("astrophysics", target_astrophysics),
        # Подготовка к плазме (буст добычи).
        ("laser", 10),
        ("energy", 8),
        ("ion", 5),
        ("plasma", 12),
        # Расширение флота/слотов.
        ("computer", 8),
        ("impulse_drive", 6),
        ("shielding", 5),
        ("hyperspace", 8),
        ("intergalactic_research_network", 3),
        ("astrophysics", target_astrophysics + 4),
        ("plasma", 20),
    ]


class ResearchPlanner:
    def __init__(self, target_colonies: int = 8):
        # Астрофизика для target_colonies колоний: max_colonies(astro) >= n.
        self.target_astrophysics = max(1, 2 * target_colonies - 1)
        self.plan = default_plan(self.target_astrophysics)

    def next(self, state: GameState) -> Optional[Tuple[str, int, str]]:
        """Следующая технология: (ключ, целевой уровень, причина) или None."""
        for key, target in self.plan:
            current = state.research_level(key)
            if current >= target:
                continue
            # Достраиваем зависимости, если они не выполнены.
            dep = self._unmet_prereq(state, key)
            if dep is not None:
                dep_key, dep_level = dep
                return (dep_key, state.research_level(dep_key) + 1,
                        f"требование для {key}")
            return (key, current + 1, f"план -> ур.{target}")
        return None

    def _unmet_prereq(self, state: GameState, key: str, _seen=None):
        _seen = _seen or set()
        if key in _seen:
            return None
        _seen.add(key)
        for req_key, req_level in PREREQS.get(key, []):
            if state.research_level(req_key) < req_level:
                # Сначала зависимости зависимости.
                deeper = self._unmet_prereq(state, req_key, _seen)
                if deeper is not None:
                    return deeper
                return (req_key, req_level)
        return None
