// Preset weapons and ship builds. This is placeholder data for the combat
// prototype — later it becomes data-driven (loaded from files) and hooked to
// the tech-level / market systems. Enemy archetypes each pair an AI style with
// a matching hull + weapon layout so their tactics read clearly in play.
#pragma once
#include "ship.hpp"
#include "world.hpp"

namespace sim {

// ---- Weapon catalogue ---------------------------------------------------

inline WeaponDef wpAutocannon() {
    WeaponDef d; d.name = "Autocannon"; d.cls = WeaponClass::Kinetic;
    d.dmgMin = 6; d.dmgMax = 10; d.range = 240; d.projectileSpeed = 620;
    d.cooldown = 0.22f; d.heatPerShot = 9; d.heatCapacity = 90; d.coolRate = 40;
    d.energyPerShot = 2.5f; d.spreadDeg = 4.5f;
    return d;
}
inline WeaponDef wpPulseLaser() {
    WeaponDef d; d.name = "Pulse Laser"; d.cls = WeaponClass::Energy;
    d.dmgMin = 10; d.dmgMax = 14; d.range = 340; d.projectileSpeed = 1400;
    d.cooldown = 0.5f; d.heatPerShot = 20; d.heatCapacity = 100; d.coolRate = 34;
    d.energyPerShot = 7; d.spreadDeg = 2.0f;
    return d;
}
inline WeaponDef wpHeavyBlaster() {
    WeaponDef d; d.name = "Heavy Blaster"; d.cls = WeaponClass::Energy;
    d.dmgMin = 26; d.dmgMax = 38; d.range = 300; d.projectileSpeed = 1000;
    d.cooldown = 1.1f; d.heatPerShot = 42; d.heatCapacity = 100; d.coolRate = 26;
    d.energyPerShot = 16; d.spreadDeg = 2.5f; d.splashRadius = 34;
    return d;
}
inline WeaponDef wpRailgun() {
    WeaponDef d; d.name = "Railgun"; d.cls = WeaponClass::Kinetic;
    d.dmgMin = 34; d.dmgMax = 46; d.range = 560; d.projectileSpeed = 1700;
    d.cooldown = 1.6f; d.heatPerShot = 55; d.heatCapacity = 100; d.coolRate = 22;
    d.energyPerShot = 20; d.spreadDeg = 1.0f;
    return d;
}
inline WeaponDef wpMissile() {
    WeaponDef d; d.name = "Missile Rack"; d.cls = WeaponClass::Missile;
    d.dmgMin = 40; d.dmgMax = 40; d.range = 620; d.projectileSpeed = 360;
    d.cooldown = 1.4f; d.heatPerShot = 30; d.heatCapacity = 100; d.coolRate = 20;
    d.energyPerShot = 10; d.spreadDeg = 1.0f; d.ammo = 12; d.splashRadius = 40;
    return d;
}
inline WeaponDef wpPDTurret() {
    WeaponDef d; d.name = "PD Turret"; d.cls = WeaponClass::Kinetic;
    d.dmgMin = 4; d.dmgMax = 7; d.range = 220; d.projectileSpeed = 900;
    d.cooldown = 0.15f; d.heatPerShot = 6; d.heatCapacity = 80; d.coolRate = 44;
    d.energyPerShot = 1.5f; d.spreadDeg = 5.0f; d.disableChance = 0.05f;
    return d;
}

inline WeaponInstance mount(WeaponDef d, Mount m) {
    WeaponInstance w; w.def = d; w.mount = m; return w;
}

// ---- Ship builds --------------------------------------------------------

// Player: a versatile corvette. Front punch, side broadsides, a rear PD turret,
// a beefy reactor and a level-3 computer for auto fire-control.
inline Ship makePlayerCorvette(int id) {
    Ship s; s.id = id; s.name = "Player Corvette"; s.faction = Faction::Player; s.ai = AIStyle::None;
    s.hull.maxHp = 300; s.hull.mass = 120; s.hull.radius = 18;
    s.reactor.output = 55; s.reactor.capacity = 160;
    s.computer.level = 3;
    s.engine.thrust = 12000; s.engine.turnRate = 2.8f;
    s.shield.max = 160; s.shield.regen = 18; s.shield.mitigation = 0.15f;
    s.weapons.push_back(mount(wpPulseLaser(), Mount::Front));
    s.weapons.push_back(mount(wpAutocannon(), Mount::Front));
    s.weapons.push_back(mount(wpHeavyBlaster(), Mount::Left));
    s.weapons.push_back(mount(wpHeavyBlaster(), Mount::Right));
    s.weapons.push_back(mount(wpMissile(), Mount::Front));
    s.weapons.push_back(mount(wpPDTurret(), Mount::Turret));
    s.spawn();
    return s;
}

// Ally frigate — supports the player, charges the nearest threat.
inline Ship makeAllyFrigate(int id) {
    Ship s; s.id = id; s.name = "Ally Frigate"; s.faction = Faction::Ally; s.ai = AIStyle::AllyGuard;
    s.hull.maxHp = 260; s.hull.mass = 110;
    s.reactor.output = 46; s.reactor.capacity = 130; s.computer.level = 2;
    s.engine.thrust = 11000; s.engine.turnRate = 2.7f;
    s.shield.max = 130; s.shield.regen = 15; s.shield.mitigation = 0.1f;
    s.weapons.push_back(mount(wpPulseLaser(), Mount::Front));
    s.weapons.push_back(mount(wpAutocannon(), Mount::Front));
    s.weapons.push_back(mount(wpPDTurret(), Mount::Turret));
    s.spawn();
    return s;
}

// --- Enemy archetypes, each with a distinct tactical identity ---

inline Ship makeEnemyBrawler(int id) {
    Ship s; s.id = id; s.name = "Brawler"; s.faction = Faction::Enemy; s.ai = AIStyle::Charger;
    s.hull.maxHp = 180; s.hull.mass = 100;
    s.reactor.output = 34; s.reactor.capacity = 90; s.computer.level = 1;
    s.engine.thrust = 10000; s.engine.turnRate = 2.6f;
    s.shield.max = 70; s.shield.regen = 10;
    s.weapons.push_back(mount(wpAutocannon(), Mount::Front));
    s.weapons.push_back(mount(wpPulseLaser(), Mount::Front));
    s.spawn();
    return s;
}
inline Ship makeEnemyOrbiter(int id) {
    Ship s; s.id = id; s.name = "Orbiter"; s.faction = Faction::Enemy; s.ai = AIStyle::Orbiter;
    s.hull.maxHp = 160; s.hull.mass = 90;
    s.reactor.output = 40; s.reactor.capacity = 100; s.computer.level = 2;
    s.engine.thrust = 11000; s.engine.turnRate = 3.0f;
    s.shield.max = 80; s.shield.regen = 12;
    s.weapons.push_back(mount(wpHeavyBlaster(), Mount::Left));
    s.weapons.push_back(mount(wpAutocannon(), Mount::Left));
    s.weapons.push_back(mount(wpPDTurret(), Mount::Right));
    s.spawn();
    return s;
}
inline Ship makeEnemySniper(int id) {
    Ship s; s.id = id; s.name = "Sniper"; s.faction = Faction::Enemy; s.ai = AIStyle::Sniper;
    s.hull.maxHp = 130; s.hull.mass = 95;
    s.reactor.output = 42; s.reactor.capacity = 120; s.computer.level = 2;
    s.engine.thrust = 9000; s.engine.turnRate = 2.2f;
    s.shield.max = 60; s.shield.regen = 10;
    s.weapons.push_back(mount(wpRailgun(), Mount::Front));
    s.spawn();
    return s;
}
inline Ship makeEnemySkirmisher(int id) {
    Ship s; s.id = id; s.name = "Skirmisher"; s.faction = Faction::Enemy; s.ai = AIStyle::Skirmisher;
    s.hull.maxHp = 120; s.hull.mass = 70;
    s.reactor.output = 38; s.reactor.capacity = 90; s.computer.level = 2;
    s.engine.thrust = 13000; s.engine.turnRate = 3.4f;
    s.shield.max = 60; s.shield.regen = 12;
    s.weapons.push_back(mount(wpAutocannon(), Mount::Rear));
    s.weapons.push_back(mount(wpMissile(), Mount::Rear));
    s.spawn();
    return s;
}
inline Ship makeEnemyZealot(int id) {
    Ship s; s.id = id; s.name = "Zealot"; s.faction = Faction::Enemy; s.ai = AIStyle::Zealot;
    s.hull.maxHp = 110; s.hull.mass = 80;
    s.reactor.output = 32; s.reactor.capacity = 70; s.computer.level = 1;
    s.engine.thrust = 14000; s.engine.turnRate = 3.2f;
    s.shield.max = 40; s.shield.regen = 8;
    s.weapons.push_back(mount(wpHeavyBlaster(), Mount::Front));
    s.spawn();
    return s;
}

} // namespace sim
