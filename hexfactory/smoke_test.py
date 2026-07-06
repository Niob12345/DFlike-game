"""Headless smoke test: exercises worldgen, sim, save/load and rendering."""
import os
os.environ["SDL_VIDEODRIVER"] = "dummy"
os.environ["SDL_AUDIODRIVER"] = "dummy"

import random
from game import worldgen, simulation as SIM, resources as R, recipes as RC, save as SAVE
from game.app import GameApp


def test_worldgen_deposits():
    w = worldgen.World(1337)
    fams = {}
    for q in range(-40, 40):
        for r in range(-40, 40):
            d = w.deposit_at(q, r)
            if d:
                fams[d.family] = fams.get(d.family, 0) + 1
    assert fams, "no deposits generated"
    print("deposit families found:", fams)
    assert len(fams) >= 4, f"expected variety, got {fams}"


def test_prices_monotone():
    # higher-tier goods should generally cost more than raw
    assert R.get("advanced_core").price > R.get("iron").price > R.get("poly_ore").price
    print("prices ok:", {k: R.get(k).price for k in
          ["poly_ore", "iron", "steel", "circuit", "advanced_core"]})


def test_full_chain():
    w = worldgen.World(1337)
    sim = SIM.Simulation(w)
    # find a poly deposit
    poly = None
    for q in range(-60, 60):
        for r in range(-60, 60):
            d = w.deposit_at(q, r)
            if d and d.resource == "poly_ore":
                poly = (q, r); break
        if poly: break
    assert poly, "no poly deposit found"
    # extractor on deposit -> conveyor -> refinery sorting
    sim.place_building(poly, "extractor", 3, free=True)
    nb = (poly[0] + 1, poly[1])
    sim.place_building(nb, "refinery", 3, free=True)
    sim.set_recipe(nb, "sort_poly")
    sim.place_conveyor(poly, nb, "poly_ore")
    # warehouse to catch output
    wh = (nb[0] + 1, nb[1])
    sim.place_building(wh, "warehouse", free=True)
    sim.place_conveyor(nb, wh, "conc_iron")
    for _ in range(2000):
        sim.tick(1 / 30.0)
    assert sim.stats["crafts"] > 0, "no crafts happened"
    assert sim.stock.get("conc_iron", 0) > 0, "no iron concentrate reached warehouse"
    print("chain ok — crafts:", sim.stats["crafts"],
          "conc_iron in bank:", round(sim.stock["conc_iron"], 1),
          "budget used:", round(sim.budget_used, 1))
    # save/load round trip (cross-platform temp path)
    import tempfile
    p = SAVE.save(sim, os.path.join(tempfile.gettempdir(), "hf_test_save.json"))
    sim2 = SAVE.load(p)
    assert len(sim2.machines) == len(sim.machines)
    print("save/load ok:", len(sim2.machines), "machines")


def test_render_frames():
    app = GameApp()
    # place a couple buildings near origin for drawing
    app.sim.place_building((0, 0), "warehouse", free=True)
    app.sim.place_building((1, 0), "furnace", 2, free=True)
    app.sim.set_recipe((1, 0), "smelt_iron")
    app.sim.place_conveyor((1, 0), (0, 0), "iron")
    for _ in range(5):
        app.sim.tick(0.033)
        app.render()
    print("render ok — 5 frames drawn")


if __name__ == "__main__":
    test_worldgen_deposits()
    test_prices_monotone()
    test_full_chain()
    test_render_frames()
    print("\nALL SMOKE TESTS PASSED")
