#include "hextactics/unit.hpp"

namespace ht {

Role roleFromString(const std::string& s) {
    if (s == "tank")    return Role::Tank;
    if (s == "support") return Role::Support;
    if (s == "special") return Role::Special;
    return Role::DPS;
}

TargetPolicy targetPolicyFromString(const std::string& s) {
    if (s == "lowestHp")    return TargetPolicy::LowestHp;
    if (s == "highestHp")   return TargetPolicy::HighestHp;
    if (s == "threat" || s == "mostThreat") return TargetPolicy::MostThreat;
    if (s == "lowestArmor") return TargetPolicy::LowestArmor;
    if (s == "highestArmor" || s == "tank") return TargetPolicy::HighestArmor;
    if (s == "fastest")     return TargetPolicy::Fastest;
    if (s == "boss")        return TargetPolicy::HighestHp;
    if (s == "role" || s == "preferRole")   return TargetPolicy::PreferRole;
    return TargetPolicy::Nearest;
}

SpCharge spChargeFromString(const std::string& s) {
    if (s == "offensive" || s == "onAttack") return SpCharge::Offensive;
    if (s == "defensive" || s == "onHit")    return SpCharge::Defensive;
    return SpCharge::Auto;
}

const char* roleToString(Role r) {
    switch (r) {
        case Role::Tank:    return "tank";
        case Role::Support: return "support";
        case Role::Special: return "special";
        case Role::DPS:     default: return "dps";
    }
}

} // namespace ht
