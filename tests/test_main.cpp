// Lightweight test harness for the tactical core — no external framework so CI
// stays dependency-free. Each CHECK records a failure and keeps going.
#include "hextactics/hex.hpp"
#include "hextactics/grid.hpp"
#include "hextactics/pathfinding.hpp"
#include "hextactics/damage.hpp"
#include "hextactics/battle.hpp"
#include "hextactics/json.hpp"

#include <iostream>
#include <cmath>
#include <string>

using namespace ht;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond) do {                                            \
    ++g_checks;                                                     \
    if (!(cond)) {                                                  \
        ++g_failures;                                               \
        std::cerr << "FAIL " << __FILE__ << ":" << __LINE__         \
                  << "  " << #cond << "\n";                         \
    }                                                               \
} while (0)

static bool approx(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) < eps;
}

// --- hex coordinate math ----------------------------------------------------
static void testHex() {
    CHECK(hexDistance(Hex(0, 0), Hex(0, 0)) == 0);
    CHECK(hexDistance(Hex(0, 0), Hex(3, 0)) == 3);
    CHECK(hexDistance(Hex(0, 0), Hex(-2, -1)) == 3);
    CHECK(hexNeighbors(Hex(0, 0)).size() == 6);

    // Every neighbour is exactly distance 1.
    for (const Hex& n : hexNeighbors(Hex(2, -1)))
        CHECK(hexDistance(Hex(2, -1), n) == 1);

    // Line includes both endpoints and has length distance+1.
    auto line = hexLine(Hex(0, 0), Hex(4, 0));
    CHECK(line.size() == 5);
    CHECK(line.front() == Hex(0, 0));
    CHECK(line.back() == Hex(4, 0));

    // Range r contains 1 + 3r(r+1) hexes.
    CHECK(hexRange(Hex(0, 0), 1).size() == 7);
    CHECK(hexRange(Hex(0, 0), 2).size() == 19);

    // s-coordinate invariant.
    Hex h(3, -5);
    CHECK(h.q + h.r + h.s() == 0);
}

// Build a simple rectangular grid of plains for path/LOS tests.
static HexGrid rectGrid(int w, int h) {
    HexGrid g;
    for (int q = 0; q < w; ++q)
        for (int r = 0; r < h; ++r)
            g.set(Hex(q, r), Tile{Terrain::Plain, 0, false}); // not deployable by default
    return g;
}

// --- pathfinding ------------------------------------------------------------
static void testPathfinding() {
    HexGrid g = rectGrid(6, 6);
    auto p = findPath(g, Hex(0, 0), Hex(5, 0));
    CHECK(!p.empty());
    CHECK(p.front() == Hex(0, 0));
    CHECK(p.back() == Hex(5, 0));

    // Wall off a column except one gap; path must still exist and detour.
    for (int r = 0; r < 6; ++r)
        g.set(Hex(3, r), Tile{Terrain::Obstacle, 0, false});
    g.set(Hex(3, 5), Tile{Terrain::Plain, 0, true}); // a single gap
    auto p2 = findPath(g, Hex(0, 0), Hex(5, 0));
    CHECK(!p2.empty());
    CHECK(p2.back() == Hex(5, 0));
    // The detour must pass through the only gap.
    bool throughGap = false;
    for (const Hex& h : p2) if (h == Hex(3, 5)) throughGap = true;
    CHECK(throughGap);

    // Fully wall it off → no path.
    g.set(Hex(3, 5), Tile{Terrain::Obstacle, 0, false});
    CHECK(findPath(g, Hex(0, 0), Hex(5, 0)).empty());

    // Higher move cost should be reflected in pathCost.
    HexGrid g2 = rectGrid(4, 1);
    g2.set(Hex(1, 0), Tile{Terrain::Forest, 0, true}); // cost 2.0
    auto p3 = findPath(g2, Hex(0, 0), Hex(3, 0));
    CHECK(approx(pathCost(g2, p3), 1.0 + 2.0 + 1.0));
}

// --- line of sight ----------------------------------------------------------
static void testLineOfSight() {
    HexGrid g = rectGrid(6, 1);
    CHECK(g.lineOfSight(Hex(0, 0), Hex(5, 0)));
    g.set(Hex(3, 0), Tile{Terrain::Mountain, 0, true}); // blocks LOS
    CHECK(!g.lineOfSight(Hex(0, 0), Hex(5, 0)));
    // Endpoints blocking LOS does not block a shot to/from that very hex.
    CHECK(g.lineOfSight(Hex(2, 0), Hex(3, 0)));
}

// --- combat resolution ------------------------------------------------------
static void testCombat() {
    DamageCatalog cat = DamageCatalog::defaults();
    std::mt19937 rng(1);

    // Physical: armour subtracts flat, penetration restores it.
    Attack a; a.amount = 50; a.type = "slashing";
    Defense d; d.armor = 20;
    CHECK(approx(resolveAttack(cat, a, d, rng).damage, 30.0));
    a.penetration = 10;
    CHECK(approx(resolveAttack(cat, a, d, rng).damage, 40.0));

    // Magical: resistance scales, vulnerability (negative) amplifies.
    Attack f; f.amount = 100; f.type = "fire";
    Defense r; r.resist["fire"] = 0.25;
    CHECK(approx(resolveAttack(cat, f, r, rng).damage, 75.0));
    Defense v; v.resist["fire"] = -0.5; // vulnerable
    CHECK(approx(resolveAttack(cat, f, v, rng).damage, 150.0));

    // Cover reduces multiplicatively.
    Defense c; c.coverReduction = 0.5;
    CHECK(approx(resolveAttack(cat, f, c, rng).damage, 50.0));

    // Guaranteed dodge → zero, flagged.
    Defense dodge; dodge.dodgeChance = 1.0;
    HitResult hr = resolveAttack(cat, a, dodge, rng);
    CHECK(hr.dodged && approx(hr.damage, 0.0));

    // Guaranteed crit scales base before mitigation.
    Attack crit; crit.amount = 10; crit.type = "slashing";
    crit.critChance = 1.0; crit.critMultiplier = 2.0;
    Defense none;
    HitResult cr = resolveAttack(cat, crit, none, rng);
    CHECK(cr.crit && approx(cr.damage, 20.0));
}

// --- JSON parser ------------------------------------------------------------
static void testJson() {
    JsonValue v = JsonValue::parse(R"({
        "a": 1, "b": [true, false, null], "c": "hi",
        "n": { "x": -3.5 } // trailing comment
    })");
    CHECK(v.isObject());
    CHECK(v["a"].asInt() == 1);
    CHECK(v["b"].size() == 3);
    CHECK(v["b"][0].asBool() == true);
    CHECK(v["b"][2].isNull());
    CHECK(v["c"].asString() == "hi");
    CHECK(approx(v["n"]["x"].asDouble(), -3.5));
    CHECK(v["missing"].isNull());

    bool threw = false;
    try { JsonValue::parse("{ bad }"); } catch (...) { threw = true; }
    CHECK(threw);
}

// --- end-to-end battle ------------------------------------------------------
static void testBattle() {
    // A straight 6-wide corridor; one attacker walks from (0,0) to the goal.
    HexGrid g = rectGrid(6, 1);
    g.set(Hex(2, 0), Tile{Terrain::Plain, 0, true}); // deployable defender slot
    Tile dep{Terrain::Plain, 0, true}; dep.deployable = true;
    g.set(Hex(2, 0), dep);

    UnitTemplate raider;
    raider.id = "raider"; raider.name = "Raider"; raider.maxHp = 40;
    raider.attack = 10; raider.moveSpeed = 5.0; raider.attackRange = 1;
    raider.attackInterval = 1.0; raider.blockCount = 0;

    UnitTemplate wall;
    wall.id = "wall"; wall.name = "Wall"; wall.maxHp = 1000; wall.attack = 100;
    wall.damageType = "slashing"; wall.attackRange = 1; wall.attackInterval = 0.5;
    wall.moveSpeed = 0; wall.blockCount = 1; wall.deployCost = 5;

    std::unordered_map<std::string, UnitTemplate> tmpl{{"raider", raider}, {"wall", wall}};

    Mission m;
    m.name = "test"; m.goal = Hex(5, 0); m.lives = 1; m.deployPoints = 10;
    m.spawns = { SpawnEvent{0.5, "raider", Hex(0, 0)} };

    // 1) Undefended: the raider leaks through and we lose.
    {
        Battle b(g, m, DamageCatalog::defaults(), tmpl, 7);
        int guard = 0;
        while (b.outcome() == BattleOutcome::Ongoing && guard++ < 100000)
            b.update(1.0 / 30.0);
        CHECK(b.outcome() == BattleOutcome::Defeat);
    }

    // 2) Wall on the choke blocks and kills the raider → victory, no leak.
    {
        Battle b(g, m, DamageCatalog::defaults(), tmpl, 7);
        int id = b.deploy("wall", Hex(2, 0));
        CHECK(id >= 0);
        CHECK(b.deployPointsRemaining() == 5);
        int guard = 0;
        while (b.outcome() == BattleOutcome::Ongoing && guard++ < 100000)
            b.update(1.0 / 30.0);
        CHECK(b.outcome() == BattleOutcome::Victory);
        CHECK(b.lives() == 1);
    }

    // 3) Determinism: identical seeds → identical end time.
    auto runClock = [&](uint32_t seed) {
        Battle b(g, m, DamageCatalog::defaults(), tmpl, seed);
        b.deploy("wall", Hex(2, 0));
        int guard = 0;
        while (b.outcome() == BattleOutcome::Ongoing && guard++ < 100000)
            b.update(1.0 / 30.0);
        return b.clock();
    };
    CHECK(approx(runClock(99), runClock(99)));

    // 4) Deployment guards: can't place off-map / non-deployable / twice.
    {
        Battle b(g, m, DamageCatalog::defaults(), tmpl, 1);
        CHECK(b.deploy("wall", Hex(0, 0)) < 0);   // not deployable
        CHECK(b.deploy("wall", Hex(99, 99)) < 0); // off map
        CHECK(b.deploy("wall", Hex(2, 0)) >= 0);
        CHECK(b.deploy("wall", Hex(2, 0)) < 0);   // occupied
    }
}

int main() {
    testHex();
    testPathfinding();
    testLineOfSight();
    testCombat();
    testJson();
    testBattle();

    std::cout << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures) {
        std::cerr << g_failures << " FAILURE(S)\n";
        return 1;
    }
    std::cout << "all tests passed\n";
    return 0;
}
