"""Тесты: щиты, невидимость, ауры, настройки, ручные волны."""
import pytest

from hexguard.content.loader import load_content
from hexguard.core.game import Game
from hexguard.core.hexmath import axial_to_pixel


@pytest.fixture(scope="module")
def content():
    return load_content()


def _sandbox(content):
    return Game(content, content.maps["z_polygon"], sandbox=True)


def test_shield_absorbs_before_hp(content):
    g = _sandbox(content)
    e = g.spawn_enemy("pancirnik")           # щит 1200
    assert e.shield_hp == 1200
    hp0 = e.hp
    g.deal_damage(None, e, 500, "true")
    assert e.shield_hp == 700 and e.hp == hp0
    g.deal_damage(None, e, 1000, "true")     # 700 в щит, 300 в тело
    assert e.shield_hp == 0
    assert e.hp == pytest.approx(hp0 - 300)


def test_invisible_untargetable_until_blocked(content):
    g = _sandbox(content)
    sniper = g.deploy("sniper_strizh", (5, 2), 3)
    e = g.spawn_enemy("prizrak")
    e.x, e.y = axial_to_pixel((4, 2), 1.0)   # прямо в зоне снайпера
    assert e.has_flag("invisible")
    assert g._pick_target(sniper) is None    # не видит
    blocker = g.deploy("guard_rjev", (4, 3), 0)
    e.x, e.y = axial_to_pixel((4, 3), 1.0)
    e.blocked_by = blocker
    blocker.blocked.append(e)
    # блокирующий видит и бьёт, снайпер — по-прежнему нет
    assert g._pick_target(blocker) is e
    assert g._pick_target(sniper) is None


def test_aura_buffs_neighbors_not_self(content):
    g = _sandbox(content)
    leader = g.spawn_enemy("vozhak")         # аура atk x1.35 R2
    minion = g.spawn_enemy("slime")
    far = g.spawn_enemy("slime")
    leader.x, leader.y = axial_to_pixel((5, 3), 1.0)
    minion.x, minion.y = axial_to_pixel((6, 3), 1.0)
    far.x, far.y = axial_to_pixel((11, 3), 1.0)
    base = minion.edef.atk
    g.update(1 / 30)
    assert minion.atk == pytest.approx(base * 1.35)
    assert far.atk == pytest.approx(far.edef.atk)
    assert leader.atk == pytest.approx(leader.edef.atk)   # себя не баффает
    # аура спадает после смерти носителя
    g.deal_damage(None, leader, 10 ** 6, "true")
    for _ in range(30):
        g.update(1 / 30)
    assert minion.atk == pytest.approx(base)


def test_settings_roundtrip(tmp_path, monkeypatch):
    from hexguard import settings
    monkeypatch.setattr(settings, "SETTINGS_PATH",
                        tmp_path / "s.json")
    s = settings.load_settings()
    assert s["tilt"] is True                 # дефолт
    s["tilt"] = False
    settings.save_settings(s)
    assert settings.load_settings()["tilt"] is False


def test_manual_waves_editor_logic(content):
    """Конструктор волн: добавление/удаление/сборка данных."""
    import os
    os.environ.setdefault("SDL_VIDEODRIVER", "dummy")
    import pygame
    from hexguard.ui.app import App
    from hexguard.ui.map_editor import MapEditorScene
    app = App.__new__(App)
    pygame.init()
    app.settings = {"tilt": True}
    app.screen = pygame.display.set_mode((1400, 860))
    app.content = content
    app.mods_dir = None
    me = MapEditorScene(app)
    # рисуем минимальную карту: дорога от спавна к базе
    for c in range(2, 12):
        me.grid[4][c] = "."
    me.grid[4][1] = "1"
    me.grid[4][12] = "B"
    # вручную собираем волны
    me._add_wave()
    sp = me._cur_spawn()
    sp["enemy"] = "prizrak"
    sp["count"] = 5
    sp["interval"] = 1.5
    me._add_spawn()
    me._cur_spawn()["enemy"] = "vozhak"
    me._add_wave()
    me._cur_spawn()["enemy"] = "pancirnik"
    assert len(me.waves) == 2
    assert len(me.waves[0]["spawns"]) == 2
    data = me._build_data()
    assert me._validate(data) is None
    used = {s2["enemy"] for w in data["waves"] for s2 in w["spawns"]}
    assert used == {"prizrak", "vozhak", "pancirnik"}
    # удаление спавна и волны
    me.wi, me.si = 0, 0
    me._del_spawn()
    assert len(me.waves[0]["spawns"]) == 1
    me._del_wave()
    assert len(me.waves) == 1
