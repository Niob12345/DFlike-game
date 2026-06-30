"""Загрузка и валидация конфигурации бота."""
from __future__ import annotations

import os
from dataclasses import dataclass, field
from typing import Any, Dict

try:
    import yaml  # type: ignore
except ImportError:  # pragma: no cover
    yaml = None

from .data import ResourceWeights


@dataclass
class StrategyConfig:
    # Веса ценности ресурсов для ROI-оценки.
    weight_metal: float = 1.0
    weight_crystal: float = 1.5
    weight_deuterium: float = 3.0
    # Максимальные уровни шахт (чтобы бот не строил бесконечно).
    max_metal_mine: int = 30
    max_crystal_mine: int = 28
    max_deuterium_mine: int = 26
    # Запас энергии: строить электростанцию, пока доступная энергия < этого.
    min_energy_buffer: float = 0.0
    # За сколько часов вперёд проверять переполнение хранилищ.
    storage_horizon_hours: float = 6.0
    # Строить термоядерную станцию вместо солнечной при достижении этого
    # уровня солнечной (0 = никогда).
    fusion_after_solar_level: int = 0

    @property
    def weights(self) -> ResourceWeights:
        return ResourceWeights(self.weight_metal, self.weight_crystal, self.weight_deuterium)


@dataclass
class AccountConfig:
    universe: str = ""        # имя вселенной, напр. "Quantum"
    server_url: str = ""      # напр. "https://s123-en.ogame.gameforge.com"
    language: str = "en"
    email: str = ""
    password: str = ""


@dataclass
class BotConfig:
    mode: str = "simulate"           # "simulate" | "live"
    headless: bool = True
    poll_interval_seconds: float = 300.0
    min_action_delay: float = 2.0    # антибот: пауза между действиями
    max_action_delay: float = 7.0
    universe_speed: int = 1
    energy_tech: int = 0
    account: AccountConfig = field(default_factory=AccountConfig)
    strategy: StrategyConfig = field(default_factory=StrategyConfig)
    # Параметры демо-симуляции.
    sim_hours: float = 48.0
    sim_temperature: int = 30


def _expand_env(value: Any) -> Any:
    if isinstance(value, str):
        return os.path.expandvars(value)
    return value


def load_config(path: str) -> BotConfig:
    if yaml is None:
        raise RuntimeError("Не установлен PyYAML. Выполните: pip install pyyaml")
    with open(path, "r", encoding="utf-8") as fh:
        raw: Dict[str, Any] = yaml.safe_load(fh) or {}

    cfg = BotConfig()
    cfg.mode = raw.get("mode", cfg.mode)
    cfg.headless = raw.get("headless", cfg.headless)
    cfg.poll_interval_seconds = raw.get("poll_interval_seconds", cfg.poll_interval_seconds)
    cfg.min_action_delay = raw.get("min_action_delay", cfg.min_action_delay)
    cfg.max_action_delay = raw.get("max_action_delay", cfg.max_action_delay)
    cfg.universe_speed = raw.get("universe_speed", cfg.universe_speed)
    cfg.energy_tech = raw.get("energy_tech", cfg.energy_tech)
    cfg.sim_hours = raw.get("sim_hours", cfg.sim_hours)
    cfg.sim_temperature = raw.get("sim_temperature", cfg.sim_temperature)

    acc = raw.get("account", {}) or {}
    cfg.account = AccountConfig(
        universe=_expand_env(acc.get("universe", "")),
        server_url=_expand_env(acc.get("server_url", "")),
        language=_expand_env(acc.get("language", "en")),
        email=_expand_env(acc.get("email", "")),
        password=_expand_env(acc.get("password", "")),
    )

    strat = raw.get("strategy", {}) or {}
    base = StrategyConfig()
    cfg.strategy = StrategyConfig(
        weight_metal=strat.get("weight_metal", base.weight_metal),
        weight_crystal=strat.get("weight_crystal", base.weight_crystal),
        weight_deuterium=strat.get("weight_deuterium", base.weight_deuterium),
        max_metal_mine=strat.get("max_metal_mine", base.max_metal_mine),
        max_crystal_mine=strat.get("max_crystal_mine", base.max_crystal_mine),
        max_deuterium_mine=strat.get("max_deuterium_mine", base.max_deuterium_mine),
        min_energy_buffer=strat.get("min_energy_buffer", base.min_energy_buffer),
        storage_horizon_hours=strat.get("storage_horizon_hours", base.storage_horizon_hours),
        fusion_after_solar_level=strat.get("fusion_after_solar_level", base.fusion_after_solar_level),
    )
    return cfg
