"""Тесты второй итерации: генератор карт, зональные навыки,
мультибазы, песочница, сохранение пользовательского контента."""
import pytest

from hexguard.content import customs
from hexguard.content.loader import load_content
from hexguard.core.game import Game
from hexguard.core.grid import MapDef
from hexguard.core.mapgen import generate_map
from hexguard.core.units import Enemy
from hexguard.core.waves import WaveScheduler


@pytest.fixture(scope="module")
def content():
    return load_content()


def test_generator_many_seeds(content):
    flying = {eid for eid, e in content.enemies.items() if e.flying}
    for seed in range(25):
        data = generate_map(width=12 + seed % 9, height=7 + seed % 5,
                            lanes=(seed % 3) + 1,
                            difficulty=(seed % 5) + 1, seed=seed)
        m = MapDef.from_json(data)
        ws = WaveScheduler(m, flying)
        assert ws.total_enemies > 0
        assert m.spawns and m.bases


def test_generator_deterministic():
    a = generate_map(seed=123)
    b = generate_map(seed=123)
    assert a["layout"] == b["layout"]


def test_multiple_bases():
    m = MapDef.from_json({
        "id": "t2b",
        "layout": ["#######",
                   "#1...B#",
                   "##...##",
                   "#2...B#",
                   "#######"],
        "waves": [{"delay": 1, "spawns": [
            {"enemy": "slime", "count": 1, "spawn": "1"},
            {"enemy": "slime", "count": 1, "spawn": "2"},
        ]}],
    })
    assert len(m.bases) == 2
    ws = WaveScheduler(m, set())
    # каждый идёт к своей (ближайшей) базе
    ends = {ev.route[-1] for ev in ws.events}
    assert ends == set(m.bases)


def test_sandbox_никогда_не_завершается(content):
    g = Game(content, content.maps["z_polygon"], sandbox=True)
    for _ in range(300):
        g.update(1 / 30)
    assert not g.finished
    e = g.spawn_enemy("slime")
    assert e in g.enemies


def test_zone_damage_rotates_with_facing(content):
    g = Game(content, content.maps["z_polygon"], sandbox=True)
    op = g.deploy("guard_rjev", (5, 3), 0)      # взгляд на восток
    assert op is not None
    op.skill = None                              # чистый стенд
    route = [(1, 1), (9, 1)]
    east = Enemy(content.enemies["slime"], route)
    east.x, east.y = __import__(
        "hexguard.core.hexmath", fromlist=["axial_to_pixel"]
    ).axial_to_pixel((6, 3), 1.0)                # гекс справа от юнита
    g.enemies.append(east)
    from hexguard.core.skills import SKILL_EFFECTS
    fx = {"type": "zone_damage", "tiles": [[1, 0]], "mult": 1.0,
          "dtype": "true", "hits": 2}
    hp0 = east.hp
    SKILL_EFFECTS["zone_damage"](g, op, fx)
    assert east.hp == pytest.approx(hp0 - 2 * op.atk)
    # разворачиваем юнит на запад — та же зона больше не достаёт
    op.facing = 3
    hp1 = east.hp
    SKILL_EFFECTS["zone_damage"](g, op, fx)
    assert east.hp == hp1


def test_zone_stun_and_heal(content):
    g = Game(content, content.maps["z_polygon"], sandbox=True)
    op = g.deploy("guard_rjev", (5, 3), 0)
    ally = g.deploy("vanguard_verny", (6, 3), 0)
    ally.hp = 100
    from hexguard.core.skills import SKILL_EFFECTS
    SKILL_EFFECTS["zone_heal"](g, op, {"tiles": [[1, 0]], "mult": 2.0})
    assert ally.hp == pytest.approx(100 + 2 * op.atk)
    e = g.spawn_enemy("slime")
    e.x, e.y = __import__(
        "hexguard.core.hexmath", fromlist=["axial_to_pixel"]
    ).axial_to_pixel((6, 3), 1.0)
    SKILL_EFFECTS["zone_stun"](g, op, {"tiles": [[1, 0]], "duration": 3})
    assert e.stunned


def test_customs_roundtrip(tmp_path):
    customs.save_entry(tmp_path, "operators", "u_test", {
        "name": "Тест", "class": "guard", "cost": 10, "block": 1,
        "position": "melee", "hp": 1000, "atk": 300, "def": 100, "res": 0,
        "attack_interval": 1.0, "redeploy_time": 30,
        "range": [[0, 0], [1, 0]], "traits": {},
    })
    customs.save_entry(tmp_path, "skills", "sk_test", {
        "name": "Тестовый", "sp_cost": 10,
        "effects": [{"type": "zone_damage", "tiles": [[1, 0]], "mult": 2}],
    })
    customs.save_map(tmp_path, {
        "id": "u_map", "name": "Тест-карта",
        "layout": ["#####", "#1.B#", "#####"],
        "waves": [{"delay": 1, "spawns": [
            {"enemy": "slime", "count": 1, "spawn": "1"}]}],
    })
    c = load_content(tmp_path)
    assert "u_test" in c.operators
    assert "sk_test" in c.skills
    assert "u_map" in c.maps
    # удаление
    assert customs.delete_entry(tmp_path, "operators", "u_test")
    c2 = load_content(tmp_path)
    assert "u_test" not in c2.operators


def test_slugify():
    assert customs.slugify("Мой Юнит 7", "u").startswith("u_")
    assert customs.slugify("", "u") == "u_unit"
