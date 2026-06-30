#!/usr/bin/env python3
"""Точка входа OGame-бота.

Примеры:
  python run.py simulate                 # демо: симуляция экономики 48 часов
  python run.py simulate --hours 168     # неделя
  python run.py plan                      # что строить на старте
  python run.py run --config config.yaml  # боевой режим (реальный аккаунт)
"""
from __future__ import annotations

import argparse
import sys

from ogame_bot.automation import Bot, _fmt
from ogame_bot.config import BotConfig, load_config
from ogame_bot.logger import get_logger
from ogame_bot.simulator import SimulatedGameClient, make_starter_planet
from ogame_bot.strategy import Strategy

log = get_logger()


def _load(args) -> BotConfig:
    if args.config:
        return load_config(args.config)
    cfg = BotConfig()
    if getattr(args, "hours", None):
        cfg.sim_hours = args.hours
    return cfg


def cmd_simulate(args) -> int:
    cfg = _load(args)
    planet = make_starter_planet(temperature=cfg.sim_temperature)
    client = SimulatedGameClient(
        [planet], universe_speed=cfg.universe_speed, energy_tech=cfg.energy_tech
    )
    bot = Bot(client, cfg)

    log.info("=== Симуляция %s часов ===", cfg.sim_hours)
    horizon = cfg.sim_hours * 3600.0
    builds = 0
    safety = 0
    while client.now() < horizon and safety < 100000:
        safety += 1
        results = bot.tick()
        r = results[0]
        if r.action == "built":
            builds += 1
        # Проматываем время до следующего действия, но не дальше горизонта.
        step = min(r.sleep_seconds, horizon - client.now())
        if step <= 0:
            break
        client.advance(step)

    from ogame_bot import economy
    prod = economy.compute_production(planet, cfg.energy_tech)
    log.info("--- Итог за %s ---", _fmt(horizon))
    log.info("Построек выполнено: %s", builds)
    log.info("Уровни: %s", _format_levels(planet))
    log.info(
        "Добыча/час: M %.0f  C %.0f  D %.0f  | энергия %.0f",
        prod.metal, prod.crystal, prod.deuterium, prod.energy_available,
    )
    return 0


def cmd_plan(args) -> int:
    cfg = _load(args)
    planet = make_starter_planet(temperature=cfg.sim_temperature)
    strategy = Strategy(cfg.strategy, energy_tech=cfg.energy_tech)
    log.info("Следующие 15 рекомендованных построек со старта:")
    client = SimulatedGameClient([planet], cfg.universe_speed, cfg.energy_tech)
    for i in range(1, 16):
        order = strategy.decide(planet)
        if order is None:
            log.info("%2d. цели достигнуты", i)
            break
        log.info("%2d. %s", i, order)
        planet.levels[order.building_key] = order.target_level  # считаем построенным
    return 0


def cmd_run(args) -> int:
    if not args.config:
        log.error("Боевой режим требует --config с данными аккаунта.")
        return 2
    cfg = load_config(args.config)
    if cfg.mode != "live":
        log.warning("mode != 'live' в конфиге — выполняю симуляцию вместо боевого режима.")
        return cmd_simulate(args)
    from ogame_bot.browser import PlaywrightGameClient

    client = PlaywrightGameClient(cfg)
    bot = Bot(client, cfg)
    bot.run_forever()
    return 0


def _format_levels(planet) -> str:
    from ogame_bot.data import BUILDINGS
    parts = []
    for key, b in BUILDINGS.items():
        lvl = planet.level(key)
        if lvl:
            parts.append(f"{b.name}={lvl}")
    return ", ".join(parts) or "—"


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="OGame automation bot")
    sub = parser.add_subparsers(dest="command", required=True)

    p_sim = sub.add_parser("simulate", help="офлайн-симуляция экономики")
    p_sim.add_argument("--config")
    p_sim.add_argument("--hours", type=float)
    p_sim.set_defaults(func=cmd_simulate)

    p_plan = sub.add_parser("plan", help="показать план застройки")
    p_plan.add_argument("--config")
    p_plan.set_defaults(func=cmd_plan)

    p_run = sub.add_parser("run", help="боевой режим (реальный аккаунт)")
    p_run.add_argument("--config", required=True)
    p_run.set_defaults(func=cmd_run)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
