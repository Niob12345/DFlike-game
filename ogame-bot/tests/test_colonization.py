from ogame_bot import colonization
from ogame_bot.colonization import ColonizationConfig
from ogame_bot.models import Coords, GameState, PlanetState


def _state(astro, colonies_coords=()):
    home = PlanetState(id="home", name="H", coords="1:200:8", is_homeworld=True)
    planets = [home]
    for i, c in enumerate(colonies_coords):
        planets.append(PlanetState(id=f"c{i}", name="C", coords=c))
    return GameState(planets=planets, research={"astrophysics": astro})


def test_allowed_colonies_from_astro():
    assert colonization.allowed_colonies(_state(1), ColonizationConfig()) == 1
    assert colonization.allowed_colonies(_state(3), ColonizationConfig()) == 2
    assert colonization.allowed_colonies(_state(9), ColonizationConfig()) == 5


def test_needs_more_colonies():
    assert colonization.needs_more_colonies(_state(3), ColonizationConfig())
    st = _state(1, colonies_coords=["1:201:8"])
    assert not colonization.needs_more_colonies(st, ColonizationConfig())


def test_first_target_is_far_galaxy():
    st = _state(3)
    home = Coords.parse("1:200:8")
    # Слоты: рядом (1:201:8) и в дальней галактике (4:76:8).
    slots = [Coords(1, 201, 8), Coords(4, 76, 8)]
    target = colonization.pick_target(st, slots, ColonizationConfig(far_colonies=1))
    assert target.galaxy == 4


def test_second_target_is_near_after_far_done():
    # Дальняя колония уже есть -> следующая рядом с домом.
    st = _state(5, colonies_coords=["4:76:8"])
    slots = [Coords(1, 201, 8), Coords(7, 90, 8)]
    target = colonization.pick_target(st, slots, ColonizationConfig(far_colonies=1))
    assert target.galaxy == 1


def test_position_preference_prefers_middle():
    st = _state(3, colonies_coords=["4:76:8"])  # far done -> near preference
    slots = [Coords(1, 201, 1), Coords(1, 201, 8)]
    target = colonization.pick_target(st, slots, ColonizationConfig())
    assert target.position == 8
