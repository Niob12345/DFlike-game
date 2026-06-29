// Lightweight test harness for the tactical core — no external framework so CI
// stays dependency-free. Each CHECK records a failure and keeps going.
#include "hextactics/hex.hpp"
#include "hextactics/grid.hpp"
#include "hextactics/pathfinding.hpp"
#include "hextactics/damage.hpp"
#include "hextactics/effects.hpp"
#include "hextactics/unit.hpp"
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

// A rectangular grid of the given terrain id (default plain, non-deployable).
static HexGrid rectGrid(int w, int h, const std::string& terr = "plain") {
    HexGrid g;
    for (int q = 0; q < w; ++q)
        for (int r = 0; r < h; ++r)
            g.setTile(Hex(q, r), terr);
    return g;
}

// --- hex coordinate math ----------------------------------------------------
static void testHex() {
    CHECK(hexDistance(Hex(0, 0), Hex(0, 0)) == 0);
    CHECK(hexDistance(Hex(0, 0), Hex(3, 0)) == 3);
    CHECK(hexDistance(Hex(0, 0), Hex(-2, -1)) == 3);
    CHECK(hexNeighbors(Hex(0, 0)).size() == 6);
    for (const Hex& n : hexNeighbors(Hex(2, -1)))
        CHECK(hexDistance(Hex(2, -1), n) == 1);
    auto line = hexLine(Hex(0, 0), Hex(4, 0));
    CHECK(line.size() == 5);
    CHECK(line.front() == Hex(0, 0));
    CHECK(line.back() == Hex(4, 0));
    CHECK(hexRange(Hex(0, 0), 1).size() == 7);
    CHECK(hexRange(Hex(0, 0), 2).size() == 19);
    Hex h(3, -5);
    CHECK(h.q + h.r + h.s() == 0);
}

// --- terrain catalogue (data-driven hex types) ------------------------------
static void testTerrainCatalog() {
    HexGrid g;
    const TerrainCatalog& cat = g.catalog();
    // Default kinds the design asks for are present.
    for (const char* id : {"plain","forest","mountain","highground","water",
                           "ice","lava","sanctum","hole","obstacle"})
        CHECK(cat.index(id) >= 0);

    g.setTile(Hex(0,0), "hole");
    g.setTile(Hex(1,0), "mountain");
    g.setTile(Hex(2,0), "water");
    g.setTile(Hex(3,0), "obstacle");
    g.setTile(Hex(4,0), "highground");

    CHECK(g.instantDeath(Hex(0,0)));          // hole kills
    CHECK(!g.routable(Hex(0,0)));             // pathing avoids holes
    CHECK(g.passable(Hex(0,0)));              // but it can be occupied (e.g. pushed in)
    CHECK(g.highGround(Hex(1,0)));            // mountain is high ground
    CHECK(g.blocksLos(Hex(1,0)));
    CHECK(!g.terrainAt(Hex(2,0)).auraEffects.empty()); // water carries a slow aura
    CHECK(!g.passable(Hex(3,0)));             // obstacle impassable
    CHECK(g.highGround(Hex(4,0)));

    // Unknown id falls back to plain rather than throwing.
    g.setTile(Hex(5,0), "nonexistent");
    CHECK(g.terrainAt(Hex(5,0)).id == "plain");

    // A mod can add a brand-new terrain kind purely through the catalogue.
    TerrainType acidPool{"acid", 1.5, true, false, 0.0, false, false, {}, {"poisoned"}};
    int idx = g.catalog().upsert(acidPool);
    CHECK(idx >= 0);
    g.setTile(Hex(6,0), "acid");
    CHECK(g.terrainAt(Hex(6,0)).auraEffects.size() == 1);
}

// --- pathfinding ------------------------------------------------------------
static void testPathfinding() {
    HexGrid g = rectGrid(6, 6);
    auto p = findPath(g, Hex(0, 0), Hex(5, 0));
    CHECK(!p.empty());
    CHECK(p.front() == Hex(0, 0));
    CHECK(p.back() == Hex(5, 0));

    for (int r = 0; r < 6; ++r) g.setTile(Hex(3, r), "obstacle");
    g.setTile(Hex(3, 5), "plain"); // a single gap
    auto p2 = findPath(g, Hex(0, 0), Hex(5, 0));
    CHECK(!p2.empty());
    bool throughGap = false;
    for (const Hex& h : p2) if (h == Hex(3, 5)) throughGap = true;
    CHECK(throughGap);

    g.setTile(Hex(3, 5), "obstacle");
    CHECK(findPath(g, Hex(0, 0), Hex(5, 0)).empty());

    // Forest's higher move cost is reflected in pathCost.
    HexGrid g2 = rectGrid(4, 1);
    g2.setTile(Hex(1, 0), "forest"); // cost 2.0
    auto p3 = findPath(g2, Hex(0, 0), Hex(3, 0));
    CHECK(approx(pathCost(g2, p3), 1.0 + 2.0 + 1.0));

    // Holes are routed around: a corridor blocked only by a hole has no path.
    HexGrid g3 = rectGrid(3, 1);
    g3.setTile(Hex(1, 0), "hole");
    CHECK(findPath(g3, Hex(0, 0), Hex(2, 0)).empty());
}

// --- line of sight ----------------------------------------------------------
static void testLineOfSight() {
    HexGrid g = rectGrid(6, 1);
    CHECK(g.lineOfSight(Hex(0, 0), Hex(5, 0)));
    g.setTile(Hex(3, 0), "mountain"); // blocks LOS
    CHECK(!g.lineOfSight(Hex(0, 0), Hex(5, 0)));
    CHECK(g.lineOfSight(Hex(2, 0), Hex(3, 0))); // endpoint never blocks
}

// --- combat resolution ------------------------------------------------------
static void testCombat() {
    DamageCatalog cat = DamageCatalog::defaults();
    std::mt19937 rng(1);

    Attack a; a.amount = 50; a.type = "slashing";
    Defense d; d.armor = 20;
    CHECK(approx(resolveAttack(cat, a, d, rng).damage, 30.0));
    a.penetration = 10;
    CHECK(approx(resolveAttack(cat, a, d, rng).damage, 40.0));

    Attack f; f.amount = 100; f.type = "fire";
    Defense r; r.resist["fire"] = 0.25;
    CHECK(approx(resolveAttack(cat, f, r, rng).damage, 75.0));
    Defense v; v.resist["fire"] = -0.5;
    CHECK(approx(resolveAttack(cat, f, v, rng).damage, 150.0));

    Defense c; c.coverReduction = 0.5;
    CHECK(approx(resolveAttack(cat, f, c, rng).damage, 50.0));

    Defense dodge; dodge.dodgeChance = 1.0;
    HitResult hr = resolveAttack(cat, a, dodge, rng);
    CHECK(hr.dodged && approx(hr.damage, 0.0));

    Attack crit; crit.amount = 10; crit.type = "slashing";
    crit.critChance = 1.0; crit.critMultiplier = 2.0;
    Defense none;
    HitResult cr = resolveAttack(cat, crit, none, rng);
    CHECK(cr.crit && approx(cr.damage, 20.0));
}

// --- status effects (buffs / debuffs) ---------------------------------------
static void testEffects() {
    StatusCatalog cat = StatusCatalog::defaults();
    UnitTemplate tt; tt.attack = 50; tt.armor = 10; tt.moveSpeed = 2.0;
    Unit u; u.tmpl = &tt;

    // Slow scales move speed multiplicatively.
    applyStatus(u.statuses, cat.find("chilled")); // 40% slow
    CHECK(approx(u.effMoveSpeed(), 2.0 * 0.6));

    // Attack buff and armour debuff stack additively.
    applyStatus(u.statuses, cat.find("rallied"));  // +15 atk
    applyStatus(u.statuses, cat.find("rallied"));  // stacks → +30
    CHECK(approx(u.effAttack(), 50.0 + 30.0));
    applyStatus(u.statuses, cat.find("weakened")); // -8 armour
    CHECK(approx(u.effArmor(), 2.0));

    // Stun is detected.
    CHECK(!u.stunned());
    applyStatus(u.statuses, cat.find("stunned"));
    CHECK(u.stunned());

    // Stacking is capped at maxStacks (rallied = 3).
    applyStatus(u.statuses, cat.find("rallied"));
    applyStatus(u.statuses, cat.find("rallied"));
    int rallyStacks = 0;
    for (auto& s : u.statuses) if (s.def->id == "rallied") rallyStacks = s.stacks;
    CHECK(rallyStacks == 3);
}

// Common helpers for battle-level tests.
static UnitTemplate stationaryAttacker(const std::string& id, double hp) {
    UnitTemplate t; t.id = id; t.name = id; t.maxHp = hp; t.attack = 5;
    t.moveSpeed = 0.0; t.attackRange = 1; t.attackInterval = 1.0;
    return t;
}

static void runToEnd(Battle& b, int cap = 200000) {
    int guard = 0;
    while (b.outcome() == BattleOutcome::Ongoing && guard++ < cap)
        b.update(1.0 / 30.0);
}

// --- tile auras, temporary hazards and weather apply statuses ---------------
static void testEnvironmentAuras() {
    auto hasKind = [](const Unit& u, EffectKind k) {
        for (auto& s : u.statuses) if (s.def && s.def->kind == k) return true;
        return false;
    };

    // Sanctum aura grants regen to whoever stands on it.
    {
        HexGrid g = rectGrid(3, 1);
        g.setTile(Hex(1, 0), "sanctum", /*deployable=*/true);
        UnitTemplate wall = stationaryAttacker("wall", 100); wall.blockCount = 1;
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"wall", wall}}, 1);
        b.deploy("wall", Hex(1, 0));
        b.update(1.0 / 30.0);
        CHECK(!b.units().empty());
        CHECK(hasKind(b.units()[0], EffectKind::HealOverTime));
    }

    // Global weather (cold) slows attackers.
    {
        HexGrid g = rectGrid(4, 1);
        UnitTemplate r = stationaryAttacker("r", 100); r.moveSpeed = 2.0;
        Mission m; m.playerBases = {Hex(3, 0)}; m.lives = 1;
        m.globalEffects = { GlobalEffect{"chilled", GlobalEffect::Attackers} };
        m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"r", r}}, 1);
        b.update(1.0 / 30.0);
        const Unit* a = nullptr;
        for (auto& u : b.units()) if (u.faction == Faction::Attacker) a = &u;
        CHECK(a && a->slowMultiplier() < 1.0);
    }

    // A player-stamped fire hazard applies burning to occupants.
    {
        HexGrid g = rectGrid(3, 1);
        UnitTemplate r = stationaryAttacker("r", 100);
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"r", r}}, 1);
        b.applyHexEffect(Hex(0, 0), "burning", 10.0);
        b.update(1.0 / 30.0);
        const Unit* a = nullptr;
        for (auto& u : b.units()) if (u.faction == Faction::Attacker) a = &u;
        CHECK(a && hasKind(*a, EffectKind::DamageOverTime));
    }
}

// --- holes kill, damage-over-time kills -------------------------------------
static void testHazardsKill() {
    // A unit standing on a hole dies; the base is untouched → victory.
    {
        HexGrid g = rectGrid(3, 1);
        g.setTile(Hex(0, 0), "hole");
        UnitTemplate r = stationaryAttacker("r", 100);
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"r", r}}, 1);
        runToEnd(b);
        CHECK(b.outcome() == BattleOutcome::Victory);
        CHECK(b.lives() == 1);
    }

    // Lava's burning aura kills a stationary attacker over time.
    {
        HexGrid g = rectGrid(3, 1);
        g.setTile(Hex(0, 0), "lava");
        UnitTemplate r = stationaryAttacker("r", 60); // 18 dmg/s burn → dies in ~3.3s
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"r", r}}, 1);
        runToEnd(b);
        CHECK(b.outcome() == BattleOutcome::Victory);
        CHECK(b.clock() > 1.0);
    }
}

// --- high ground extends ranged reach ---------------------------------------
static void testHighGround() {
    // Ranger range 4; target sits at distance 5. On plain it can't reach.
    UnitTemplate ranger; ranger.id = "ranger"; ranger.name = "Ranger";
    ranger.maxHp = 100; ranger.attack = 60; ranger.damageType = "piercing";
    ranger.attackRange = 4; ranger.attackInterval = 0.5; ranger.moveSpeed = 0.0;
    UnitTemplate dummy = stationaryAttacker("dummy", 120);

    auto build = [&](const std::string& terr) {
        HexGrid g = rectGrid(7, 1);
        g.setTile(Hex(5, 0), terr, /*deployable=*/true);
        Mission m; m.playerBases = {Hex(6, 0)}; m.lives = 1;
        m.spawns = { SpawnEvent{0.0, "dummy", Hex(0, 0)} }; // distance 5 from (5,0)
        return std::make_pair(g, m);
    };

    // Plain: out of range → the stationary dummy never dies, battle stays open.
    {
        auto [g, m] = build("plain");
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"ranger", ranger}, {"dummy", dummy}}, 1);
        b.deploy("ranger", Hex(5, 0));
        runToEnd(b, 3000); // ~100s sim time cap
        CHECK(b.outcome() == BattleOutcome::Ongoing);
    }
    // High ground: +1 range reaches distance 5 → dummy dies, victory.
    {
        auto [g, m] = build("highground");
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
                 {{"ranger", ranger}, {"dummy", dummy}}, 1);
        b.deploy("ranger", Hex(5, 0));
        runToEnd(b, 3000);
        CHECK(b.outcome() == BattleOutcome::Victory);
    }
}

// --- neutral objective capture ----------------------------------------------
static void testObjective() {
    HexGrid g = rectGrid(3, 1);
    g.setTile(Hex(0, 0), "plain", false, 0, SiteType::NeutralObjective);
    UnitTemplate r = stationaryAttacker("r", 100);
    Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
    m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
    Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(),
             {{"r", r}}, 1);
    CHECK(b.objectiveOwner(Hex(0, 0)) == -1); // uncontrolled at start
    b.update(1.0 / 30.0);
    CHECK(b.objectiveOwner(Hex(0, 0)) == 1);  // attacker on it → attacker controls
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

// --- end-to-end battle: blocking, leaking, determinism, deploy guards --------
static void testBattle() {
    HexGrid g = rectGrid(6, 1);
    g.setTile(Hex(2, 0), "plain", /*deployable=*/true);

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
    m.name = "test"; m.playerBases = {Hex(5, 0)}; m.lives = 1; m.deployPoints = 10;
    m.spawns = { SpawnEvent{0.5, "raider", Hex(0, 0)} };

    // 1) Undefended: the raider leaks through and we lose.
    {
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(), tmpl, 7);
        runToEnd(b);
        CHECK(b.outcome() == BattleOutcome::Defeat);
    }
    // 2) Wall on the choke blocks and kills the raider → victory, no leak.
    {
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(), tmpl, 7);
        int id = b.deploy("wall", Hex(2, 0));
        CHECK(id >= 0);
        CHECK(b.deployPointsRemaining() == 5);
        runToEnd(b);
        CHECK(b.outcome() == BattleOutcome::Victory);
        CHECK(b.lives() == 1);
    }
    // 3) Determinism: identical seeds → identical end time.
    auto runClock = [&](uint32_t seed) {
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(), tmpl, seed);
        b.deploy("wall", Hex(2, 0));
        runToEnd(b);
        return b.clock();
    };
    CHECK(approx(runClock(99), runClock(99)));
    // 4) Deployment guards.
    {
        Battle b(g, m, DamageCatalog::defaults(), StatusCatalog::defaults(), tmpl, 1);
        CHECK(b.deploy("wall", Hex(0, 0)) < 0);   // not deployable
        CHECK(b.deploy("wall", Hex(99, 99)) < 0); // off map
        CHECK(b.deploy("wall", Hex(2, 0)) >= 0);
        CHECK(b.deploy("wall", Hex(2, 0)) < 0);   // occupied
    }
}

int main() {
    testHex();
    testTerrainCatalog();
    testPathfinding();
    testLineOfSight();
    testCombat();
    testEffects();
    testEnvironmentAuras();
    testHazardsKill();
    testHighGround();
    testObjective();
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
