"""Оркестратор бота: цикл «прочитать состояние -> решить -> построить».

Работает поверх любого GameClient (симулятор или реальный браузер).
"""
from __future__ import annotations

import math
import random
import time
from dataclasses import dataclass
from typing import List, Optional

from . import economy
from .client import GameClient
from .config import BotConfig
from .logger import get_logger
from .models import BuildOrder, PlanetState
from .strategy import Strategy

log = get_logger()


@dataclass
class TickResult:
    """Что бот сделал на одной планете и когда его стоит будить снова."""
    planet_id: str
    action: str             # "built" | "waiting" | "busy" | "idle" | "done"
    detail: str
    sleep_seconds: float


class Bot:
    def __init__(self, client: GameClient, config: BotConfig):
        self.client = client
        self.cfg = config
        self.strategy = Strategy(config.strategy, energy_tech=config.energy_tech)

    def _now(self) -> float:
        # Симулятор предоставляет собственные часы.
        if hasattr(self.client, "now"):
            return self.client.now()  # type: ignore[attr-defined]
        return time.time()

    def tick_planet(self, planet: PlanetState) -> TickResult:
        self.client.refresh(planet)

        # Если идёт стройка — ждём её завершения.
        if planet.is_busy and planet.busy_until:
            remaining = max(0.0, planet.busy_until - self._now())
            if remaining > 0:
                return TickResult(
                    planet.id, "busy",
                    f"стройка завершится через {_fmt(remaining)}",
                    remaining + 1,
                )

        order: Optional[BuildOrder] = self.strategy.decide(planet)
        if order is None:
            return TickResult(
                planet.id, "done", "все цели достигнуты",
                self.cfg.poll_interval_seconds,
            )

        if planet.resources.can_afford(order.cost):
            ok = self.client.build(planet, order.building_key, order.tech_id)
            if ok:
                log.info("[%s] строю %s", planet.name, order)
                return TickResult(planet.id, "built", str(order), 2.0)
            return TickResult(
                planet.id, "idle", f"не удалось построить {order.building_key}",
                self.cfg.poll_interval_seconds,
            )

        # Не хватает ресурсов — считаем, сколько ждать накопления.
        prod = economy.compute_production(planet, self.cfg.energy_tech)
        wait = economy.time_to_afford(planet, order.cost, prod)
        if math.isinf(wait):
            return TickResult(
                planet.id, "idle",
                f"недостижимо: {order.building_key} (нет добычи нужного ресурса)",
                self.cfg.poll_interval_seconds,
            )
        wait = min(wait, self.cfg.poll_interval_seconds)
        return TickResult(
            planet.id, "waiting",
            f"коплю на {order.building_key} ур.{order.target_level}, ~{_fmt(wait)}",
            max(5.0, wait),
        )

    def tick(self) -> List[TickResult]:
        results = []
        for planet in self.client.get_planets():
            results.append(self.tick_planet(planet))
        return results

    def run_forever(self) -> None:
        """Боевой цикл: бесконечно опрашивает планеты (для live-режима)."""
        self.client.login()
        log.info("Бот запущен в режиме '%s'", self.cfg.mode)
        try:
            while True:
                results = self.tick()
                sleep = min((r.sleep_seconds for r in results), default=self.cfg.poll_interval_seconds)
                sleep = max(sleep, self.cfg.min_action_delay)
                self._human_sleep(sleep)
        except KeyboardInterrupt:
            log.info("Остановлено пользователем.")
        finally:
            self.client.close()

    def _human_sleep(self, seconds: float) -> None:
        jitter = random.uniform(self.cfg.min_action_delay, self.cfg.max_action_delay)
        total = seconds + jitter
        log.info("Сплю %s", _fmt(total))
        time.sleep(total)


def _fmt(seconds: float) -> str:
    seconds = int(seconds)
    h, rem = divmod(seconds, 3600)
    m, s = divmod(rem, 60)
    if h:
        return f"{h}ч {m}м"
    if m:
        return f"{m}м {s}с"
    return f"{s}с"
