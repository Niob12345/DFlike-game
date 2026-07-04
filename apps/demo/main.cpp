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

// Render the board over its offset (col,row) bounds — works for any map shape.
static void printField(const Battle& b) {
    const HexGrid& g = b.grid();
    int minC = 1<<30, maxC = -(1<<30), minR = 1<<30, maxR = -(1<<30);
    for (const auto& kv : g.tiles()) {
        int c, r; hexToOffsetQ(kv.first, c, r);
        minC = std::min(minC, c); maxC = std::max(maxC, c);
        minR = std::min(minR, r); maxR = std::max(maxR, r);
    }
    for (int r = minR; r <= maxR; ++r) {
        for (int c = minC; c <= maxC; ++c) {
            std::cout << ((c & 1) ? "  " : "");
            Hex h = hexFromOffsetQ(c, r);
            if (!g.contains(h)) { std::cout << "    "; continue; }
            char ch = terrainGlyph(g.terrainAt(h).id);
            if (g.at(h).site == SiteType::EnemyBase)  ch = 'E';
            if (g.at(h).site == SiteType::PlayerBase) ch = '*';
            if (const Unit* u = b.unitAt(h))
                ch = (u->faction == Faction::Defender)
                        ? (char)std::toupper(u->tmpl->name[0])
                        : (char)std::tolower(u->tmpl->name[0]);
            std::cout << " " << ch << "  ";
        }
        std::cout << "\n";
    }
}

int main(int argc, char** argv) {
    std::string dataDir = (argc > 1) ? argv[1] : "data";
    try {
        Content content = loadContent(dataDir);
        auto templates  = loadUnits(dataDir);

        Mission mission;
        HexGrid grid = loadMapFile(dataDir + "/maps/verge_pass.json", mission);

        Battle battle(std::move(grid), mission, content, templates, /*seed=*/2026);
        battle.onEvent = [](const std::string& s) { std::cout << "  [log] " << s << "\n"; };

        std::cout << "=== " << mission.name << " ===\n";
        std::cout << "11x11 hexes (flat-top). Deep cold slows attackers. "
                  << "Max route points: " << battle.maxWaypoints() << ".\n";
        std::cout << "Legend: A-Z ours, a-z enemies, * base, E enemy base, # wall, O hole,\n"
                  << "        ~ water, : ice, ! lava, $ sanctum, + high, , forest\n";
        std::cout << "Start DP: " << (int)battle.dp() << "\n\n";

        // Auto-play showcase: units use skills automatically and a squad is
        // summoned onto deployable tiles as DP allows (map-agnostic).
        battle.setAutoSkills(true);
        battle.setSpeed(2.0);
        auto autoDeploy = [&]{ // blockers on melee slots, shooters on ranged
            static const char* meleePick[]  = {"guardian", "templar", "lancer"};
            static const char* rangedPick[] = {"ranger", "flamecaster", "mender", "pyromancer"};
            for (const auto& kv : battle.grid().tiles()) {
                if (!kv.second.deployable || battle.unitAt(kv.first)) continue;
                bool ranged = kv.second.deploy == DeployKind::Ranged;
                const char* const* pick = ranged ? rangedPick : meleePick;
                for (size_t pi = 0; pi < (ranged ? 4u : 3u); ++pi) { const char* id = pick[pi];
                    if (battle.canSummon(id, kv.first)) { battle.summon(id, kv.first); return; } }
            }
        };
        std::cout << "--- simulation (speed x" << battle.time().speed << ") ---\n";

        double nextSnapshot = 0.0;
        const double frame = 1.0 / 30.0;
        int safety = 0;

        while (battle.outcome() == BattleOutcome::Ongoing && safety++ < 300000) {
            autoDeploy();
            battle.update(frame);

            if (battle.clock() >= nextSnapshot) {
                std::cout << "\nt=" << std::fixed << std::setprecision(1) << battle.clock()
                          << "s  lives=" << battle.lives()
                          << "  DP=" << (int)battle.dp()
                          << "  units=" << battle.units().size() << "\n";
                printField(battle);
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
