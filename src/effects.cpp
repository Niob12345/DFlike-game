#include "hextactics/effects.hpp"

namespace ht {

EffectKind effectKindFromString(const std::string& s) {
    if (s == "heal" || s == "healOverTime") return EffectKind::HealOverTime;
    if (s == "slow")        return EffectKind::Slow;
    if (s == "attackMod")   return EffectKind::AttackMod;
    if (s == "defenseMod")  return EffectKind::DefenseMod;
    if (s == "stun")        return EffectKind::Stun;
    if (s == "taunt")       return EffectKind::Taunt;
    if (s == "stealth")     return EffectKind::Stealth;
    if (s == "damageTakenMod") return EffectKind::DamageTakenMod;
    if (s == "reflect")     return EffectKind::Reflect;
    return EffectKind::DamageOverTime; // default / "damageOverTime"
}

const char* effectKindToString(EffectKind k) {
    switch (k) {
        case EffectKind::HealOverTime: return "heal";
        case EffectKind::Slow:         return "slow";
        case EffectKind::AttackMod:    return "attackMod";
        case EffectKind::DefenseMod:   return "defenseMod";
        case EffectKind::Stun:         return "stun";
        case EffectKind::Taunt:        return "taunt";
        case EffectKind::Stealth:      return "stealth";
        case EffectKind::DamageTakenMod: return "damageTakenMod";
        case EffectKind::Reflect:      return "reflect";
        case EffectKind::DamageOverTime: default: return "damageOverTime";
    }
}

StatusCatalog StatusCatalog::defaults() {
    StatusCatalog c;
    // Damage over time — a tile of fire or a fire spell leaves this behind.
    c.add({"burning",   EffectKind::DamageOverTime, 18.0, "fire",      3.0, 3, "Burning"});
    c.add({"poisoned",  EffectKind::DamageOverTime, 10.0, "arcane",    5.0, 5, "Poisoned"});
    // Heal over time — a healing tile / sanctum.
    c.add({"regen",     EffectKind::HealOverTime,   20.0, "",          0.0, 1, "Regenerating"});
    // Movement debuffs — liquid, ice, or map-wide cold.
    c.add({"chilled",   EffectKind::Slow,           0.40, "",          0.0, 1, "Chilled"});
    c.add({"mired",     EffectKind::Slow,           0.55, "",          0.0, 1, "Mired"});
    // Combat buffs / debuffs.
    c.add({"rallied",   EffectKind::AttackMod,      15.0, "",          0.0, 3, "Rallied"});
    c.add({"weakened",  EffectKind::DefenseMod,     -8.0, "",          0.0, 3, "Weakened"});
    // Hard crowd control.
    c.add({"stunned",   EffectKind::Stun,            0.0, "",          1.5, 1, "Stunned"});
    // Threat / positioning.
    c.add({"taunting",  EffectKind::Taunt,           0.0, "",          3.0, 1, "Taunting"});
    c.add({"hidden",    EffectKind::Stealth,         0.0, "",          4.0, 1, "Hidden"});
    // Break / stagger: takes extra damage. Reflect: returns damage to attackers.
    c.add({"exposed",   EffectKind::DamageTakenMod,  0.35, "",         4.0, 3, "Exposed"});
    c.add({"spikes",    EffectKind::Reflect,         0.30, "",         5.0, 1, "Spiked"});
    // Passive "tough": permanent damage reduction (negative damage-taken mod).
    c.add({"hardened",  EffectKind::DamageTakenMod, -0.25, "",         0.0, 1, "Hardened"});
    return c;
}

void applyStatus(std::vector<ActiveStatus>& list, const StatusEffectDef* def,
                 double durationOverride) {
    if (!def) return;
    double dur = (durationOverride <= kUseDefDuration / 2) ? def->duration : durationOverride;
    double rem = (dur <= 0.0) ? -1.0 : dur; // <= 0 → permanent until removed

    for (auto& s : list) {
        if (s.def == def) {
            // Refresh: keep the longer remaining time; a permanent one stays permanent.
            if (s.remaining < 0.0 || rem < 0.0) s.remaining = -1.0;
            else s.remaining = std::max(s.remaining, rem);
            if (s.stacks < def->maxStacks) ++s.stacks;
            return;
        }
    }
    list.push_back(ActiveStatus{def, rem, 1});
}

} // namespace ht
