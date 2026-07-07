// The ship: a hull with modular components. Adds the two new subsystems the
// brief asked for — an energy reactor that gates every powered module, and a
// main computer that buffs stats and enables automatic fire control.
#pragma once
#include <string>
#include <vector>
#include "vec2.hpp"
#include "weapon.hpp"

namespace sim {

enum class Faction { Player, Ally, Enemy };

enum class AIStyle { None, Charger, Orbiter, Skirmisher, Sniper, Zealot, AllyGuard };

// --- Modules -------------------------------------------------------------

struct Hull {
    float maxHp = 240.0f;
    float mass = 100.0f;   // higher mass => slower to accelerate and turn
    float radius = 16.0f;  // collision / draw size
};

// NEW: energy source. Produces power into a capacitor pool; every powered
// module draws from it. Overload => modules throttle (see Ship::updatePower).
struct Reactor {
    float output = 40.0f;    // energy per second regenerated
    float capacity = 120.0f; // capacitor buffer for burst firing
};

// NEW: main computer. Global stat boost + automation. Higher level => tighter
// aim, faster gun cycling, better turn assist, and enables auto-battle.
struct Computer {
    int level = 1;
    float draw = 5.0f;              // continuous power cost
    float accuracyBonusDeg = 1.5f;  // spread reduction per level
    float cooldownFactor = 0.05f;   // gun cooldown reduction per level
    float turnAssist = 0.06f;       // turn-rate bonus per level
    bool autoFire = true;           // auto-fire guns that bear on the target
};

struct Engine {
    float thrust = 9000.0f;   // linear force; accel = thrust/mass
    float turnRate = 2.6f;    // rad/s at nominal mass
    float draw = 8.0f;        // continuous power cost while thrusting
    float reverseFactor = 0.5f;
};

struct Shield {
    float max = 120.0f;
    float value = 120.0f;
    float regen = 14.0f;   // per second
    float draw = 6.0f;     // continuous power cost while regenerating
    float mitigation = 0.0f; // flat fraction of damage absorbed while up (0..0.9)
};

// --- Ship ----------------------------------------------------------------

struct Ship {
    int id = -1;
    std::string name;
    Faction faction = Faction::Enemy;
    AIStyle ai = AIStyle::Charger;

    // Transform / kinematics
    Vec2 pos;
    Vec2 vel;
    float heading = 0.0f;   // radians
    float angVel = 0.0f;

    // Modules
    Hull hull;
    Reactor reactor;
    Computer computer;
    Engine engine;
    Shield shield;
    std::vector<WeaponInstance> weapons; // more than five allowed

    // Runtime state
    float hp = 0.0f;
    float energy = 0.0f;      // current capacitor charge
    float powerFactor = 1.0f; // 0..1, how well demand was met last tick
    int targetId = -1;
    bool alive = true;

    // Control intent (set by AI or player each tick)
    float desiredHeading = 0.0f;
    float throttle = 0.0f; // -1..1 (negative = reverse thrust)

    void spawn() {
        hp = hull.maxHp;
        energy = reactor.capacity;
        shield.value = shield.max;
        alive = true;
        for (auto& w : weapons) w.initRuntime();
    }

    float turnRate() const {
        float massFactor = 100.0f / (hull.mass + 1.0f);
        float assist = 1.0f + computer.level * computer.turnAssist * powerFactor;
        return engine.turnRate * massFactor * assist;
    }

    float linearAccel() const { return engine.thrust / (hull.mass + 1.0f); }

    float maxFrontRange() const {
        float r = 0.0f;
        for (const auto& w : weapons)
            if (w.mount == Mount::Front || w.mount == Mount::Turret)
                r = w.def.range > r ? w.def.range : r;
        return r > 0 ? r : 300.0f;
    }
    // Widest range among all guns — used by AIs that fight from any facing.
    float maxAnyRange() const {
        float r = 0.0f;
        for (const auto& w : weapons) r = w.def.range > r ? w.def.range : r;
        return r > 0 ? r : 300.0f;
    }

    float gunCooldownMult() const {
        float m = 1.0f - computer.level * computer.cooldownFactor * powerFactor;
        return clampf(m, 0.4f, 1.0f);
    }
    float aimSpreadDeg(float base) const {
        return clampf(base - computer.level * computer.accuracyBonusDeg * powerFactor, 0.2f, 30.0f);
    }
};

} // namespace sim
