// Procedural galaxy generation — foundation only. Combat is the focus for now,
// so this just lays down a large, varied star map that later systems (economy,
// factions, dominators) will populate. Deterministic from a seed.
#pragma once
#include <string>
#include <vector>
#include "vec2.hpp"
#include "rng.hpp"

namespace sim {

enum class SystemKind {
    Dead,       // barren rocks, no life
    AsteroidField,
    Sparse,     // a station or two, thin population
    Populated,  // planets with real economies
    Hub         // dense, high-traffic core world
};

struct Planet {
    std::string name;
    int population = 0;   // 0 => uninhabited
    int techLevel = 1;    // I..VIII (see docs 04-technology)
    bool hasMarket = false;
};

struct StarSystem {
    std::string name;
    Vec2 pos;             // galactic-map coordinates
    SystemKind kind = SystemKind::Dead;
    int planetCount = 0;
    std::vector<Planet> planets;
};

struct Galaxy {
    std::vector<StarSystem> systems;
    unsigned seed = 0;
};

inline const char* kindName(SystemKind k) {
    switch (k) {
        case SystemKind::Dead: return "Dead";
        case SystemKind::AsteroidField: return "AsteroidField";
        case SystemKind::Sparse: return "Sparse";
        case SystemKind::Populated: return "Populated";
        case SystemKind::Hub: return "Hub";
    }
    return "?";
}

// Scatter `count` systems across a square map of side `mapSize`, with a
// realistic-ish spread of system kinds. Stars sit at varying distances (random
// placement), some barren, some crowded — as requested.
inline Galaxy generateGalaxy(unsigned seed, int count = 240, float mapSize = 12000.0f) {
    Galaxy g; g.seed = seed;
    Rng rng(seed);
    g.systems.reserve(count);
    for (int i = 0; i < count; ++i) {
        StarSystem sys;
        sys.pos = { rng.range(0, mapSize), rng.range(0, mapSize) };
        sys.name = "SYS-" + std::to_string(1000 + i);

        float roll = rng.unit();
        if (roll < 0.30f)      sys.kind = SystemKind::Dead;
        else if (roll < 0.50f) sys.kind = SystemKind::AsteroidField;
        else if (roll < 0.78f) sys.kind = SystemKind::Sparse;
        else if (roll < 0.95f) sys.kind = SystemKind::Populated;
        else                   sys.kind = SystemKind::Hub;

        int planets = 0;
        switch (sys.kind) {
            case SystemKind::Dead:          planets = rng.rangeI(0, 3); break;
            case SystemKind::AsteroidField: planets = rng.rangeI(0, 2); break;
            case SystemKind::Sparse:        planets = rng.rangeI(1, 4); break;
            case SystemKind::Populated:     planets = rng.rangeI(2, 6); break;
            case SystemKind::Hub:           planets = rng.rangeI(4, 9); break;
        }
        sys.planetCount = planets;
        for (int p = 0; p < planets; ++p) {
            Planet pl;
            pl.name = sys.name + "-" + std::to_string(p + 1);
            bool inhabited = (sys.kind == SystemKind::Populated || sys.kind == SystemKind::Hub)
                             ? rng.chance(0.7f)
                             : (sys.kind == SystemKind::Sparse ? rng.chance(0.35f) : false);
            if (inhabited) {
                pl.population = rng.rangeI(1, sys.kind == SystemKind::Hub ? 900 : 200) * 1000000;
                pl.techLevel = rng.rangeI(1, sys.kind == SystemKind::Hub ? 6 : 4);
                pl.hasMarket = true;
            }
            sys.planets.push_back(pl);
        }
        g.systems.push_back(std::move(sys));
    }
    return g;
}

} // namespace sim
