// The combat world and its fixed-step simulation.
//
// Design notes (mapping to the brief):
//  * "Parallel action timelines" — there are no turns. Every ship and every gun
//    advances on its own clock each fixed dt; a gun fires whenever ITS cooldown,
//    heat, energy and firing arc allow. Fast guns fire many times while a heavy
//    gun cycles once.
//  * "Positional weapon slots" — a gun only fires when the target lies inside its
//    mount's arc, so orientation is a tactical choice (charge with front guns,
//    orbit with broadsides, kite with rear guns).
//  * "Reactor gates equipment" — every powered action pulls from the capacitor;
//    an overloaded ship throttles engines, shields and guns.
#pragma once
#include <vector>
#include <cmath>
#include "ship.hpp"
#include "rng.hpp"

namespace sim {

struct Projectile {
    Vec2 pos;
    Vec2 vel;
    float dmg = 0.0f;
    int ownerFaction = 0;   // Faction cast to int
    int homingTargetId = -1;
    float ttl = 1.0f;
    float radius = 3.0f;
    float splashRadius = 0.0f;
    float disableChance = 0.0f;
    WeaponClass cls = WeaponClass::Kinetic;
    bool dead = false;
};

struct World {
    std::vector<Ship> ships;
    std::vector<Projectile> projectiles;
    Rng rng{1234};
    float time = 0.0f;

    Ship* find(int id) {
        for (auto& s : ships) if (s.id == id) return &s;
        return nullptr;
    }
};

inline bool hostile(Faction a, Faction b) {
    bool aEnemy = (a == Faction::Enemy);
    bool bEnemy = (b == Faction::Enemy);
    return aEnemy != bEnemy; // Enemy vs {Player, Ally}
}

inline Ship* nearestHostile(World& w, const Ship& self) {
    Ship* best = nullptr;
    float bd = 1e18f;
    for (auto& s : w.ships) {
        if (!s.alive || s.id == self.id) continue;
        if (!hostile(self.faction, s.faction)) continue;
        float d = lengthSq(s.pos - self.pos);
        if (d < bd) { bd = d; best = &s; }
    }
    return best;
}

// ---- Firing geometry ----------------------------------------------------

// Is `target` inside this weapon's arc and range, given the ship's heading?
inline bool weaponCanBear(const Ship& s, const WeaponInstance& w, Vec2 targetPos) {
    Vec2 rel = targetPos - s.pos;
    float dist = length(rel);
    if (dist > w.def.range) return false;
    MountArc arc = arcFor(w.mount);
    float bearing = angleOf(rel);
    float relAng = wrapPi(bearing - s.heading);
    float off = std::fabs(wrapPi(relAng - degToRad(arc.centerDeg)));
    return off <= degToRad(arc.halfWidthDeg);
}

// Lead the target for a projectile of given speed. Falls back to current pos.
inline Vec2 interceptPoint(Vec2 shooter, Vec2 tpos, Vec2 tvel, float projSpeed) {
    Vec2 rel = tpos - shooter;
    float a = dot(tvel, tvel) - projSpeed * projSpeed;
    float b = 2.0f * dot(rel, tvel);
    float c = dot(rel, rel);
    if (std::fabs(a) < 1e-3f) return tpos;
    float disc = b * b - 4 * a * c;
    if (disc < 0) return tpos;
    float sq = std::sqrt(disc);
    float t1 = (-b + sq) / (2 * a);
    float t2 = (-b - sq) / (2 * a);
    float t = 1e18f;
    if (t1 > 0) t = t1;
    if (t2 > 0 && t2 < t) t = t2;
    if (t > 1e17f) return tpos;
    return tpos + tvel * t;
}

// ---- AI -----------------------------------------------------------------

// Fills desiredHeading / throttle / targetId for an AI-controlled ship.
inline void computeControl(World& w, Ship& s) {
    Ship* tgt = nullptr;
    if (s.targetId >= 0) { Ship* t = w.find(s.targetId); if (t && t->alive && hostile(s.faction, t->faction)) tgt = t; }
    if (!tgt) tgt = nearestHostile(w, s);
    if (!tgt) { s.throttle = 0.0f; s.targetId = -1; return; }
    s.targetId = tgt->id;

    Vec2 to = tgt->pos - s.pos;
    float dist = length(to);
    if (dist < 1e-3f) dist = 1e-3f;
    Vec2 dir = to / dist;
    float faceHeading = angleOf(dir);

    switch (s.ai) {
        case AIStyle::Zealot: {
            s.desiredHeading = faceHeading; s.throttle = 1.0f; break;
        }
        case AIStyle::Sniper: {
            float r = s.maxFrontRange();
            s.desiredHeading = faceHeading;
            if (dist < r * 0.85f) s.throttle = -0.7f;
            else if (dist > r)    s.throttle = 0.5f;
            else                  s.throttle = 0.0f;
            break;
        }
        case AIStyle::Orbiter: {
            float radius = s.maxAnyRange() * 0.6f;
            Vec2 tangent = perp(dir);                 // fly at 90° => broadsides bear
            Vec2 move = tangent + dir * clampf((dist - radius) * 0.004f, -1.0f, 1.0f);
            s.desiredHeading = angleOf(move);
            s.throttle = 1.0f;
            break;
        }
        case AIStyle::Skirmisher: {
            float kite = s.maxAnyRange() * 0.7f;
            if (dist < kite)            { s.desiredHeading = angleOf(dir * -1.0f); s.throttle = 1.0f; } // flee, rear guns bear
            else if (dist > kite * 1.4f){ s.desiredHeading = faceHeading;          s.throttle = 1.0f; }
            else                        { s.desiredHeading = angleOf(perp(dir));   s.throttle = 0.6f; }
            break;
        }
        case AIStyle::Charger:
        case AIStyle::AllyGuard:
        default: {
            float opt = s.maxFrontRange() * 0.7f;
            s.desiredHeading = faceHeading;
            if (dist > opt)            s.throttle = 1.0f;
            else if (dist < opt * 0.6f) s.throttle = -0.6f;
            else                        s.throttle = 0.15f;
            break;
        }
    }
}

// ---- Power / movement / firing per ship ---------------------------------

inline void updatePower(Ship& s, float dt) {
    s.energy = clampf(s.energy + s.reactor.output * dt, 0.0f, s.reactor.capacity);
    float demand = s.computer.draw;
    if (std::fabs(s.throttle) > 0.01f) demand += s.engine.draw;
    bool regenning = s.shield.value < s.shield.max;
    if (regenning) demand += s.shield.draw;

    float need = demand * dt;
    if (s.energy >= need) { s.energy -= need; s.powerFactor = 1.0f; }
    else { s.powerFactor = need > 1e-6f ? s.energy / need : 1.0f; s.energy = 0.0f; }

    if (regenning)
        s.shield.value = clampf(s.shield.value + s.shield.regen * dt * s.powerFactor, 0.0f, s.shield.max);
}

inline void updateMovement(Ship& s, float dt) {
    float d = angleDelta(s.heading, s.desiredHeading);
    float maxTurn = s.turnRate() * dt;
    s.heading = wrapPi(s.heading + clampf(d, -maxTurn, maxTurn));

    float a = s.linearAccel() * s.powerFactor;
    float t = s.throttle >= 0 ? s.throttle : s.throttle * s.engine.reverseFactor;
    s.vel += fromAngle(s.heading) * (a * t * dt);

    const float drag = 0.7f;
    s.vel *= (1.0f - drag * dt);
    s.pos += s.vel * dt;
}

inline void applyDamage(Ship& s, float dmg) {
    if (s.shield.value > 0.0f) {
        float d2 = dmg * (1.0f - s.shield.mitigation);
        float absorbed = d2 < s.shield.value ? d2 : s.shield.value;
        s.shield.value -= absorbed;
        float rem = d2 - absorbed;
        s.hp -= rem;
    } else {
        s.hp -= dmg;
    }
    if (s.hp <= 0.0f) { s.hp = 0.0f; s.alive = false; }
}

inline void fireWeapon(World& w, Ship& s, WeaponInstance& wp, Ship& target) {
    Vec2 muzzle = s.pos + fromAngle(s.heading) * s.hull.radius;
    float speed = wp.def.projectileSpeed > 1.0f ? wp.def.projectileSpeed : 900.0f;
    Vec2 aim = interceptPoint(muzzle, target.pos, target.vel, speed);
    Vec2 dir = normalized(aim - muzzle);
    float spread = degToRad(s.aimSpreadDeg(wp.def.spreadDeg));
    float jitter = w.rng.range(-spread, spread);
    float ang = angleOf(dir) + jitter;

    Projectile p;
    p.pos = muzzle;
    p.vel = fromAngle(ang) * speed;
    p.dmg = w.rng.range(wp.def.dmgMin, wp.def.dmgMax);
    p.ownerFaction = static_cast<int>(s.faction);
    p.cls = wp.def.cls;
    p.ttl = wp.def.range / speed + 0.05f;
    p.splashRadius = wp.def.splashRadius;
    p.disableChance = wp.def.disableChance;
    p.homingTargetId = (wp.def.cls == WeaponClass::Missile) ? target.id : -1;
    w.projectiles.push_back(p);

    s.energy -= wp.def.energyPerShot;
    wp.onFired(s.gunCooldownMult());
}

inline void updateWeapons(World& w, Ship& s, float dt) {
    Ship* tgt = (s.targetId >= 0) ? w.find(s.targetId) : nullptr;
    if (!tgt || !tgt->alive || !hostile(s.faction, tgt->faction)) tgt = nearestHostile(w, s);
    for (auto& wp : s.weapons) {
        wp.tickThermal(dt);
        if (!tgt) continue;
        if (!wp.readyToFire()) continue;
        if (s.energy < wp.def.energyPerShot) continue;
        if (!weaponCanBear(s, wp, tgt->pos)) continue;
        fireWeapon(w, s, wp, *tgt);
    }
}

// ---- Projectiles --------------------------------------------------------

inline void updateProjectiles(World& w, float dt) {
    for (auto& p : w.projectiles) {
        if (p.dead) continue;
        if (p.homingTargetId >= 0) {
            Ship* t = w.find(p.homingTargetId);
            if (t && t->alive) {
                float speed = length(p.vel);
                Vec2 want = normalized(t->pos - p.pos);
                float cur = angleOf(p.vel);
                float d = angleDelta(cur, angleOf(want));
                float maxt = 3.5f * dt;
                p.vel = fromAngle(cur + clampf(d, -maxt, maxt)) * speed;
            }
        }
        p.pos += p.vel * dt;
        p.ttl -= dt;
        if (p.ttl <= 0.0f) { p.dead = true; continue; }

        for (auto& s : w.ships) {
            if (!s.alive) continue;
            if (!hostile(static_cast<Faction>(p.ownerFaction), s.faction)) continue;
            if (lengthSq(s.pos - p.pos) <= (s.hull.radius + p.radius) * (s.hull.radius + p.radius)) {
                applyDamage(s, p.dmg);
                if (p.disableChance > 0.0f && w.rng.chance(p.disableChance) && !s.weapons.empty()) {
                    auto& dw = s.weapons[w.rng.rangeI(0, (int)s.weapons.size() - 1)];
                    dw.heat = dw.def.heatCapacity; dw.overheated = true; // knock a gun offline briefly
                }
                if (p.splashRadius > 0.0f) {
                    for (auto& o : w.ships) {
                        if (!o.alive || o.id == s.id) continue;
                        if (!hostile(static_cast<Faction>(p.ownerFaction), o.faction)) continue;
                        if (lengthSq(o.pos - p.pos) <= p.splashRadius * p.splashRadius)
                            applyDamage(o, p.dmg * 0.5f);
                    }
                }
                p.dead = true;
                break;
            }
        }
    }
    // compact
    size_t n = 0;
    for (auto& p : w.projectiles) if (!p.dead) w.projectiles[n++] = p;
    w.projectiles.resize(n);
}

// ---- Top-level step -----------------------------------------------------

inline void stepWorld(World& w, float dt) {
    for (auto& s : w.ships) {
        if (!s.alive) continue;
        if (s.faction != Faction::Player && s.ai != AIStyle::None) computeControl(w, s);
        updatePower(s, dt);
        updateMovement(s, dt);
    }
    for (auto& s : w.ships) {
        if (!s.alive) continue;
        updateWeapons(w, s, dt);
    }
    updateProjectiles(w, dt);
    w.time += dt;
}

// Convenience for tests / headless sims: run until one side is gone or timeout.
// Returns +1 if player/ally side survives, -1 if enemy side survives, 0 on draw.
inline int runBattle(World& w, float dt, float maxTime) {
    while (w.time < maxTime) {
        stepWorld(w, dt);
        bool friendlies = false, enemies = false;
        for (auto& s : w.ships) {
            if (!s.alive) continue;
            if (s.faction == Faction::Enemy) enemies = true; else friendlies = true;
        }
        if (!enemies) return friendlies ? 1 : 0;
        if (!friendlies) return -1;
    }
    return 0;
}

} // namespace sim
