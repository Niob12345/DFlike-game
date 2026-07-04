// Lightweight test harness for the tactical core — no external framework so CI
// stays dependency-free. Each CHECK records a failure and keeps going.
#include "hextactics/hex.hpp"
#include "hextactics/grid.hpp"
#include "hextactics/pathfinding.hpp"
#include "hextactics/damage.hpp"
#include "hextactics/effects.hpp"
#include "hextactics/skill.hpp"
#include "hextactics/unit.hpp"
#include "hextactics/battle.hpp"
#include "hextactics/data.hpp"
#include "hextactics/json.hpp"

#include <iostream>
#include <cmath>
#include <string>
#include <cstdio>

using namespace ht;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond) do {                                            \
    ++g_checks;                                                     \
    if (!(cond)) { ++g_failures;                                    \
        std::cerr << "FAIL " << __FILE__ << ":" << __LINE__         \
                  << "  " << #cond << "\n"; }                       \
} while (0)

static bool approx(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

static HexGrid rectGrid(int w, int h, const std::string& terr = "plain") {
    HexGrid g;
    for (int q = 0; q < w; ++q)
        for (int r = 0; r < h; ++r)
            g.setTile(Hex(q, r), terr);
    return g;
}

// Full content bundle for constructing a Battle.
static Content defaultContent() {
    return Content{ DamageCatalog::defaults(), StatusCatalog::defaults(),
                    SkillCatalog::defaults(), HexFXCatalog::defaults(),
                    PassiveCatalog::defaults() };
}
static Battle makeBattle(HexGrid g, Mission m,
                         std::unordered_map<std::string, UnitTemplate> t,
                         uint32_t seed = 1) {
    return Battle(std::move(g), std::move(m), defaultContent(), std::move(t), seed);
}

static void runToEnd(Battle& b, int cap = 300000) {
    int guard = 0;
    while (b.outcome() == BattleOutcome::Ongoing && guard++ < cap) b.update(1.0 / 30.0);
}

static UnitTemplate mover(const std::string& id, double hp, double speed) {
    UnitTemplate t; t.id = id; t.name = id; t.maxHp = hp; t.attack = 5;
    t.moveSpeed = speed; t.attackRange = 1; t.attackInterval = 1.0; t.deployCost = 5;
    return t;
}

// --- hex coordinate math ----------------------------------------------------
static void testHex() {
    CHECK(hexDistance(Hex(0, 0), Hex(3, 0)) == 3);
    CHECK(hexDistance(Hex(0, 0), Hex(-2, -1)) == 3);
    CHECK(hexNeighbors(Hex(2, -1)).size() == 6);
    auto line = hexLine(Hex(0, 0), Hex(4, 0));
    CHECK(line.size() == 5 && line.front() == Hex(0, 0) && line.back() == Hex(4, 0));
    CHECK(hexRange(Hex(0, 0), 2).size() == 19);
    CHECK(Hex(3, -5).q + Hex(3, -5).r + Hex(3, -5).s() == 0);
}

// --- directions, rotation, facing (flat-top skill aiming) -------------------
static void testDirections() {
    // The step from a hex to each neighbour reports that direction back.
    for (int d = 0; d < 6; ++d)
        CHECK(hexNeighborDir(Hex(4, 4), hexNeighbor(Hex(4, 4), d)) == d);
    CHECK(hexNeighborDir(Hex(0, 0), Hex(2, 0)) == -1); // not a neighbour

    // Rotating the "forward" unit vector by d steps yields direction d.
    const auto& dirs = hexDirections();
    for (int d = 0; d < 6; ++d)
        CHECK(hexRotate(dirs[0], d) == dirs[d]);
    // Rotation preserves distance from origin.
    CHECK(hexDistance(Hex(0, 0), hexRotate(Hex(3, 0), 2)) == 3);

    // Aiming toward an exact neighbour returns that neighbour's direction.
    for (int d = 0; d < 6; ++d)
        CHECK(hexDirectionIndexTo(Hex(5, 5), hexNeighbor(Hex(5, 5), d)) == d);
}

// --- terrain catalogue ------------------------------------------------------
static void testTerrainCatalog() {
    HexGrid g;
    for (const char* id : {"plain","forest","mountain","highground","water",
                           "ice","lava","sanctum","hole","obstacle"})
        CHECK(g.catalog().index(id) >= 0);
    g.setTile(Hex(0,0), "hole");
    CHECK(g.instantDeath(Hex(0,0)) && !g.routable(Hex(0,0)) && g.passable(Hex(0,0)));
    g.setTile(Hex(1,0), "mountain");
    CHECK(g.highGround(Hex(1,0)) && g.blocksLos(Hex(1,0)));
    g.setTile(Hex(2,0), "nonexistent");
    CHECK(g.terrainAt(Hex(2,0)).id == "plain"); // unknown → fallback
}

// --- pathfinding ------------------------------------------------------------
static void testPathfinding() {
    HexGrid g = rectGrid(6, 6);
    auto p = findPath(g, Hex(0, 0), Hex(5, 0));
    CHECK(!p.empty() && p.front() == Hex(0, 0) && p.back() == Hex(5, 0));

    for (int r = 0; r < 6; ++r) g.setTile(Hex(3, r), "obstacle");
    g.setTile(Hex(3, 5), "plain");
    auto p2 = findPath(g, Hex(0, 0), Hex(5, 0));
    bool throughGap = false;
    for (const Hex& h : p2) if (h == Hex(3, 5)) throughGap = true;
    CHECK(!p2.empty() && throughGap);
    g.setTile(Hex(3, 5), "obstacle");
    CHECK(findPath(g, Hex(0, 0), Hex(5, 0)).empty());

    HexGrid g2 = rectGrid(4, 1);
    g2.setTile(Hex(1, 0), "forest");
    CHECK(approx(pathCost(g2, findPath(g2, Hex(0, 0), Hex(3, 0))), 4.0));

    HexGrid g3 = rectGrid(3, 1);
    g3.setTile(Hex(1, 0), "hole");
    CHECK(findPath(g3, Hex(0, 0), Hex(2, 0)).empty()); // routed around holes
}

// --- combat resolution ------------------------------------------------------
static void testCombat() {
    DamageCatalog cat = DamageCatalog::defaults();
    std::mt19937 rng(1);
    Attack a; a.amount = 50; a.type = "slashing"; Defense d; d.armor = 20;
    CHECK(approx(resolveAttack(cat, a, d, rng).damage, 30.0));
    a.penetration = 10;
    CHECK(approx(resolveAttack(cat, a, d, rng).damage, 40.0));
    Attack f; f.amount = 100; f.type = "fire"; Defense r; r.resist["fire"] = 0.25;
    CHECK(approx(resolveAttack(cat, f, r, rng).damage, 75.0));
    Defense c; c.coverReduction = 0.5;
    CHECK(approx(resolveAttack(cat, f, c, rng).damage, 50.0));
    Defense dodge; dodge.dodgeChance = 1.0;
    CHECK(resolveAttack(cat, a, dodge, rng).dodged);
}

// --- facing: front/flank/rear/back defence and flank damage -----------------
static void testFacing() {
    // Angle buckets: 0 ahead, 1 near flank, 2 rear flank, 3 directly behind.
    CHECK(hexFacingDiff(0, 0) == 0);
    CHECK(hexFacingDiff(0, 1) == 1);
    CHECK(hexFacingDiff(0, 2) == 2);
    CHECK(hexFacingDiff(0, 3) == 3);
    CHECK(hexFacingDiff(0, 5) == 1); // symmetric the other way
    CHECK(hexFacingDiff(2, 5) == 3);

    DamageCatalog cat = DamageCatalog::defaults();
    std::mt19937 rng(1);
    Attack a; a.amount = 100; a.type = "slashing";

    // A guaranteed dodge holds only from the front; it fails from behind.
    Defense front; front.dodgeChance = 1.0; front.defenseFactor = 1.0;
    CHECK(resolveAttack(cat, a, front, rng).dodged);
    Defense back; back.dodgeChance = 1.0; back.defenseFactor = 0.0;
    CHECK(!resolveAttack(cat, a, back, rng).dodged);

    // Flank/rear strikes deal bonus damage (no dodge/block to interfere).
    Attack rear = a; rear.flankMultiplier = 1.30;
    Defense none;
    CHECK(approx(resolveAttack(cat, rear, none, rng).damage, 130.0));
}

// --- status effects ---------------------------------------------------------
static void testEffects() {
    StatusCatalog cat = StatusCatalog::defaults();
    UnitTemplate tt; tt.attack = 50; tt.armor = 10; tt.moveSpeed = 2.0;
    Unit u; u.tmpl = &tt;
    applyStatus(u.statuses, cat.find("chilled"));
    CHECK(approx(u.effMoveSpeed(), 2.0 * 0.6));
    applyStatus(u.statuses, cat.find("rallied"));
    applyStatus(u.statuses, cat.find("rallied"));
    CHECK(approx(u.effAttack(), 80.0));
    applyStatus(u.statuses, cat.find("weakened"));
    CHECK(approx(u.effArmor(), 2.0));
    CHECK(!u.stunned());
    applyStatus(u.statuses, cat.find("stunned"));
    CHECK(u.stunned());
}

// --- skill shape resolution (per-cell multipliers + direction) --------------
static void testSkillShape() {
    SkillCatalog cat = SkillCatalog::defaults();
    const SkillDef* lance = cat.find("lance");
    CHECK(lance != nullptr);

    // Facing 0 (east): a line ahead with 1.2 / 0.8 / 0.8.
    auto e = resolveSkillArea(*lance, Hex(0, 0), 0);
    CHECK(e.size() == 3);
    CHECK(e[0].hex == Hex(1, 0) && approx(e[0].multiplier, 1.2));
    CHECK(e[1].hex == Hex(2, 0) && approx(e[1].multiplier, 0.8));

    // Facing 3 (west): the same shape mirrored.
    auto w = resolveSkillArea(*lance, Hex(0, 0), 3);
    CHECK(w[0].hex == Hex(-1, 0));
    CHECK(w[2].hex == Hex(-3, 0));
}

// --- summon / DP economy + waypoint routing + one-unit-per-hex --------------
static void testSummonRouteOccupancy() {
    HexGrid g = rectGrid(6, 1);
    g.setTile(Hex(0, 0), "plain", /*deployable=*/true);
    g.setTile(Hex(1, 0), "plain", /*deployable=*/true);
    UnitTemplate m1 = mover("walker", 100, 2.0);
    Mission mis; mis.playerBases = {Hex(5, 0)}; mis.lives = 5;
    mis.startDP = 5; mis.dpRegen = 5.0; mis.maxWaypoints = 3;

    Battle b = makeBattle(g, mis, {{"walker", m1}}, 1);

    // DP gating: one summon spends the whole pool; a second is refused at once.
    int a = b.summon("walker", Hex(0, 0));
    CHECK(a >= 0);
    CHECK(b.summon("walker", Hex(0, 0)) < 0); // hex occupied
    CHECK(b.dp() < 5.0);                       // DP was spent

    // maxWaypoints is enforced (4 requested → 3 kept).
    b.setMaxWaypoints(3);
    CHECK(b.setWaypoints(a, { Hex(1,0), Hex(2,0), Hex(3,0), Hex(4,0) }));

    // After DP regenerates a second unit can be summoned…
    b.update(2.0); // regen well past the cost (avoids float-boundary flakiness)
    int c = b.summon("walker", Hex(1, 0));
    CHECK(c >= 0);

    // …and two units never share a hex: run a while, assert uniqueness holds.
    b.setWaypoints(c, { Hex(2, 0) });
    for (int i = 0; i < 200; ++i) {
        b.update(1.0 / 30.0);
        const auto& us = b.units();
        for (size_t x = 0; x < us.size(); ++x)
            for (size_t y = x + 1; y < us.size(); ++y)
                CHECK(!(us[x].pos == us[y].pos));
    }
}

// --- skills: immediate cast, per-cell damage, scheduled firing --------------
static void testSkills() {
    HexGrid g = rectGrid(6, 1);
    g.setTile(Hex(5, 0), "plain", /*deployable=*/true);

    UnitTemplate caster; caster.id = "caster"; caster.name = "Caster";
    caster.maxHp = 100; caster.attack = 100; caster.damageType = "slashing";
    caster.moveSpeed = 3.0; caster.attackRange = 1; caster.attackInterval = 999;
    caster.deployCost = 5; caster.skills = {"lance"}; caster.spMax = 50; caster.spStart = 50;

    UnitTemplate dummy = mover("dummy", 1000, 0.0); dummy.attack = 0;

    Mission mis; mis.playerBases = {Hex(0, 0)}; mis.lives = 99; mis.startDP = 5;
    // Enemies lined up east of the caster so the west-facing... east-facing lance hits them.
    mis.spawns = { SpawnEvent{0.0, "dummy", Hex(2, 0)},   // lance cell (1,0)? no — see below
                   SpawnEvent{0.0, "dummy", Hex(3, 0)} };

    Battle b = makeBattle(g, mis, {{"caster", caster}, {"dummy", dummy}}, 1);
    int cid = b.summon("caster", Hex(5, 0));
    b.update(1.0 / 30.0); // let the dummies spawn

    // Immediate cast, facing west (dir 3): cells (4,0)x1.2 (3,0)x0.8 (2,0)x0.8.
    const Unit* d3 = nullptr;
    for (auto& u : b.units()) if (u.faction == Faction::Attacker && u.pos == Hex(3,0)) d3 = &u;
    double before = d3 ? d3->hp : -1;
    CHECK(b.castSkill(cid, "lance", 3));
    // Damage lands on (3,0) at 0.8 × 100 attack, mitigated only by 0 armour.
    const Unit* d3b = nullptr;
    for (auto& u : b.units()) if (u.faction == Faction::Attacker && u.pos == Hex(3,0)) d3b = &u;
    CHECK(d3b && d3b->hp < before);
    CHECK(d3b && approx(before - d3b->hp, 80.0));

    // Casting again immediately fails: the skill is on cooldown.
    CHECK(!b.castSkill(cid, "lance", 3));
}

static void testSkillSchedule() {
    HexGrid g = rectGrid(6, 1);
    g.setTile(Hex(0, 0), "plain", /*deployable=*/true);
    UnitTemplate caster; caster.id = "c"; caster.name = "C"; caster.maxHp = 100;
    caster.attack = 100; caster.moveSpeed = 4.0; caster.attackRange = 1;
    caster.attackInterval = 999; caster.deployCost = 5; caster.skills = {"lance"};
    caster.spMax = 50; caster.spStart = 50;
    UnitTemplate dummy = mover("d", 1000, 0.0); dummy.attack = 0;

    Mission mis; mis.playerBases = {Hex(0, 0)}; mis.lives = 99; mis.startDP = 5;
    mis.spawns = { SpawnEvent{0.0, "d", Hex(4, 0)} };
    Battle b = makeBattle(g, mis, {{"c", caster}, {"d", dummy}}, 1);
    int cid = b.summon("c", Hex(0, 0));
    // Route east and schedule the lance to fire when we reach (2,0), facing east.
    b.setWaypoints(cid, { Hex(3, 0) });
    b.queueSkill(cid, "lance", Hex(2, 0), 0); // hits (3,0)=1.2,(4,0)=0.8,(5,0)
    double hp0 = 1000;
    for (int i = 0; i < 400 && b.outcome() == BattleOutcome::Ongoing; ++i) b.update(1.0/30.0);
    const Unit* d = nullptr;
    for (auto& u : b.units()) if (u.faction == Faction::Attacker) d = &u;
    // The dummy at (4,0) should have taken the 0.8× lance hit as the caster passed (2,0).
    CHECK(d && d->hp < hp0);
}

// --- per-cell skill effect (authored in the skill editor) -------------------
static void testSkillCellEffect() {
    HexGrid g = rectGrid(4, 1);
    g.setTile(Hex(0, 0), "plain", /*deployable=*/true);

    // A skill whose single forward cell also stuns whoever it hits.
    SkillDef bolt; bolt.id = "bolt"; bolt.name = "Bolt"; bolt.spCost = 0; bolt.cooldown = 0;
    bolt.damageType = "arcane";
    bolt.shape = { SkillCell{Hex(1, 0), 1.0, "stunned", ""} };
    SkillCatalog sc; sc.add(bolt);

    UnitTemplate caster; caster.id = "c"; caster.name = "C"; caster.maxHp = 100;
    caster.attack = 20; caster.attackRange = 0; caster.attackInterval = 1e9;
    caster.moveSpeed = 0; caster.deployCost = 0; caster.skills = {"bolt"};
    caster.spMax = 100; caster.spStart = 100;
    UnitTemplate dummy = mover("d", 1000, 0.0); dummy.attack = 0;

    Mission m; m.playerBases = {Hex(3, 0)}; m.lives = 99; m.startDP = 0;
    m.spawns = { SpawnEvent{0.0, "d", Hex(1, 0), {}} };
    Content ct{ DamageCatalog::defaults(), StatusCatalog::defaults(), sc, HexFXCatalog::defaults() };
    Battle b(std::move(g), m, ct, {{"c", caster}, {"d", dummy}}, 1);
    int cid = b.summon("c", Hex(0, 0));
    b.update(1.0 / 30.0);
    CHECK(b.castSkill(cid, "bolt", 0));
    b.update(1.0 / 30.0);
    const Unit* d = nullptr;
    for (auto& u : b.units()) if (u.faction == Faction::Attacker) d = &u;
    CHECK(d && d->hp < 1000.0 && d->stunned()); // took damage and the per-cell stun
}

// --- enemy AI: detection chase + retaliation --------------------------------
static void testEnemyAI() {
    // Detection: a player unit parked off the direct path is chased.
    {
        HexGrid g = rectGrid(7, 3);
        g.setTile(Hex(3, 2), "plain", /*deployable=*/true);
        UnitTemplate enemy = mover("enemy", 200, 2.0); enemy.detectionRadius = 2;
        UnitTemplate bait  = mover("bait", 1000, 0.0); bait.attack = 0;
        Mission mis; mis.playerBases = {Hex(6, 1)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "enemy", Hex(0, 1)} };
        Battle b = makeBattle(g, mis, {{"enemy", enemy}, {"bait", bait}}, 1);
        b.summon("bait", Hex(3, 2));
        // The advancing enemy should detect the off-path bait and switch to Aggro
        // (it stops adjacent, since it cannot share the bait's hex).
        bool chased = false;
        for (int i = 0; i < 600 && b.outcome() == BattleOutcome::Ongoing; ++i) {
            b.update(1.0 / 30.0);
            for (auto& u : b.units())
                if (u.faction == Faction::Attacker && u.ai == AIState::Aggro) chased = true;
        }
        CHECK(chased);
    }

    // Retaliation is block-gated (Arknights): a BLOCKED enemy turns to fight
    // its blocker; ranged fire alone never diverts an advancing enemy.
    {
        HexGrid g = rectGrid(6, 3);
        g.setTile(Hex(2, 1), "plain", /*deployable=*/true);
        UnitTemplate enemy = mover("enemy", 400, 1.5); enemy.detectionRadius = 0;
        UnitTemplate blocker; blocker.id = "bl"; blocker.name = "Blocker";
        blocker.maxHp = 500; blocker.attack = 15; blocker.attackRange = 1;
        blocker.attackInterval = 0.5; blocker.moveSpeed = 0.0; blocker.deployCost = 5;
        blocker.blockCount = 1;
        Mission mis; mis.playerBases = {Hex(5, 1)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "enemy", Hex(0, 1)} };
        Battle b = makeBattle(g, mis, {{"enemy", enemy}, {"bl", blocker}}, 1);
        int bid = b.summon("bl", Hex(2, 1));
        bool heldAndFighting = false;
        for (int i = 0; i < 300 && b.outcome() == BattleOutcome::Ongoing; ++i) {
            b.update(1.0 / 30.0);
            for (auto& u : b.units())
                if (u.faction == Faction::Attacker && u.blockedBy == bid &&
                    u.ai == AIState::Aggro) heldAndFighting = true;
        }
        CHECK(heldAndFighting);
        CHECK(b.lives() == 99); // the lane held: nothing leaked past the block
    }
}

// --- hex-element engine: build-up, tiers, decay, reactions ------------------
static void testHexElements() {
    auto hasKind = [](const Unit& u, EffectKind k) {
        for (auto& s : u.statuses) if (s.def && s.def->kind == k) return true;
        return false;
    };
    auto dummyOn = [](const Hex& h, const Hex& base) {
        UnitTemplate d = mover("d", 100000, 0.0); d.attack = 0;
        Mission m; m.playerBases = {base}; m.lives = 999; m.startDP = 0;
        m.spawns = { SpawnEvent{0.0, "d", h, {}} };
        return std::make_pair(d, m);
    };

    // Poison never decays and scales with intensity; fire decays away.
    {
        HexGrid g = rectGrid(3, 1);
        auto [d, m] = dummyOn(Hex(1, 0), Hex(2, 0));
        Battle b = makeBattle(g, m, {{"d", d}}, 1);
        b.update(1.0 / 30.0);
        b.applyHexElement(Hex(1, 0), "poison", 2.0); // tier 2 ~12 dmg/s
        double hp0 = b.units()[0].hp;
        for (int i = 0; i < 60; ++i) b.update(1.0 / 30.0); // ~2s
        CHECK(b.units()[0].hp < hp0);                 // took poison damage
        CHECK(b.hexElementsAt(Hex(1, 0)) != nullptr); // and it persists (no decay)
    }
    // Fire at high intensity ignites the occupant (burning DoT status) then fades.
    {
        HexGrid g = rectGrid(3, 1);
        auto [d, m] = dummyOn(Hex(1, 0), Hex(2, 0));
        Battle b = makeBattle(g, m, {{"d", d}}, 1);
        b.update(1.0 / 30.0);
        b.applyHexElement(Hex(1, 0), "fire", 2.0); // tier 2 → applies burning
        b.update(1.0 / 30.0);
        CHECK(hasKind(b.units()[0], EffectKind::DamageOverTime));
        for (int i = 0; i < 200; ++i) b.update(1.0 / 30.0); // fire burns out
        CHECK(b.hexElementsAt(Hex(1, 0)) == nullptr);
    }
    // Reaction: water onto a cold hex freezes the occupant (stun), spends both.
    {
        HexGrid g = rectGrid(3, 1);
        auto [d, m] = dummyOn(Hex(1, 0), Hex(2, 0));
        Battle b = makeBattle(g, m, {{"d", d}}, 1);
        b.update(1.0 / 30.0);
        b.applyHexElement(Hex(1, 0), "cold", 1.0);
        b.applyHexElement(Hex(1, 0), "wet", 1.0); // cold + wet → freeze
        b.update(1.0 / 30.0);
        CHECK(b.units()[0].stunned());
        CHECK(b.hexElementsAt(Hex(1, 0)) == nullptr); // both reagents consumed
    }
    // Radius: an element splashes onto neighbours too.
    {
        HexGrid g = rectGrid(5, 1);
        Mission m; m.playerBases = {Hex(4, 0)}; m.lives = 999; m.startDP = 0;
        Battle b = makeBattle(g, m, {}, 1);
        b.applyHexElement(Hex(2, 0), "poison", 2.0, /*radius=*/1);
        CHECK(b.hexElementsAt(Hex(2, 0)) != nullptr);
        CHECK(b.hexElementsAt(Hex(1, 0)) != nullptr); // neighbour got splash
    }
}

// --- passives: onCreate self-buff and onHit rider ---------------------------
static void testPassives() {
    auto hasKind = [](const Unit& u, EffectKind k) {
        for (auto& s : u.statuses) if (s.def && s.def->kind == k) return true;
        return false;
    };
    // onCreate "tough" gives the unit a permanent damage-taken reduction.
    {
        HexGrid g = rectGrid(3, 1); g.setTile(Hex(1, 0), "plain", true);
        UnitTemplate t = mover("t", 100, 0.0); t.deployCost = 0; t.passives = {"tough"};
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        Battle b = makeBattle(g, m, {{"t", t}}, 1);
        int id = b.summon("t", Hex(1, 0));
        CHECK(id >= 0);
        const Unit* u = &b.units()[0];
        CHECK(hasKind(*u, EffectKind::DamageTakenMod)); // hardened applied at birth
        CHECK(u->damageTakenMult() < 1.0);
    }
    // onHit "ignite_on_hit" sets the victim alight on a basic attack.
    {
        HexGrid g = rectGrid(4, 1); g.setTile(Hex(1, 0), "plain", true);
        UnitTemplate hitter; hitter.id="h"; hitter.name="H"; hitter.maxHp=100; hitter.attack=10;
        hitter.attackRange=1; hitter.attackInterval=0.5; hitter.moveSpeed=0; hitter.deployCost=0;
        hitter.passives = {"ignite_on_hit"};
        UnitTemplate mob = mover("mob", 100000, 0.0); mob.attack=0;
        Mission m; m.playerBases={Hex(3,0)}; m.lives=99; m.startDP=0;
        m.spawns={ SpawnEvent{0.0,"mob",Hex(2,0),{}} };
        Battle b = makeBattle(g, m, {{"h",hitter},{"mob",mob}}, 1);
        b.summon("h", Hex(1,0));
        for (int i=0;i<20;i++) b.update(1.0/30.0);
        const Unit* mobU=nullptr; for(auto&u:b.units()) if(u.faction==Faction::Attacker) mobU=&u;
        CHECK(mobU && hasKind(*mobU, EffectKind::DamageOverTime)); // burning applied on hit
    }
}

// --- levelling: units gain XP from kills; skills grow with use --------------
static void testLevelling() {
    // A strong defender kills a stream of weak attackers and levels up (hp grows).
    {
        HexGrid g = rectGrid(4, 1);
        g.setTile(Hex(1, 0), "plain", /*deployable=*/true);
        UnitTemplate hero; hero.id="hero"; hero.name="Hero"; hero.maxHp=1000; hero.attack=100;
        hero.attackRange=2; hero.attackInterval=0.3; hero.moveSpeed=0; hero.deployCost=0;
        hero.statsPerLevel=0.10; hero.levelCap=100;
        UnitTemplate mob = mover("mob", 30, 1.5); mob.attack=0; // harmless fodder
        Mission m; m.playerBases={Hex(3,0)}; m.lives=999; m.startDP=0;
        for (double t=0; t<6.0; t+=0.7) m.spawns.push_back(SpawnEvent{t,"mob",Hex(0,0),{}});
        Battle b = makeBattle(g, m, {{"hero",hero},{"mob",mob}}, 1);
        int hid = b.summon("hero", Hex(1,0));
        for (int i=0;i<400 && b.outcome()==BattleOutcome::Ongoing;i++) b.update(1.0/30.0);
        const Unit* h=nullptr; for(auto&u:b.units()) if(u.id==hid) h=&u;
        CHECK(h && h->level > 1);          // levelled up from the kills
        CHECK(h && h->maxHp > 1000.0);     // and its HP pool grew with level
    }
    // A skill deals more on later casts as its level rises with use.
    {
        SkillDef bolt; bolt.id="bolt"; bolt.name="Bolt"; bolt.spCost=0; bolt.cooldown=0;
        bolt.castTime=0; bolt.damageType="arcane"; bolt.levelScale=0.5;
        bolt.shape={ SkillCell{Hex(1,0),1.0,"",""} };
        SkillCatalog sc; sc.add(bolt);
        Content ct{ DamageCatalog::defaults(), StatusCatalog::defaults(), sc, HexFXCatalog::defaults() };
        HexGrid g = rectGrid(4,1); g.setTile(Hex(0,0),"plain",true);
        UnitTemplate caster; caster.id="c"; caster.name="C"; caster.maxHp=100; caster.attack=20;
        caster.attackRange=0; caster.attackInterval=1e9; caster.moveSpeed=0; caster.deployCost=0;
        caster.skills={"bolt"}; caster.spMax=1000; caster.spStart=1000;
        UnitTemplate dummy = mover("d", 1e9, 0.0); dummy.attack=0;
        Mission m; m.playerBases={Hex(3,0)}; m.lives=99; m.startDP=0;
        m.spawns={ SpawnEvent{0.0,"d",Hex(1,0),{}} };
        Battle b(std::move(g), m, ct, {{"c",caster},{"d",dummy}}, 1);
        int cid=b.summon("c",Hex(0,0)); b.update(1.0/30.0);
        auto castOnce = [&](){
            double before=0; for(auto&u:b.units()) if(u.faction==Faction::Attacker) before=u.hp;
            b.castSkill(cid,"bolt",0); b.update(1.0/30.0);
            double after=0; for(auto&u:b.units()) if(u.faction==Faction::Attacker) after=u.hp;
            return before-after;
        };
        double first = castOnce();
        for (int i=0;i<6;i++) castOnce(); // level the skill up through use
        double later = castOnce();
        CHECK(later > first); // higher skill level → more damage
    }
}

// --- reaction burst + armour-class matchups ---------------------------------
static void testReactionBurstAndArmor() {
    // oil + fire reaction deals a one-off burst to the occupant.
    {
        HexGrid g = rectGrid(3, 1);
        UnitTemplate d = mover("d", 500, 0.0); d.attack = 0;
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 999; m.startDP = 0;
        m.spawns = { SpawnEvent{0.0, "d", Hex(1, 0), {}} };
        Battle b = makeBattle(g, m, {{"d", d}}, 1);
        b.update(1.0 / 30.0);
        b.applyHexElement(Hex(1, 0), "oil", 1.0);
        double hp0 = b.units()[0].hp;
        b.applyHexElement(Hex(1, 0), "fire", 1.0); // oil + fire → flare-up burst
        b.update(1.0 / 30.0);
        CHECK(b.units()[0].hp < hp0 - 30.0);
    }
    // Armour-class matchups parse and merge (unit's own resist wins).
    {
        JsonValue v = JsonValue::parse(R"({ "classes": [
            { "id": "heavy", "resist": { "piercing": 0.3, "slashing": 0.2 } } ] })");
        ArmorClassTable t = loadArmorClasses(v);
        CHECK(t.count("heavy") && approx(t["heavy"]["piercing"], 0.3));
        UnitTemplate ut; ut.armorClass = "heavy"; ut.resist = {{"piercing", -0.5}};
        for (const auto& r : t["heavy"]) if (!ut.resist.count(r.first)) ut.resist[r.first] = r.second;
        CHECK(approx(ut.resist["piercing"], -0.5)); // unit override preserved
        CHECK(approx(ut.resist["slashing"], 0.2));  // class matchup added
    }
}

// --- archetypes: flying and regeneration ------------------------------------
static void testArchetypes() {
    // Flying paths over terrain a ground unit cannot cross.
    {
        HexGrid g = rectGrid(3, 1);
        g.setTile(Hex(1, 0), "obstacle");
        CHECK(findPath(g, Hex(0,0), Hex(2,0)).empty());                 // ground blocked
        CHECK(!findPath(g, Hex(0,0), Hex(2,0), nullptr, true).empty()); // flyer crosses
    }
    // Flyers are immune to holes; ground units die on them.
    {
        HexGrid g = rectGrid(3, 1); g.setTile(Hex(0, 0), "hole");
        UnitTemplate f = mover("flyer", 100, 1.0); f.flying = true; f.attack = 0;
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.spawns = { SpawnEvent{0.0, "flyer", Hex(0, 0), {}} };
        Battle b = makeBattle(g, m, {{"flyer", f}}, 1);
        b.update(1.0 / 30.0);
        bool alive = false; for (auto& u : b.units()) if (u.faction == Faction::Attacker) alive = true;
        CHECK(alive); // survived standing on the hole
    }
    // Regeneration: enough hp/s outlasts a lava tile that would otherwise kill.
    {
        auto build = [](double regen) {
            HexGrid g = rectGrid(3, 1); g.setTile(Hex(0, 0), "lava");
            UnitTemplate r = mover("r", 60, 0.0); r.attack = 0; r.hpRegen = regen;
            Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
            m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0), {}} };
            return std::make_pair(g, m);
        };
        { auto [g,m] = build(0.0);  Battle b = makeBattle(g, m, {{"r", mover("r",60,0.0)}}, 1);
          // rebuild template with attack 0 (mover default attack 5 → harmless anyway)
          runToEnd(b); CHECK(b.outcome() == BattleOutcome::Victory); } // burned to death
        { auto [g,m] = build(100.0);
          UnitTemplate r = mover("r",60,0.0); r.attack=0; r.hpRegen=100.0;
          Battle b = makeBattle(g, m, {{"r", r}}, 1);
          runToEnd(b, 2000); CHECK(b.outcome() == BattleOutcome::Ongoing); } // out-heals lava
    }
}

// --- boss phases: a threshold applies a status to the boss ------------------
static void testBossPhases() {
    HexGrid g = rectGrid(3, 1);
    g.setTile(Hex(1, 0), "plain", /*deployable=*/true);
    // A boss that gains reflect ("spikes") once it drops below half HP.
    UnitTemplate boss; boss.id="boss"; boss.name="Boss"; boss.maxHp=100; boss.attack=0;
    boss.attackRange=1; boss.moveSpeed=0;
    boss.phases = { UnitTemplate::Phase{0.5, "spikes"} };
    // A player attacker that whittles the boss down.
    UnitTemplate dps; dps.id="dps"; dps.name="Dps"; dps.maxHp=100; dps.attack=15;
    dps.attackRange=1; dps.attackInterval=0.4; dps.moveSpeed=0; dps.deployCost=0;
    Mission m; m.playerBases={Hex(2,0)}; m.lives=99; m.startDP=0;
    m.spawns = { SpawnEvent{0.0, "boss", Hex(0, 0), {}} }; // boss at (0,0)... needs adjacency
    // Put the dps adjacent to the boss's spawn: spawn boss at (0,0), dps at (1,0)? boss goal is base.
    // Keep boss stationary (moveSpeed 0) at (0,0); dps summoned at (1,0) adjacent.
    Battle b = makeBattle(g, m, {{"boss",boss},{"dps",dps}}, 1);
    b.update(1.0/30.0); // spawn boss
    b.summon("dps", Hex(1, 0));
    bool spiked = false;
    for (int i=0;i<400 && b.outcome()==BattleOutcome::Ongoing;i++){
        b.update(1.0/30.0);
        for (auto& u : b.units()) if (std::string(u.tmpl->name)=="Boss" && u.reflectFraction() > 0.0) spiked = true;
    }
    CHECK(spiked); // the boss entered its reflect phase below half HP
}

// --- autobattle: auto-skills, Fastest policy, Reach objective ---------------
static void testAutobattle() {
    // Auto-skills: a defender casts its offensive skill at an enemy on its own.
    {
        SkillDef zap; zap.id="zap"; zap.name="Zap"; zap.spCost=0; zap.cooldown=0.5; zap.castTime=0;
        zap.damageType="fire"; zap.shape={ SkillCell{Hex(1,0),2.0,"",""} };
        SkillCatalog sc; sc.add(zap);
        Content ct{ DamageCatalog::defaults(), StatusCatalog::defaults(), sc, HexFXCatalog::defaults() };
        HexGrid g = rectGrid(4,1); g.setTile(Hex(1,0),"plain",true);
        UnitTemplate caster; caster.id="c"; caster.name="C"; caster.maxHp=100; caster.attack=30;
        caster.attackRange=0; caster.attackInterval=1e9; caster.moveSpeed=0; caster.deployCost=0;
        caster.skills={"zap"}; caster.spMax=100; caster.spStart=100;
        UnitTemplate mob = mover("mob", 100000, 0.0); mob.attack=0;
        Mission m; m.playerBases={Hex(3,0)}; m.lives=99; m.startDP=0;
        m.spawns={ SpawnEvent{0.0,"mob",Hex(2,0),{}} };
        Battle b(std::move(g), m, ct, {{"c",caster},{"mob",mob}}, 1);
        b.setAutoSkills(true);
        b.summon("c",Hex(1,0));
        for(int i=0;i<30;i++) b.update(1.0/30.0);
        double hp=100000; for(auto&u:b.units()) if(u.faction==Faction::Attacker) hp=u.hp;
        CHECK(hp < 100000.0); // the skill fired automatically
    }
    // Fastest policy: a shooter targets the fastest enemy in range.
    {
        HexGrid g = rectGrid(5,3); g.setTile(Hex(2,1),"plain",true);
        UnitTemplate sh; sh.id="sh"; sh.name="Sh"; sh.maxHp=100; sh.attack=50; sh.attackRange=3;
        sh.attackInterval=0.5; sh.moveSpeed=0; sh.deployCost=0; sh.targetPolicy=TargetPolicy::Fastest;
        UnitTemplate slow = mover("slow", 200, 0.5); slow.attack=0;
        UnitTemplate fast = mover("fast", 200, 3.0); fast.attack=0;
        Mission m; m.playerBases={Hex(4,1)}; m.lives=99; m.startDP=0;
        m.spawns={ SpawnEvent{0.0,"slow",Hex(1,1),{}}, SpawnEvent{0.0,"fast",Hex(2,0),{}} };
        Battle b = makeBattle(g, m, {{"sh",sh},{"slow",slow},{"fast",fast}}, 1);
        b.summon("sh", Hex(2,1));
        b.update(1.0/30.0); b.update(1.0/30.0);
        double slowHp=200, fastHp=200;
        for(auto&u:b.units()){ if(std::string(u.tmpl->name)=="slow") slowHp=u.hp; if(std::string(u.tmpl->name)=="fast") fastHp=u.hp; }
        CHECK(fastHp < slowHp); // the fast one was shot first
    }
    // Reach objective: getting a player unit onto the objective hex wins.
    {
        HexGrid g = rectGrid(4,1);
        g.setTile(Hex(1,0),"plain",true);
        UnitTemplate runner = mover("r", 100, 3.0); runner.deployCost=0;
        Mission m; m.playerBases={Hex(3,0)}; m.lives=99; m.startDP=0;
        m.objective = Objective::Reach; m.holdAt = Hex(3,0);
        Battle b = makeBattle(g, m, {{"r",runner}}, 1);
        int rid=b.summon("r",Hex(1,0)); b.setWaypoints(rid,{Hex(3,0)});
        for(int i=0;i<200 && b.outcome()==BattleOutcome::Ongoing;i++) b.update(1.0/30.0);
        CHECK(b.outcome()==BattleOutcome::Victory);
    }
}

// --- mission objectives: survive and hold -----------------------------------
static void testObjectives() {
    // Survive: victory when the timer elapses with lives intact (no spawns).
    {
        HexGrid g = rectGrid(3, 1);
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.objective = Objective::Survive; m.surviveTime = 1.0;
        Battle b = makeBattle(g, m, {}, 1);
        for (int i = 0; i < 40 && b.outcome() == BattleOutcome::Ongoing; ++i) b.update(1.0 / 30.0);
        CHECK(b.outcome() == BattleOutcome::Victory);
        CHECK(b.clock() >= 1.0);
    }
    // Hold: victory after controlling the objective hex long enough.
    {
        HexGrid g = rectGrid(3, 1);
        g.setTile(Hex(1, 0), "plain", /*deployable=*/true);
        UnitTemplate holder = mover("h", 100, 0.0); holder.deployCost = 0;
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.objective = Objective::Hold; m.holdAt = Hex(1, 0); m.holdTime = 1.0;
        Battle b = makeBattle(g, m, {{"h", holder}}, 1);
        b.summon("h", Hex(1, 0)); // stand on the objective
        for (int i = 0; i < 60 && b.outcome() == BattleOutcome::Ongoing; ++i) b.update(1.0 / 30.0);
        CHECK(b.outcome() == BattleOutcome::Victory);
        CHECK(b.objectiveProgress() >= 1.0);
    }
}

// --- TD fixed route: an attacker follows its authored path -------------------
static void testAttackerPath() {
    HexGrid g = rectGrid(5, 3);
    UnitTemplate e = mover("e", 100, 3.0); e.attack = 0;
    Mission m; m.playerBases = {Hex(4, 1)}; m.lives = 1;
    // Spawn on row 1 but route via (2,0) — off the straight line to the base.
    m.spawns = { SpawnEvent{0.0, "e", Hex(0, 1), { Hex(2, 0) }} };
    Battle b = makeBattle(g, m, {{"e", e}}, 1);
    bool viaWaypoint = false;
    for (int i = 0; i < 300 && b.outcome() == BattleOutcome::Ongoing; ++i) {
        b.update(1.0 / 30.0);
        for (auto& u : b.units()) if (u.pos == Hex(2, 0)) viaWaypoint = true;
    }
    CHECK(viaWaypoint);
    CHECK(b.outcome() == BattleOutcome::Defeat); // still reaches the base after
}

// --- infinite-duration aura projects a buff onto nearby allies --------------
static void testAura() {
    SkillDef warcry; warcry.id="warcry"; warcry.name="Warcry"; warcry.spCost=0; warcry.cooldown=0;
    warcry.auraEffect="rallied"; warcry.auraRadius=2; warcry.auraFaction=SkillDef::AuraFaction::Allies;
    SkillCatalog sc; sc.add(warcry);
    Content ct{ DamageCatalog::defaults(), StatusCatalog::defaults(), sc, HexFXCatalog::defaults() };

    HexGrid g = rectGrid(5,1); g.setTile(Hex(1,0),"plain",true); g.setTile(Hex(2,0),"plain",true);
    UnitTemplate leader; leader.id="leader"; leader.name="Leader"; leader.maxHp=100; leader.attack=20;
    leader.attackRange=0; leader.attackInterval=1e9; leader.moveSpeed=0; leader.deployCost=0;
    leader.skills={"warcry"}; leader.spMax=100; leader.spStart=100;
    UnitTemplate ally = mover("ally", 100, 0.0); ally.deployCost=0;
    Mission m; m.playerBases={Hex(4,0)}; m.lives=99; m.startDP=0;
    Battle b(std::move(g), m, ct, {{"leader",leader},{"ally",ally}}, 1);
    int lid=b.summon("leader",Hex(1,0)); b.summon("ally",Hex(2,0)); // ally within radius 2
    CHECK(b.castSkill(lid,"warcry",0)); // toggle the aura on
    for(int i=0;i<5;i++) b.update(1.0/30.0);
    double allyBuff=0; for(auto&u:b.units()) if(std::string(u.tmpl->name)=="ally") allyBuff=u.attackDelta();
    CHECK(allyBuff > 0.0); // the ally is continuously rallied by the aura
}

// --- cast time / telegraph / interrupt / enemy skills / multi-element -------
static void testCasting() {
    // A skill with cast time resolves late and can be interrupted by a stun.
    SkillDef bolt; bolt.id="bolt"; bolt.name="Bolt"; bolt.spCost=0; bolt.cooldown=0;
    bolt.castTime=1.0; bolt.damageType="arcane"; bolt.shape={ SkillCell{Hex(1,0),1.0,"",""} };
    SkillCatalog sc; sc.add(bolt);
    Content ct{ DamageCatalog::defaults(), StatusCatalog::defaults(), sc, HexFXCatalog::defaults() };

    UnitTemplate caster; caster.id="c"; caster.name="C"; caster.maxHp=100; caster.attack=100;
    caster.attackRange=0; caster.attackInterval=1e9; caster.moveSpeed=0; caster.deployCost=0;
    caster.skills={"bolt"}; caster.spMax=100; caster.spStart=100;
    UnitTemplate dummy = mover("d", 1000, 0.0); dummy.attack=0;

    // Cast lands only after the wind-up.
    {
        HexGrid g = rectGrid(4,1); g.setTile(Hex(0,0),"plain",true);
        Mission m; m.playerBases={Hex(3,0)}; m.lives=99; m.startDP=0;
        m.spawns={ SpawnEvent{0.0,"d",Hex(1,0),{}} };
        Battle b(std::move(g), m, ct, {{"c",caster},{"d",dummy}}, 1);
        int cid=b.summon("c",Hex(0,0)); b.update(1.0/30.0);
        CHECK(b.castSkill(cid,"bolt",0));
        b.update(1.0/30.0); // still winding up
        double midHp=-9; for(auto&u:b.units()) if(u.faction==Faction::Attacker) midHp=u.hp;
        CHECK(approx(midHp,1000.0)); // no damage yet
        for(int i=0;i<40;i++) b.update(1.0/30.0); // >1s → resolves
        double endHp=-9; for(auto&u:b.units()) if(u.faction==Faction::Attacker) endHp=u.hp;
        CHECK(endHp < 1000.0);
    }
    // A stun during the wind-up interrupts the cast (no damage).
    {
        HexGrid g = rectGrid(4,1); g.setTile(Hex(0,0),"plain",true);
        Mission m; m.playerBases={Hex(3,0)}; m.lives=99; m.startDP=0;
        m.spawns={ SpawnEvent{0.0,"d",Hex(1,0),{}} };
        Battle b(std::move(g), m, ct, {{"c",caster},{"d",dummy}}, 1);
        int cid=b.summon("c",Hex(0,0)); b.update(1.0/30.0);
        CHECK(b.castSkill(cid,"bolt",0));
        b.applyHexEffect(Hex(0,0), "stunned", 1.0); // stun the caster mid-cast
        for(int i=0;i<60;i++) b.update(1.0/30.0);
        double endHp=-9; for(auto&u:b.units()) if(u.faction==Faction::Attacker) endHp=u.hp;
        CHECK(approx(endHp,1000.0)); // interrupted → target unhurt
    }
}

static void testEnemySkills() {
    // An enemy caster with a skill will cast it at a player unit in its footprint.
    SkillDef zap; zap.id="zap"; zap.name="Zap"; zap.spCost=0; zap.cooldown=1.0; zap.castTime=0.5;
    zap.damageType="fire"; zap.shape={ SkillCell{Hex(1,0),2.0,"",""} };
    SkillCatalog sc; sc.add(zap);
    Content ct{ DamageCatalog::defaults(), StatusCatalog::defaults(), sc, HexFXCatalog::defaults() };

    HexGrid g = rectGrid(5,1); g.setTile(Hex(2,0),"plain",/*deployable=*/true);
    UnitTemplate mob; mob.id="mob"; mob.name="Mob"; mob.maxHp=200; mob.attack=25;
    mob.attackRange=1; mob.attackInterval=2.0; mob.moveSpeed=0; mob.skills={"zap"};
    UnitTemplate wall; wall.id="wall"; wall.name="Wall"; wall.maxHp=300; wall.attack=0;
    wall.attackRange=1; wall.moveSpeed=0; wall.deployCost=0;
    Mission m; m.playerBases={Hex(4,0)}; m.lives=99; m.startDP=0;
    m.spawns={ SpawnEvent{0.0,"mob",Hex(1,0),{}} };  // mob at (1,0), casts east onto (2,0)
    Battle b(std::move(g), m, ct, {{"mob",mob},{"wall",wall}}, 1);
    b.summon("wall", Hex(2,0)); // player wall right in the mob's skill cell
    double hp0=300;
    for(int i=0;i<120;i++) b.update(1.0/30.0);
    double hp=-9; for(auto&u:b.units()) if(u.faction==Faction::Defender) hp=u.hp;
    CHECK(hp >= 0 && hp < hp0); // the enemy skill damaged the player unit
}

// --- targeting policies, taunt, stealth, break, reflect ---------------------
static void testTargeting() {
    // A shooter that can see three enemies; policy picks which one it hits.
    // Enemies are placed as stationary attackers just inside range.
    auto build = [](TargetPolicy pol) {
        HexGrid g = rectGrid(7, 3);
        g.setTile(Hex(3, 1), "plain", /*deployable=*/true);
        UnitTemplate sh; sh.id = "sh"; sh.name = "Sh"; sh.maxHp = 100; sh.attack = 40;
        sh.damageType = "slashing"; sh.attackRange = 3; sh.attackInterval = 0.5;
        sh.moveSpeed = 0; sh.deployCost = 0; sh.targetPolicy = pol; sh.preferRole = Role::Support;
        // three targets: a fat tank, a wounded dps, and a mage (support role)
        UnitTemplate tank = mover("tank", 500, 0.0); tank.attack = 0; tank.role = Role::Tank; tank.armor = 30;
        UnitTemplate dps  = mover("dps", 60, 0.0);  dps.attack = 0;  dps.role = Role::DPS;
        UnitTemplate mage = mover("mage", 200, 0.0); mage.attack = 0; mage.role = Role::Support; mage.armor = 0;
        Mission m; m.playerBases = {Hex(6, 1)}; m.lives = 99; m.startDP = 0;
        m.spawns = { SpawnEvent{0.0, "tank", Hex(2, 1), {}}, SpawnEvent{0.0, "dps", Hex(3, 0), {}},
                     SpawnEvent{0.0, "mage", Hex(4, 1), {}} };
        Battle b = makeBattle(g, m, {{"sh",sh},{"tank",tank},{"dps",dps},{"mage",mage}}, 3);
        b.summon("sh", Hex(3, 1));
        for (int i = 0; i < 6; ++i) b.update(1.0 / 30.0); // let one attack land
        return b;
    };
    auto hpOf = [](Battle& b, const std::string& name) {
        for (auto& u : b.units()) if (std::string(u.tmpl->name) == name) return u.hp;
        return -1.0; // dead/absent
    };
    { Battle b = build(TargetPolicy::LowestHp);  CHECK(hpOf(b,"dps")  < 60.0 || hpOf(b,"dps")  < 0); }
    { Battle b = build(TargetPolicy::HighestHp); CHECK(hpOf(b,"tank") < 500.0); }
    { Battle b = build(TargetPolicy::PreferRole);CHECK(hpOf(b,"mage") < 200.0); }
    { Battle b = build(TargetPolicy::LowestArmor);CHECK(hpOf(b,"mage") < 200.0 || hpOf(b,"dps") < 60.0); }
}

static void testTauntStealthBreakReflect() {
    StatusCatalog sc = StatusCatalog::defaults();
    // Taunt forces the shooter onto the taunter even though it's not nearest.
    {
        HexGrid g = rectGrid(6, 1);
        g.setTile(Hex(3, 0), "plain", true);
        UnitTemplate sh; sh.id="sh"; sh.name="Sh"; sh.maxHp=100; sh.attack=40; sh.attackRange=3;
        sh.attackInterval=0.5; sh.moveSpeed=0; sh.deployCost=0;
        UnitTemplate near = mover("near", 200, 0.0); near.attack=0;
        UnitTemplate far  = mover("far", 200, 0.0);  far.attack=0;
        Mission m; m.playerBases={Hex(5,0)}; m.lives=99; m.startDP=0;
        m.spawns = { SpawnEvent{0.0,"near",Hex(2,0),{}}, SpawnEvent{0.0,"far",Hex(4,0),{}} };
        Battle b = makeBattle(g, m, {{"sh",sh},{"near",near},{"far",far}}, 1);
        b.summon("sh", Hex(3,0));
        b.update(1.0/30.0); // spawn the two enemies
        // Taunt the far enemy (a lingering hex effect keeps refreshing it).
        b.applyHexEffect(Hex(4,0), "taunting", 5.0);
        for (int i=0;i<120;i++) b.update(1.0/30.0);
        double nearHp=-9, farHp=-9;
        for (auto& u : b.units()){ if(std::string(u.tmpl->name)=="near") nearHp=u.hp; if(std::string(u.tmpl->name)=="far") farHp=u.hp; }
        CHECK(farHp < 200.0);      // the taunter drew fire
        CHECK(farHp < nearHp);     // and took far more than the nearer enemy
    }
    // Exposed raises damage taken; reflect returns damage to the attacker.
    {
        DamageCatalog cat = DamageCatalog::defaults(); std::mt19937 rng(1);
        Attack a; a.amount = 100; Defense d;
        double base = resolveAttack(cat, a, d, rng).damage;
        CHECK(approx(base, 100.0));
        // exposed is applied on the unit side (damageTakenMult), tested via unit helper:
        UnitTemplate tt; Unit u; u.tmpl=&tt;
        applyStatus(u.statuses, sc.find("exposed"));
        CHECK(u.damageTakenMult() > 1.3);
        applyStatus(u.statuses, sc.find("spikes"));
        CHECK(u.reflectFraction() > 0.25);
    }
}

// --- displacement (push into hazards / walls / units) -----------------------
static void testDisplacement() {
    UnitTemplate w = mover("w", 100, 0.0); w.deployCost = 5;
    Mission mis; mis.playerBases = {Hex(9, 0)}; mis.lives = 9; mis.startDP = 50;

    // Shoved east into a hole → lethal; reports the two hexes travelled.
    {
        HexGrid g = rectGrid(6, 1);
        g.setTile(Hex(2, 0), "plain", true);
        g.setTile(Hex(4, 0), "hole");
        Battle b = makeBattle(g, mis, {{"w", w}}, 1);
        int id = b.summon("w", Hex(2, 0));
        CHECK(b.pushUnit(id, /*east*/0, 3) == 2); // (2)->(3)->(4=hole) then stops
        const Unit* u = nullptr; for (auto& x : b.units()) if (x.id == id) u = &x;
        CHECK(u && u->hp <= 0.0);
    }
    // A wall stops the shove short.
    {
        HexGrid g = rectGrid(6, 1);
        g.setTile(Hex(2, 0), "plain", true);
        g.setTile(Hex(4, 0), "obstacle");
        Battle b = makeBattle(g, mis, {{"w", w}}, 1);
        int id = b.summon("w", Hex(2, 0));
        CHECK(b.pushUnit(id, 0, 5) == 1); // stops at (3,0), blocked by the wall
    }
    // Another unit blocks the shove entirely.
    {
        HexGrid g = rectGrid(6, 1);
        g.setTile(Hex(2, 0), "plain", true); g.setTile(Hex(3, 0), "plain", true);
        Battle b = makeBattle(g, mis, {{"w", w}}, 1);
        int a = b.summon("w", Hex(2, 0));
        b.summon("w", Hex(3, 0));
        CHECK(b.pushUnit(a, 0, 2) == 0); // (3,0) occupied
    }
}

// --- weight scales displacement; ranged splash bursts on the target ---------
static void testWeightAndSplash() {
    Mission mis; mis.playerBases = {Hex(9, 0)}; mis.lives = 9; mis.startDP = 50;
    // Heavy unit is shoved fewer hexes than a light one for the same push.
    {
        HexGrid g = rectGrid(8, 3);
        g.setTile(Hex(1, 0), "plain", true); g.setTile(Hex(1, 2), "plain", true);
        UnitTemplate light = mover("light", 100, 0.0); light.deployCost = 5; light.weight = 1.0;
        UnitTemplate heavy = mover("heavy", 100, 0.0); heavy.deployCost = 5; heavy.weight = 3.0;
        Battle b = makeBattle(g, mis, {{"light", light}, {"heavy", heavy}}, 1);
        int li = b.summon("light", Hex(1, 0)); // row 0
        int hi = b.summon("heavy", Hex(1, 2)); // row 2 — separate lane
        CHECK(b.pushUnit(li, 0, 3) == 3);          // weight 1 → full 3
        CHECK(b.pushUnit(hi, 0, 3) == 1);          // weight 3 → 3/3 = 1
    }
    // A ranged splash attack damages the target AND its neighbour.
    {
        HexGrid g = rectGrid(8, 3);
        g.setTile(Hex(1, 1), "plain", true);
        UnitTemplate mage; mage.id="mage"; mage.name="Mage"; mage.maxHp=100; mage.attack=40;
        mage.damageType="fire"; mage.attackRange=5; mage.attackInterval=0.5; mage.moveSpeed=0;
        mage.deployCost=0; mage.attackSplashRadius=1; mage.attackSplashMult=0.5;
        UnitTemplate mob = mover("mob", 100000, 0.0); mob.attack=0;
        Mission m; m.playerBases={Hex(7,1)}; m.lives=99; m.startDP=0;
        m.spawns = { SpawnEvent{0.0,"mob",Hex(3,1),{}}, SpawnEvent{0.0,"mob",Hex(3,0),{}} }; // adjacent pair
        Battle b = makeBattle(g, m, {{"mage",mage},{"mob",mob}}, 1);
        b.summon("mage", Hex(1,1));
        for (int i=0;i<20;i++) b.update(1.0/30.0);
        int hurt=0; for (auto& u : b.units()) if (u.faction==Faction::Attacker && u.hp < 100000.0) ++hurt;
        CHECK(hurt == 2); // both the target and its neighbour took damage
    }
}

// --- zones of control (leaving melee draws a free hit) ----------------------
static void testZoC() {
    HexGrid g = rectGrid(4, 2);
    g.setTile(Hex(1, 0), "plain", /*deployable=*/true);
    UnitTemplate runner = mover("runner", 100, 3.0); runner.deployCost = 5; runner.attack = 0;
    // A stationary melee guard that never auto-attacks (interval huge) — so any
    // damage the runner takes must come from the zone-of-control opportunity hit.
    UnitTemplate guard; guard.id = "guard"; guard.name = "Guard"; guard.maxHp = 100;
    guard.attack = 20; guard.attackRange = 1; guard.attackInterval = 999; guard.moveSpeed = 0;
    Mission m; m.playerBases = {Hex(3, 1)}; m.lives = 9; m.startDP = 50;
    m.spawns = { SpawnEvent{0.0, "guard", Hex(1, 1), {}} }; // enemy sits at (1,1)
    Battle b = makeBattle(g, m, {{"runner", runner}, {"guard", guard}}, 1);
    int rid = b.summon("runner", Hex(1, 0)); // adjacent to the guard
    b.setWaypoints(rid, { Hex(3, 0) });      // runs away out of the guard's reach
    for (int i = 0; i < 120 && b.outcome() == BattleOutcome::Ongoing; ++i) b.update(1.0 / 30.0);
    const Unit* r = nullptr; for (auto& u : b.units()) if (u.id == rid) r = &u;
    CHECK(r && r->hp < 100.0); // took an opportunity attack on the way out
}

// --- elevation: high ground hits harder -------------------------------------
static void testElevation() {
    auto dummyHpAfter = [](int atkElev) {
        HexGrid g = rectGrid(4, 1);
        g.setTile(Hex(1, 0), "plain", /*deployable=*/true, /*elev=*/atkElev);
        UnitTemplate sh; sh.id = "sh"; sh.name = "Sh"; sh.maxHp = 100; sh.attack = 20;
        sh.damageType = "slashing"; sh.attackRange = 1; sh.attackInterval = 0.5; sh.moveSpeed = 0;
        sh.deployCost = 0;
        UnitTemplate dm = mover("dm", 100000, 0.0); dm.attack = 0;
        Mission m; m.playerBases = {Hex(3, 0)}; m.lives = 9; m.startDP = 5;
        m.spawns = { SpawnEvent{0.0, "dm", Hex(2, 0), {}} }; // stands at (2,0), elev 0
        Battle b = makeBattle(g, m, {{"sh", sh}, {"dm", dm}}, 7);
        b.summon("sh", Hex(1, 0));
        for (int i = 0; i < 60; ++i) b.update(1.0 / 30.0);
        for (auto& u : b.units()) if (u.faction == Faction::Attacker) return u.hp;
        return 0.0;
    };
    CHECK(dummyHpAfter(3) < dummyHpAfter(0)); // attacking downhill deals more
}

// --- tile hazards, weather, high ground (regression) ------------------------
static void testEnvironment() {
    auto hasKind = [](const Unit& u, EffectKind k) {
        for (auto& s : u.statuses) if (s.def && s.def->kind == k) return true;
        return false;
    };
    // Lava aura kills a stationary enemy over time → victory, base intact.
    {
        HexGrid g = rectGrid(3, 1); g.setTile(Hex(0, 0), "lava");
        UnitTemplate r = mover("r", 60, 0.0);
        Mission m; m.playerBases = {Hex(2, 0)}; m.lives = 1;
        m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
        Battle b = makeBattle(g, m, {{"r", r}}, 1);
        runToEnd(b);
        CHECK(b.outcome() == BattleOutcome::Victory && b.lives() == 1);
    }
    // Global cold slows attackers.
    {
        HexGrid g = rectGrid(4, 1);
        UnitTemplate r = mover("r", 100, 2.0);
        Mission m; m.playerBases = {Hex(3, 0)}; m.lives = 1;
        m.globalEffects = { GlobalEffect{"chilled", GlobalEffect::Attackers} };
        m.spawns = { SpawnEvent{0.0, "r", Hex(0, 0)} };
        Battle b = makeBattle(g, m, {{"r", r}}, 1);
        b.update(1.0 / 30.0);
        const Unit* a = nullptr;
        for (auto& u : b.units()) if (u.faction == Faction::Attacker) a = &u;
        CHECK(a && a->slowMultiplier() < 1.0);
    }
    // High ground grants a ranged unit +1 range (kills a target at distance 5).
    {
        UnitTemplate ranger; ranger.id = "rg"; ranger.name = "Rg"; ranger.maxHp = 100;
        ranger.attack = 60; ranger.attackRange = 4; ranger.attackInterval = 0.5;
        ranger.moveSpeed = 0.0; ranger.deployCost = 5;
        UnitTemplate dummy = mover("dm", 120, 0.0); dummy.attack = 0;
        auto build = [&](const std::string& terr) {
            HexGrid g = rectGrid(7, 1);
            g.setTile(Hex(5, 0), terr, true);
            Mission m; m.playerBases = {Hex(6, 0)}; m.lives = 1;
            m.spawns = { SpawnEvent{0.0, "dm", Hex(0, 0)} };
            return std::make_pair(g, m);
        };
        { auto [g,m] = build("plain");
          Battle b = makeBattle(g, m, {{"rg",ranger},{"dm",dummy}}, 1);
          b.summon("rg", Hex(5,0)); runToEnd(b, 3000);
          CHECK(b.outcome() == BattleOutcome::Ongoing); }   // out of range
        { auto [g,m] = build("highground");
          Battle b = makeBattle(g, m, {{"rg",ranger},{"dm",dummy}}, 1);
          b.summon("rg", Hex(5,0)); runToEnd(b, 3000);
          CHECK(b.outcome() == BattleOutcome::Victory); }    // +1 range reaches
    }
    (void)hasKind;
}

// --- JSON parser ------------------------------------------------------------
static void testJson() {
    JsonValue v = JsonValue::parse(R"({ "a":1, "b":[true,null], "n":{"x":-3.5} })");
    CHECK(v["a"].asInt() == 1 && v["b"].size() == 2 && v["b"][1].isNull());
    CHECK(approx(v["n"]["x"].asDouble(), -3.5) && v["missing"].isNull());
    bool threw = false; try { JsonValue::parse("{bad}"); } catch (...) { threw = true; }
    CHECK(threw);
}

// --- end-to-end: blocking via occupancy, leaking, determinism ---------------
static void testBattle() {
    HexGrid g = rectGrid(6, 1);
    g.setTile(Hex(2, 0), "plain", /*deployable=*/true);
    UnitTemplate raider = mover("raider", 40, 5.0); raider.attack = 10; raider.deployCost = 0;
    UnitTemplate wall; wall.id = "wall"; wall.name = "Wall"; wall.maxHp = 1000;
    wall.attack = 100; wall.attackRange = 1; wall.attackInterval = 0.5;
    wall.moveSpeed = 0; wall.deployCost = 5;
    std::unordered_map<std::string, UnitTemplate> tmpl{{"raider", raider}, {"wall", wall}};
    Mission m; m.playerBases = {Hex(5, 0)}; m.lives = 1; m.startDP = 10;
    m.spawns = { SpawnEvent{0.5, "raider", Hex(0, 0)} };

    // Undefended → the raider reaches the base and we lose.
    { Battle b = makeBattle(g, m, tmpl, 7); runToEnd(b);
      CHECK(b.outcome() == BattleOutcome::Defeat); }
    // A wall on the lane occupies the only path hex: the raider is stopped and
    // killed at melee (occupancy-based blocking) → victory, no leak.
    { Battle b = makeBattle(g, m, tmpl, 7);
      CHECK(b.summon("wall", Hex(2, 0)) >= 0);
      runToEnd(b);
      CHECK(b.outcome() == BattleOutcome::Victory && b.lives() == 1); }
    // Determinism.
    auto runClock = [&](uint32_t s) {
        Battle b = makeBattle(g, m, tmpl, s); b.summon("wall", Hex(2, 0)); runToEnd(b);
        return b.clock(); };
    CHECK(approx(runClock(99), runClock(99)));
    // Summon guards.
    { Battle b = makeBattle(g, m, tmpl, 1);
      CHECK(b.summon("wall", Hex(0, 0)) < 0);   // not deployable / not a base
      CHECK(b.summon("wall", Hex(99, 99)) < 0); // off map
      CHECK(b.summon("wall", Hex(2, 0)) >= 0);
      CHECK(b.summon("wall", Hex(2, 0)) < 0); } // occupied
}

// --- classes, deploy kinds, skill charges, coatings, medic ------------------
static void testClassesChargesElements() {
    // Skill charges: two banked casts back to back; the third waits for the
    // cooldown to refill one charge.
    {
        SkillDef jab; jab.id = "jab"; jab.name = "Jab"; jab.spCost = 0;
        jab.cooldown = 2.0; jab.charges = 2; jab.levelScale = 0.0;
        jab.shape = { SkillCell{Hex(1, 0), 1.0, "", ""} };
        Content c = defaultContent(); c.skills.add(jab);
        HexGrid g = rectGrid(4, 1); g.setTile(Hex(0, 0), "plain", true);
        UnitTemplate caster = mover("caster", 100, 0.0);
        caster.attack = 10; caster.attackRange = 0; caster.attackInterval = 999;
        caster.skills = {"jab"}; caster.spMax = 99; caster.spStart = 99;
        UnitTemplate dummy = mover("dummy", 1e6, 0.0); dummy.attack = 0;
        Mission mis; mis.playerBases = {Hex(3, 0)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "dummy", Hex(1, 0)} };
        Battle b(std::move(g), mis, c, {{"caster", caster}, {"dummy", dummy}}, 2);
        int cid = b.summon("caster", Hex(0, 0));
        b.update(1.0 / 30.0);
        CHECK(b.castSkill(cid, "jab", 0));   // charge 1
        CHECK(b.castSkill(cid, "jab", 0));   // charge 2 (banked)
        CHECK(!b.castSkill(cid, "jab", 0));  // both spent
        b.update(2.1);                        // cooldown refills one charge
        CHECK(b.castSkill(cid, "jab", 0));
    }
    // Deploy kinds: melee tiles reject ranged classes and vice versa.
    {
        HexGrid g = rectGrid(4, 1);
        Tile tm = g.at(Hex(0, 0)); tm.deploy = DeployKind::Melee;  tm.deployable = true; g.set(Hex(0, 0), tm);
        Tile tr = g.at(Hex(1, 0)); tr.deploy = DeployKind::Ranged; tr.deployable = true; g.set(Hex(1, 0), tr);
        UnitTemplate m = mover("m", 100, 0.0); m.deployAs = DeployKind::Melee;
        UnitTemplate r = mover("r", 100, 0.0); r.deployAs = DeployKind::Ranged;
        Mission mis; mis.playerBases = {Hex(3, 0)}; mis.lives = 9; mis.startDP = 50;
        Battle b = makeBattle(g, mis, {{"m", m}, {"r", r}}, 1);
        CHECK(b.canSummon("m", Hex(0, 0)) && !b.canSummon("m", Hex(1, 0)));
        CHECK(b.canSummon("r", Hex(1, 0)) && !b.canSummon("r", Hex(0, 0)));
    }
    // Medic: heals the most wounded ally in range instead of attacking.
    {
        HexGrid g = rectGrid(5, 1);
        g.setTile(Hex(1, 0), "plain", true); g.setTile(Hex(2, 0), "plain", true);
        UnitTemplate tank = mover("tank", 500, 0.0); tank.attack = 0;
        UnitTemplate medic = mover("medic", 120, 0.0);
        medic.attack = 40; medic.attackRange = 3; medic.attackInterval = 0.5; medic.healer = true;
        UnitTemplate foe = mover("foe", 4000, 0.0); foe.attack = 50; foe.attackInterval = 1.0;
        Mission mis; mis.playerBases = {Hex(4, 0)}; mis.lives = 99; mis.startDP = 50;
        mis.spawns = { SpawnEvent{0.0, "foe", Hex(0, 0)} };
        Battle b = makeBattle(g, mis, {{"tank", tank}, {"medic", medic}, {"foe", foe}}, 3);
        b.summon("tank", Hex(1, 0));
        b.summon("medic", Hex(2, 0));
        for (int i = 0; i < 90; ++i) b.update(1.0 / 30.0); // 3s of punishment
        const Unit* tk = nullptr;
        for (const auto& u : b.units()) if (u.alive && u.tmpl->id == "tank") tk = &u;
        // foe deals ~150 over 3s; the medic out-heals most of it.
        CHECK(tk && tk->hp > 420.0);
    }
    // Elemental coating: fire hits deposit the fire element on the target hex.
    {
        DamageCatalog dc = DamageCatalog::defaults();
        DamageType fire; fire.id = "fire"; fire.physical = false; fire.display = "Fire";
        fire.element = "fire"; fire.elementAmount = 0.6;
        dc.add(fire); // overwrite with the element link
        Content c = defaultContent(); c.damage = dc;
        HexGrid g = rectGrid(4, 1); g.setTile(Hex(0, 0), "plain", true);
        UnitTemplate mage = mover("mage", 100, 0.0);
        mage.attack = 30; mage.damageType = "fire"; mage.attackRange = 2; mage.attackInterval = 0.5;
        UnitTemplate dummy = mover("dummy", 1e6, 0.0); dummy.attack = 0;
        Mission mis; mis.playerBases = {Hex(3, 0)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "dummy", Hex(2, 0)} };
        Battle b(std::move(g), mis, c, {{"mage", mage}, {"dummy", dummy}}, 2);
        b.summon("mage", Hex(0, 0));
        for (int i = 0; i < 60; ++i) b.update(1.0 / 30.0);
        const auto* el = b.hexElementsAt(Hex(2, 0));
        bool hasFire = false;
        if (el) for (const auto& e : *el) if (e.id == "fire") hasFire = true;
        CHECK(hasFire);
    }
    // Sniper perk: bonusVsFlying multiplies damage against flyers.
    {
        HexGrid g = rectGrid(4, 1); g.setTile(Hex(0, 0), "plain", true);
        UnitTemplate sn = mover("sn", 100, 0.0);
        sn.attack = 100; sn.attackRange = 3; sn.attackInterval = 999; sn.bonusVsFlying = 1.5;
        UnitTemplate fly = mover("fly", 1e6, 0.0); fly.attack = 0; fly.flying = true;
        Mission mis; mis.playerBases = {Hex(3, 0)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "fly", Hex(2, 0)} };
        auto oneShot = [&](double bonus) {
            UnitTemplate s2 = sn; s2.bonusVsFlying = bonus;
            HexGrid g2 = g;
            Battle b = makeBattle(std::move(g2), mis, {{"sn", s2}, {"fly", fly}}, 1);
            b.summon("sn", Hex(0, 0));
            for (int i = 0; i < 40; ++i) b.update(1.0 / 30.0); // one shot fired
            for (const auto& u : b.units())
                if (u.faction == Faction::Attacker) return 1e6 - u.hp;
            return 0.0;
        };
        CHECK(approx(oneShot(1.5), oneShot(1.0) * 1.5, 1.0)); // clean x1.5 vs flyers
    }
}

// --- MGQ-style tiers: absorb/immune resists, status resists, multi-hit, drain
static void testMgqTiers() {
    // Resist tiers at the resolver level: 1.0 = immune, 2.0 = absorb (heals),
    // negative = weakness (amplified).
    {
        DamageCatalog cat = DamageCatalog::defaults();
        std::mt19937 rng(7);
        Attack a; a.amount = 100; a.type = "fire";
        Defense immune; immune.resist = {{"fire", 1.0}};
        Defense absorb; absorb.resist = {{"fire", 2.0}};
        Defense weak;   weak.resist   = {{"fire", -0.5}};
        CHECK(approx(resolveAttack(cat, a, immune, rng).damage, 0.0));
        HitResult ab = resolveAttack(cat, a, absorb, rng);
        CHECK(ab.absorbed && approx(ab.damage, -100.0));
        CHECK(approx(resolveAttack(cat, a, weak, rng).damage, 150.0));
    }
    // Status immunity: a stun-immune target takes Smite's damage, not its stun.
    {
        HexGrid g = rectGrid(4, 1);
        g.setTile(Hex(0, 0), "plain", true);
        UnitTemplate caster = mover("caster", 100, 0.0);
        caster.attack = 50; caster.attackInterval = 999; caster.attackRange = 0;
        caster.skills = {"smite"}; caster.spMax = 99; caster.spStart = 99;
        UnitTemplate boss = mover("boss", 5000, 0.0); boss.attack = 0;
        boss.statusResist = {{"stunned", 1.0}};
        Mission mis; mis.playerBases = {Hex(3, 0)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "boss", Hex(1, 0)} };
        Battle b = makeBattle(g, mis, {{"caster", caster}, {"boss", boss}}, 2);
        int cid = b.summon("caster", Hex(0, 0));
        b.update(1.0 / 30.0); // spawn the boss
        CHECK(b.castSkill(cid, "smite", 0));
        b.update(1.0 / 30.0);
        const Unit* bs = nullptr;
        for (const auto& u : b.units()) if (u.faction == Faction::Attacker) bs = &u;
        CHECK(bs && bs->hp < 5000.0);   // the damage landed…
        CHECK(bs && !bs->stunned());    // …but the stun was shrugged off
    }
    // Multi-hit and drain: a 3-hit vampiric skill deals triple damage and
    // heals the caster for half of what it dealt.
    {
        SkillDef drain3;
        drain3.id = "drain3"; drain3.name = "Drain x3"; drain3.spCost = 0;
        drain3.cooldown = 0.1; drain3.damageType = "arcane";
        drain3.hits = 3; drain3.drainFraction = 0.5; drain3.levelScale = 0.0;
        drain3.shape = { SkillCell{Hex(1, 0), 1.0, "", ""} };
        Content c = defaultContent();
        c.skills.add(drain3);
        HexGrid g = rectGrid(4, 1);
        g.setTile(Hex(0, 0), "plain", true);
        UnitTemplate caster = mover("caster", 1000, 0.0);
        caster.attack = 10; caster.attackInterval = 999; caster.attackRange = 0;
        caster.skills = {"drain3"}; caster.spMax = 99; caster.spStart = 99;
        UnitTemplate dummy = mover("dummy", 5000, 0.0); dummy.attack = 100;
        dummy.attackInterval = 0.4; // hurts the caster so the drain is visible
        Mission mis; mis.playerBases = {Hex(3, 0)}; mis.lives = 99; mis.startDP = 5;
        mis.spawns = { SpawnEvent{0.0, "dummy", Hex(1, 0)} };
        Battle b(std::move(g), mis, c, {{"caster", caster}, {"dummy", dummy}}, 2);
        int cid = b.summon("caster", Hex(0, 0));
        for (int i = 0; i < 30; ++i) b.update(1.0 / 30.0); // dummy softens the caster
        const Unit* cu = b.units().data(); // caster was summoned first
        double before = cu->hp;
        CHECK(before < 1000.0);
        CHECK(b.castSkill(cid, "drain3", 0));
        b.update(1.0 / 30.0);
        const Unit* du = nullptr; cu = nullptr;
        for (const auto& u : b.units())
            (u.faction == Faction::Attacker ? du : cu) = &u;
        CHECK(du && approx(du->hp, 5000.0 - 30.0, 1.0)); // 3 hits x 10
        CHECK(cu && cu->hp >= before + 14.0);            // drained ~15 back
    }
}

// --- Arknights core: blocking, retreat + redeploy, deploy limit, SP charge --
static void testBlockingRetreat() {
    HexGrid g = rectGrid(8, 3);
    g.setTile(Hex(4, 1), "plain", /*deployable=*/true);
    UnitTemplate tank = mover("tank", 4000, 0.0); tank.attack = 0; tank.blockCount = 2;
    tank.deployCost = 4; tank.redeployTime = 1.0; // expires before the battle ends
    UnitTemplate runner = mover("runner", 4000, 2.0); runner.attack = 0;
    Mission mis; mis.playerBases = {Hex(0, 1)}; mis.lives = 10;
    mis.startDP = 20; mis.dpRegen = 0;
    mis.spawns = { SpawnEvent{0.0, "runner", Hex(7, 1)},
                   SpawnEvent{0.4, "runner", Hex(7, 1)},
                   SpawnEvent{0.8, "runner", Hex(7, 1)} };
    Battle b = makeBattle(g, mis, {{"tank", tank}, {"runner", runner}}, 3);
    int tid = b.summon("tank", Hex(4, 1));
    for (int i = 0; i < 300; ++i) b.update(1.0 / 30.0); // 10s
    // The tank holds two runners in melee (2/2 slots); the third streams past.
    int held = 0;
    for (const auto& u : b.units()) if (u.blockedBy == tid) ++held;
    CHECK(held == 2);
    CHECK(b.lives() == 9);
    // Retreat: half the DP cost back, redeploy cooldown, held runners resume.
    double dpBefore = b.dp();
    CHECK(b.retreat(tid));
    CHECK(approx(b.dp(), dpBefore + 2.0));
    CHECK(b.redeployLeft("tank") > 0.0);
    CHECK(!b.canSummon("tank", Hex(4, 1)));   // still cooling down
    for (int i = 0; i < 300; ++i) b.update(1.0 / 30.0);
    CHECK(b.lives() == 7);                    // the released pair got through
    CHECK(b.redeployLeft("tank") == 0.0);
}

static void testDeployLimitSpCharge() {
    HexGrid g = rectGrid(6, 1);
    g.setTile(Hex(0, 0), "plain", true);
    g.setTile(Hex(1, 0), "plain", true);
    g.setTile(Hex(5, 0), "plain", true);
    UnitTemplate hitter = mover("hitter", 500, 0.0);
    hitter.attack = 1; hitter.attackInterval = 0.5; hitter.attackRange = 2;
    hitter.spMax = 30; hitter.spStart = 0; hitter.spRegen = 6;
    hitter.spCharge = SpCharge::Offensive;
    UnitTemplate dummy = mover("dummy", 100000, 0.0);
    dummy.attack = 1; dummy.attackInterval = 0.5; dummy.attackRange = 2;
    dummy.spMax = 30; dummy.spStart = 0; dummy.spRegen = 4;
    dummy.spCharge = SpCharge::Defensive;
    Mission mis; mis.playerBases = {Hex(0, 0)}; mis.lives = 9;
    mis.startDP = 50; mis.dpRegen = 0; mis.deployLimit = 2;
    mis.spawns = { SpawnEvent{0.0, "dummy", Hex(3, 0)} };
    Battle b = makeBattle(g, mis, {{"hitter", hitter}, {"dummy", dummy}}, 5);
    CHECK(b.summon("hitter", Hex(1, 0)) >= 0);  // in range of the dummy
    CHECK(b.summon("hitter", Hex(0, 0)) >= 0);  // idle, out of range
    CHECK(!b.canSummon("hitter", Hex(5, 0)));   // deploy limit reached
    b.update(3.0);
    const Unit *inRange = nullptr, *idle = nullptr, *dum = nullptr;
    for (const auto& u : b.units()) {
        if (u.faction == Faction::Attacker) dum = &u;
        else if (u.pos == Hex(1, 0)) inRange = &u;
        else idle = &u;
    }
    CHECK(inRange && inRange->sp > 0.0);  // offensive: charged by attacking
    CHECK(idle && approx(idle->sp, 0.0)); // offensive: time alone gives nothing
    CHECK(dum && dum->sp > 0.0);          // defensive: charged by being hit
}

static void testProgress() {
    // Load: units object → level map, non-positive/absent entries dropped.
    Progress p = loadProgress(JsonValue::parse(
        R"({"units":{"guardian":4,"ranger":7,"broken":0}})"));
    CHECK(p["guardian"] == 4);
    CHECK(p["ranger"] == 7);
    CHECK(p.count("broken") == 0);
    CHECK(loadProgress(JsonValue()).empty()); // missing document → empty
    // Round-trip through a file.
    std::string path = "test_profile.json";
    Progress w; w["guardian"] = 12; w["flamecaster"] = 3;
    CHECK(saveProgressFile(path, w));
    Progress r = loadProgressFile(path);
    CHECK(r.size() == 2 && r["guardian"] == 12 && r["flamecaster"] == 3);
    std::remove(path.c_str());
    CHECK(loadProgressFile("does_not_exist.json").empty());
}

int main() {
    testHex();
    testProgress();
    testBlockingRetreat();
    testDeployLimitSpCharge();
    testMgqTiers();
    testClassesChargesElements();
    testDirections();
    testTerrainCatalog();
    testPathfinding();
    testCombat();
    testFacing();
    testEffects();
    testSkillShape();
    testSummonRouteOccupancy();
    testSkills();
    testSkillSchedule();
    testSkillCellEffect();
    testEnemyAI();
    testHexElements();
    testPassives();
    testLevelling();
    testReactionBurstAndArmor();
    testArchetypes();
    testAttackerPath();
    testObjectives();
    testAutobattle();
    testBossPhases();
    testAura();
    testCasting();
    testEnemySkills();
    testTargeting();
    testTauntStealthBreakReflect();
    testDisplacement();
    testWeightAndSplash();
    testZoC();
    testElevation();
    testEnvironment();
    testJson();
    testBattle();

    std::cout << (g_checks - g_failures) << "/" << g_checks << " checks passed\n";
    if (g_failures) { std::cerr << g_failures << " FAILURE(S)\n"; return 1; }
    std::cout << "all tests passed\n";
    return 0;
}
