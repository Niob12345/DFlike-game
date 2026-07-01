"""Движок принятия решений: что строить на планете следующим.

Приоритеты (оптимальная экономико-экспансионная стратегия):
  1. Дефицит энергии        -> солнечная/термоядерная электростанция.
  2. Переполнение хранилища  -> хранилище.
  3. Нужное сооружение       -> фабрика роботов / лаборатория / верфь / наниты.
  4. Иначе                   -> апгрейд шахты с лучшим ROI (с учётом плазмы).

Сооружения нужны для оптимума: робофабрика ускоряет стройку, лаборатория
открывает исследования, верфь — корабли/колонизаторы, наниты — позднюю стадию.
"""
from __future__ import annotations

from typing import Optional

from . import economy
from .config import StrategyConfig
from .data import BUILDINGS, MINES, STORAGES
from .models import BuildOrder, GameState, PlanetState


class Strategy:
    def __init__(self, config: StrategyConfig, energy_tech: int = 0):
        self.cfg = config
        self.energy_tech = energy_tech
        self._max_levels = {
            "metal_mine": config.max_metal_mine,
            "crystal_mine": config.max_crystal_mine,
            "deuterium_synthesizer": config.max_deuterium_mine,
        }

    def _plasma(self, state: Optional[GameState]) -> int:
        return state.research_level("plasma") if state else 0

    def decide(self, planet: PlanetState, state: Optional[GameState] = None) -> Optional[BuildOrder]:
        order = self._energy_order(planet, state)
        if order is not None:
            return order
        order = self._storage_order(planet, state)
        if order is not None:
            return order
        order = self._facility_order(planet, state)
        if order is not None:
            return order
        return self._mine_order(planet, state)

    # --- Энергия -----------------------------------------------------------
    def _energy_order(self, planet, state) -> Optional[BuildOrder]:
        prod = economy.compute_production(planet, self.energy_tech, self._plasma(state))
        if prod.energy_available >= self.cfg.min_energy_buffer:
            return None
        solar_lvl = planet.level("solar_plant")
        use_fusion = (
            self.cfg.fusion_after_solar_level > 0
            and solar_lvl >= self.cfg.fusion_after_solar_level
        )
        key = "fusion_reactor" if use_fusion else "solar_plant"
        b = BUILDINGS[key]
        target = planet.level(key) + 1
        return BuildOrder("building", key, b.tech_id, target, b.cost(target),
                          reason=f"дефицит энергии ({prod.energy_available:.0f})")

    # --- Хранилища ---------------------------------------------------------
    def _storage_order(self, planet, state) -> Optional[BuildOrder]:
        prod = economy.compute_production(planet, self.energy_tech, self._plasma(state))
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
            if projected >= capacity and current >= capacity * 0.85:
                key = STORAGES[res]
                b = BUILDINGS[key]
                target = planet.level(key) + 1
                return BuildOrder("building", key, b.tech_id, target, b.cost(target),
                                  reason=f"хранилище {res} почти полно")
        return None

    # --- Сооружения --------------------------------------------------------
    def _facility_order(self, planet, state) -> Optional[BuildOrder]:
        mm = planet.level("metal_mine")
        # Все сооружения стоят дейтерий — не строим их без добычи дейтерия,
        # иначе бот застрянет в ожидании недостижимой стоимости.
        if planet.level("deuterium_synthesizer") < 1:
            return None
        is_home = planet.is_homeworld or (state is not None and state.homeworld() is planet)

        # Фабрика роботов — ускоряет всю стройку (строим на каждой планете).
        robo = planet.level("robotics_factory")
        robo_target = 2 if mm < 20 else (10 if mm < 30 else robo)
        if robo < robo_target and mm >= 4:
            return self._fac_order("robotics_factory", planet)

        if is_home:
            # Лаборатория — растёт вместе с экономикой, открывает исследования.
            lab = planet.level("research_lab")
            lab_target = min(12, 1 + mm // 3)
            if lab < lab_target and mm >= 3:
                return self._fac_order("research_lab", planet)

            # Верфь — для колонизаторов и транспортов при экспансии.
            ship = planet.level("shipyard")
            want_ships = state is not None and state.research_level("astrophysics") >= 1
            ship_target = 4 if want_ships else (1 if mm >= 8 else 0)
            if ship < ship_target and robo >= 2:
                return self._fac_order("shipyard", planet)

            # Фабрика нанитов — поздняя стадия, сильно ускоряет стройку.
            nanite = planet.level("nanite_factory")
            if nanite < 1 and robo >= 10 and mm >= 22:
                return self._fac_order("nanite_factory", planet)
        return None

    def _fac_order(self, key, planet) -> BuildOrder:
        b = BUILDINGS[key]
        target = planet.level(key) + 1
        return BuildOrder("building", key, b.tech_id, target, b.cost(target),
                          reason="сооружение (оптимум)")

    # --- Шахты (ROI + соотношения) -----------------------------------------
    def _mine_order(self, planet, state) -> Optional[BuildOrder]:
        # Сначала держим оптимальные соотношения: кристалл и дейтерий не должны
        # сильно отставать от металла. Это же гарантирует добычу дейтерия.
        mm = planet.level("metal_mine")
        cm = planet.level("crystal_mine")
        dm = planet.level("deuterium_synthesizer")
        crystal_target = mm - self.cfg.crystal_offset
        deut_target = mm - self.cfg.deut_offset
        if cm < crystal_target and cm < self._max_levels["crystal_mine"]:
            return self._ratio_order("crystal_mine", cm)
        if dm < deut_target and dm < self._max_levels["deuterium_synthesizer"]:
            return self._ratio_order("deuterium_synthesizer", dm)

        plasma = self._plasma(state)
        best: Optional[BuildOrder] = None
        best_roi = -1.0
        for key in MINES:
            level = planet.level(key)
            if level >= self._max_levels[key]:
                continue
            target = level + 1
            gain = self._production_gain(planet, key, target, plasma)
            value_gain = gain * self._gain_weight(key)
            cost = BUILDINGS[key].cost(target)
            cost_value = cost.total(self.cfg.weights)
            if cost_value <= 0:
                continue
            roi = value_gain / cost_value
            if roi > best_roi:
                best_roi = roi
                best = BuildOrder("building", key, BUILDINGS[key].tech_id, target, cost,
                                  reason=f"ROI {roi * 1000:.2f}/k")
        return best

    def _ratio_order(self, key, level) -> BuildOrder:
        b = BUILDINGS[key]
        target = level + 1
        return BuildOrder("building", key, b.tech_id, target, b.cost(target),
                          reason="соотношение шахт")

    def _production_gain(self, planet, key, target, plasma) -> float:
        cur = planet.level(key)
        if key == "metal_mine":
            base = economy.metal_production(target) - economy.metal_production(cur)
            return base * (1 + 0.01 * plasma)
        if key == "crystal_mine":
            base = economy.crystal_production(target) - economy.crystal_production(cur)
            return base * (1 + 0.0066 * plasma)
        if key == "deuterium_synthesizer":
            base = (economy.deuterium_production(target, planet.temperature)
                    - economy.deuterium_production(cur, planet.temperature))
            return base * (1 + 0.0033 * plasma)
        return 0.0

    def _gain_weight(self, key) -> float:
        return {
            "metal_mine": self.cfg.weight_metal,
            "crystal_mine": self.cfg.weight_crystal,
            "deuterium_synthesizer": self.cfg.weight_deuterium,
        }[key]
