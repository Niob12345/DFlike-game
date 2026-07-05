import pytest

from hexguard.content.loader import load_content
from hexguard.core.game import Game
from hexguard.core.grid import MapDef
from hexguard.core.pathfinding import build_route, find_path
from hexguard.core.waves import WaveScheduler


@pytest.fixture(scope="module")
def content():
    return load_content()


def test_content_loads(content):
    assert len(content.operators) >= 10
    assert len(content.enemies) >= 10
    assert len(content.maps) >= 3
    for op in content.operators.values():
        if op.skill:
            assert op.skill in content.skills, f"нет навыка {op.skill}"


def test_all_routes_buildable(content):
    """Каждая волна каждой карты должна иметь проходимый маршрут."""
    flying = {eid for eid, e in content.enemies.items() if e.flying}
    for m in content.maps.values():
        ws = WaveScheduler(m, flying)
        if m.waves:
            assert ws.total_enemies > 0
        for ev in ws.events:
            assert ev.enemy_id in content.enemies
            assert len(ev.route) >= 2


def test_pathfinding_simple():
    m = MapDef.from_json({
        "id": "t", "layout": ["#####", "#1.B#", "#####"], "waves": [],
    })
    p = find_path(m, m.spawns["1"], m.base)
    assert p is not None and p[0] == m.spawns["1"] and p[-1] == m.base


def test_pathfinding_blocked():
    m = MapDef.from_json({
        "id": "t", "layout": ["#####", "#1#B#", "#####"], "waves": [],
    })
    assert find_path(m, m.spawns["1"], m.base) is None
    with pytest.raises(ValueError):
        build_route(m, [m.spawns["1"], m.base])


def test_damage_formulas(content):
    g = Game(content, content.maps["m01"])
    op = g.deploy("vanguard_verny", (7, 1), 3)
    assert op is not None
    from hexguard.core.units import Enemy
    e = Enemy(content.enemies["shieldman"], [(1, 1), (2, 1)])
    g.enemies.append(e)
    # физический урон уходит в пол 5% из-за брони
    dealt = g.deal_damage(op, e, 100, "physical")
    assert dealt == pytest.approx(5.0)
    dealt = g.deal_damage(op, e, 100, "arts")     # res 10 -> 90
    assert dealt == pytest.approx(90.0)
    dealt = g.deal_damage(op, e, 100, "true")
    assert dealt == pytest.approx(100.0)


def test_deploy_rules(content):
    g = Game(content, content.maps["m01"])
    # дальнику нельзя на дорогу, ближнику нельзя на высоту
    assert not g.can_deploy("sniper_strizh", (7, 1))
    assert not g.can_deploy("vanguard_verny", (4, 2))
    assert g.can_deploy("sniper_strizh", (4, 2))
    assert g.can_deploy("vanguard_verny", (7, 1))
    op = g.deploy("vanguard_verny", (7, 1), 3)
    assert op and not g.can_deploy("guard_rjev", (7, 1))  # тайл занят
    # DP списались
    assert g.dp == pytest.approx(12 - 8)
    # после отзыва — возврат половины и кулдаун
    g.retreat(op)
    assert g.dp == pytest.approx(8)
    assert not g.card_for("vanguard_verny").ready


def test_blocking_and_combat(content):
    g = Game(content, content.maps["m01"])
    route = g.scheduler.events[0].route
    g.scheduler.events = []                  # без штатных волн — чистый стенд
    g.dp = 99
    op = g.deploy("defender_bastion", (5, 1), 3)  # блок 3
    assert op is not None
    from hexguard.core.units import Enemy
    for _ in range(3):
        e = Enemy(content.enemies["slime"], route)
        g.enemies.append(e)
    for _ in range(30 * 60):
        g.update(1 / 30)
        if not g.enemies:
            break
    # защитник должен был заблокировать и перебить слизней без утечек
    assert g.leaked == 0
    assert g.killed >= 3 or not g.enemies


def test_flying_ignores_block(content):
    g = Game(content, content.maps["m01"])
    g.deploy("defender_bastion", (5, 1), 3)
    from hexguard.core.units import Enemy
    e = Enemy(content.enemies["drone"], [(1, 1), (5, 1), (9, 1)])
    g.enemies.append(e)
    for _ in range(30 * 40):
        g.update(1 / 30)
        if not e.alive:
            break
    assert e.blocked_by is None  # летуна никто не блокировал


def test_skill_dp_gain(content):
    g = Game(content, content.maps["m01"])
    op = g.deploy("vanguard_verny", (7, 1), 3)
    op.skill.sp = op.skill.sdef.sp_cost
    dp_before = g.dp
    assert g.activate_skill(op)
    assert g.dp == pytest.approx(dp_before + 7)
    assert not g.activate_skill(op)  # SP обнулился


def test_map01_winnable_with_scripted_play(content):
    g = Game(content, content.maps["m01"])
    plan = [
        (1.0, "vanguard_verny", (7, 1), 3),
        (14.0, "sniper_strizh", (4, 2), 0),
        (26.0, "defender_bastion", (5, 3), 0),
        (36.0, "medic_militsa", (4, 4), 1),
        (48.0, "guard_rjev", (6, 3), 0),
        (60.0, "supporter_tkachiha", (0, 4), 0),
    ]
    pending = list(plan)
    t, dt = 0.0, 1 / 30
    while not g.finished and t < 900:
        g.update(dt)
        t += dt
        for item in list(pending):
            when, key, tile, facing = item
            if t >= when and g.can_deploy(key, tile):
                if g.deploy(key, tile, facing):
                    pending.remove(item)
        for op in g.operators:
            if op.skill and op.skill.sdef.trigger == "manual" and op.skill.ready:
                g.activate_skill(op)
    assert g.victory, f"поражение: жизни {g.life}, убито {g.killed}, утекло {g.leaked}"


def test_defeat_without_defense(content):
    g = Game(content, content.maps["m01"])
    t = 0.0
    while not g.finished and t < 900:
        g.update(1 / 30)
        t += 1 / 30
    assert g.finished and not g.victory
