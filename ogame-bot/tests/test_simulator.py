from ogame_bot.automation import Bot
from ogame_bot.config import BotConfig
from ogame_bot.models import GameState
from ogame_bot.simulator import SimulatedGameClient, make_starter_state


def _client(state=None):
    state = state or make_starter_state()
    return SimulatedGameClient(state), state


def test_resources_accumulate_over_time():
    c, state = _client()
    p = state.planets[0]
    start = p.resources.metal
    c.advance(3600)
    assert p.resources.metal > start


def test_build_consumes_resources_and_completes():
    c, state = _client()
    p = state.planets[0]
    assert c.build(p, "metal_mine", 1)
    assert p.is_busy
    c.advance(10 * 3600)
    assert p.level("metal_mine") == 1
    assert not p.is_busy


def test_research_completes():
    c, state = _client()
    state.planets[0].levels["research_lab"] = 3
    state.planets[0].resources.metal = 10000
    state.planets[0].resources.crystal = 10000
    state.planets[0].resources.deuterium = 10000
    assert c.research("energy", 113)
    c.advance(100 * 3600)
    assert state.research_level("energy") == 1


def test_ship_build_adds_ships():
    c, state = _client()
    p = state.planets[0]
    p.resources.metal = 100000
    p.resources.crystal = 100000
    assert c.build_ship(p, "small_cargo", 202, 2)
    c.advance(100 * 3600)
    assert p.ship_count("small_cargo") == 2


def test_bot_reaches_colonization_in_long_sim():
    cfg = BotConfig()
    c, state = _client()
    bot = Bot(c, cfg)
    horizon = 3000 * 3600
    safety = 0
    while c.now() < horizon and safety < 300000:
        safety += 1
        step = min(bot.tick().sleep_seconds, horizon - c.now())
        if step <= 0:
            break
        c.advance(step)
    # Должны появиться колонии и продвинуться исследования.
    assert state.research_level("astrophysics") >= 1
    assert len(state.planets) >= 2


def test_sim_terminates_without_zeno_stall():
    """Регрессия: раньше бот зависал в микро-ожиданиях у границы стоимости."""
    cfg = BotConfig()
    c, state = _client()
    bot = Bot(c, cfg)
    horizon = 200 * 3600
    safety = 0
    while c.now() < horizon and safety < 100000:
        safety += 1
        step = min(bot.tick().sleep_seconds, horizon - c.now())
        if step <= 0:
            break
        c.advance(step)
    assert c.now() >= horizon  # время реально дошло до горизонта
