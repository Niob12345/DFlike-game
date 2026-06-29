// demo — a headless console driver for the tactical core.
//
// It loads data, deploys a small squad, then runs the real-time-with-pause
// simulation to completion, printing an ASCII snapshot of the hex field every
// second. No graphics: this exercises the Model so a future View (SFML/SDL2)
// has a proven simulation to render.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#include <iostream>
#include <iomanip>
#include <string>

using namespace ht;

// Render the hex field as offset rows (odd rows shifted right) so the ASCII
// view roughly matches the staggered hex layout.
static void printField(const Battle& b, int W, int H) {
    const HexGrid& g = b.grid();
    for (int r = 0; r < H; ++r) {
        std::cout << (r % 2 ? "  " : "");
        for (int q = 0; q < W; ++q) {
            Hex h(q, r);
            char c = '.';
            if (!g.contains(h)) { std::cout << "    "; continue; }
            switch (g.at(h).terrain) {
                case Terrain::Forest:   c = ','; break;
                case Terrain::Mountain: c = '^'; break;
                case Terrain::Water:    c = '~'; break;
                case Terrain::Obstacle: c = '#'; break;
                default:                c = '.'; break;
            }
            const Unit* u = b.unitAt(h);
            if (u) c = (u->faction == Faction::Defender)
                       ? (char)std::toupper(u->tmpl->name[0])
                       : (char)std::tolower(u->tmpl->name[0]);
            if (h == b.mission().goal && !u) c = '*';
            std::cout << " " << c << "  ";
        }
        std::cout << "\n";
    }
}

int main(int argc, char** argv) {
    std::string dataDir = (argc > 1) ? argv[1] : "data";
    std::string mapPath = dataDir + "/maps/verge_pass.json";

    try {
        DamageCatalog cat = loadDamageCatalogFile(dataDir + "/damage_types.json");
        auto templates = loadUnitDir(dataDir + "/units");

        Mission mission;
        HexGrid grid = loadMapFile(mapPath, mission);

        Battle battle(std::move(grid), mission, cat, templates, /*seed=*/2026);
        battle.onEvent = [](const std::string& s) { std::cout << "  [log] " << s << "\n"; };

        std::cout << "=== " << mission.name << " ===\n";
        std::cout << "Deploy budget: " << battle.deployPointsRemaining() << " points\n\n";

        // Plan a defence: tank the choke gap, flank with ranged DPS.
        battle.deploy("guardian",   Hex(6, 2));   // holds the single passable gap
        battle.deploy("ranger",     Hex(4, 1));   // covers the approach
        battle.deploy("ranger",     Hex(7, 3));   // covers the exit
        battle.deploy("pyromancer", Hex(7, 1));   // burns the queued attackers

        std::cout << "\nAfter deployment: " << battle.deployPointsRemaining()
                  << " points left\n";

        // Demonstrate the time controls: run at x2, pause/inspect, resume.
        battle.setSpeed(2.0);
        std::cout << "\n--- simulation (speed x" << battle.time().speed << ") ---\n";

        const int W = 12, H = 5;
        double nextSnapshot = 0.0;
        const double frame = 1.0 / 30.0;
        int safety = 0;

        while (battle.outcome() == BattleOutcome::Ongoing && safety++ < 100000) {
            battle.update(frame);
            if (battle.clock() >= nextSnapshot) {
                std::cout << "\nt=" << std::fixed << std::setprecision(1) << battle.clock()
                          << "s  lives=" << battle.lives()
                          << "  units=" << battle.units().size() << "\n";
                printField(battle, W, H);
                nextSnapshot += 3.0;
            }
        }

        bool finished = battle.outcome() != BattleOutcome::Ongoing;
        std::cout << "\n=== Result: "
                  << (battle.outcome() == BattleOutcome::Victory ? "VICTORY" :
                      battle.outcome() == BattleOutcome::Defeat   ? "DEFEAT"  : "TIMEOUT")
                  << " (t=" << std::fixed << std::setprecision(1) << battle.clock()
                  << "s, lives=" << battle.lives() << ") ===\n";
        // The demo is a smoke test: success means the simulation ran to a
        // terminal state without crashing, regardless of who won.
        return finished ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
