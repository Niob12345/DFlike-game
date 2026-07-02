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
    # Оптимальные соотношения шахт: кристалл отстаёт от металла на offset,
    # дейтерий — ещё больше (классический баланс OGame).
    crystal_offset: int = 2
    deut_offset: int = 5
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
class ScheduleConfig:
    """Планировщик активности (анти-бан): окна «дня игрока» + сессии/перерывы."""
    enabled: bool = False            # включать для боевого режима
    adaptive: bool = True            # входить к моменту накопления ресурсов,
                                     # а не дробить день на фикс. сессии/перерывы
    tz_offset_hours: float = 0.0     # сдвиг «местного» времени
    active_start_hour: float = 8.0   # начало дня игрока
    active_end_hour: float = 24.0    # конец дня игрока (24 = полночь)
    daily_jitter_hours: float = 1.0  # ± случайный сдвиг границ каждый день
    session_min_minutes: float = 5.0
    session_max_minutes: float = 40.0
    break_min_minutes: float = 10.0
    break_max_minutes: float = 120.0
    seed: int = 0                    # 0 = случайный сид на каждый запуск


@dataclass
class FleetConfig:
    balance_enabled: bool = True          # выравнивать ресурсы между колониями
    balance_min_transfer: float = 50_000  # минимальный объём перевозки
    evacuation_enabled: bool = True       # эвакуировать ресурсы при атаке
    evacuation_lead_seconds: float = 1800.0  # за сколько до удара эвакуировать
    min_loot_to_react: float = 20000.0    # не реагировать, если грабёж меньше этого


@dataclass
class ColonizationSettings:
    enabled: bool = True
    target_colonies: int = 8       # сколько колоний хотим всего
    far_colonies: int = 1          # из них в дальней галактике
    far_galaxy_offset: int = 3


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
    build_jitter_seconds: float = 180.0  # случайная задержка стройки (до 3 мин)
    early_game: bool = False             # раннее развитие: очень короткий кулдаун
    early_game_jitter_seconds: float = 20.0
    adaptive_wait: bool = True           # спать до момента, когда постройка по карману
    max_wait_seconds: float = 14400.0    # потолок ожидания (4 ч) в адаптивном режиме
    universe_speed: int = 1
    research_speed: int = 1
    energy_tech: int = 0
    account: AccountConfig = field(default_factory=AccountConfig)
    strategy: StrategyConfig = field(default_factory=StrategyConfig)
    fleet: FleetConfig = field(default_factory=FleetConfig)
    colonization: ColonizationSettings = field(default_factory=ColonizationSettings)
    schedule: ScheduleConfig = field(default_factory=ScheduleConfig)
    research_enabled: bool = True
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
    cfg.build_jitter_seconds = raw.get("build_jitter_seconds", cfg.build_jitter_seconds)
    cfg.early_game = raw.get("early_game", cfg.early_game)
    cfg.early_game_jitter_seconds = raw.get("early_game_jitter_seconds", cfg.early_game_jitter_seconds)
    cfg.adaptive_wait = raw.get("adaptive_wait", cfg.adaptive_wait)
    cfg.max_wait_seconds = raw.get("max_wait_seconds", cfg.max_wait_seconds)
    cfg.universe_speed = raw.get("universe_speed", cfg.universe_speed)
    cfg.research_speed = raw.get("research_speed", cfg.research_speed)
    cfg.energy_tech = raw.get("energy_tech", cfg.energy_tech)
    cfg.research_enabled = raw.get("research_enabled", cfg.research_enabled)
    cfg.sim_hours = raw.get("sim_hours", cfg.sim_hours)
    cfg.sim_temperature = raw.get("sim_temperature", cfg.sim_temperature)

    fl = raw.get("fleet", {}) or {}
    fb = FleetConfig()
    cfg.fleet = FleetConfig(
        balance_enabled=fl.get("balance_enabled", fb.balance_enabled),
        balance_min_transfer=fl.get("balance_min_transfer", fb.balance_min_transfer),
        evacuation_enabled=fl.get("evacuation_enabled", fb.evacuation_enabled),
        evacuation_lead_seconds=fl.get("evacuation_lead_seconds", fb.evacuation_lead_seconds),
        min_loot_to_react=fl.get("min_loot_to_react", fb.min_loot_to_react),
    )

    sc = raw.get("schedule", {}) or {}
    sb = ScheduleConfig()
    cfg.schedule = ScheduleConfig(
        enabled=sc.get("enabled", sb.enabled),
        adaptive=sc.get("adaptive", sb.adaptive),
        tz_offset_hours=sc.get("tz_offset_hours", sb.tz_offset_hours),
        active_start_hour=sc.get("active_start_hour", sb.active_start_hour),
        active_end_hour=sc.get("active_end_hour", sb.active_end_hour),
        daily_jitter_hours=sc.get("daily_jitter_hours", sb.daily_jitter_hours),
        session_min_minutes=sc.get("session_min_minutes", sb.session_min_minutes),
        session_max_minutes=sc.get("session_max_minutes", sb.session_max_minutes),
        break_min_minutes=sc.get("break_min_minutes", sb.break_min_minutes),
        break_max_minutes=sc.get("break_max_minutes", sb.break_max_minutes),
        seed=sc.get("seed", sb.seed),
    )

    col = raw.get("colonization", {}) or {}
    cb = ColonizationSettings()
    cfg.colonization = ColonizationSettings(
        enabled=col.get("enabled", cb.enabled),
        target_colonies=col.get("target_colonies", cb.target_colonies),
        far_colonies=col.get("far_colonies", cb.far_colonies),
        far_galaxy_offset=col.get("far_galaxy_offset", cb.far_galaxy_offset),
    )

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
        crystal_offset=strat.get("crystal_offset", base.crystal_offset),
        deut_offset=strat.get("deut_offset", base.deut_offset),
        min_energy_buffer=strat.get("min_energy_buffer", base.min_energy_buffer),
        storage_horizon_hours=strat.get("storage_horizon_hours", base.storage_horizon_hours),
        fusion_after_solar_level=strat.get("fusion_after_solar_level", base.fusion_after_solar_level),
    )
    return cfg
