// passive.hpp — always-on unit passives (TЗ §2.4 passives).
//
// A passive is a small data-driven rule: a trigger plus a status to apply. This
// covers the common cases (permanent self-buffs, on-hit riders, retaliation)
// while staying extensible — new passives are data, and genuinely new trigger
// kinds are the only thing that ever needs a code change.
#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace ht {

enum class PassiveTrigger {
    OnCreate,   // apply the status to self when the unit enters battle (auras/regen/tough)
    OnHit,      // when this unit lands a basic attack, apply the status to the victim
    OnHitTaken  // when this unit is hit, apply the status to the attacker (thorns-like)
};
PassiveTrigger passiveTriggerFromString(const std::string& s);

struct PassiveDef {
    std::string id;
    PassiveTrigger trigger = PassiveTrigger::OnCreate;
    std::string applyStatus;   // status id to apply when the trigger fires
    double chance = 1.0;       // 0..1 proc chance (OnHit/OnHitTaken)
    double duration = 0.0;     // <= 0 → permanent (OnCreate) / status default (procs)
    std::string display;
};

class PassiveCatalog {
public:
    void add(const PassiveDef& d) { defs_[d.id] = d; }
    const PassiveDef* find(const std::string& id) const {
        auto it = defs_.find(id);
        return it == defs_.end() ? nullptr : &it->second;
    }
    const std::unordered_map<std::string, PassiveDef>& all() const { return defs_; }
    static PassiveCatalog defaults();
private:
    std::unordered_map<std::string, PassiveDef> defs_;
};

} // namespace ht
