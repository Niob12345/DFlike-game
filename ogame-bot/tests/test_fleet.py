from ogame_bot import fleet
from ogame_bot.models import Attack, GameState, PlanetState, Resources


def _planet(pid, coords, **ships):
    p = PlanetState(id=pid, name=pid, coords=coords)
    p.ships = dict(ships)
    p.resources = Resources(100000, 50000, 20000)
    return p


def test_cargo_capacity():
    assert fleet.total_cargo_capacity({"large_cargo": 2}) == 50000
    assert fleet.total_cargo_capacity({"small_cargo": 3}) == 15000


def test_ships_for_amount_prefers_large():
    ships = fleet.ships_for_amount(30000, {"large_cargo": 5, "small_cargo": 10})
    assert ships.get("large_cargo") == 2  # 2*25000 >= 30000


def test_evacuation_sends_to_nearest_own_planet():
    home = _planet("home", "1:200:8", large_cargo=10)
    home.is_homeworld = True
    colony = _planet("c1", "1:205:8", large_cargo=5)
    state = GameState(planets=[home, colony])
    m = fleet.evacuation_mission(state, colony)
    assert m is not None
    assert m.mission == "deployment"
    assert m.target_coords == "1:200:8"
    assert m.resources.total() > 0


def test_evacuation_fleetsave_when_alone():
    home = _planet("home", "1:200:8", large_cargo=10)
    home.is_homeworld = True
    state = GameState(planets=[home])
    m = fleet.evacuation_mission(state, home)
    assert m is not None
    assert m.mission == "fleetsave"


def test_evacuation_none_without_cargo_ships():
    p = _planet("home", "1:200:8")  # без кораблей
    state = GameState(planets=[p])
    assert fleet.evacuation_mission(state, p) is None


def test_planets_under_attack_detects_within_lead():
    p = _planet("home", "1:200:8", large_cargo=1)
    state = GameState(planets=[p], attacks=[Attack("home", arrival_time=1000)])
    hit = fleet.planets_under_attack(state, now=0, lead_seconds=1800)
    assert p in hit
    # Слишком рано (запас меньше времени до удара).
    assert fleet.planets_under_attack(state, now=0, lead_seconds=100) == []


def test_estimate_loot_is_half():
    p = _planet("home", "1:200:8")  # 100000+50000+20000 = 170000
    assert fleet.estimate_loot(p) == 85000


def test_worth_reacting_threshold():
    rich = _planet("home", "1:200:8")            # loot 85000
    poor = _planet("c1", "1:201:8")
    poor.resources = Resources(1000, 1000, 0)    # loot 1000
    assert fleet.worth_reacting(rich, min_loot=20000)
    assert not fleet.worth_reacting(poor, min_loot=20000)


def test_next_hostile_attack_skips_minor():
    home = _planet("home", "1:200:8")            # крупная — стоит реакции
    home.is_homeworld = True
    poor = _planet("c1", "1:201:8"); poor.resources = Resources(500, 500, 0)
    state = GameState(planets=[home, poor], attacks=[
        Attack("c1", arrival_time=500),          # мелкая, ближе по времени
        Attack("home", arrival_time=2000),       # крупная, дальше
    ])
    atk = fleet.next_hostile_attack(state, now=0, min_loot=20000)
    assert atk is not None and atk.planet_id == "home"


def test_balance_moves_from_rich_to_poor():
    rich = _planet("home", "1:200:8", large_cargo=20)
    rich.is_homeworld = True
    rich.resources = Resources(500000, 500000, 0)
    poor = _planet("c1", "1:201:8")
    poor.resources = Resources(1000, 1000, 0)
    state = GameState(planets=[rich, poor])
    m = fleet.balance_mission(state, min_transfer=50000)
    assert m is not None
    assert m.origin_id == "home"
    assert m.target_coords == "1:201:8"
