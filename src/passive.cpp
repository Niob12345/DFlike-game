#include "hextactics/passive.hpp"

namespace ht {

PassiveTrigger passiveTriggerFromString(const std::string& s) {
    if (s == "onHit")      return PassiveTrigger::OnHit;
    if (s == "onHitTaken") return PassiveTrigger::OnHitTaken;
    return PassiveTrigger::OnCreate;
}

PassiveCatalog PassiveCatalog::defaults() {
    PassiveCatalog c;
    // Permanent self-buffs applied on entering battle.
    c.add({"regeneration", PassiveTrigger::OnCreate, "regen",    1.0, 0.0, "Regeneration"});
    c.add({"tough",        PassiveTrigger::OnCreate, "hardened", 1.0, 0.0, "Tough"});
    c.add({"thorns",       PassiveTrigger::OnCreate, "spikes",   1.0, 0.0, "Thorns"});
    // On-hit riders.
    c.add({"ignite_on_hit",PassiveTrigger::OnHit,    "burning",  1.0, 0.0, "Igniting"});
    c.add({"sunder",       PassiveTrigger::OnHit,    "exposed",  0.5, 0.0, "Sundering"});
    return c;
}

} // namespace ht
