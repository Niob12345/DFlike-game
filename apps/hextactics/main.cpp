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
    auto templates  = loadUnitDir(dataDir + "/units");
    Mission mission;
    HexGrid grid = loadMapFile(mapFile, mission);
    Battle b(std::move(grid), mission, content, templates, 2026);

    // A minimal auto-defence so the shell is playable end to end: summon the
    // cheapest affordable defender on each base and let the battle resolve.
    std::string cheapest; int best = 1 << 30;
    for (auto& kv : templates)
        if (kv.second.deployCost > 0 && kv.second.deployCost < best &&
            kv.second.attackRange >= 1 && kv.second.moveSpeed >= 0.0 &&
            kv.first != "raider" && kv.first != "brute") { best = kv.second.deployCost; cheapest = kv.first; }
    for (const Hex& base : mission.playerBases)
        for (const Hex& n : hexNeighbors(base))
            if (b.canSummon(cheapest, n)) { b.summon(cheapest, n); break; }

    std::cout << "Playing '" << mission.name << "' (auto-defence: " << cheapest << ")\n";
    int guard = 0;
    while (b.outcome() == BattleOutcome::Ongoing && guard++ < 300000) b.update(1.0 / 30.0);
    std::cout << "Result: "
              << (b.outcome() == BattleOutcome::Victory ? "VICTORY" : "DEFEAT")
              << "  (t=" << (int)b.clock() << "s, lives=" << b.lives() << ")\n";
    return 0;
}

static int list(const std::string& dataDir) {
    Content content = loadContent(dataDir);
    auto templates  = loadUnitDir(dataDir + "/units");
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
