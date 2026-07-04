// hextactics — the single desktop application front door (seed).
//
// This is the beginning of the unified app: today a terminal shell over the
// engine (play a mission, list content, point at the editors). The graphical
// frontend (SFML/SDL2, flat-top) will slot in behind the same subcommands and
// the same Content/Battle model — see DESKTOP_APP.md.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#include <iostream>
#include <string>

using namespace ht;

static int play(const std::string& dataDir, const std::string& mapFile) {
    Content content = loadContent(dataDir);
    auto templates  = loadUnits(dataDir);
    Mission mission;
    HexGrid grid = loadMapFile(mapFile, mission);
    Battle b(std::move(grid), mission, content, templates, 2026);

    // Auto-defence: tank the choke, ranged on high tiles, reinforcing as DP
    // regenerates. Units use their skills automatically.
    b.setAutoSkills(true);
    auto autoDeploy = [&]{
        static const char* meleePick[]  = {"guardian", "templar", "lancer"};
        static const char* rangedPick[] = {"ranger", "flamecaster", "mender", "pyromancer"};
        for (const auto& kv : b.grid().tiles()) {
            if (!kv.second.deployable || b.unitAt(kv.first)) continue;
            bool ranged = kv.second.deploy == DeployKind::Ranged;
            const char* const* pick = ranged ? rangedPick : meleePick;
            for (size_t pi = 0; pi < (ranged ? 4u : 3u); ++pi) { const char* id = pick[pi];
                if (b.canSummon(id, kv.first)) { b.summon(id, kv.first); return; } }
        }
    };
    std::cout << "Playing '" << mission.name << "' (auto-defence)\n";
    int guard = 0;
    while (b.outcome() == BattleOutcome::Ongoing && guard++ < 300000) { autoDeploy(); b.update(1.0 / 30.0); }
    std::cout << "Result: "
              << (b.outcome() == BattleOutcome::Victory ? "VICTORY" : "DEFEAT")
              << "  (t=" << (int)b.clock() << "s, lives=" << b.lives() << ")\n";
    return 0;
}

static int list(const std::string& dataDir) {
    Content content = loadContent(dataDir);
    auto templates  = loadUnits(dataDir);
    std::cout << "Units:\n";
    for (auto& kv : templates)
        std::cout << "  " << kv.first << "  (" << roleToString(kv.second.role)
                  << ", hp " << (int)kv.second.maxHp << ", move " << kv.second.moveSpeed
                  << (kv.second.flying ? ", flying" : "")
                  << (kv.second.hpRegen > 0 ? ", regen" : "") << ")\n";
    std::cout << "Skills:\n";
    for (auto& kv : content.skills.all())
        std::cout << "  " << kv.first << "  (" << kv.second.shape.size() << " cells)\n";
    std::cout << "Hex elements:\n";
    for (auto& kv : content.hexfx.elements())
        std::cout << "  " << kv.first << "\n";
    return 0;
}

int main(int argc, char** argv) {
    std::string dataDir = "data";
    std::string cmd = argc > 1 ? argv[1] : "help";
    try {
        if (cmd == "play")
            return play(dataDir, argc > 2 ? argv[2] : dataDir + "/maps/verge_pass.json");
        if (cmd == "list") return list(dataDir);
        std::cout <<
            "Hex Tactics — unified app (seed)\n"
            "  hextactics play [map.json]   run a mission (auto-defence for now)\n"
            "  hextactics list              list units / skills / elements\n"
            "\nAuthoring tools (open in a browser):\n"
            "  tools/skill_editor.html      design skills + a live test zone\n"
            "  tools/map_editor.html        paint maps and enemy routes\n"
            "\nSee DESKTOP_APP.md for the graphical-frontend roadmap.\n";
        return cmd == "help" ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
