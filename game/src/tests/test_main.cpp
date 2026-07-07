// Headless tests for the simulation core. No rendering deps — this is what we
// compile and run in the sandbox and in CI to prove the mechanics behave.
#include <cstdio>
#include <cmath>
#include <string>
#include "../sim/world.hpp"
#include "../sim/loadouts.hpp"
#include "../sim/galaxy.hpp"
#include "../sim/market.hpp"

using namespace sim;

static int g_fail = 0;
static int g_total = 0;
#define CHECK(cond, msg) do { \
    ++g_total; \
    if (!(cond)) { std::printf("  FAIL: %s\n", msg); ++g_fail; } \
} while (0)

// --- Firing arcs ---------------------------------------------------------
static void test_arcs() {
    std::printf("[arcs]\n");
    Ship s; s.pos = {0, 0}; s.heading = 0.0f; // facing +X
    WeaponInstance front = mount(wpAutocannon(), Mount::Front);
    WeaponInstance right = mount(wpAutocannon(), Mount::Right);
    WeaponInstance rear  = mount(wpAutocannon(), Mount::Rear);

    CHECK(weaponCanBear(s, front, {100, 0}),  "front gun should bear on target ahead");
    CHECK(!weaponCanBear(s, front, {-100, 0}), "front gun should NOT bear on target behind");
    CHECK(weaponCanBear(s, right, {0, 100}),  "right gun should bear on target to +Y (right when facing +X)");
    CHECK(!weaponCanBear(s, right, {0, -100}), "right gun should NOT bear on target to -Y");
    CHECK(weaponCanBear(s, rear, {-100, 0}),  "rear gun should bear on target behind");
    CHECK(!weaponCanBear(s, front, {1000, 0}), "target beyond range should not bear");
}

// --- Reactor / power throttling -----------------------------------------
static void test_power() {
    std::printf("[power]\n");
    // Starved reactor: tiny output & capacity, heavy continuous draw.
    Ship s = makePlayerCorvette(1);
    s.reactor.output = 1.0f; s.reactor.capacity = 1.0f; s.energy = 0.0f;
    s.throttle = 1.0f; s.shield.value = 0.0f; // force shield regen demand too
    updatePower(s, 1.0f / 60.0f);
    CHECK(s.powerFactor < 1.0f, "starved reactor must throttle (powerFactor < 1)");

    // Healthy reactor meets demand.
    Ship h = makePlayerCorvette(2);
    h.energy = h.reactor.capacity; h.throttle = 1.0f;
    updatePower(h, 1.0f / 60.0f);
    CHECK(h.powerFactor > 0.99f, "healthy reactor should meet demand (powerFactor ~1)");
}

// --- Weapon heat / repeat fire ------------------------------------------
static void test_heat() {
    std::printf("[heat]\n");
    // Fire a heavy gun as fast as its own cooldown allows for several seconds:
    // per-shot heat outpaces cooling, so it must overheat and then lock out.
    WeaponInstance w = mount(wpHeavyBlaster(), Mount::Front);
    w.initRuntime();
    int shots = 0; bool everOverheated = false;
    for (int i = 0; i < 600; ++i) { // 6 s at dt = 0.01
        if (w.readyToFire()) { w.onFired(1.0f); ++shots; }
        w.tickThermal(0.01f);
        if (w.overheated) everOverheated = true;
    }
    CHECK(everOverheated, "sustained fire should overheat a heavy gun");
    // Without the overheat lockout it would fire ~5 times; the lockout caps it.
    CHECK(shots >= 2, "gun should still land several shots before/after overheating");

    // A fast light gun fires many more times than a heavy one over the same span.
    WeaponInstance fast = mount(wpAutocannon(), Mount::Front); fast.initRuntime();
    WeaponInstance slow = mount(wpHeavyBlaster(), Mount::Front); slow.initRuntime();
    int fs = 0, ss = 0;
    for (int i = 0; i < 300; ++i) { // 3 s at dt=0.01
        if (fast.readyToFire()) { fast.onFired(1.0f); ++fs; } fast.tickThermal(0.01f);
        if (slow.readyToFire()) { slow.onFired(1.0f); ++ss; } slow.tickThermal(0.01f);
    }
    CHECK(fs > ss, "light fast gun should land more shots than heavy gun in same time");
}

// --- Combat outcomes -----------------------------------------------------
static void test_combat() {
    std::printf("[combat]\n");
    // Overwhelming friendly force should win.
    {
        World w;
        Ship p = makePlayerCorvette(1); p.ai = AIStyle::Charger; p.pos = {0, 0};
        Ship a = makeAllyFrigate(2); a.pos = {60, 0};
        Ship e = makeEnemyZealot(3); e.pos = {500, 0};
        w.ships = {p, a, e};
        int r = runBattle(w, 1.0f / 60.0f, 60.0f);
        CHECK(r == 1, "corvette + frigate should defeat a lone zealot");
    }
    // A lone weak enemy should lose to the player corvette 1v1.
    {
        World w;
        Ship p = makePlayerCorvette(1); p.ai = AIStyle::Charger; p.pos = {0, 0};
        Ship e = makeEnemySkirmisher(3); e.pos = {400, 50};
        w.ships = {p, e};
        int r = runBattle(w, 1.0f / 60.0f, 90.0f);
        CHECK(r == 1, "player corvette should beat a lone skirmisher");
    }
    // Damage actually flows: something dies in a mixed brawl (not a timeout draw
    // with everyone full HP).
    {
        World w;
        Ship p = makePlayerCorvette(1); p.ai = AIStyle::Charger; p.pos = {0, 0};
        Ship e1 = makeEnemyBrawler(3); e1.pos = {300, 0};
        Ship e2 = makeEnemyOrbiter(4); e2.pos = {-300, 100};
        w.ships = {p, e1, e2};
        runBattle(w, 1.0f / 60.0f, 40.0f);
        bool someoneHurt = false;
        for (auto& s : w.ships) if (!s.alive || s.hp < s.hull.maxHp) someoneHurt = true;
        CHECK(someoneHurt, "ships should take damage in a brawl");
    }
}

// --- Market --------------------------------------------------------------
static void test_market() {
    std::printf("[market]\n");
    Rng rng(7);
    Market agr = makeMarket("Agri", EconomyType::Agrarian, rng);
    Market ind = makeMarket("Indu", EconomyType::Industrial, rng);

    // Producer sells its product cheaper than a consumer of it.
    CHECK(agr.price(Good::Food) < ind.price(Good::Food),
          "food should be cheaper on an agrarian (producer) world");
    CHECK(ind.price(Good::Equipment) < agr.price(Good::Equipment),
          "equipment should be cheaper on an industrial (producer) world");

    // A real trade turns a profit: buy food cheap on Agri, sell on Indu.
    float filled = 0.0f;
    float cost = agr.buy(Good::Food, 50.0f, filled);
    float revenue = ind.sell(Good::Food, filled);
    CHECK(filled > 0.0f, "should be able to buy some food");
    CHECK(revenue > cost, "buy-low/sell-high route should be profitable");

    // Buying raises the local price (scarcer); the route saturates.
    Market m = makeMarket("X", EconomyType::Trade, rng);
    float p0 = m.price(Good::Luxury);
    float f2; m.buy(Good::Luxury, 60.0f, f2);
    float p1 = m.price(Good::Luxury);
    CHECK(p1 > p0, "buying should push the local price up");

    // Dumping a lot onto one market drives its price down (anti-infinite-money).
    Market d = makeMarket("Y", EconomyType::Trade, rng);
    float d0 = d.price(Good::Weapons);
    d.sell(Good::Weapons, 200.0f);
    float d1 = d.price(Good::Weapons);
    CHECK(d1 < d0, "dumping cargo should tank the local price");
}

// --- Galaxy --------------------------------------------------------------
static void test_galaxy() {
    std::printf("[galaxy]\n");
    Galaxy g = generateGalaxy(42, 240);
    CHECK((int)g.systems.size() == 240, "galaxy should have requested system count");

    int inhabited = 0, dead = 0, populated = 0;
    for (auto& s : g.systems) {
        if (s.kind == SystemKind::Dead) ++dead;
        if (s.kind == SystemKind::Populated || s.kind == SystemKind::Hub) ++populated;
        for (auto& p : s.planets) if (p.population > 0) ++inhabited;
    }
    CHECK(dead > 0 && populated > 0, "galaxy should have both dead and populated systems (variety)");
    CHECK(inhabited > 0, "galaxy should contain inhabited planets");

    // Deterministic from seed.
    Galaxy g2 = generateGalaxy(42, 240);
    bool same = g.systems.size() == g2.systems.size();
    for (size_t i = 0; same && i < g.systems.size(); ++i)
        same = (g.systems[i].kind == g2.systems[i].kind) &&
               std::fabs(g.systems[i].pos.x - g2.systems[i].pos.x) < 1e-4f;
    CHECK(same, "galaxy generation must be deterministic for a fixed seed");
}

int main() {
    test_arcs();
    test_power();
    test_heat();
    test_combat();
    test_market();
    test_galaxy();
    std::printf("\n%d/%d checks passed\n", g_total - g_fail, g_total);
    if (g_fail) { std::printf("RESULT: FAILED (%d)\n", g_fail); return 1; }
    std::printf("RESULT: OK\n");
    return 0;
}
