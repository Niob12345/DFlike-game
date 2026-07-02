"""Оркестратор бота: цикл «прочитать состояние -> решить -> действовать».

Порядок приоритетов на каждом тике:
  1. Эвакуация ресурсов с атакуемых планет (fleetsave/deployment).
  2. Исследования (общая очередь аккаунта).
  3. Колонизация (строим колонизатор и отправляем на лучшую пустую планету).
  4. Застройка каждой планеты (с задержкой стройки до 5 минут).
  5. Балансировка ресурсов между колониями (равномерное развитие).

Работает поверх любого GameClient (симулятор или реальный браузер).
"""
from __future__ import annotations

import math
import random
import time
from dataclasses import dataclass
from typing import Dict, List, Optional

from . import colonization, economy, fleet
from .client import GameClient
from .colonization import ColonizationConfig
from .config import BotConfig
from .data import BUILDINGS, RESEARCH, SHIPS
from .logger import get_logger
from .models import BuildOrder, Coords, GameState, PlanetState
from .research import ResearchPlanner
from .schedule import ActivityScheduler
from .strategy import Strategy

log = get_logger()


@dataclass
class TickResult:
    action: str
    detail: str
    sleep_seconds: float


class Bot:
    def __init__(self, client: GameClient, config: BotConfig):
        self.client = client
        self.cfg = config
        self.strategy = Strategy(config.strategy, energy_tech=config.energy_tech)
        self.research_planner = ResearchPlanner(config.colonization.target_colonies)
        self.col_cfg = ColonizationConfig(
            far_colonies=config.colonization.far_colonies,
            far_galaxy_offset=config.colonization.far_galaxy_offset,
            max_colonies=0,
        )
        self.scheduler = ActivityScheduler(config.schedule)
        # Запланированное время постройки на планете (джиттер до 5 минут).
        self._build_eta: Dict[str, float] = {}
        self._build_key: Dict[str, str] = {}

    def _now(self) -> float:
        if hasattr(self.client, "now"):
            return self.client.now()  # type: ignore[attr-defined]
        return time.time()

    def _cap(self) -> float:
        """Потолок ожидания: в адаптивном режиме спим до готовности ресурсов."""
        if self.cfg.adaptive_wait:
            return self.cfg.max_wait_seconds
        return self.cfg.poll_interval_seconds

    # --- Один полный тик ---------------------------------------------------
    def tick(self) -> TickResult:
        # Анти-бан: вне окна активности (ночь/перерыв) бот не действует.
        session_left = None
        if self.cfg.schedule.enabled:
            active, until_change = self.scheduler.poll(self._now())
            if not active:
                return TickResult("offline", "вне окна активности (анти-бан)",
                                  max(self.cfg.min_action_delay, until_change))
            session_left = until_change

        state = self.client.get_state()
        sleeps: List[float] = []

        # 1. Эвакуация при атаке — наивысший приоритет.
        if self.cfg.fleet.evacuation_enabled:
            r = self._handle_evacuation(state)
            if r is not None:
                sleeps.append(r)

        # 2. Исследования.
        if self.cfg.research_enabled:
            sleeps.append(self._handle_research(state))

        # 3. Колонизация.
        if self.cfg.colonization.enabled:
            sleeps.append(self._handle_colonization(state))

        # 4. Застройка планет.
        for planet in state.planets:
            if planet.is_moon:
                continue
            sleeps.append(self._tick_planet(planet, state))

        # 5. Балансировка колоний.
        if self.cfg.fleet.balance_enabled:
            self._handle_balance(state)

        sleep = min([s for s in sleeps if s > 0], default=self.cfg.poll_interval_seconds)
        # Не действуем дольше текущей сессии — иначе следующий тик уйдёт в перерыв.
        if session_left is not None:
            sleep = min(sleep, session_left)
        # Проснуться заранее, если приближается атака, ради которой стоит реагировать.
        if self.cfg.fleet.evacuation_enabled:
            atk = fleet.next_hostile_attack(state, self._now(),
                                            self.cfg.fleet.min_loot_to_react)
            if atk is not None:
                wake = atk.arrival_time - self.cfg.fleet.evacuation_lead_seconds
                remaining = wake - self._now()
                if remaining > 0:
                    sleep = min(sleep, remaining)
        return TickResult("tick", f"{len(state.planets)} планет", sleep)

    # --- 1. Эвакуация ------------------------------------------------------
    def _handle_evacuation(self, state: GameState) -> Optional[float]:
        lead = self.cfg.fleet.evacuation_lead_seconds
        targets = fleet.planets_under_attack(state, self._now(), lead)
        acted = False
        for planet in targets:
            self.client.refresh(planet)
            # Расчёт целесообразности: если грабёж невелик — не реагируем.
            if not fleet.worth_reacting(planet, self.cfg.fleet.min_loot_to_react):
                log.info("[%s] атака неопасна (грабёж ~%.0f < %.0f) — игнорирую",
                         planet.name, fleet.estimate_loot(planet),
                         self.cfg.fleet.min_loot_to_react)
                continue
            hs = state.research_level("hyperspace")
            mission = fleet.evacuation_mission(state, planet, hs)
            if mission and (mission.ships or mission.resources.total() > 0):
                if self.client.send_fleet(mission):
                    log.warning("[%s] ЭВАКУАЦИЯ: %s", planet.name, mission)
                    acted = True
        return 5.0 if acted else None

    # --- 2. Исследования ---------------------------------------------------
    def _handle_research(self, state: GameState) -> float:
        if state.research_busy and state.research_busy_until:
            return max(1.0, state.research_busy_until - self._now())
        home = state.homeworld()
        if home is None or home.level("research_lab") < 1:
            return self._cap()
        nxt = self.research_planner.next(state)
        if nxt is None:
            return self._cap()
        key, target, reason = nxt
        r = RESEARCH[key]
        cost = r.cost(target)
        self.client.refresh(home)
        if home.resources.can_afford(cost):
            if self.client.research(key, r.tech_id):
                log.info("Исследую %s -> ур.%d (%s)", r.name, target, reason)
                return 3.0
            return self.cfg.poll_interval_seconds
        prod = economy.compute_production(home, self.cfg.energy_tech,
                                          state.research_level("plasma"))
        wait = economy.time_to_afford(home, cost, prod)
        return _clamp(wait, self._cap())

    # --- 3. Колонизация ----------------------------------------------------
    def _handle_colonization(self, state: GameState) -> float:
        if not colonization.needs_more_colonies(state, self.col_cfg):
            return self._cap()
        home = state.homeworld()
        if home is None or not home.coords:
            return self._cap()
        self.client.refresh(home)

        # Нужен колонизатор на родной планете.
        if home.ship_count("colony_ship") < 1:
            if home.level("shipyard") < 1:
                return self._cap()  # верфь построит стратегия
            s = SHIPS["colony_ship"]
            if home.resources.can_afford(s.cost):
                if self.client.build_ship(home, "colony_ship", s.tech_id, 1):
                    log.info("Строю колонизатор на %s", home.name)
                    return 5.0
            prod = economy.compute_production(home, self.cfg.energy_tech,
                                              state.research_level("plasma"))
            return _clamp(economy.time_to_afford(home, s.cost, prod), self._cap())

        # Есть колонизатор — ищем цель и отправляем.
        target = self._pick_colony_target(state, home)
        if target is None:
            return self._cap()
        mission = fleet.FleetMission(
            home.id, str(target), "colonization",
            ships={"colony_ship": 1}, reason="колонизация",
        )
        if self.client.send_fleet(mission):
            log.info("Колонизирую %s (%s)", target,
                     "дальняя галактика" if colonization._want_far(state, self.col_cfg)
                     else "рядом с домом")
            return 10.0
        return self.cfg.poll_interval_seconds

    def _pick_colony_target(self, state: GameState, home: PlanetState) -> Optional[Coords]:
        home_c = Coords.parse(home.coords)
        if colonization._want_far(state, self.col_cfg):
            near = Coords(colonization.preferred_far_region(home_c, self.col_cfg),
                          self._rand_system(), 8)
        else:
            near = Coords(home_c.galaxy, home_c.system, 8)
        slots = self.client.scan_empty_slots(near, 30)
        return colonization.pick_target(state, slots, self.col_cfg)

    def _rand_system(self) -> int:
        return random.randint(1, 499)

    # --- 4. Застройка планеты (с джиттером) --------------------------------
    def _tick_planet(self, planet: PlanetState, state: GameState) -> float:
        self.client.refresh(planet)
        if planet.is_busy:
            if planet.busy_until:
                remaining = max(0.0, planet.busy_until - self._now())
                if remaining > 0:
                    return remaining + 1
            else:
                # Live-режим: точное время окончания неизвестно — ждём и перепроверим.
                return self.cfg.poll_interval_seconds

        order = self.strategy.decide(planet, state)
        if order is None:
            self._build_eta.pop(planet.id, None)
            return self._cap()

        if not planet.resources.can_afford(order.cost):
            self._build_eta.pop(planet.id, None)
            prod = economy.compute_production(planet, self.cfg.energy_tech,
                                              state.research_level("plasma"))
            wait = economy.time_to_afford(planet, order.cost, prod)
            return _clamp(wait, self._cap())

        # Ресурсы есть. Не строим мгновенно: назначаем случайный момент.
        eta = self._build_eta.get(planet.id)
        if eta is None or self._build_key.get(planet.id) != order.key:
            jitter = (self.cfg.early_game_jitter_seconds if self.cfg.early_game
                      else self.cfg.build_jitter_seconds)
            delay = random.uniform(0, jitter)
            self._build_eta[planet.id] = self._now() + delay
            self._build_key[planet.id] = order.key
            return max(1.0, delay)

        if self._now() < eta:
            return max(1.0, eta - self._now())

        # Время пришло — строим.
        self._build_eta.pop(planet.id, None)
        self._build_key.pop(planet.id, None)
        if self.client.build(planet, order.key, order.tech_id):
            log.info("[%s] строю %s", planet.name, order)
            return 2.0
        return self.cfg.poll_interval_seconds

    # --- 5. Балансировка ---------------------------------------------------
    def _handle_balance(self, state: GameState) -> None:
        hs = state.research_level("hyperspace")
        mission = fleet.balance_mission(state, self.cfg.fleet.balance_min_transfer, hs)
        if mission and mission.ships:
            if self.client.send_fleet(mission):
                log.info("Балансировка: %s", mission)

    # --- Боевой цикл -------------------------------------------------------
    def run_forever(self, stop_event=None) -> None:
        """Основной цикл. stop_event (threading.Event) — для остановки из GUI."""
        self.client.login()
        log.info("Бот запущен в режиме '%s'", self.cfg.mode)
        try:
            while not (stop_event and stop_event.is_set()):
                result = self.tick()
                sleep = max(result.sleep_seconds, self.cfg.min_action_delay)
                if not self._human_sleep(sleep, stop_event):
                    break
        except KeyboardInterrupt:
            log.info("Остановлено пользователем.")
        finally:
            self.client.close()
            log.info("Бот остановлен.")

    def _human_sleep(self, seconds: float, stop_event=None) -> bool:
        """Спим с антибот-джиттером. False если во время сна пришёл стоп."""
        jitter = random.uniform(self.cfg.min_action_delay, self.cfg.max_action_delay)
        total = seconds + jitter
        log.info("Сплю %s", _fmt(total))
        if stop_event is not None:
            return not stop_event.wait(total)
        time.sleep(total)
        return True


MIN_SLEEP = 1.0  # нижняя граница шага: гасит «зеноновские» микро-ожидания


def _clamp(wait: float, cap: float) -> float:
    if math.isinf(wait) or wait <= 0:
        return cap
    # Не возвращаем ожидания меньше секунды: из-за float ресурсы копятся
    # асимптотически к стоимости, и без пола бот застрял бы в микро-шагах.
    return max(MIN_SLEEP, min(wait, cap))


def _fmt(seconds: float) -> str:
    seconds = int(seconds)
    h, rem = divmod(seconds, 3600)
    m, s = divmod(rem, 60)
    if h:
        return f"{h}ч {m}м"
    if m:
        return f"{m}м {s}с"
    return f"{s}с"
