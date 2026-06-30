"""Движок принятия решений: что строить на планете следующим.

Алгоритм (по приоритету):
  1. Дефицит энергии  -> солнечная (или термоядерная) электростанция.
  2. Грозит переполнение хранилища -> соответствующее хранилище.
  3. Иначе -> апгрейд шахты с лучшим ROI (прирост добычи на единицу стоимости).

Чистая логика, не зависит от браузера — полностью тестируется офлайн.
"""
from __future__ import annotations

from typing import Optional

from . import economy
from .config import StrategyConfig
from .data import BUILDINGS, MINES, STORAGES
from .models import BuildOrder, PlanetState


class Strategy:
    def __init__(self, config: StrategyConfig, energy_tech: int = 0):
        self.cfg = config
        self.energy_tech = energy_tech
        self._max_levels = {
            "metal_mine": config.max_metal_mine,
            "crystal_mine": config.max_crystal_mine,
            "deuterium_synthesizer": config.max_deuterium_mine,
        }

    def decide(self, planet: PlanetState) -> Optional[BuildOrder]:
        """Вернуть следующую постройку или None, если цели достигнуты."""
        order = self._energy_order(planet)
        if order is not None:
            return order

        order = self._storage_order(planet)
        if order is not None:
            return order

        return self._mine_order(planet)

    # --- Энергия -----------------------------------------------------------
    def _energy_order(self, planet: PlanetState) -> Optional[BuildOrder]:
        prod = economy.compute_production(planet, self.energy_tech)
        if prod.energy_available >= self.cfg.min_energy_buffer:
            return None

        # Выбор между солнечной и термоядерной станцией.
        solar_lvl = planet.level("solar_plant")
        use_fusion = (
            self.cfg.fusion_after_solar_level > 0
            and solar_lvl >= self.cfg.fusion_after_solar_level
        )
        key = "fusion_reactor" if use_fusion else "solar_plant"
        b = BUILDINGS[key]
        target = planet.level(key) + 1
        return BuildOrder(
            key, b.tech_id, target, b.cost(target),
            reason=f"дефицит энергии ({prod.energy_available:.0f})",
        )

    # --- Хранилища ---------------------------------------------------------
    def _storage_order(self, planet: PlanetState) -> Optional[BuildOrder]:
        prod = economy.compute_production(planet, self.energy_tech)
        cap = economy.planet_capacity(planet)
        horizon = self.cfg.storage_horizon_hours
        checks = [
            ("metal", planet.resources.metal, prod.metal, cap.metal),
            ("crystal", planet.resources.crystal, prod.crystal, cap.crystal),
            ("deuterium", planet.resources.deuterium, prod.deuterium, cap.deuterium),
        ]
        for res, current, rate, capacity in checks:
            if rate <= 0:
                continue
            projected = current + rate * horizon
            # Реагируем только когда хранилище уже почти полно.
            if projected >= capacity and current >= capacity * 0.85:
                key = STORAGES[res]
                b = BUILDINGS[key]
                target = planet.level(key) + 1
                return BuildOrder(
                    key, b.tech_id, target, b.cost(target),
                    reason=f"хранилище {res} почти полно",
                )
        return None

    # --- Шахты (ROI) -------------------------------------------------------
    def _mine_order(self, planet: PlanetState) -> Optional[BuildOrder]:
        best: Optional[BuildOrder] = None
        best_roi = -1.0
        for key in MINES:
            level = planet.level(key)
            if level >= self._max_levels[key]:
                continue
            target = level + 1
            gain = self._production_gain(planet, key, target)
            value_gain = gain * self._gain_weight(key)
            cost = BUILDINGS[key].cost(target)
            cost_value = cost.total(self.cfg.weights)
            if cost_value <= 0:
                continue
            roi = value_gain / cost_value
            if roi > best_roi:
                best_roi = roi
                best = BuildOrder(
                    key, BUILDINGS[key].tech_id, target, cost,
                    reason=f"ROI {roi * 1000:.2f}/k",
                )
        return best

    def _production_gain(self, planet: PlanetState, key: str, target: int) -> float:
        """Прирост добычи в час при апгрейде шахты до target."""
        cur = planet.level(key)
        if key == "metal_mine":
            return economy.metal_production(target) - economy.metal_production(cur)
        if key == "crystal_mine":
            return economy.crystal_production(target) - economy.crystal_production(cur)
        if key == "deuterium_synthesizer":
            return (
                economy.deuterium_production(target, planet.temperature)
                - economy.deuterium_production(cur, planet.temperature)
            )
        return 0.0

    def _gain_weight(self, key: str) -> float:
        return {
            "metal_mine": self.cfg.weight_metal,
            "crystal_mine": self.cfg.weight_crystal,
            "deuterium_synthesizer": self.cfg.weight_deuterium,
        }[key]
