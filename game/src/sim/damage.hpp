// Damage types and shield types with a resistance matrix. This is what makes
// weapon choice and shield choice a rock-paper-scissors layer:
//   * A shield "good against" a damage type drains slowly when hit by it (holds
//     long); a shield "bad against" a type drains fast and collapses, exposing
//     the hull. EM overloads every shield.
#pragma once
#include "vec2.hpp"

namespace sim {

enum class DamageType { Kinetic, Energy, Explosive, EM, COUNT };
constexpr int DMG_COUNT = static_cast<int>(DamageType::COUNT);

enum class ShieldType { None, KineticDeflector, EnergyBarrier, ForceField, COUNT };
constexpr int SHIELD_COUNT = static_cast<int>(ShieldType::COUNT);

inline const char* damageName(DamageType d) {
    switch (d) {
        case DamageType::Kinetic:   return "Kinetic";
        case DamageType::Energy:    return "Energy";
        case DamageType::Explosive: return "Explosive";
        case DamageType::EM:        return "EM";
        default: return "?";
    }
}
inline const char* shieldName(ShieldType s) {
    switch (s) {
        case ShieldType::None:             return "None";
        case ShieldType::KineticDeflector: return "Kinetic";
        case ShieldType::EnergyBarrier:    return "Energy";
        case ShieldType::ForceField:       return "Force";
        default: return "?";
    }
}

// shieldDrain[shield][damage]: how much shield charge one point of that damage
// costs. <1 => shield resists (lasts long). >1 => shield is weak to it.
inline float shieldDrain(ShieldType s, DamageType d) {
    // rows: KineticDeflector, EnergyBarrier, ForceField     cols: Kin Ene Exp EM
    static const float table[3][DMG_COUNT] = {
        /* KineticDeflector */ {0.50f, 1.50f, 0.80f, 1.80f},
        /* EnergyBarrier    */ {1.50f, 0.50f, 1.10f, 1.80f},
        /* ForceField       */ {0.90f, 0.90f, 0.90f, 1.30f},
    };
    int si = static_cast<int>(s) - 1; // None has no row
    if (si < 0) return 1.0f;
    return table[si][static_cast<int>(d)];
}

} // namespace sim
