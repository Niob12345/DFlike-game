// effects.hpp — status effects on units (buffs / debuffs / DoT / HoT).
//
// Effects are data-driven: a small set of primitive *kinds* is combined and
// tuned entirely from data, so content (and mods) can define new burns, chills,
// rallies, regens, etc. without touching engine code. Hex tiles, temporary
// hazards (e.g. a patch of fire) and map-wide weather all apply units' status
// effects through this same system (TЗ §2.4 buffs/debuffs, stacking).
#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>

namespace ht {

// The primitive behaviours an effect can have. New tunings come from data; only
// a genuinely new mechanic needs a new kind here.
enum class EffectKind {
    DamageOverTime, // magnitude = damage per second (uses damageType)
    HealOverTime,   // magnitude = hp healed per second
    Slow,           // magnitude = fraction (0..1) of move speed removed
    AttackMod,      // magnitude = flat attack delta (negative = debuff)
    DefenseMod,     // magnitude = flat armor delta (negative = debuff)
    Stun,           // unit cannot move or attack while active
    Taunt,          // enemies must target this unit
    Stealth,        // this unit cannot be targeted
    DamageTakenMod, // magnitude = extra fraction of damage taken (armor break / stagger)
    Reflect         // magnitude = fraction of damage returned to the attacker
};

EffectKind effectKindFromString(const std::string& s);
const char* effectKindToString(EffectKind k);

// Immutable definition of a status effect (loaded from data).
struct StatusEffectDef {
    std::string id;
    EffectKind kind = EffectKind::DamageOverTime;
    double magnitude = 0.0;          // meaning depends on kind (see above)
    std::string damageType = "fire"; // DamageOverTime only
    double duration = 0.0;           // seconds; <= 0 means "until removed"
    int maxStacks = 1;               // how many times it can pile up
    std::string display;             // human-readable label
};

// Catalogue of known status effects.
class StatusCatalog {
public:
    void add(const StatusEffectDef& d) { defs_[d.id] = d; }
    bool has(const std::string& id) const { return defs_.count(id) > 0; }
    // Returns nullptr if the id is unknown (callers tolerate missing content).
    const StatusEffectDef* find(const std::string& id) const {
        auto it = defs_.find(id);
        return it == defs_.end() ? nullptr : &it->second;
    }
    const std::unordered_map<std::string, StatusEffectDef>& all() const { return defs_; }

    static StatusCatalog defaults();

private:
    // unordered_map keeps element addresses stable across inserts, so the
    // pointers handed out by find() stay valid for a battle's lifetime.
    std::unordered_map<std::string, StatusEffectDef> defs_;
};

// A live status riding on a unit.
struct ActiveStatus {
    const StatusEffectDef* def = nullptr;
    double remaining = -1.0; // seconds left; < 0 means it never expires on its own
    int stacks = 1;
};

// Apply (or refresh) a status on a unit's status list. Re-applying refreshes the
// remaining time and adds a stack up to maxStacks. `durationOverride` lets auras
// and weather impose a short refresh window independent of the def's own
// duration; pass the sentinel to use the def's duration.
constexpr double kUseDefDuration = -1e9;
void applyStatus(std::vector<ActiveStatus>& list, const StatusEffectDef* def,
                 double durationOverride = kUseDefDuration);

} // namespace ht
