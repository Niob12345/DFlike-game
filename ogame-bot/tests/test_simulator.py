from ogame_bot.automation import Bot
from ogame_bot.config import BotConfig
from ogame_bot.simulator import SimulatedGameClient, make_starter_planet


def test_resources_accumulate_over_time():
    p = make_starter_planet()
    client = SimulatedGameClient([p])
    start = p.resources.metal
    client.advance(3600)  # 1 час
    assert p.resources.metal > start  # базовая добыча 30/ч


def test_build_consumes_resources_and_sets_busy():
    p = make_starter_planet()
    client = SimulatedGameClient([p])
    ok = client.build(p, "metal_mine", 1)
    assert ok
    assert p.is_busy
    assert p.resources.metal < 500  # 60 списано


def test_build_completes_after_time():
    p = make_starter_planet()
    client = SimulatedGameClient([p])
    client.build(p, "metal_mine", 1)
    client.advance(10 * 3600)  # с запасом
    assert p.level("metal_mine") == 1
    assert not p.is_busy


def test_bot_builds_something_in_simulation():
    cfg = BotConfig()
    p = make_starter_planet()
    client = SimulatedGameClient([p], cfg.universe_speed, cfg.energy_tech)
    bot = Bot(client, cfg)
    builds = 0
    horizon = 24 * 3600
    safety = 0
    while client.now() < horizon and safety < 10000:
        safety += 1
        r = bot.tick()[0]
        if r.action == "built":
            builds += 1
        step = min(r.sleep_seconds, horizon - client.now())
        if step <= 0:
            break
        client.advance(step)
    assert builds >= 1
    assert p.level("metal_mine") >= 1
