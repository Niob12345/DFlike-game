#!/usr/bin/env python3
"""Точка входа OGame-бота.

Примеры:
  python run.py simulate                 # демо: симуляция экономики 48 часов
  python run.py simulate --hours 336     # 2 недели (увидеть колонизацию)
  python run.py plan                      # план застройки и исследований
  python run.py run --config config.yaml  # боевой режим (реальный аккаунт)
"""
from __future__ import annotations

import argparse
import sys

from ogame_bot.automation import Bot, _fmt
from ogame_bot.config import BotConfig, load_config
from ogame_bot.logger import get_logger
from ogame_bot.research import ResearchPlanner
from ogame_bot.simulator import SimulatedGameClient, make_starter_state
from ogame_bot.strategy import Strategy

log = get_logger()


def _load(args) -> BotConfig:
    if getattr(args, "config", None):
        return load_config(args.config)
    cfg = BotConfig()
    if getattr(args, "hours", None):
        cfg.sim_hours = args.hours
    return cfg


def cmd_simulate(args) -> int:
    cfg = _load(args)
    state = make_starter_state(temperature=cfg.sim_temperature)
    client = SimulatedGameClient(
        state, universe_speed=cfg.universe_speed,
        research_speed=cfg.research_speed, energy_tech=cfg.energy_tech,
    )
    bot = Bot(client, cfg)

    log.info("=== Симуляция %s часов ===", cfg.sim_hours)
    horizon = cfg.sim_hours * 3600.0
    safety = 0
    while client.now() < horizon and safety < 200000:
        safety += 1
        result = bot.tick()
        step = min(result.sleep_seconds, horizon - client.now())
        if step <= 0:
            break
        client.advance(step)

    from ogame_bot import economy
    log.info("--- Итог за %s ---", _fmt(horizon))
    log.info("Планет: %d | Исследования: %s", len(state.planets),
             _format_levels(state.research, research=True))
    for p in state.planets:
        prod = economy.compute_production(p, cfg.energy_tech,
                                          state.research_level("plasma"))
        log.info("  [%s %s] %s", p.name, p.coords, _format_levels(p.levels))
        log.info("      добыча/ч M %.0f C %.0f D %.0f | флот %s",
                 prod.metal, prod.crystal, prod.deuterium, p.ships or "—")
    return 0


def cmd_plan(args) -> int:
    cfg = _load(args)
    state = make_starter_state(temperature=cfg.sim_temperature)
    planet = state.planets[0]
    strategy = Strategy(cfg.strategy, energy_tech=cfg.energy_tech)
    log.info("=== 20 первых построек на родной планете ===")
    for i in range(1, 21):
        order = strategy.decide(planet, state)
        if order is None:
            log.info("%2d. цели достигнуты", i)
            break
        log.info("%2d. %s", i, order)
        planet.levels[order.key] = order.target_level

    log.info("=== Порядок исследований (до колонизации) ===")
    planner = ResearchPlanner(cfg.colonization.target_colonies)
    for i in range(1, 16):
        nxt = planner.next(state)
        if nxt is None:
            break
        key, target, reason = nxt
        log.info("%2d. %s -> ур.%d (%s)", i, key, target, reason)
        state.research[key] = target
    log.info("Целевая астрофизика: %d (для %d колоний)",
             planner.target_astrophysics, cfg.colonization.target_colonies)
    return 0


def cmd_run(args) -> int:
    cfg = load_config(args.config)
    if cfg.mode != "live":
        log.warning("mode != 'live' — выполняю симуляцию вместо боевого режима.")
        return cmd_simulate(args)
    from ogame_bot.browser import PlaywrightGameClient

    client = PlaywrightGameClient(cfg)
    bot = Bot(client, cfg)
    bot.run_forever()
    return 0


def _format_levels(levels: dict, research: bool = False) -> str:
    from ogame_bot.data import BUILDINGS, RESEARCH
    reg = RESEARCH if research else BUILDINGS
    parts = [f"{reg[k].name if k in reg else k}={v}" for k, v in levels.items() if v]
    return ", ".join(parts) or "—"


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="OGame automation bot")
    sub = parser.add_subparsers(dest="command", required=True)

    p_sim = sub.add_parser("simulate", help="офлайн-симуляция экономики")
    p_sim.add_argument("--config")
    p_sim.add_argument("--hours", type=float)
    p_sim.set_defaults(func=cmd_simulate)

    p_plan = sub.add_parser("plan", help="показать план застройки и исследований")
    p_plan.add_argument("--config")
    p_plan.set_defaults(func=cmd_plan)

    p_run = sub.add_parser("run", help="боевой режим (реальный аккаунт)")
    p_run.add_argument("--config", required=True)
    p_run.set_defaults(func=cmd_run)

    args = parser.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
