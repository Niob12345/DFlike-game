from ogame_bot.automation import Bot
from ogame_bot.config import BotConfig
from ogame_bot.simulator import SimulatedGameClient, make_starter_state


def _bot(cfg=None):
    cfg = cfg or BotConfig()
    state = make_starter_state()
    # Дать ресурсов, чтобы первая постройка была сразу по карману.
    state.planets[0].resources.metal = 5000
    state.planets[0].resources.crystal = 5000
    c = SimulatedGameClient(state)
    return Bot(c, cfg), c, state


def test_build_is_delayed_by_jitter_not_instant():
    cfg = BotConfig()
    cfg.build_jitter_seconds = 300
    bot, c, state = _bot(cfg)
    p = state.planets[0]
    # Первый тик: ресурсы есть, но постройка НЕ ставится мгновенно.
    bot.tick()
    assert not p.is_busy          # ещё не строим
    assert p.id in bot._build_eta  # назначен момент в пределах джиттера
    eta = bot._build_eta[p.id]
    assert 0 <= eta - c.now() <= 300


def test_build_happens_after_jitter_delay():
    cfg = BotConfig()
    cfg.build_jitter_seconds = 300
    bot, c, state = _bot(cfg)
    p = state.planets[0]
    for _ in range(20):
        step = bot.tick().sleep_seconds
        c.advance(step)
        if p.is_busy or p.level("metal_mine") >= 1:
            break
    assert p.is_busy or p.level("metal_mine") >= 1


def test_evacuation_triggered_on_attack():
    cfg = BotConfig()
    bot, c, state = _bot(cfg)
    home = state.planets[0]
    home.ships = {"large_cargo": 20}
    home.resources.metal = 200000
    # Вторая планета, чтобы было куда эвакуировать.
    colony = make_starter_state().planets[0]
    colony.id = "c1"; colony.coords = "1:201:8"; colony.is_homeworld = False
    state.planets.append(colony)
    c.inject_attack("home", in_seconds=1000)  # удар через ~17 минут

    metal_before = home.resources.metal
    bot.tick()  # эвакуация в приоритете
    # Ресурсы улетели с атакуемой планеты (или груз в пути).
    assert home.resources.metal < metal_before
