#include "hextactics/damage.hpp"
#include <stdexcept>
#include <algorithm>

namespace ht {

const DamageType& DamageCatalog::get(const std::string& id) const {
    auto it = types_.find(id);
    if (it == types_.end())
        throw std::runtime_error("unknown damage type: " + id);
    return it->second;
}

DamageCatalog DamageCatalog::defaults() {
    DamageCatalog c;
    // Physical family — mitigated by armour.
    c.add({"piercing",    true,  "Piercing"});
    c.add({"slashing",    true,  "Slashing"});
    c.add({"bludgeoning", true,  "Bludgeoning"});
    // Magical / elemental family — mitigated by per-type resistance.
    c.add({"arcane",      false, "Arcane"});
    c.add({"fire",        false, "Fire"});
    c.add({"ice",         false, "Ice"});
    c.add({"lightning",   false, "Lightning"});
    return c;
}

static double rollUnit(std::mt19937& rng) {
    return std::uniform_real_distribution<double>(0.0, 1.0)(rng);
}

HitResult resolveAttack(const DamageCatalog& cat, const Attack& atk,
                        const Defense& def, std::mt19937& rng) {
    HitResult res;

    // Facing scales the defender's ability to react: a frontal attack meets full
    // dodge/block, a flank meets less, a strike from directly behind meets none.
    double face = std::min(1.0, std::max(0.0, def.defenseFactor));

    // Dodge negates the hit entirely.
    if (def.dodgeChance > 0.0 && rollUnit(rng) < def.dodgeChance * face) {
        res.dodged = true;
        return res;
    }

    const DamageType& dt = cat.get(atk.type);
    double dmg = atk.amount;

    // Crit scales the base before mitigation.
    if (atk.critChance > 0.0 && rollUnit(rng) < atk.critChance) {
        res.crit = true;
        dmg *= atk.critMultiplier;
    }

    if (dt.physical) {
        // Armour is flat; penetration shaves it before it applies.
        double effArmor = std::max(0.0, def.armor - atk.penetration);
        dmg = std::max(0.0, dmg - effArmor);
    } else {
        // Resistance is a fraction with MGQ-style tiers: negative = weakness
        // (amplified), 0..1 = resist, exactly 1 = immune, above 1 = absorb —
        // the "damage" becomes negative and heals the target instead.
        double r = 0.0;
        auto it = def.resist.find(atk.type);
        if (it != def.resist.end()) r = it->second;
        r = std::max(-1.0, r - atk.penetration); // allow vulnerability (negative)
        r = std::min(2.0, r);                     // absorb caps at healing 100%
        dmg *= (1.0 - r);
        if (dmg <= 0.0) {                         // immune or absorbed
            res.absorbed = dmg < 0.0;
            res.damage = dmg;                     // negative = heal
            return res;
        }
    }

    // Block lands after mitigation, as a flat reduction (also scaled by facing).
    if (def.blockChance > 0.0 && rollUnit(rng) < def.blockChance * face) {
        res.blocked = true;
        dmg = std::max(0.0, dmg - def.blockAmount);
    }

    // Terrain cover applies as a multiplicative reduction.
    double cover = std::min(0.95, std::max(0.0, def.coverReduction));
    dmg *= (1.0 - cover);

    // Flank/rear strikes hit harder.
    dmg *= std::max(1.0, atk.flankMultiplier);

    res.damage = std::max(0.0, dmg);
    return res;
}

} // namespace ht
