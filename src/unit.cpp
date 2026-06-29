#include "hextactics/unit.hpp"

namespace ht {

Role roleFromString(const std::string& s) {
    if (s == "tank")    return Role::Tank;
    if (s == "support") return Role::Support;
    if (s == "special") return Role::Special;
    return Role::DPS;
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
