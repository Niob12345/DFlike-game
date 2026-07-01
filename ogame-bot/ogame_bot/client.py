"""Абстрактный интерфейс игрового клиента.

Реализуют:
  * SimulatedGameClient  — офлайн-симуляция (тесты, демо);
  * PlaywrightGameClient — реальная автоматизация браузера.

Бот (automation.py) работает только через этот интерфейс.
"""
from __future__ import annotations

import abc
from typing import List

from .models import Coords, GameState, PlanetState


class GameClient(abc.ABC):
    @abc.abstractmethod
    def login(self) -> None:
        """Войти в игру (для симуляции — no-op)."""

    @abc.abstractmethod
    def get_state(self) -> GameState:
        """Полное состояние аккаунта: планеты + исследования + атаки."""

    def get_planets(self) -> List[PlanetState]:
        return self.get_state().planets

    @abc.abstractmethod
    def refresh(self, planet: PlanetState) -> PlanetState:
        """Обновить ресурсы/постройки/флот одной планеты."""

    @abc.abstractmethod
    def build(self, planet: PlanetState, building_key: str, tech_id: int) -> bool:
        """Поставить постройку здания в очередь."""

    # --- Расширенные действия (по умолчанию недоступны) -------------------
    def research(self, key: str, tech_id: int) -> bool:
        return False

    def build_ship(self, planet: PlanetState, key: str, tech_id: int, amount: int = 1) -> bool:
        return False

    def send_fleet(self, mission) -> bool:
        return False

    def scan_empty_slots(self, near: Coords, max_results: int = 20) -> List[Coords]:
        return []

    @abc.abstractmethod
    def close(self) -> None:
        """Освободить ресурсы."""
