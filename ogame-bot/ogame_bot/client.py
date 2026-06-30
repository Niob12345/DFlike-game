"""Абстрактный интерфейс игрового клиента.

Один и тот же интерфейс реализуют:
  * SimulatedGameClient  — офлайн-симуляция (тесты, демо);
  * PlaywrightGameClient — реальная автоматизация браузера.

Бот (automation.py) работает только через этот интерфейс и не знает,
живой это аккаунт или симуляция.
"""
from __future__ import annotations

import abc
from typing import List

from .models import PlanetState


class GameClient(abc.ABC):
    @abc.abstractmethod
    def login(self) -> None:
        """Войти в игру (для симуляции — no-op)."""

    @abc.abstractmethod
    def get_planets(self) -> List[PlanetState]:
        """Список планет аккаунта с актуальным состоянием."""

    @abc.abstractmethod
    def refresh(self, planet: PlanetState) -> PlanetState:
        """Обновить ресурсы/постройки одной планеты."""

    @abc.abstractmethod
    def build(self, planet: PlanetState, building_key: str, tech_id: int) -> bool:
        """Поставить постройку в очередь. True при успехе."""

    @abc.abstractmethod
    def close(self) -> None:
        """Освободить ресурсы."""
