// Weapons. A weapon now projects a *damage zone* (a cone from the ship) rather
// than just a bullet: beams are narrow/long/high-damage with strong pierce,
// kinetic scatter is wide/short/lower-damage with weak pierce, missiles are
// homing projectiles, and "special" weapons do radial or utility effects.
// Every gun keeps its own heat/cooldown/ammo timeline.
#pragma once
#include <string>
#include "vec2.hpp"
#include "damage.hpp"

namespace sim {

enum class WeaponFamily { Beam, Kinetic, Missile, Special };

enum class FireMode {
    Cone,       // instant damage to everything inside a cone (beam / scatter)
    Projectile, // spawns a travelling shell/missile
    Radial      // instant damage in a full circle around the ship (EM pulse, nova)
};

enum class Mount { Front, Left, Right, Rear, Turret };

struct MountArc { float centerDeg; float halfWidthDeg; };

inline MountArc arcFor(Mount m) {
    switch (m) {
        case Mount::Front:  return {0.0f, 55.0f};
        case Mount::Left:   return {-90.0f, 70.0f};
        case Mount::Right:  return {90.0f, 70.0f};
        case Mount::Rear:   return {180.0f, 55.0f};
        case Mount::Turret: return {0.0f, 180.0f};
    }
    return {0.0f, 55.0f};
}
inline const char* mountShort(Mount m) {
    switch (m) { case Mount::Front: return "F"; case Mount::Left: return "L";
                 case Mount::Right: return "R"; case Mount::Rear: return "B";
                 case Mount::Turret: return "T"; } return "?";
}
inline const char* familyName(WeaponFamily f) {
    switch (f) { case WeaponFamily::Beam: return "Beam"; case WeaponFamily::Kinetic: return "Kinetic";
                 case WeaponFamily::Missile: return "Missile"; case WeaponFamily::Special: return "Special"; }
    return "?";
}

struct WeaponDef {
    std::string name;
    WeaponFamily family = WeaponFamily::Kinetic;
    DamageType dmgType = DamageType::Kinetic;
    FireMode mode = FireMode::Cone;

    float dmgMin = 8.0f, dmgMax = 12.0f; // per shot, at the muzzle
    float range = 300.0f;

    // Cone geometry (the visible damage zone; apex at the ship, widening out).
    float coneHalfDeg = 8.0f;  // half-angle: small = narrow beam, large = scatter
    float damageFar = 0.6f;    // damage fraction at max range (distance falloff)
    float edgeFalloff = 0.4f;  // damage lost at the cone edge vs centreline (0..1)
    float pierce = 0.9f;       // damage retained per additional target hit (0..1)

    // Timeline / cost
    float cooldown = 0.6f;
    float heatPerShot = 18.0f, heatCapacity = 100.0f, coolRate = 34.0f;
    float energyPerShot = 6.0f;
    float apCost = 0.0f;       // action points to fire (special / heavy weapons)
    int   ammo = -1;           // -1 = unlimited

    // Projectile-only
    float projectileSpeed = 500.0f;
    float spreadDeg = 2.0f;

    // Effects
    float splashRadius = 0.0f;
    float disableChance = 0.0f; // chance to knock a target module offline (EM)
};

struct WeaponInstance {
    WeaponDef def;
    Mount mount = Mount::Front;
    bool active = true;   // toggled by the weapon tab; inactive guns hold fire
    // runtime timeline
    float heat = 0.0f;
    float cooldown = 0.0f;
    bool overheated = false;
    int ammoLeft = -1;

    void initRuntime() { ammoLeft = def.ammo; heat = 0; cooldown = 0; overheated = false; active = true; }

    void tickThermal(float dt) {
        heat = clampf(heat - def.coolRate * dt, 0.0f, def.heatCapacity);
        if (cooldown > 0.0f) cooldown -= dt;
        if (overheated && heat <= def.heatCapacity * 0.4f) overheated = false;
    }
    bool readyToFire() const { return active && cooldown <= 0.0f && !overheated && ammoLeft != 0; }
    void onFired(float cooldownMult) {
        cooldown = def.cooldown * cooldownMult;
        heat += def.heatPerShot;
        if (heat >= def.heatCapacity) { heat = def.heatCapacity; overheated = true; }
        if (ammoLeft > 0) ammoLeft--;
    }
};

} // namespace sim
