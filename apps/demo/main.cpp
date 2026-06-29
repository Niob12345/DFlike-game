// demo — a headless console driver for the tactical core.
//
// Loads data, deploys a small squad, casts a tile hazard, then runs the
// real-time-with-pause simulation to completion, printing an ASCII snapshot of
// the hex field. No graphics: this exercises the Model so a future View
// (SFML/SDL2) has a proven simulation to render.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#include <iostream>
#include <iomanip>
#include <string>

using namespace ht;

// Glyph for a terrain id (units and sites are drawn on top of this).
static char terrainGlyph(const std::string& id) {
    if (id == "forest")     return ',';
    if (id == "mountain")   return '^';
    if (id == "highground") return '+';
    if (id == "water")      return '~';
    if (id == "ice")        return ':';
    if (id == "lava")       return '!';
    if (id == "sanctum")    return '$';
    if (id == "hole")       return 'O';
    if (id == "obstacle")   return '#';
    return '.'; // plain
}

// Render the hex field as offset rows (odd rows shifted right) so the ASCII
// view roughly matches the staggered hex layout.
static void printField(const Battle& b, int W, int H) {
    const HexGrid& g = b.grid();
    for (int r = 0; r < H; ++r) {
        std::cout << (r % 2 ? "  " : "");
        for (int q = 0; q < W; ++q) {
            Hex h(q, r);
            if (!g.contains(h)) { std::cout << "    "; continue; }
            char c = terrainGlyph(g.terrainAt(h).id);
            switch (g.at(h).site) {
                case SiteType::EnemyBase:        c = 'E'; break;
                case SiteType::PlayerBase:       c = '*'; break;
                case SiteType::NeutralObjective: c = '?'; break;
                default: break;
            }
            if (const Unit* u = b.unitAt(h))
                c = (u->faction == Faction::Defender)
                        ? (char)std::toupper(u->tmpl->name[0])
                        : (char)std::tolower(u->tmpl->name[0]);
            std::cout << " " << c << "  ";
        }
        std::cout << "\n";
    }
}

int main(int argc, char** argv) {
    std::string dataDir = (argc > 1) ? argv[1] : "data";

    try {
        DamageCatalog dmg = loadDamageCatalogFile(dataDir + "/damage_types.json");
        StatusCatalog fx  = loadStatusCatalogFile(dataDir + "/effects.json");
        auto templates    = loadUnitDir(dataDir + "/units");

        Mission mission;
        HexGrid grid = loadMapFile(dataDir + "/maps/verge_pass.json", mission);

        Battle battle(std::move(grid), mission, dmg, fx, templates, /*seed=*/2026);
        battle.onEvent = [](const std::string& s) { std::cout << "  [log] " << s << "\n"; };

        std::cout << "=== " << mission.name << " ===\n";
        std::cout << "Map: 11x11 hexes. Weather: deep cold slows attackers.\n";
        std::cout << "Legend: A-Z defenders, a-z enemies, * player base, E enemy base,\n"
                  << "        # wall, O hole, ~ water, : ice, ! lava, $ sanctum, + high, , forest\n";
        std::cout << "Deploy budget: " << battle.deployPointsRemaining() << " points\n\n";

        // Plan a defence: tank the choke gap (a healing sanctum), put ranged DPS on
        // the high tiles flanking it, and a mage just behind.
        battle.deploy("guardian",   Hex(5, 5));   // holds the gap, healed by the sanctum
        battle.deploy("ranger",     Hex(6, 4));   // high ground → extra range
        battle.deploy("ranger",     Hex(6, 6));   // high ground → extra range
        battle.deploy("pyromancer", Hex(7, 5));   // burns the queued attackers
        std::cout << "\nAfter deployment: " << battle.deployPointsRemaining() << " points left\n";

        // An event/spell: ignite an approach tile so enemies walk through fire.
        battle.applyHexEffect(Hex(1, 5), "burning", 30.0);

        battle.setSpeed(2.0);
        std::cout << "\n--- simulation (speed x" << battle.time().speed << ") ---\n";

        const int W = 11, H = 11;
        double nextSnapshot = 0.0;
        const double frame = 1.0 / 30.0;
        int safety = 0;

        while (battle.outcome() == BattleOutcome::Ongoing && safety++ < 200000) {
            battle.update(frame);
            if (battle.clock() >= nextSnapshot) {
                std::cout << "\nt=" << std::fixed << std::setprecision(1) << battle.clock()
                          << "s  lives=" << battle.lives()
                          << "  units=" << battle.units().size() << "\n";
                printField(battle, W, H);
                nextSnapshot += 4.0;
            }
        }

        bool finished = battle.outcome() != BattleOutcome::Ongoing;
        std::cout << "\n=== Result: "
                  << (battle.outcome() == BattleOutcome::Victory ? "VICTORY" :
                      battle.outcome() == BattleOutcome::Defeat   ? "DEFEAT"  : "TIMEOUT")
                  << " (t=" << std::fixed << std::setprecision(1) << battle.clock()
                  << "s, lives=" << battle.lives() << ") ===\n";
        return finished ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
