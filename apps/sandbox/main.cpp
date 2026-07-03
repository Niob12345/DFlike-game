// sandbox — a headless "test zone" for authored content (TЗ §3 test area).
//
// Two roles:
//   sandbox skills                     list the skills in the catalogue
//   sandbox skill <id> [dir] [attack]  fire a skill at dummies on every target
//                                      cell and report the damage/effects, plus
//                                      a front-vs-back facing demonstration
//   sandbox map <file.json>            validate a map: bounds, terrain tally,
//                                      sites, and that every spawn can reach a base
//
// It runs the real engine, so it doubles as a check that content exported from
// the editors actually works before it ships in a mission.
#include "hextactics/data.hpp"
#include "hextactics/battle.hpp"
#include "hextactics/pathfinding.hpp"
#include <iostream>
#include <iomanip>
#include <map>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <string>

using namespace ht;

static const char* kDirNames[6] = {"E", "NE", "NW", "W", "SW", "SE"};

static int cmdSkills(const std::string& dataDir) {
    SkillCatalog sk = loadSkillCatalogFile(dataDir + "/skills.json");
    std::cout << "Skills (" << sk.all().size() << "):\n";
    for (const auto& kv : sk.all()) {
        const SkillDef& s = kv.second;
        std::cout << "  " << std::left << std::setw(12) << s.id
                  << " sp=" << s.spCost << " cd=" << s.cooldown
                  << " cells=" << s.shape.size()
                  << (s.damageType.empty() ? "" : "  dmg=" + s.damageType)
                  << (s.applyEffect.empty() ? "" : "  effect=" + s.applyEffect) << "\n";
    }
    return 0;
}

static int cmdSkill(const std::string& dataDir, const std::string& id, int dir, double attack) {
    Content content = loadContent(dataDir);
    const SkillDef* def = content.skills.find(id);
    if (!def) { std::cerr << "no such skill: " << id << "\n"; return 1; }

    const Hex C(10, 10);
    HexGrid grid;
    for (int q = 0; q < 21; ++q)
        for (int r = 0; r < 21; ++r)
            grid.setTile(Hex(q, r), "plain", /*deployable=*/true);

    // A caster that never auto-attacks (range 0), so only the skill acts.
    UnitTemplate caster;
    caster.id = "caster"; caster.name = "Caster"; caster.maxHp = 1000;
    caster.attack = attack; caster.damageType = "slashing"; caster.attackRange = 0;
    caster.attackInterval = 1e9; caster.moveSpeed = 0; caster.deployCost = 0;
    caster.skills = {id}; caster.spMax = 1e6; caster.spStart = 1e6;
    UnitTemplate dummy;
    dummy.id = "dummy"; dummy.name = "Dummy"; dummy.maxHp = 1e7; dummy.attack = 0;
    dummy.moveSpeed = 0; dummy.attackRange = 0; dummy.deployCost = 0;

    Mission m; m.playerBases = {Hex(20, 0)}; m.lives = 9999;
    m.startDP = 0; m.dpRegen = 0;
    auto area = resolveSkillArea(*def, C, dir);
    for (const auto& c : area)
        if (!(c.hex == C)) m.spawns.push_back(SpawnEvent{0.0, "dummy", c.hex});

    Battle b(std::move(grid), m, content, {{"caster", caster}, {"dummy", dummy}}, 42);
    int cid = b.summon("caster", C);
    b.update(1.0 / 30.0); // spawn the dummies

    // Snapshot dummy HP by hex, fire, snapshot again.
    auto hpByHex = [&]() {
        std::map<std::pair<int,int>, double> h;
        for (const auto& u : b.units())
            if (u.faction == Faction::Attacker) h[{u.pos.q, u.pos.r}] = u.hp;
        return h;
    };
    auto before = hpByHex();
    bool cast = b.castSkill(cid, id, dir);
    b.update(1.0 / 30.0);
    auto after = hpByHex();

    std::cout << "=== " << def->name << "  (aim " << kDirNames[((dir%6)+6)%6]
              << ", caster ATK " << attack << ") ===\n";
    if (!cast) { std::cout << "(cast failed — not enough SP?)\n"; return 1; }
    std::cout << "cell (dq,dr)   x mult   damage dealt\n";
    for (const auto& c : area) {
        int dq = c.hex.q - C.q, dr = c.hex.r - C.r;
        double dmgDealt = 0.0;
        auto key = std::make_pair(c.hex.q, c.hex.r);
        if (before.count(key) && after.count(key)) dmgDealt = before[key] - after[key];
        else if (before.count(key)) dmgDealt = before[key]; // died
        std::cout << "  (" << std::setw(2) << dq << "," << std::setw(2) << dr << ")"
                  << "     x" << std::fixed << std::setprecision(2) << c.multiplier
                  << "     " << std::setprecision(1) << dmgDealt << "\n";
    }
    if (!def->applyEffect.empty()) std::cout << "applies status: " << def->applyEffect << "\n";
    if (!def->groundEffect.empty()) std::cout << "leaves ground: " << def->groundEffect
                                              << " for " << def->groundDuration << "s\n";

    // Facing demo: same hit to a target's front vs. its back.
    std::mt19937 rng(1);
    Attack fa; fa.amount = attack; fa.type = "slashing";
    Defense fr; fr.dodgeChance = 0.5; fr.defenseFactor = 1.0;
    Defense bk; bk.dodgeChance = 0.5; bk.defenseFactor = 0.0;
    Attack ba = fa; ba.flankMultiplier = 1.30;
    std::cout << "\nfacing: a 50%-dodge target takes 0 when the hit is dodged from the\n"
              << "front, but from directly behind dodge is nullified and the strike\n"
              << "also deals +30% (e.g. " << (int)resolveAttack(content.damage, ba, bk, rng).damage
              << " vs base " << (int)attack << ").\n";
    return 0;
}

// A simple deterministic "standard defence": summon affordable player units on
// deployable hexes, cycling through the roster. Used by the balance harness.
static void autoDefend(Battle& b, const std::unordered_map<std::string, UnitTemplate>& templates) {
    std::vector<std::string> squad;
    for (const auto& kv : templates)
        if (kv.second.deployCost > 0) squad.push_back(kv.first);
    std::sort(squad.begin(), squad.end());
    if (squad.empty()) return;
    std::vector<Hex> spots;
    for (const auto& kv : b.grid().tiles()) if (kv.second.deployable) spots.push_back(kv.first);
    std::sort(spots.begin(), spots.end(), [](const Hex& a, const Hex& c){
        return a.q != c.q ? a.q < c.q : a.r < c.r; });
    size_t si = 0;
    for (const Hex& h : spots) { if (b.summon(squad[si % squad.size()], h) >= 0) ++si; }
}

// Monte-Carlo balance harness: run the same scripted defence across many seeds
// and report the outcome spread (TЗ — tunable, measurable difficulty). Options
// let tests/players vary autobattle behaviour: skills on/off, targeting policy,
// and objective override (clear/TD/survive/hold/reach).
struct SimOpts { bool useSkills = false; std::string policy; std::string objective; };

static int cmdSim(const std::string& dataDir, const std::string& file, int trials, const SimOpts& opt) {
    Content content = loadContent(dataDir);
    auto templates  = loadUnits(dataDir);
    Mission mission;
    HexGrid gridTmpl = loadMapFile(file, mission);

    // Apply autobattle settings to the roster / mission.
    if (!opt.policy.empty())
        for (auto& kv : templates)
            if (kv.second.deployCost > 0) kv.second.targetPolicy = targetPolicyFromString(opt.policy);
    if (!opt.objective.empty()) mission.objective = objectiveFromString(opt.objective);

    int wins = 0; double sumLives = 0, sumTime = 0; int minLives = 1<<30, maxLives = -1;
    for (int seed = 0; seed < trials; ++seed) {
        HexGrid g = gridTmpl;
        Battle b(std::move(g), mission, content, templates, (uint32_t)(seed + 1));
        b.setAutoSkills(opt.useSkills);
        autoDefend(b, templates);
        int guard = 0;
        while (b.outcome() == BattleOutcome::Ongoing && guard++ < 200000) {
            b.update(1.0 / 30.0);
            if (guard % 30 == 0) autoDefend(b, templates); // reinforce as DP regenerates
        }
        if (b.outcome() == BattleOutcome::Victory) ++wins;
        sumLives += b.lives(); sumTime += b.clock();
        minLives = std::min(minLives, b.lives()); maxLives = std::max(maxLives, b.lives());
    }
    std::cout << "=== balance sim: " << mission.name << "  (" << trials << " trials"
              << (opt.useSkills ? ", skills" : "")
              << (opt.policy.empty() ? "" : ", policy=" + opt.policy)
              << (opt.objective.empty() ? "" : ", obj=" + opt.objective) << ") ===\n";
    std::cout << "win rate : " << (100.0 * wins / trials) << "%  (" << wins << "/" << trials << ")\n";
    std::cout << "avg lives left: " << (sumLives / trials) << "  [min " << minLives << ", max " << maxLives << "]\n";
    std::cout << "avg battle time: " << (sumTime / trials) << "s\n";
    double wr = 100.0 * wins / trials;
    // Difficulty weighs both win rate and how much the defence bled: a flawless
    // hold is trivial, but winning while losing most of your lives is not.
    double livesFrac = mission.lives > 0 ? (sumLives / trials) / mission.lives : 1.0;
    std::string verdict = wr < 20 ? "TOO HARD — defence rarely holds"
                        : (wr > 90 && livesFrac > 0.85) ? "TRIVIAL — barely pressured"
                        : "playable — defence is pressured";
    std::cout << "verdict : " << verdict << "  (lives kept " << (int)(livesFrac * 100) << "%)\n";
    return 0;
}

static int cmdMap(const std::string& dataDir, const std::string& file) {
    (void)dataDir;
    Mission mission;
    HexGrid grid = loadMapFile(file, mission);

    int minQ = 1<<30, maxQ = -(1<<30), minR = 1<<30, maxR = -(1<<30);
    std::map<std::string,int> terr;
    int deployable = 0; std::map<std::string,int> sites;
    for (const auto& kv : grid.tiles()) {
        minQ = std::min(minQ, kv.first.q); maxQ = std::max(maxQ, kv.first.q);
        minR = std::min(minR, kv.first.r); maxR = std::max(maxR, kv.first.r);
        terr[grid.catalog().at(kv.second.terrain).id]++;
        if (kv.second.deployable) deployable++;
        if (kv.second.site != SiteType::None) sites[siteToString(kv.second.site)]++;
    }
    std::cout << "=== " << mission.name << " ===\n";
    std::cout << "tiles: " << grid.tiles().size()
              << "  bounds q[" << minQ << "," << maxQ << "] r[" << minR << "," << maxR << "]\n";
    std::cout << "deployable: " << deployable << "  player bases: " << mission.playerBases.size()
              << "  lives: " << mission.lives << "  startDP: " << mission.startDP << "\n";
    std::cout << "terrain:";
    for (const auto& kv : terr) std::cout << " " << kv.first << "=" << kv.second;
    std::cout << "\nsites:";
    for (const auto& kv : sites) std::cout << " " << kv.first << "=" << kv.second;
    std::cout << "\n";

    // Playability: can each spawn reach a player base?
    int ok = 0, bad = 0;
    for (const auto& s : mission.spawns) {
        auto path = findPath(grid, s.spawn, mission.nearestBase(s.spawn));
        if (path.empty()) {
            ++bad;
            std::cout << "  UNREACHABLE: " << s.unitId << " @ (" << s.spawn.q << ","
                      << s.spawn.r << ") has no path to a base\n";
        } else ++ok;
    }
    std::cout << "spawns: " << mission.spawns.size() << "  reachable: " << ok
              << (bad ? "  BAD: " + std::to_string(bad) : "  (all reach a base)") << "\n";
    return bad ? 2 : 0;
}

int main(int argc, char** argv) {
    // Data directory: HT_DATA overrides the default, handy for testing exports.
    const char* env = std::getenv("HT_DATA");
    std::string dataDir = env ? env : "data";
    if (argc < 2) {
        std::cerr << "usage:\n"
                  << "  sandbox skills\n"
                  << "  sandbox skill <id> [dir 0..5] [casterAttack]\n"
                  << "  sandbox map <file.json>\n"
                  << "  sandbox sim <file.json> [trials]   Monte-Carlo balance harness\n";
        return 1;
    }
    try {
        std::string cmd = argv[1];
        if (cmd == "skills") return cmdSkills(dataDir);
        if (cmd == "skill") {
            if (argc < 3) { std::cerr << "skill id required\n"; return 1; }
            int dir = (argc > 3) ? std::stoi(argv[3]) : 0;
            double atk = (argc > 4) ? std::stod(argv[4]) : 100.0;
            return cmdSkill(dataDir, argv[2], dir, atk);
        }
        if (cmd == "map") {
            if (argc < 3) { std::cerr << "map file required\n"; return 1; }
            return cmdMap(dataDir, argv[2]);
        }
        if (cmd == "sim") {
            if (argc < 3) { std::cerr << "sim <map> [trials] [--skills] [--policy P] [--objective O]\n"; return 1; }
            int trials = 50; SimOpts opt;
            for (int i = 3; i < argc; ++i) {
                std::string a = argv[i];
                if (a == "--skills") opt.useSkills = true;
                else if (a == "--policy" && i + 1 < argc) opt.policy = argv[++i];
                else if (a == "--objective" && i + 1 < argc) opt.objective = argv[++i];
                else if (a[0] != '-') trials = std::max(1, std::stoi(a));
            }
            return cmdSim(dataDir, argv[2], trials, opt);
        }
        std::cerr << "unknown command: " << cmd << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
