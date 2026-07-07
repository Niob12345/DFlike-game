// Preset weapons, ships and enemy races. Placeholder data for the prototype
// (data-driven later). Each enemy race has a distinct doctrine expressed through
// hull/shield/engine/weapon choices, so their tactics read clearly in play.
#pragma once
#include <vector>
#include "ship.hpp"
#include "world.hpp"

namespace sim {

// ======================= WEAPON CATALOGUE ===============================
// -- Beams: narrow, long, high damage, strong pierce (Energy) --
inline WeaponDef wpPulseLaser() {
    WeaponDef d; d.name="Pulse Laser"; d.family=WeaponFamily::Beam; d.dmgType=DamageType::Energy; d.mode=FireMode::Cone;
    d.dmgMin=9; d.dmgMax=13; d.range=380; d.coneHalfDeg=6; d.damageFar=0.7f; d.edgeFalloff=0.3f; d.pierce=0.85f;
    d.cooldown=0.45f; d.heatPerShot=18; d.heatCapacity=100; d.coolRate=34; d.energyPerShot=6; return d;
}
inline WeaponDef wpBeamLance() {
    WeaponDef d; d.name="Beam Lance"; d.family=WeaponFamily::Beam; d.dmgType=DamageType::Energy; d.mode=FireMode::Cone;
    d.dmgMin=30; d.dmgMax=42; d.range=620; d.coneHalfDeg=3.5f; d.damageFar=0.75f; d.edgeFalloff=0.2f; d.pierce=0.95f;
    d.cooldown=1.4f; d.heatPerShot=55; d.heatCapacity=100; d.coolRate=24; d.energyPerShot=20; d.apCost=1; return d;
}
inline WeaponDef wpArcCaster() {
    WeaponDef d; d.name="Arc Caster"; d.family=WeaponFamily::Beam; d.dmgType=DamageType::Energy; d.mode=FireMode::Cone;
    d.dmgMin=14; d.dmgMax=20; d.range=320; d.coneHalfDeg=14; d.damageFar=0.55f; d.edgeFalloff=0.5f; d.pierce=0.6f;
    d.cooldown=0.8f; d.heatPerShot=30; d.heatCapacity=100; d.coolRate=30; d.energyPerShot=11; return d;
}
// -- Kinetic: wide, short, high AoE, low pierce --
inline WeaponDef wpAutocannon() {
    WeaponDef d; d.name="Autocannon"; d.family=WeaponFamily::Kinetic; d.dmgType=DamageType::Kinetic; d.mode=FireMode::Cone;
    d.dmgMin=6; d.dmgMax=10; d.range=260; d.coneHalfDeg=16; d.damageFar=0.5f; d.edgeFalloff=0.5f; d.pierce=0.25f;
    d.cooldown=0.22f; d.heatPerShot=9; d.heatCapacity=90; d.coolRate=40; d.energyPerShot=2.5f; return d;
}
inline WeaponDef wpScattergun() {
    WeaponDef d; d.name="Scattergun"; d.family=WeaponFamily::Kinetic; d.dmgType=DamageType::Kinetic; d.mode=FireMode::Cone;
    d.dmgMin=12; d.dmgMax=18; d.range=170; d.coneHalfDeg=34; d.damageFar=0.35f; d.edgeFalloff=0.7f; d.pierce=0.15f;
    d.cooldown=0.6f; d.heatPerShot=24; d.heatCapacity=100; d.coolRate=34; d.energyPerShot=5; return d;
}
inline WeaponDef wpGatling() {
    WeaponDef d; d.name="Gatling"; d.family=WeaponFamily::Kinetic; d.dmgType=DamageType::Kinetic; d.mode=FireMode::Cone;
    d.dmgMin=5; d.dmgMax=8; d.range=220; d.coneHalfDeg=20; d.damageFar=0.45f; d.edgeFalloff=0.55f; d.pierce=0.2f;
    d.cooldown=0.12f; d.heatPerShot=7; d.heatCapacity=90; d.coolRate=46; d.energyPerShot=2; return d;
}
inline WeaponDef wpRailgun() {
    WeaponDef d; d.name="Railgun"; d.family=WeaponFamily::Kinetic; d.dmgType=DamageType::Kinetic; d.mode=FireMode::Cone;
    d.dmgMin=34; d.dmgMax=48; d.range=640; d.coneHalfDeg=2.5f; d.damageFar=0.85f; d.edgeFalloff=0.1f; d.pierce=0.4f;
    d.cooldown=1.7f; d.heatPerShot=55; d.heatCapacity=100; d.coolRate=22; d.energyPerShot=20; d.apCost=1; return d;
}
inline WeaponDef wpPDTurret() {
    WeaponDef d; d.name="PD Turret"; d.family=WeaponFamily::Kinetic; d.dmgType=DamageType::Kinetic; d.mode=FireMode::Cone;
    d.dmgMin=4; d.dmgMax=7; d.range=220; d.coneHalfDeg=30; d.damageFar=0.5f; d.edgeFalloff=0.5f; d.pierce=0.2f;
    d.cooldown=0.15f; d.heatPerShot=6; d.heatCapacity=80; d.coolRate=44; d.energyPerShot=1.5f; return d;
}
// -- Missiles: homing projectiles, ammo-limited, explosive splash --
inline WeaponDef wpMissileRack() {
    WeaponDef d; d.name="Missile Rack"; d.family=WeaponFamily::Missile; d.dmgType=DamageType::Explosive; d.mode=FireMode::Projectile;
    d.dmgMin=38; d.dmgMax=38; d.range=620; d.projectileSpeed=360; d.cooldown=1.3f; d.heatPerShot=30; d.heatCapacity=100;
    d.coolRate=20; d.energyPerShot=10; d.ammo=14; d.splashRadius=45; d.spreadDeg=1; return d;
}
inline WeaponDef wpTorpedo() {
    WeaponDef d; d.name="Torpedo"; d.family=WeaponFamily::Missile; d.dmgType=DamageType::Explosive; d.mode=FireMode::Projectile;
    d.dmgMin=90; d.dmgMax=90; d.range=700; d.projectileSpeed=240; d.cooldown=3.0f; d.heatPerShot=40; d.heatCapacity=100;
    d.coolRate=16; d.energyPerShot=18; d.ammo=5; d.splashRadius=70; d.spreadDeg=1; d.apCost=2; return d;
}
inline WeaponDef wpRocketPod() {
    WeaponDef d; d.name="Rocket Pod"; d.family=WeaponFamily::Missile; d.dmgType=DamageType::Explosive; d.mode=FireMode::Projectile;
    d.dmgMin=20; d.dmgMax=20; d.range=400; d.projectileSpeed=520; d.cooldown=0.5f; d.heatPerShot=16; d.heatCapacity=90;
    d.coolRate=30; d.energyPerShot=4; d.ammo=24; d.splashRadius=24; d.spreadDeg=5; return d;
}
// -- Special: radial / EM / utility --
inline WeaponDef wpEMPulse() {
    WeaponDef d; d.name="EM Pulse"; d.family=WeaponFamily::Special; d.dmgType=DamageType::EM; d.mode=FireMode::Radial;
    d.dmgMin=6; d.dmgMax=10; d.range=240; d.damageFar=0.6f; d.pierce=1.0f; d.cooldown=2.5f; d.heatPerShot=40;
    d.heatCapacity=100; d.coolRate=24; d.energyPerShot=16; d.apCost=2; d.disableChance=0.5f; return d;
}
inline WeaponDef wpNovaBlast() {
    WeaponDef d; d.name="Nova Blast"; d.family=WeaponFamily::Special; d.dmgType=DamageType::Energy; d.mode=FireMode::Radial;
    d.dmgMin=22; d.dmgMax=30; d.range=200; d.damageFar=0.4f; d.pierce=1.0f; d.cooldown=3.5f; d.heatPerShot=60;
    d.heatCapacity=100; d.coolRate=20; d.energyPerShot=26; d.apCost=3; return d;
}

inline WeaponInstance mount(WeaponDef d, Mount m) { WeaponInstance w; w.def=d; w.mount=m; return w; }

// ======================= SHIP BUILDS ====================================
inline Ship makePlayerCorvette(int id) {
    Ship s; s.id=id; s.name="Player Corvette"; s.race="Coalition"; s.faction=Faction::Player; s.ai=AIStyle::None;
    s.hull.maxHp=300; s.hull.mass=120; s.hull.radius=18;
    s.reactor.output=60; s.reactor.capacity=175; s.computer.level=3;
    s.engine.thrust=12000; s.engine.turnRate=2.8f;
    s.shield.type=ShieldType::ForceField; s.shield.max=160; s.shield.regen=18;
    s.apMax=7;
    s.weapons.push_back(mount(wpPulseLaser(),  Mount::Front));
    s.weapons.push_back(mount(wpAutocannon(),  Mount::Front));
    s.weapons.push_back(mount(wpBeamLance(),   Mount::Left));   // heavy beam broadside
    s.weapons.push_back(mount(wpScattergun(),  Mount::Right));  // kinetic broadside
    s.weapons.push_back(mount(wpMissileRack(), Mount::Front));
    s.weapons.push_back(mount(wpEMPulse(),     Mount::Turret));
    s.spawn(); return s;
}
inline Ship makeAllyFrigate(int id) {
    Ship s; s.id=id; s.name="Ally Frigate"; s.race="Coalition"; s.faction=Faction::Ally; s.ai=AIStyle::AllyGuard;
    s.hull.maxHp=260; s.hull.mass=110;
    s.reactor.output=48; s.reactor.capacity=140; s.computer.level=2;
    s.engine.thrust=11000; s.engine.turnRate=2.7f;
    s.shield.type=ShieldType::EnergyBarrier; s.shield.max=130; s.shield.regen=15;
    s.weapons.push_back(mount(wpPulseLaser(), Mount::Front));
    s.weapons.push_back(mount(wpArcCaster(),  Mount::Left));
    s.weapons.push_back(mount(wpPDTurret(),   Mount::Turret));
    s.spawn(); return s;
}

// --- Verai Swarm: speed & numbers, fragile, kinetic ---
inline Ship makeVeraiWasp(int id) {
    Ship s; s.id=id; s.name="Verai Wasp"; s.race="Verai"; s.faction=Faction::Enemy; s.ai=AIStyle::Swarm;
    s.hull.maxHp=70; s.hull.mass=45; s.hull.radius=11;
    s.reactor.output=30; s.reactor.capacity=60; s.computer.level=1;
    s.engine.thrust=15000; s.engine.turnRate=4.2f;
    s.shield.type=ShieldType::EnergyBarrier; s.shield.max=25; s.shield.regen=8;
    s.weapons.push_back(mount(wpGatling(), Mount::Front));
    s.spawn(); return s;
}
inline Ship makeVeraiDartling(int id) {
    Ship s = makeVeraiWasp(id); s.name="Verai Dartling"; s.hull.maxHp=55; s.engine.thrust=16500; s.engine.turnRate=4.6f;
    s.weapons.clear(); s.weapons.push_back(mount(wpAutocannon(), Mount::Front)); s.spawn(); return s;
}

// --- Kroog Dominion: armor, mass & raw power, slow ---
inline Ship makeKroogBastion(int id) {
    Ship s; s.id=id; s.name="Kroog Bastion"; s.race="Kroog"; s.faction=Faction::Enemy; s.ai=AIStyle::Charger;
    s.hull.maxHp=420; s.hull.mass=240; s.hull.radius=26;
    s.hull.armor[(int)DamageType::Kinetic]=0.25f; s.hull.armor[(int)DamageType::Energy]=0.1f;
    s.reactor.output=58; s.reactor.capacity=170; s.computer.level=2;
    s.engine.thrust=9000; s.engine.turnRate=1.4f;
    s.shield.type=ShieldType::ForceField; s.shield.max=220; s.shield.regen=16;
    s.apMax=8;
    s.weapons.push_back(mount(wpBeamLance(), Mount::Front));
    s.weapons.push_back(mount(wpRailgun(),   Mount::Front));
    s.weapons.push_back(mount(wpTorpedo(),   Mount::Left));
    s.spawn(); return s;
}
inline Ship makeKroogSledge(int id) {
    Ship s; s.id=id; s.name="Kroog Sledge"; s.race="Kroog"; s.faction=Faction::Enemy; s.ai=AIStyle::Charger;
    s.hull.maxHp=320; s.hull.mass=180; s.hull.radius=22;
    s.hull.armor[(int)DamageType::Kinetic]=0.2f;
    s.reactor.output=48; s.reactor.capacity=140; s.computer.level=1;
    s.engine.thrust=9500; s.engine.turnRate=1.7f;
    s.shield.type=ShieldType::ForceField; s.shield.max=140; s.shield.regen=12;
    s.weapons.push_back(mount(wpRailgun(),     Mount::Front));
    s.weapons.push_back(mount(wpMissileRack(), Mount::Front));
    s.spawn(); return s;
}

// --- Sivid Enclave: beam tech, energy shields, standoff ---
inline Ship makeSividLancer(int id) {
    Ship s; s.id=id; s.name="Sivid Lancer"; s.race="Sivid"; s.faction=Faction::Enemy; s.ai=AIStyle::Sniper;
    s.hull.maxHp=130; s.hull.mass=95; s.hull.radius=16;
    s.reactor.output=46; s.reactor.capacity=135; s.computer.level=2;
    s.engine.thrust=9000; s.engine.turnRate=2.2f;
    s.shield.type=ShieldType::EnergyBarrier; s.shield.max=90; s.shield.regen=14;
    s.weapons.push_back(mount(wpBeamLance(), Mount::Front));
    s.spawn(); return s;
}
inline Ship makeSividWarden(int id) {
    Ship s; s.id=id; s.name="Sivid Warden"; s.race="Sivid"; s.faction=Faction::Enemy; s.ai=AIStyle::Orbiter;
    s.hull.maxHp=160; s.hull.mass=100; s.hull.radius=17;
    s.reactor.output=44; s.reactor.capacity=120; s.computer.level=2;
    s.engine.thrust=10500; s.engine.turnRate=2.8f;
    s.shield.type=ShieldType::EnergyBarrier; s.shield.max=100; s.shield.regen=14;
    s.weapons.push_back(mount(wpArcCaster(),  Mount::Left));
    s.weapons.push_back(mount(wpPulseLaser(), Mount::Left));
    s.spawn(); return s;
}

// --- Klarg Raiders: hit-and-run, missiles, kinetic shields ---
inline Ship makeKlargCutter(int id) {
    Ship s; s.id=id; s.name="Klarg Cutter"; s.race="Klarg"; s.faction=Faction::Enemy; s.ai=AIStyle::Skirmisher;
    s.hull.maxHp=110; s.hull.mass=70; s.hull.radius=14;
    s.reactor.output=38; s.reactor.capacity=95; s.computer.level=2;
    s.engine.thrust=13500; s.engine.turnRate=3.4f;
    s.shield.type=ShieldType::KineticDeflector; s.shield.max=60; s.shield.regen=12;
    s.weapons.push_back(mount(wpAutocannon(), Mount::Rear));
    s.weapons.push_back(mount(wpRocketPod(),  Mount::Rear));
    s.spawn(); return s;
}
inline Ship makeKlargMarauder(int id) {
    Ship s; s.id=id; s.name="Klarg Marauder"; s.race="Klarg"; s.faction=Faction::Enemy; s.ai=AIStyle::Skirmisher;
    s.hull.maxHp=150; s.hull.mass=85; s.hull.radius=16;
    s.reactor.output=42; s.reactor.capacity=110; s.computer.level=2;
    s.engine.thrust=12500; s.engine.turnRate=3.0f;
    s.shield.type=ShieldType::KineticDeflector; s.shield.max=80; s.shield.regen=12;
    s.weapons.push_back(mount(wpMissileRack(), Mount::Rear));
    s.weapons.push_back(mount(wpScattergun(),  Mount::Rear));
    s.spawn(); return s;
}

// --- Morth Zealots: reckless rammers, explosive/kinetic ---
inline Ship makeMorthReaver(int id) {
    Ship s; s.id=id; s.name="Morth Reaver"; s.race="Morth"; s.faction=Faction::Enemy; s.ai=AIStyle::Zealot;
    s.hull.maxHp=140; s.hull.mass=85; s.hull.radius=15;
    s.hull.armor[(int)DamageType::Explosive]=0.2f;
    s.reactor.output=36; s.reactor.capacity=80; s.computer.level=1;
    s.engine.thrust=14000; s.engine.turnRate=3.2f;
    s.shield.type=ShieldType::KineticDeflector; s.shield.max=45; s.shield.regen=8;
    s.weapons.push_back(mount(wpScattergun(), Mount::Front));
    s.weapons.push_back(mount(wpRocketPod(),  Mount::Front));
    s.spawn(); return s;
}

// --- Nyx Weavers: EM disruptors, force shields, orbit-and-disable ---
inline Ship makeNyxDisruptor(int id) {
    Ship s; s.id=id; s.name="Nyx Disruptor"; s.race="Nyx"; s.faction=Faction::Enemy; s.ai=AIStyle::Orbiter;
    s.hull.maxHp=120; s.hull.mass=90; s.hull.radius=16;
    s.reactor.output=48; s.reactor.capacity=140; s.computer.level=3;
    s.engine.thrust=10500; s.engine.turnRate=2.9f;
    s.shield.type=ShieldType::ForceField; s.shield.max=90; s.shield.regen=14;
    s.apMax=8;
    s.weapons.push_back(mount(wpArcCaster(), Mount::Left));
    s.weapons.push_back(mount(wpEMPulse(),   Mount::Turret));
    s.spawn(); return s;
}

// ======================= WAVE BUILDERS ==================================
// A mixed skirmish showcasing several races and every AI doctrine.
inline void buildMixedWave(World& w) {
    w.ships.clear(); w.projectiles.clear(); w.fx.clear(); w.time = 0; w.turn = 1;
    Ship p = makePlayerCorvette(1); p.pos={0,0};
    Ship a = makeAllyFrigate(2);    a.pos={-90,40};
    w.ships.push_back(p); w.ships.push_back(a);
    int id = 10;
    Ship e1 = makeKroogBastion(id++);   e1.pos={780,0};
    Ship e2 = makeSividLancer(id++);    e2.pos={950,-220};
    Ship e3 = makeKlargCutter(id++);    e3.pos={600,320};
    Ship e4 = makeVeraiWasp(id++);      e4.pos={520,-260};
    Ship e5 = makeVeraiDartling(id++);  e5.pos={560,-320};
    Ship e6 = makeMorthReaver(id++);    e6.pos={700,260};
    Ship e7 = makeNyxDisruptor(id++);   e7.pos={880,180};
    w.ships.push_back(e1); w.ships.push_back(e2); w.ships.push_back(e3);
    w.ships.push_back(e4); w.ships.push_back(e5); w.ships.push_back(e6); w.ships.push_back(e7);
    startPlanning(w);
}

} // namespace sim
