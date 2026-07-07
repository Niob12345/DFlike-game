// The combat world and its simulation.
//
//  * Timelines: every gun advances on its own heat/cooldown/ammo clock.
//  * Turns: play proceeds in turns. During Planning the world is frozen and the
//    player spends action points (move aim, special actions); during Resolving
//    the fixed-step engine runs the turn's worth of time and the timelines play
//    out. (RealTime phase runs the engine continuously — used by tests.)
//  * Weapons project damage *zones* (cones) with distance + edge falloff and
//    pierce; missiles are projectiles; specials can be radial.
//  * Damage and shields are typed (see damage.hpp).
#pragma once
#include <vector>
#include <algorithm>
#include <cmath>
#include "ship.hpp"
#include "rng.hpp"

namespace sim {

struct Projectile {
    Vec2 pos, vel;
    float dmg = 0.0f;
    DamageType dmgType = DamageType::Explosive;
    int ownerFaction = 0;
    int homingTargetId = -1;
    float ttl = 1.0f;
    float radius = 3.0f;
    float splashRadius = 0.0f;
    float disableChance = 0.0f;
    WeaponFamily family = WeaponFamily::Missile;
    bool dead = false;
};

// Transient visual for a weapon discharge (drawn by the front-end).
struct FireFx {
    Vec2 origin;
    float dir = 0.0f;
    float range = 0.0f;
    float halfAngleDeg = 0.0f;
    WeaponFamily family = WeaponFamily::Beam;
    FireMode mode = FireMode::Cone;
    float life = 0.12f;
};

enum class Phase { RealTime, Planning, Resolving };

struct World {
    std::vector<Ship> ships;
    std::vector<Projectile> projectiles;
    std::vector<FireFx> fx;
    Rng rng{1234};
    float time = 0.0f;

    Phase phase = Phase::Planning;
    int turn = 1;
    float turnDuration = 3.0f;
    float resolveLeft = 0.0f;

    Ship* find(int id) { for (auto& s : ships) if (s.id == id) return &s; return nullptr; }
};

inline bool hostile(Faction a, Faction b) {
    return (a == Faction::Enemy) != (b == Faction::Enemy);
}

inline Ship* nearestHostile(World& w, const Ship& self) {
    Ship* best = nullptr; float bd = 1e18f;
    for (auto& s : w.ships) {
        if (!s.alive || s.id == self.id || !hostile(self.faction, s.faction)) continue;
        float d = lengthSq(s.pos - self.pos);
        if (d < bd) { bd = d; best = &s; }
    }
    return best;
}

// ---- Typed damage -------------------------------------------------------

inline void applyDamage(Ship& s, float dmg, DamageType type) {
    if (s.shield.type != ShieldType::None && s.shield.value > 0.0f) {
        float drain = shieldDrain(s.shield.type, type);
        float cost = dmg * drain;
        if (s.shield.value >= cost) { s.shield.value -= cost; return; }
        float passRaw = (cost - s.shield.value) / drain; // remaining damage after shield fails
        s.shield.value = 0.0f;
        dmg = passRaw;
    }
    float reduced = dmg * (1.0f - s.hull.armor[static_cast<int>(type)]);
    s.hp -= reduced;
    if (s.hp <= 0.0f) { s.hp = 0.0f; s.alive = false; }
}

inline void maybeDisable(World& w, Ship& s, float chance) {
    if (chance > 0.0f && w.rng.chance(chance) && !s.weapons.empty()) {
        auto& dw = s.weapons[w.rng.rangeI(0, (int)s.weapons.size() - 1)];
        dw.heat = dw.def.heatCapacity; dw.overheated = true;
    }
}

// ---- Aim / arcs ---------------------------------------------------------

// The direction a weapon actually fires: the ship's aim clamped into the
// weapon's mount arc. A side gun cannot fire across the bow.
inline float weaponFireDir(const Ship& s, const WeaponInstance& w) {
    MountArc arc = arcFor(w.mount);
    float center = s.heading + degToRad(arc.centerDeg);
    float delta = wrapPi(s.aimDir - center);
    delta = clampf(delta, -degToRad(arc.halfWidthDeg), degToRad(arc.halfWidthDeg));
    return wrapPi(center + delta);
}

// Spend action points to swing the aim point toward `targetDir`. Each turn a
// small cumulative budget (freeDeg) is free; swinging further costs AP. Safe to
// call every frame during planning — the per-turn budget is tracked on the ship.
inline float adjustAim(Ship& s, float targetDir, float freeDeg = 12.0f, float costPerDeg = 0.15f) {
    float totalDelta = radToDeg(std::fabs(wrapPi(targetDir - s.aimDir)));
    if (totalDelta < 1e-4f) return s.aimDir;
    float freeRemaining = freeDeg - s.aimSpentDeg; if (freeRemaining < 0) freeRemaining = 0;
    float affordablePaid = costPerDeg > 0 ? s.ap / costPerDeg : 1e9f;
    float maxMove = freeRemaining + affordablePaid;
    float move = totalDelta < maxMove ? totalDelta : maxMove;
    float paid = move > freeRemaining ? move - freeRemaining : 0.0f;
    float sign = wrapPi(targetDir - s.aimDir) >= 0 ? 1.0f : -1.0f;
    s.aimDir = wrapPi(s.aimDir + degToRad(move * sign));
    s.aimSpentDeg += move;
    s.ap = clampf(s.ap - paid * costPerDeg, 0.0f, s.apMax + 10.0f);
    return s.aimDir;
}

// ---- Firing -------------------------------------------------------------

// Cone weapon: instant damage to every hostile inside the zone, with distance
// and off-axis falloff, and pierce across successive targets.
inline bool fireCone(World& w, Ship& s, WeaponInstance& wp, float fireDir) {
    Vec2 muzzle = s.pos + fromAngle(s.heading) * s.hull.radius;
    float half = degToRad(wp.def.coneHalfDeg);
    struct Hit { Ship* t; float dist; float mult; };
    std::vector<Hit> hits;
    for (auto& t : w.ships) {
        if (!t.alive || !hostile(s.faction, t.faction)) continue;
        Vec2 v = t.pos - muzzle; float dist = length(v);
        if (dist > wp.def.range) continue;
        float off = std::fabs(wrapPi(angleOf(v) - fireDir));
        if (wp.def.mode == FireMode::Cone && off > half) continue; // Radial ignores angle
        float distFrac = dist / wp.def.range;
        float distMult = 1.0f - (1.0f - wp.def.damageFar) * distFrac;
        float edgeMult = 1.0f;
        if (wp.def.mode == FireMode::Cone && half > 1e-4f)
            edgeMult = 1.0f - wp.def.edgeFalloff * (off / half);
        hits.push_back({&t, dist, distMult * edgeMult});
    }
    if (hits.empty()) return false;
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.dist < b.dist; });
    float base = w.rng.range(wp.def.dmgMin, wp.def.dmgMax);
    float pierceMult = 1.0f;
    for (auto& h : hits) {
        applyDamage(*h.t, base * h.mult * pierceMult, wp.def.dmgType);
        maybeDisable(w, *h.t, wp.def.disableChance);
        pierceMult *= wp.def.pierce; // beam keeps most, kinetic drops off fast
    }
    w.fx.push_back({muzzle, fireDir, wp.def.range, wp.def.coneHalfDeg, wp.def.family, wp.def.mode, 0.12f});
    return true;
}

inline bool fireProjectile(World& w, Ship& s, WeaponInstance& wp, float fireDir, Ship* target) {
    Vec2 muzzle = s.pos + fromAngle(s.heading) * s.hull.radius;
    float spread = degToRad(s.aimSpreadDeg(wp.def.spreadDeg));
    float ang = fireDir + w.rng.range(-spread, spread);
    Projectile p;
    p.pos = muzzle;
    p.vel = fromAngle(ang) * wp.def.projectileSpeed;
    p.dmg = w.rng.range(wp.def.dmgMin, wp.def.dmgMax);
    p.dmgType = wp.def.dmgType;
    p.ownerFaction = (int)s.faction;
    p.family = wp.def.family;
    p.ttl = wp.def.range / wp.def.projectileSpeed + 0.1f;
    p.splashRadius = wp.def.splashRadius;
    p.disableChance = wp.def.disableChance;
    p.homingTargetId = (target && wp.def.family == WeaponFamily::Missile) ? target->id : -1;
    w.projectiles.push_back(p);
    w.fx.push_back({muzzle, fireDir, 24.0f, 4.0f, wp.def.family, FireMode::Projectile, 0.08f});
    return true;
}

inline void updateWeapons(World& w, Ship& s, float dt) {
    Ship* tgt = (s.targetId >= 0) ? w.find(s.targetId) : nullptr;
    if (!tgt || !tgt->alive || !hostile(s.faction, tgt->faction)) tgt = nearestHostile(w, s);
    for (auto& wp : s.weapons) {
        wp.tickThermal(dt);
        if (!wp.readyToFire()) continue;
        if (s.energy < wp.def.energyPerShot) continue;
        if (wp.def.apCost > 0.0f && s.ap < wp.def.apCost) continue;
        float fireDir = weaponFireDir(s, wp);
        bool fired = false;
        if (wp.def.mode == FireMode::Projectile) {
            // only shoot if the target lies within this weapon's arc
            if (tgt) {
                MountArc arc = arcFor(wp.mount);
                float center = s.heading + degToRad(arc.centerDeg);
                Vec2 v = tgt->pos - s.pos;
                if (length(v) <= wp.def.range &&
                    std::fabs(wrapPi(angleOf(v) - center)) <= degToRad(arc.halfWidthDeg))
                    fired = fireProjectile(w, s, wp, angleOf(v), tgt);
            }
        } else {
            fired = fireCone(w, s, wp, fireDir); // Cone or Radial
        }
        if (fired) {
            s.energy -= wp.def.energyPerShot;
            s.ap = clampf(s.ap - wp.def.apCost, 0.0f, s.apMax + 10.0f);
            wp.onFired(s.gunCooldownMult());
        }
    }
}

// ---- AI -----------------------------------------------------------------

inline void computeControl(World& w, Ship& s) {
    Ship* tgt = nullptr;
    if (s.targetId >= 0) { Ship* t = w.find(s.targetId); if (t && t->alive && hostile(s.faction, t->faction)) tgt = t; }
    if (!tgt) tgt = nearestHostile(w, s);
    if (!tgt) { s.throttle = 0.0f; s.targetId = -1; return; }
    s.targetId = tgt->id;

    Vec2 to = tgt->pos - s.pos;
    float dist = length(to); if (dist < 1e-3f) dist = 1e-3f;
    Vec2 dir = to / dist;
    float faceHeading = angleOf(dir);
    s.aimDir = faceHeading; // AI concentrates fire on its target

    switch (s.ai) {
        case AIStyle::Zealot: s.desiredHeading = faceHeading; s.throttle = 1.0f; break;
        case AIStyle::Swarm:  s.desiredHeading = faceHeading; s.throttle = 1.0f; break;
        case AIStyle::Sniper: {
            float r = s.maxFrontRange(); s.desiredHeading = faceHeading;
            s.throttle = dist < r * 0.85f ? -0.7f : (dist > r ? 0.5f : 0.0f); break;
        }
        case AIStyle::Orbiter: {
            float radius = s.maxAnyRange() * 0.6f;
            Vec2 move = perp(dir) + dir * clampf((dist - radius) * 0.004f, -1.0f, 1.0f);
            s.desiredHeading = angleOf(move); s.throttle = 1.0f; break;
        }
        case AIStyle::Skirmisher: {
            float kite = s.maxAnyRange() * 0.7f;
            if (dist < kite)             { s.desiredHeading = angleOf(dir * -1.0f); s.throttle = 1.0f; }
            else if (dist > kite * 1.4f) { s.desiredHeading = faceHeading;          s.throttle = 1.0f; }
            else                         { s.desiredHeading = angleOf(perp(dir));   s.throttle = 0.6f; }
            break;
        }
        default: { // Charger / AllyGuard
            float opt = s.maxFrontRange() * 0.7f; s.desiredHeading = faceHeading;
            s.throttle = dist > opt ? 1.0f : (dist < opt * 0.6f ? -0.6f : 0.15f); break;
        }
    }
}

// ---- Power / movement / projectiles -------------------------------------

inline void updatePower(Ship& s, float dt) {
    s.energy = clampf(s.energy + s.reactor.output * dt, 0.0f, s.reactor.capacity);
    float demand = s.computer.draw;
    if (std::fabs(s.throttle) > 0.01f) demand += s.engine.draw;
    bool regenning = s.shield.value < s.shield.max && s.shield.type != ShieldType::None;
    if (regenning) demand += s.shield.draw;
    float need = demand * dt;
    if (s.energy >= need) { s.energy -= need; s.powerFactor = 1.0f; }
    else { s.powerFactor = need > 1e-6f ? s.energy / need : 1.0f; s.energy = 0.0f; }
    if (regenning) s.shield.value = clampf(s.shield.value + s.shield.regen * dt * s.powerFactor, 0.0f, s.shield.max);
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

inline void updateProjectiles(World& w, float dt) {
    for (auto& p : w.projectiles) {
        if (p.dead) continue;
        if (p.homingTargetId >= 0) {
            Ship* t = w.find(p.homingTargetId);
            if (t && t->alive) {
                float speed = length(p.vel);
                float cur = angleOf(p.vel);
                float dd = angleDelta(cur, angleOf(t->pos - p.pos));
                p.vel = fromAngle(cur + clampf(dd, -3.5f * dt, 3.5f * dt)) * speed;
            }
        }
        p.pos += p.vel * dt; p.ttl -= dt;
        if (p.ttl <= 0.0f) { p.dead = true; continue; }
        for (auto& s : w.ships) {
            if (!s.alive || !hostile((Faction)p.ownerFaction, s.faction)) continue;
            float rr = (s.hull.radius + p.radius);
            if (lengthSq(s.pos - p.pos) <= rr * rr) {
                applyDamage(s, p.dmg, p.dmgType);
                maybeDisable(w, s, p.disableChance);
                if (p.splashRadius > 0.0f)
                    for (auto& o : w.ships) {
                        if (!o.alive || o.id == s.id || !hostile((Faction)p.ownerFaction, o.faction)) continue;
                        if (lengthSq(o.pos - p.pos) <= p.splashRadius * p.splashRadius)
                            applyDamage(o, p.dmg * 0.5f, p.dmgType);
                    }
                p.dead = true; break;
            }
        }
    }
    size_t n = 0;
    for (auto& p : w.projectiles) if (!p.dead) w.projectiles[n++] = p;
    w.projectiles.resize(n);
}

inline void updateFx(World& w, float dt) {
    for (auto& f : w.fx) f.life -= dt;
    size_t n = 0;
    for (auto& f : w.fx) if (f.life > 0.0f) w.fx[n++] = f;
    w.fx.resize(n);
}

// ---- Stepping -----------------------------------------------------------

inline void stepWorld(World& w, float dt) {
    for (auto& s : w.ships) {
        if (!s.alive) continue;
        if (s.faction != Faction::Player && s.ai != AIStyle::None) computeControl(w, s);
        updatePower(s, dt);
        updateMovement(s, dt);
    }
    for (auto& s : w.ships) if (s.alive) updateWeapons(w, s, dt);
    updateProjectiles(w, dt);
    updateFx(w, dt);
    w.time += dt;
}

// Turn layer -------------------------------------------------------------

inline void startPlanning(World& w) {
    w.phase = Phase::Planning;
    for (auto& s : w.ships) if (s.alive) s.resetAP();
}
inline void beginResolve(World& w) {
    w.phase = Phase::Resolving;
    w.resolveLeft = w.turnDuration;
}
// Drive the world for one rendered frame given the current phase.
inline void advance(World& w, float dt) {
    if (w.phase == Phase::Resolving) {
        stepWorld(w, dt);
        w.resolveLeft -= dt;
        if (w.resolveLeft <= 0.0f) { w.turn++; startPlanning(w); }
    } else if (w.phase == Phase::RealTime) {
        stepWorld(w, dt);
    }
}

// Headless helper: run continuous real-time until one side is gone or timeout.
inline int runBattle(World& w, float dt, float maxTime) {
    while (w.time < maxTime) {
        stepWorld(w, dt);
        bool fr = false, en = false;
        for (auto& s : w.ships) { if (!s.alive) continue; if (s.faction == Faction::Enemy) en = true; else fr = true; }
        if (!en) return fr ? 1 : 0;
        if (!fr) return -1;
    }
    return 0;
}

} // namespace sim
