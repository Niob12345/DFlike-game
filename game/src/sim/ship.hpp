// The ship: a hull with modular components. Includes the energy reactor that
// gates every powered module and the main computer that buffs stats and runs
// fire control, plus a typed shield, an adjustable aim point ("point of view")
// and an action-point pool for the turn layer.
#pragma once
#include <string>
#include <vector>
#include "vec2.hpp"
#include "weapon.hpp"
#include "damage.hpp"

namespace sim {

enum class Faction { Player, Ally, Enemy };
enum class AIStyle { None, Charger, Orbiter, Skirmisher, Sniper, Zealot, AllyGuard, Swarm };

struct Hull {
    float maxHp = 240.0f;
    float mass = 100.0f;
    float radius = 16.0f;
    float armor[DMG_COUNT] = {0, 0, 0, 0}; // flat fraction reduction to hull (0..0.9)
};

struct Reactor { float output = 40.0f; float capacity = 120.0f; };

struct Computer {
    int level = 1;
    float draw = 5.0f;
    float accuracyBonusDeg = 1.5f;
    float cooldownFactor = 0.05f;
    float turnAssist = 0.06f;
    bool autoFire = true;
};

struct Engine {
    float thrust = 9000.0f;
    float turnRate = 2.6f;
    float draw = 8.0f;
    float reverseFactor = 0.5f;
};

struct Shield {
    ShieldType type = ShieldType::ForceField;
    float max = 120.0f;
    float value = 120.0f;
    float regen = 14.0f;
    float draw = 6.0f;
};

struct Ship {
    int id = -1;
    std::string name;
    std::string race;                 // enemy race / faction flavour
    Faction faction = Faction::Enemy;
    AIStyle ai = AIStyle::Charger;

    Vec2 pos, vel;
    float heading = 0.0f;
    float angVel = 0.0f;
    float aimDir = 0.0f;              // "point of view": where fire is concentrated

    Hull hull;
    Reactor reactor;
    Computer computer;
    Engine engine;
    Shield shield;
    std::vector<WeaponInstance> weapons;

    float hp = 0.0f;
    float energy = 0.0f;
    float powerFactor = 1.0f;
    int targetId = -1;
    bool alive = true;

    // turn layer
    float ap = 0.0f;
    float apMax = 6.0f;
    float aimSpentDeg = 0.0f; // degrees of aim already swung this turn (free budget)

    // control intent
    float desiredHeading = 0.0f;
    float throttle = 0.0f;

    void spawn() {
        hp = hull.maxHp;
        energy = reactor.capacity;
        shield.value = shield.max;
        aimDir = heading;
        alive = true;
        ap = apMax;
        aimSpentDeg = 0.0f;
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
            if (w.mount == Mount::Front || w.mount == Mount::Turret) r = w.def.range > r ? w.def.range : r;
        return r > 0 ? r : 300.0f;
    }
    float maxAnyRange() const {
        float r = 0.0f;
        for (const auto& w : weapons) r = w.def.range > r ? w.def.range : r;
        return r > 0 ? r : 300.0f;
    }
    float gunCooldownMult() const {
        return clampf(1.0f - computer.level * computer.cooldownFactor * powerFactor, 0.4f, 1.0f);
    }
    float aimSpreadDeg(float base) const {
        return clampf(base - computer.level * computer.accuracyBonusDeg * powerFactor, 0.2f, 30.0f);
    }
    void resetAP() { ap = apMax + computer.level * 0.5f; aimSpentDeg = 0.0f; }
};

} // namespace sim
