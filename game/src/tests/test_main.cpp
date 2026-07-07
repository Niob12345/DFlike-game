// Headless tests for the simulation core (v0.2): cone weapons + pierce, typed
// damage vs typed shields, turn/action-point layer, and the extended market.
#include <cstdio>
#include <cmath>
#include "../sim/world.hpp"
#include "../sim/loadouts.hpp"
#include "../sim/galaxy.hpp"
#include "../sim/market.hpp"

using namespace sim;

static int g_fail = 0, g_total = 0;
#define CHECK(cond, msg) do { ++g_total; if (!(cond)) { std::printf("  FAIL: %s\n", msg); ++g_fail; } } while (0)

// Fire directions must be clamped into a weapon's mount arc.
static void test_aim_arcs() {
    std::printf("[aim/arcs]\n");
    Ship s; s.heading = 0; s.aimDir = 0; // facing +X
    WeaponInstance front = mount(wpPulseLaser(), Mount::Front);
    WeaponInstance right = mount(wpArcCaster(),  Mount::Right);
    // Aim straight ahead: front fires ahead, right gun clamps to its arc edge.
    CHECK(std::fabs(weaponFireDir(s, front)) < 1e-3f, "front weapon fires along aim when ahead");
    s.aimDir = degToRad(90);
    CHECK(std::fabs(radToDeg(weaponFireDir(s, right)) - 90) < 1e-2f, "right gun fires at target on its side");
    s.aimDir = degToRad(-90); // aim left: right-mounted gun cannot reach, clamps away from target
    CHECK(radToDeg(weaponFireDir(s, right)) > 0, "right gun cannot fire across to the left side");
}

// Beams pierce many targets; kinetic scatter falls off fast after the first.
static void test_cone_pierce() {
    std::printf("[cone/pierce]\n");
    // Beam through a line of two targets.
    {
        World w;
        Ship sh = makePlayerCorvette(1); sh.pos = {0, 0}; sh.heading = 0; sh.aimDir = 0;
        Ship t1; t1.id = 10; t1.faction = Faction::Enemy; t1.pos = {200, 0}; t1.shield.type = ShieldType::None; t1.hull.maxHp = 500; t1.spawn();
        Ship t2; t2.id = 11; t2.faction = Faction::Enemy; t2.pos = {400, 0}; t2.shield.type = ShieldType::None; t2.hull.maxHp = 500; t2.spawn();
        w.ships = {sh, t1, t2};
        WeaponInstance beam = mount(wpBeamLance(), Mount::Front);
        bool fired = fireCone(w, w.ships[0], beam, 0.0f);
        CHECK(fired, "beam should fire when targets are in the cone");
        float d1 = 500 - w.find(10)->hp, d2 = 500 - w.find(11)->hp;
        CHECK(d1 > 0 && d2 > 0, "beam should damage both targets in line (pierce)");
        CHECK(d2 > d1 * 0.6f, "beam retains most damage on the second target");
    }
    // Kinetic scatter: second target takes far less.
    {
        World w;
        Ship sh = makePlayerCorvette(1); sh.pos = {0, 0}; sh.heading = 0; sh.aimDir = 0;
        Ship t1; t1.id = 10; t1.faction = Faction::Enemy; t1.pos = {70, 0}; t1.shield.type = ShieldType::None; t1.hull.maxHp = 500; t1.spawn();
        Ship t2; t2.id = 11; t2.faction = Faction::Enemy; t2.pos = {120, 0}; t2.shield.type = ShieldType::None; t2.hull.maxHp = 500; t2.spawn();
        w.ships = {sh, t1, t2};
        WeaponInstance sg = mount(wpScattergun(), Mount::Front);
        fireCone(w, w.ships[0], sg, 0.0f);
        float d1 = 500 - w.find(10)->hp, d2 = 500 - w.find(11)->hp;
        CHECK(d1 > 0, "scatter should damage the first target");
        CHECK(d2 < d1 * 0.4f, "scatter pierce is low: second target takes much less");
    }
}

// Distance falloff: a target near the muzzle takes more than one far away.
static void test_falloff() {
    std::printf("[falloff]\n");
    auto beamHitAt = [](float dist) {
        World w;
        Ship sh = makePlayerCorvette(1); sh.pos = {0, 0}; sh.heading = 0; sh.aimDir = 0;
        Ship t; t.id = 10; t.faction = Faction::Enemy; t.pos = {dist, 0}; t.shield.type = ShieldType::None; t.hull.maxHp = 1000; t.spawn();
        w.ships = {sh, t};
        WeaponInstance beam = mount(wpBeamLance(), Mount::Front);
        beam.def.dmgMin = beam.def.dmgMax = 40; // fixed damage to isolate falloff
        fireCone(w, w.ships[0], beam, 0.0f);
        return 1000 - w.find(10)->hp;
    };
    CHECK(beamHitAt(50) > beamHitAt(600), "damage should fall off with distance");
}

// Typed shields: an energy barrier drains slowly to energy, fast to kinetic.
static void test_shields() {
    std::printf("[shields]\n");
    auto drop = [](ShieldType st, DamageType dt) {
        Ship s; s.shield.type = st; s.shield.max = 200; s.shield.value = 200; s.hp = 100; s.hull.maxHp = 100; s.alive = true;
        applyDamage(s, 50, dt);
        return 200 - s.shield.value;
    };
    CHECK(drop(ShieldType::EnergyBarrier, DamageType::Energy) < drop(ShieldType::EnergyBarrier, DamageType::Kinetic),
          "energy shield resists energy better than kinetic");
    CHECK(drop(ShieldType::KineticDeflector, DamageType::Kinetic) < drop(ShieldType::KineticDeflector, DamageType::Energy),
          "kinetic shield resists kinetic better than energy");
    CHECK(drop(ShieldType::EnergyBarrier, DamageType::EM) > drop(ShieldType::EnergyBarrier, DamageType::Energy),
          "EM overloads shields (drains fast)");

    // Damage leaks to hull once shield is gone.
    Ship s; s.shield.type = ShieldType::None; s.shield.value = 0; s.hp = 100; s.hull.maxHp = 100; s.alive = true;
    applyDamage(s, 40, DamageType::Kinetic);
    CHECK(std::fabs(s.hp - 60) < 1e-3f, "with no shield, damage hits hull directly");
}

// Weapon timelines: heavy gun overheats; light gun lands more shots.
static void test_heat() {
    std::printf("[heat]\n");
    WeaponInstance heavy = mount(wpBeamLance(), Mount::Front); heavy.initRuntime();
    bool over = false;
    for (int i = 0; i < 600; ++i) { if (heavy.readyToFire()) heavy.onFired(1.0f); heavy.tickThermal(0.01f); if (heavy.overheated) over = true; }
    CHECK(over, "sustained heavy fire overheats");

    WeaponInstance fast = mount(wpAutocannon(), Mount::Front); fast.initRuntime();
    WeaponInstance slow = mount(wpBeamLance(), Mount::Front); slow.initRuntime();
    int fs = 0, ss = 0;
    for (int i = 0; i < 300; ++i) {
        if (fast.readyToFire()) { fast.onFired(1.0f); ++fs; } fast.tickThermal(0.01f);
        if (slow.readyToFire()) { slow.onFired(1.0f); ++ss; } slow.tickThermal(0.01f);
    }
    CHECK(fs > ss, "light fast gun lands more shots than a heavy one");
}

// Turn layer: planning resets AP, adjusting aim spends it, resolve advances time.
static void test_turns() {
    std::printf("[turns/AP]\n");
    World w;
    Ship p = makePlayerCorvette(1); p.pos = {0, 0};
    Ship e = makeVeraiWasp(10); e.pos = {600, 0};
    w.ships = {p, e};
    startPlanning(w);
    Ship& player = w.ships[0];
    CHECK(w.phase == Phase::Planning, "world starts in planning");
    CHECK(player.ap > 0.0f, "AP is restored at planning");
    float ap0 = player.ap;
    adjustAim(player, degToRad(170), 12.0f, 0.15f); // big swing => costs AP
    CHECK(player.ap < ap0, "a large aim swing spends action points");

    beginResolve(w);
    CHECK(w.phase == Phase::Resolving, "beginResolve enters resolving");
    int guard = 0;
    while (w.phase == Phase::Resolving && guard++ < 100000) advance(w, 1.0f / 60.0f);
    CHECK(w.turn == 2, "a resolved turn advances the turn counter");
    CHECK(w.time > 0.0f, "time advanced during resolution");
}

// Combat still produces sensible outcomes with the new systems.
static void test_combat() {
    std::printf("[combat]\n");
    { // player + ally beat a small swarm
        World w;
        Ship p = makePlayerCorvette(1); p.ai = AIStyle::Charger; p.pos = {0, 0};
        Ship a = makeAllyFrigate(2); a.pos = {60, 0};
        w.ships = {p, a, makeVeraiWasp(10), makeVeraiDartling(11)};
        w.ships[2].pos = {500, 30}; w.ships[3].pos = {520, -40};
        CHECK(runBattle(w, 1.0f / 60.0f, 90.0f) == 1, "corvette+frigate beat a small Verai swarm");
    }
    { // damage really flows in a mixed brawl
        World w;
        Ship p = makePlayerCorvette(1); p.ai = AIStyle::Charger; p.pos = {0, 0};
        w.ships = {p, makeKroogBastion(10), makeSividLancer(11)};
        w.ships[1].pos = {400, 0}; w.ships[2].pos = {-300, 200};
        runBattle(w, 1.0f / 60.0f, 40.0f);
        bool hurt = false; for (auto& s : w.ships) if (!s.alive || s.hp < s.hull.maxHp) hurt = true;
        CHECK(hurt, "ships take damage in a brawl");
    }
}

// Extended market: producers cheaper, routes profitable then saturate.
static void test_market() {
    std::printf("[market]\n");
    Rng rng(7);
    Market agr = makeMarket("Agri", EconomyType::Agrarian, rng);
    Market ind = makeMarket("Indu", EconomyType::Industrial, rng);
    CHECK(agr.price(Good::Food) < ind.price(Good::Food), "food cheaper on agrarian producer");
    CHECK(ind.price(Good::Machinery) < agr.price(Good::Machinery), "machinery cheaper on industrial producer");

    float filled = 0; float cost = agr.buy(Good::Food, 50, filled);
    float rev = ind.sell(Good::Food, filled);
    CHECK(filled > 0 && rev > cost, "buy-low/sell-high route is profitable");

    Market m = makeMarket("X", EconomyType::Trade, rng);
    float p0 = m.price(Good::Luxury); float f; m.buy(Good::Luxury, 60, f);
    CHECK(m.price(Good::Luxury) > p0, "buying pushes local price up");
    float d0 = m.price(Good::Weapons); m.sell(Good::Weapons, 200);
    CHECK(m.price(Good::Weapons) < d0, "dumping cargo tanks the price");

    // Ticking keeps a producer's good abundant and lifts inflation.
    Market mn = makeMarket("Mine", EconomyType::Mining, rng);
    float infl0 = mn.inflation;
    for (int i = 0; i < 200; ++i) mn.tick(rng, 0.1f);
    CHECK(mn.inflation > infl0, "inflation rises over time");
    CHECK(mn.goods[(int)Good::Ore].stock > mn.goods[(int)Good::Food].stock,
          "mining world keeps ore abundant relative to food");
    CHECK(GOOD_COUNT > 8, "market models more than eight goods");
}

static void test_galaxy() {
    std::printf("[galaxy]\n");
    Galaxy g = generateGalaxy(42, 240);
    CHECK((int)g.systems.size() == 240, "galaxy has requested system count");
    int dead = 0, populated = 0, inhabited = 0;
    for (auto& s : g.systems) {
        if (s.kind == SystemKind::Dead) ++dead;
        if (s.kind == SystemKind::Populated || s.kind == SystemKind::Hub) ++populated;
        for (auto& p : s.planets) if (p.population > 0) ++inhabited;
    }
    CHECK(dead > 0 && populated > 0 && inhabited > 0, "galaxy has variety and inhabited planets");
    Galaxy g2 = generateGalaxy(42, 240);
    bool same = true;
    for (size_t i = 0; i < g.systems.size(); ++i)
        same &= (g.systems[i].kind == g2.systems[i].kind) && std::fabs(g.systems[i].pos.x - g2.systems[i].pos.x) < 1e-4f;
    CHECK(same, "galaxy generation is deterministic");
}

int main() {
    test_aim_arcs();
    test_cone_pierce();
    test_falloff();
    test_shields();
    test_heat();
    test_turns();
    test_combat();
    test_market();
    test_galaxy();
    std::printf("\n%d/%d checks passed\n", g_total - g_fail, g_total);
    if (g_fail) { std::printf("RESULT: FAILED (%d)\n", g_fail); return 1; }
    std::printf("RESULT: OK\n");
    return 0;
}
