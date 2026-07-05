from pathlib import Path

from hexguard.content.loader import load_content
from hexguard.core.game import Game
from hexguard.core.skills import SKILL_EFFECTS

MODS = Path(__file__).resolve().parent.parent / "mods"


def test_mod_loads_and_extends():
    c = load_content(MODS)
    assert any(m["id"] == "example_mod" for m in c.mods)
    assert "caster_grom" in c.operators          # новый оператор из мода
    assert "shadow_thief" in c.enemies           # новый враг из мода
    assert "chain_lightning" in c.skills         # новый навык из мода
    assert "chain_lightning" in SKILL_EFFECTS    # эффект зарегистрирован скриптом


def test_mod_hook_fires():
    c = load_content(MODS)
    g = Game(c, c.maps["m01"])
    for _ in range(30 * 6):                      # первая волна на t=4с
        g.update(1 / 30)
    assert any("[Пример мода]" in msg for msg in g.log)


def test_chain_lightning_effect():
    c = load_content(MODS)
    g = Game(c, c.maps["m01"])
    g.dp = 99
    op = g.deploy("caster_grom", (4, 2), 0)
    assert op is not None
    from hexguard.core.units import Enemy
    route = g.scheduler.events[0].route
    enemies = [Enemy(c.enemies["slime"], route) for _ in range(3)]
    for i, e in enumerate(enemies):
        e.move(i * 0.6)
        g.enemies.append(e)
    # подвести врагов в зону действия
    for _ in range(30 * 20):
        g.update(1 / 30)
        if any(e.tile in set(op.range_tiles()) for e in enemies if e.alive):
            break
    op.skill.sp = op.skill.sdef.sp_cost
    hp_before = [e.hp for e in enemies]
    assert g.activate_skill(op)
    hurt = sum(1 for e, h in zip(enemies, hp_before) if e.hp < h)
    assert hurt >= 2, "молния должна перескочить минимум на второго врага"
