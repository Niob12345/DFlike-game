// Weapons and hardpoints. The heart of the "more than five guns, mounted on
// different sides, each firing on its own heat/cooldown timeline" design.
#pragma once
#include <string>
#include "vec2.hpp"

namespace sim {

enum class WeaponClass {
    Kinetic,  // projectile, cheap, short range, high close damage
    Energy,   // hitscan-ish, longer range, may carry special effects
    Missile   // homing projectile, ammo-limited, burst damage
};

// Where a hardpoint sits on the hull. The mount defines the firing arc, so the
// player must turn the ship to bring the right side's guns to bear.
enum class Mount { Front, Left, Right, Rear, Turret };

struct MountArc {
    float centerDeg;    // arc center relative to ship heading
    float halfWidthDeg; // half-angle of the firing cone
};

inline MountArc arcFor(Mount m) {
    switch (m) {
        case Mount::Front:  return {0.0f, 45.0f};
        case Mount::Left:   return {-90.0f, 60.0f};
        case Mount::Right:  return {90.0f, 60.0f};
        case Mount::Rear:   return {180.0f, 45.0f};
        case Mount::Turret: return {0.0f, 180.0f}; // fires in any direction
    }
    return {0.0f, 45.0f};
}

// Static definition of a weapon type (data-driven later; inline presets for now).
struct WeaponDef {
    std::string name;
    WeaponClass cls = WeaponClass::Kinetic;
    float dmgMin = 8.0f;
    float dmgMax = 12.0f;
    float range = 260.0f;
    float projectileSpeed = 520.0f; // 0 => treat as instant hitscan
    float cooldown = 0.7f;          // seconds between shots at full power
    float heatPerShot = 18.0f;      // added to the gun's heat each shot
    float heatCapacity = 100.0f;    // overheats when heat reaches this
    float coolRate = 34.0f;         // heat dissipated per second
    float energyPerShot = 6.0f;     // drawn from the reactor capacitor
    float spreadDeg = 3.0f;         // base inaccuracy before computer bonus
    int   ammo = -1;                // -1 = unlimited (energy/kinetic)
    // Special effect payloads (kept simple for the v0 core):
    float splashRadius = 0.0f;      // >0 => area damage on impact
    float disableChance = 0.0f;     // chance to briefly disable a random module
};

// A weapon installed at a hardpoint, carrying its own runtime timeline.
struct WeaponInstance {
    WeaponDef def;
    Mount mount = Mount::Front;
    // runtime state:
    float heat = 0.0f;
    float cooldown = 0.0f;   // time left until it can fire again
    bool overheated = false; // latched until heat drops below the reset band
    int ammoLeft = -1;

    void initRuntime() { ammoLeft = def.ammo; heat = 0; cooldown = 0; overheated = false; }

    // Advance heat/cooldown timers. Overheat uses hysteresis so a gun that
    // maxes out must cool to 40% before it can fire again.
    void tickThermal(float dt) {
        heat = clampf(heat - def.coolRate * dt, 0.0f, def.heatCapacity);
        if (cooldown > 0.0f) cooldown -= dt;
        if (overheated && heat <= def.heatCapacity * 0.4f) overheated = false;
    }

    bool readyToFire() const {
        return cooldown <= 0.0f && !overheated && (ammoLeft != 0);
    }

    void onFired(float cooldownMult) {
        cooldown = def.cooldown * cooldownMult;
        heat += def.heatPerShot;
        if (heat >= def.heatCapacity) { heat = def.heatCapacity; overheated = true; }
        if (ammoLeft > 0) ammoLeft--;
    }
};

} // namespace sim
