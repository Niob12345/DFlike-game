"""Скрипт примера мода: новый эффект навыка + хук на начало волны.

setup(api) вызывается один раз при загрузке контента.
  api.register_skill_effect(name, fn) — новый тип эффекта для skills.json
  api.on(event, fn)                   — подписка на события каждой партии
  api.raw                             — сырые данные (можно править на лету)
"""
from hexguard.core.hexmath import hex_distance


def chain_lightning(game, op, fx):
    """Бьёт приоритетную цель в зоне действия, затем прыгает по соседям."""
    tiles = set(op.range_tiles())
    start = [e for e in game.enemies if e.alive and e.tile in tiles]
    if not start:
        return
    target = max(start, key=lambda e: e.progress)
    dmg = op.atk * fx.get("mult", 1.8)
    falloff = fx.get("falloff", 0.75)
    hit = set()
    for _ in range(fx.get("jumps", 4) + 1):
        game.deal_damage(op, target, dmg, "arts")
        hit.add(target.uid)
        dmg *= falloff
        nxt = [e for e in game.enemies
               if e.alive and e.uid not in hit
               and hex_distance(e.tile, target.tile) <= 2]
        if not nxt:
            break
        target = min(nxt, key=lambda e: hex_distance(e.tile, target.tile))


def on_wave_start(game, index):
    game.gain_dp(2)
    game.log.append(f"[Пример мода] +2 DP за волну {index + 1}")


def setup(api):
    api.register_skill_effect("chain_lightning", chain_lightning)
    api.on("wave_start", on_wave_start)
