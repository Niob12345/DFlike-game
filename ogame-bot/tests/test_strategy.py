from ogame_bot.config import StrategyConfig
from ogame_bot.models import PlanetState, Resources
from ogame_bot.strategy import Strategy


def _planet(**levels):
    # Ресурсы ниже ёмкости хранилищ, чтобы не срабатывал guard переполнения.
    p = PlanetState(id="p", name="x", coords="", temperature=30,
                    resources=Resources(5000, 5000, 5000))
    p.levels = levels
    return p


def test_energy_deficit_prioritised():
    p = _planet(metal_mine=5, crystal_mine=5, solar_plant=0)
    order = Strategy(StrategyConfig()).decide(p)
    assert order.building_key == "solar_plant"


def test_first_build_is_a_mine_when_energy_ok():
    p = _planet(solar_plant=5)
    order = Strategy(StrategyConfig()).decide(p)
    assert order.building_key in {"metal_mine", "crystal_mine", "deuterium_synthesizer"}
    assert order.target_level == 1


def test_respects_max_levels():
    cfg = StrategyConfig(max_metal_mine=1, max_crystal_mine=1, max_deuterium_mine=1)
    p = _planet(metal_mine=1, crystal_mine=1, deuterium_synthesizer=1, solar_plant=20)
    order = Strategy(cfg).decide(p)
    assert order is None


def test_storage_built_when_almost_full():
    # Маленькое хранилище, металла под завязку, добыча идёт.
    cfg = StrategyConfig(storage_horizon_hours=6)
    p = PlanetState(id="p", name="x", coords="", temperature=30,
                    resources=Resources(metal=9900, crystal=0, deuterium=0))
    p.levels = {"metal_mine": 10, "solar_plant": 20, "metal_storage": 0}
    order = Strategy(cfg).decide(p)
    assert order.building_key == "metal_storage"


def test_metal_mine_preferred_early_by_roi():
    # На старте у металла лучший ROI (дешевле).
    p = _planet(solar_plant=10)
    order = Strategy(StrategyConfig()).decide(p)
    assert order.building_key == "metal_mine"
