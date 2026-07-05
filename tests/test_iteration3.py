"""Тесты: агро врагов, распад при смерти, саммоны, бесконечные навыки,
динамические пулы автоволн."""
import pytest

from hexguard.content.loader import load_content
from hexguard.core.game import Game
from hexguard.core.hexmath import axial_to_pixel
from hexguard.core.mapgen import build_tiers, generate_map
from hexguard.core.units import Enemy


@pytest.fixture(scope="module")
def content():
    return load_content()


def _sandbox(content):
    return Game(content, content.maps["z_polygon"], sandbox=True)


def test_ranged_enemy_targets_top_damage_dealer(content):
    g = _sandbox(content)
    first = g.deploy("vanguard_verny", (4, 3), 0)
    second = g.deploy("guard_rjev", (5, 3), 0)
    first.total_damage = 5000          # «самый опасный», хоть и выставлен раньше
    second.total_damage = 100
    e = g.spawn_enemy("imp_caster")
    e.x, e.y = axial_to_pixel((6, 3), 1.0)
    e.attack_cd = 0.0
    hp1, hp2 = first.hp, second.hp
    g._update_enemy(e, 1 / 30)
    assert first.hp < hp1 and second.hp == hp2


def test_ranged_enemy_falls_back_to_last_deployed(content):
    g = _sandbox(content)
    first = g.deploy("vanguard_verny", (4, 3), 0)
    second = g.deploy("guard_rjev", (5, 3), 0)   # выставлен последним
    e = g.spawn_enemy("imp_caster")
    e.x, e.y = axial_to_pixel((6, 3), 1.0)
    e.attack_cd = 0.0
    hp1, hp2 = first.hp, second.hp
    g._update_enemy(e, 1 / 30)
    assert second.hp < hp2 and first.hp == hp1


def test_blocked_enemy_attacks_blocker(content):
    g = _sandbox(content)
    blocker = g.deploy("defender_bastion", (5, 3), 0)
    other = g.deploy("guard_rjev", (4, 3), 0)
    other.total_damage = 9999
    e = g.spawn_enemy("imp_caster")
    e.x, e.y = axial_to_pixel((5, 3), 1.0)
    e.blocked_by = blocker
    blocker.blocked.append(e)
    e.attack_cd = 0.0
    hp_b, hp_o = blocker.hp, other.hp
    g._update_enemy(e, 1 / 30)
    assert blocker.hp < hp_b and other.hp == hp_o


def test_death_spawn_splits(content):
    g = _sandbox(content)
    e = g.spawn_enemy("slime_big")
    e.move(3.0)
    n0 = len(g.enemies)
    g.deal_damage(None, e, 10 ** 6, "true")
    children = [x for x in g.enemies if x.alive and x is not e]
    assert len(children) == n0 - 1 + 2
    # дети продолжают путь с места гибели
    for c in children:
        assert (round(c.x, 3), round(c.y, 3)) == (round(e.x, 3), round(e.y, 3))
        assert c.seg == e.seg


def test_summon_skill_places_units(content):
    g = _sandbox(content)
    op = g.deploy("caster_kuklovod", (5, 2), 3)   # маг на высоте, взгляд W
    assert op is not None
    op.skill.sp = op.skill.sdef.sp_cost
    assert g.activate_skill(op)
    pups = [o for o in g.operators if o.summoned]
    assert len(pups) == 2
    for p in pups:
        assert p.odef.id == "summon_marionetka"
        assert p.expires_at > g.time
    # призыв не занимает карточки и лимит
    assert all(c.key != "summon_marionetka" for c in g.cards)
    # марионетки блокируют врагов
    e = g.spawn_enemy("slime")
    e.x, e.y = axial_to_pixel(pups[0].tile, 1.0)
    g._update_enemy(e, 1 / 30)
    assert e.blocked_by is pups[0]
    # истечение срока: исчезают, враг освобождается
    g.time = pups[0].expires_at + 1
    for p in list(pups):
        g._update_operator(p, 1 / 30)
    assert not any(o.summoned for o in g.operators)
    assert e.blocked_by is None


def test_infinite_skill_never_ends(content):
    g = _sandbox(content)
    op = g.deploy("guard_yarost", (5, 3), 0)
    op.skill.sp = op.skill.sdef.sp_cost
    base_atk = op.atk
    assert g.activate_skill(op)
    assert op.atk == pytest.approx(base_atk * 1.9)
    for _ in range(30 * 120):                     # 2 минуты боя
        g._update_operator(op, 1 / 30)
    assert op.skill.active                         # всё ещё активен
    assert op.atk == pytest.approx(base_atk * 1.9)
    assert not op.skill.ready                      # и не перезарядится


def test_build_tiers_includes_custom_enemy(content):
    tiers = build_tiers(content.enemies)
    flat = {eid for tier in tiers for eid, _ in tier}
    assert "slime_big" in flat                     # новый враг в пулах
    assert "boss_golem" in {e for e, _ in tiers[4]}
    # враг с tier=0 не попадает
    ids_t0 = [eid for eid, e in content.enemies.items() if e.tier == 0]
    for eid in ids_t0:
        assert eid not in flat


def test_generated_map_uses_content_pools(content):
    data = generate_map(seed=5, difficulty=3, enemies=content.enemies)
    used = {sp["enemy"] for w in data["waves"] for sp in w["spawns"]}
    assert used <= set(content.enemies)


def test_tilt_view_roundtrip(content):
    """Клик по тайлу при наклонной камере попадает в тот же тайл."""
    import os
    os.environ.setdefault("SDL_VIDEODRIVER", "dummy")
    import pygame
    from hexguard.ui.app import App, BattleScene
    app = App.__new__(App)                        # без полного pygame-окна
    pygame.init()
    app.settings = {"tilt": True}
    app.screen = pygame.display.set_mode((1280, 800))
    app.content = content
    app.mods_dir = None
    sc = BattleScene(app, "m01")
    assert sc.tk < 1.0
    for t in list(sc.game.map.tiles)[::5]:
        px, py = sc.to_px(t, lifted=False)
        got = sc.tile_at_mouse((px, py))
        if sc.game.map.tile(t) != "H":            # высоты кликаются по крышке
            assert got == t
    # плоский вид
    app.settings["tilt"] = False
    sc.relayout()
    assert sc.tk == 1.0
