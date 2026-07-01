import math

from ogame_bot import economy
from ogame_bot.data import BUILDINGS
from ogame_bot.models import PlanetState, Resources


def test_mine_costs_scale_with_factor():
    mm = BUILDINGS["metal_mine"]
    assert mm.cost(1).metal == 60
    assert mm.cost(2).metal == 90       # 60 * 1.5
    assert round(mm.cost(3).metal) == 135  # 60 * 1.5^2


def test_metal_production_monotonic():
    assert economy.metal_production(1) > 0
    assert economy.metal_production(5) > economy.metal_production(4)


def test_energy_deficit_reduces_efficiency():
    planet = PlanetState(id="p", name="x", coords="", temperature=30)
    planet.levels = {"metal_mine": 10, "crystal_mine": 10, "solar_plant": 1}
    prod = economy.compute_production(planet)
    assert prod.energy_available < 0
    assert prod.efficiency < 1.0
    # При нехватке энергии добыча ниже полной.
    full = economy.metal_production(10) + economy.BASE_METAL
    assert prod.metal < full


def test_storage_capacity_grows():
    assert economy.storage_capacity(0) == 10000
    assert economy.storage_capacity(5) > economy.storage_capacity(0)


def test_time_to_afford_infinite_without_production():
    planet = PlanetState(id="p", name="x", coords="", temperature=30,
                         resources=Resources(0, 0, 0))
    prod = economy.Production(0, 0, 0, 0, 0)
    cost = BUILDINGS["metal_mine"].cost(1)
    assert math.isinf(economy.time_to_afford(planet, cost, prod))


def test_build_time_positive_and_faster_with_robotics():
    cost = BUILDINGS["metal_mine"].cost(5)
    t0 = economy.build_time_seconds(cost, robotics_level=0)
    t1 = economy.build_time_seconds(cost, robotics_level=5)
    assert t0 > t1 > 0


def test_plasma_boosts_production():
    planet = PlanetState(id="p", name="x", coords="", temperature=30)
    planet.levels = {"metal_mine": 10, "solar_plant": 20}
    base = economy.compute_production(planet, plasma_tech=0)
    boosted = economy.compute_production(planet, plasma_tech=10)
    assert boosted.metal > base.metal  # +10% при плазме 10


def test_colony_and_expedition_formulas():
    assert economy.max_colonies(1) == 1
    assert economy.max_colonies(3) == 2
    assert economy.max_planets(1) == 2   # родная + 1 колония
    assert economy.max_expeditions(9) == 3


def test_fleet_distance_and_fuel():
    from ogame_bot.models import Coords
    a, b = Coords(1, 200, 8), Coords(4, 200, 8)
    assert economy.fleet_distance(a, b) == 60000   # 3 галактики * 20000
    fuel = economy.fleet_fuel(60000, ship_fuel=50, count=2, ship_speed=7500)
    assert fuel > 0


def test_research_time_faster_with_lab():
    cost = BUILDINGS["research_lab"].cost(1)
    assert economy.research_time_seconds(cost, lab_level=1) > economy.research_time_seconds(cost, lab_level=10)
