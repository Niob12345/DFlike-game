// damage.hpp — data-driven damage types and combat resolution (TЗ §2.4).
//
// Damage types are identified by string, not a fixed enum, so mods can add new
// types (e.g. "acid", "holy") purely in data without touching core code
// (TЗ §7 — add new damage types without core changes). Each type declares
// whether it is mitigated by armour (physical) or by resistance (magical).
#pragma once
#include <string>
#include <unordered_map>
#include <random>

namespace ht {

// One entry in the damage-type catalogue.
struct DamageType {
    std::string id;            // "piercing", "fire", ...
    bool physical = true;      // physical → reduced by armour; else by resist
    std::string display;       // human-readable label
    // MGQ-style coating: elemental hits deposit this hex element on the
    // target's tile, feeding the hex-element engine (tiers + reactions —
    // e.g. lightning onto a wet tile conducts, fire onto oil ignites).
    std::string element = "";
    double elementAmount = 0.35;
};

// The catalogue of known damage types, loaded from data.
class DamageCatalog {
public:
    void add(const DamageType& t) { types_[t.id] = t; }
    bool has(const std::string& id) const { return types_.count(id) > 0; }
    const DamageType& get(const std::string& id) const;
    const std::unordered_map<std::string, DamageType>& all() const { return types_; }

    // A minimal default catalogue, used when no data file is supplied.
    static DamageCatalog defaults();

private:
    std::unordered_map<std::string, DamageType> types_;
};

// The attacking side of a single hit.
struct Attack {
    double amount = 0.0;          // base damage before mitigation
    std::string type = "slashing";
    double penetration = 0.0;     // flat armour/resist ignored
    double critChance = 0.0;      // 0..1
    double critMultiplier = 1.5;
    double flankMultiplier = 1.0; // >1 when striking a target's flank/rear
};

// The defending side of a single hit.
struct Defense {
    double armor = 0.0;                                   // flat physical mitigation
    std::unordered_map<std::string, double> resist;       // per-type, 0..1 (or >1 vulnerability as negative)
    double dodgeChance = 0.0;                              // 0..1, chance to take zero
    double blockChance = 0.0;                              // 0..1
    double blockAmount = 0.0;                              // flat reduction when a block lands
    double coverReduction = 0.0;                           // 0..1 from terrain cover
    double defenseFactor = 1.0;                            // scales dodge/block by facing (0 = struck from behind)
};

// Outcome of resolving one attack against one defender. `damage` can be
// NEGATIVE when the defender absorbs the element (MGQ-style tier): the hit
// heals instead of harming.
struct HitResult {
    double damage = 0.0;
    bool dodged = false;
    bool blocked = false;
    bool crit = false;
    bool absorbed = false;   // resist > 1 turned the hit into healing
};

// Resolve a single attack. `rng` drives the crit/dodge/block rolls so battles
// are reproducible from a seed (deterministic combat per TЗ design).
HitResult resolveAttack(const DamageCatalog& cat, const Attack& atk,
                        const Defense& def, std::mt19937& rng);

} // namespace ht
