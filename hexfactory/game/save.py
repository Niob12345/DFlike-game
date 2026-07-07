"""JSON save/load for a Simulation + world seed."""

import json
import os

from .worldgen import World
from .simulation import Simulation, Machine, Conveyor


def default_path():
    base = os.path.join(os.path.expanduser("~"), ".hexfactory")
    os.makedirs(base, exist_ok=True)
    return os.path.join(base, "save.json")


def save(sim, path=None):
    path = path or default_path()
    data = {
        "seed": sim.world.seed,
        "gen_config": sim.world.config,
        "time": sim.time,
        "budget_cap": sim.budget_cap,
        "stock": sim.stock,
        "stats": sim.stats,
        "machines": [
            {"q": q, "r": r, "kind": m.kind, "tier": m.tier, "level": m.level,
             "recipe": m.recipe, "progress": m.progress,
             "catalyst_load": m.catalyst_load}
            for (q, r), m in sim.machines.items()
        ],
        "buffers": [{"q": q, "r": r, "items": b}
                    for (q, r), b in sim.buffers.items() if b],
        "conveyors": [{"a": list(c.a), "b": list(c.b), "resource": c.resource}
                      for c in sim.conveyors],
    }
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f)
    return path


def load(path=None):
    path = path or default_path()
    with open(path, "r", encoding="utf-8") as f:
        data = json.load(f)
    world = World(data["seed"], data.get("gen_config"))
    sim = Simulation(world)
    sim.time = data.get("time", 0.0)
    sim.budget_cap = data.get("budget_cap", 1_000_000.0)
    sim.stock = data.get("stock", {})
    sim.stats = data.get("stats", {"crafts": 0})
    for md in data.get("machines", []):
        m = Machine(md["kind"], md.get("tier", 1), md.get("recipe"),
                    md.get("level", 1))
        m.progress = md.get("progress", 0.0)
        m.catalyst_load = md.get("catalyst_load", {})
        sim.machines[(md["q"], md["r"])] = m
    for bd in data.get("buffers", []):
        sim.buffers[(bd["q"], bd["r"])] = {k: float(v) for k, v in bd["items"].items()}
    for cd in data.get("conveyors", []):
        sim.conveyors.append(Conveyor(tuple(cd["a"]), tuple(cd["b"]), cd["resource"]))
    return sim


def exists(path=None):
    return os.path.exists(path or default_path())
