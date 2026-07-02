// demo — a headless console driver for the tactical core.
//
// Walks the intended flow (TЗ §6): summon units from the base for DP, plot each
// a route of waypoints, queue skills to fire along that route (aimed in a
// direction), then let the real-time simulation play out — units run their
// routes, auto-attack in range, fire skills at the marked hexes, and enemies
// advance on the base and divert to chase units they detect. No graphics.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#include <iostream>
#include <iomanip>
#include <string>

using namespace ht;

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
    return '.';
}

static void printField(const Battle& b, int W, int H) {
    const HexGrid& g = b.grid();
    for (int r = 0; r < H; ++r) {
        std::cout << (r % 2 ? "  " : "");
        for (int q = 0; q < W; ++q) {
            Hex h(q, r);
            if (!g.contains(h)) { std::cout << "    "; continue; }
            char c = terrainGlyph(g.terrainAt(h).id);
            switch (g.at(h).site) {
                case SiteType::EnemyBase:  c = 'E'; break;
                case SiteType::PlayerBase: c = '*'; break;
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
        SkillCatalog  sk  = loadSkillCatalogFile(dataDir + "/skills.json");
        auto templates    = loadUnitDir(dataDir + "/units");

        Mission mission;
        HexGrid grid = loadMapFile(dataDir + "/maps/verge_pass.json", mission);

        Battle battle(std::move(grid), mission, dmg, fx, sk, templates, /*seed=*/2026);
        battle.onEvent = [](const std::string& s) { std::cout << "  [log] " << s << "\n"; };

        std::cout << "=== " << mission.name << " ===\n";
        std::cout << "11x11 hexes (flat-top). Deep cold slows attackers. "
                  << "Max route points: " << battle.maxWaypoints() << ".\n";
        std::cout << "Legend: A-Z ours, a-z enemies, * base, E enemy base, # wall, O hole,\n"
                  << "        ~ water, : ice, ! lava, $ sanctum, + high, , forest\n";
        std::cout << "Start DP: " << (int)battle.dp() << "\n\n";

        const int WEST = 3; // direction index pointing back toward the enemy base

        // Summon the tank at the base and route it to the choke via 3 waypoints.
        int guard = battle.summon("guardian", Hex(10, 5));
        battle.setWaypoints(guard, { Hex(8, 5), Hex(6, 5), Hex(5, 5) });
        // Mark a skill to fire when it reaches the choke, aimed at the enemy.
        battle.queueSkill(guard, "smite", Hex(5, 5), WEST);

        // A ranger to a flanking high tile, with a lance queued there.
        int r1 = battle.summon("ranger", Hex(8, 4));
        battle.setWaypoints(r1, { Hex(6, 4) });
        battle.queueSkill(r1, "lance", Hex(6, 4), WEST);

        std::cout << "DP after first summons: " << (int)battle.dp() << "\n";
        // Preview a skill footprint from the ranger's current hex (what a
        // renderer would highlight; darker = higher multiplier).
        std::cout << "Lance preview (ranger's hex, facing west):";
        for (const auto& c : battle.previewSkill(r1, "lance", WEST))
            std::cout << " (" << c.hex.q << "," << c.hex.r << ")x" << c.multiplier;
        std::cout << "\n";

        battle.setSpeed(2.0);
        std::cout << "\n--- simulation (speed x" << battle.time().speed << ") ---\n";

        const int W = 11, H = 11;
        double nextSnapshot = 0.0;
        const double frame = 1.0 / 30.0;
        int safety = 0;
        bool summonedRest = false;

        while (battle.outcome() == BattleOutcome::Ongoing && safety++ < 300000) {
            battle.update(frame);

            // Once DP has regenerated, summon the rest and route them in.
            if (!summonedRest && battle.dp() >= 16.0) {
                int r2 = battle.summon("ranger", Hex(8, 6));
                battle.setWaypoints(r2, { Hex(6, 6) });
                battle.queueSkill(r2, "lance", Hex(6, 6), WEST);
                int mage = battle.summon("pyromancer", Hex(8, 5));
                battle.setWaypoints(mage, { Hex(7, 5) });
                battle.queueSkill(mage, "firestorm", Hex(7, 5), WEST);
                summonedRest = true;
                std::cout << "  [log] reinforcements summoned (DP was "
                          << (int)battle.dp() << ")\n";
            }

            if (battle.clock() >= nextSnapshot) {
                std::cout << "\nt=" << std::fixed << std::setprecision(1) << battle.clock()
                          << "s  lives=" << battle.lives()
                          << "  DP=" << (int)battle.dp()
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
