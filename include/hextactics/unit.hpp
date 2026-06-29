// unit.hpp — unit templates (data) and runtime instances (TЗ §2.3 / §2.4).
#pragma once
#include "hex.hpp"
#include "damage.hpp"
#include "effects.hpp"
#include <string>
#include <unordered_map>
#include <algorithm>

namespace ht {

// Tactical role, used for deploy filtering and AI targeting priorities.
enum class Role { Tank, DPS, Support, Special };
Role roleFromString(const std::string& s);
const char* roleToString(Role r);

// Which side a unit fights for. Defenders are the player's operators; attackers
// are the incoming waves that try to reach the goal (Arknights-style defence).
enum class Faction { Defender, Attacker };

// Immutable, data-driven definition of a unit kind (loaded from JSON).
struct UnitTemplate {
    std::string id;
    std::string name;
    Role role = Role::DPS;

    double maxHp = 100.0;
    double attack = 20.0;
    std::string damageType = "slashing";
    double penetration = 0.0;
    double critChance = 0.0;
    double critMultiplier = 1.5;

    double armor = 0.0;
    std::unordered_map<std::string, double> resist;
    double dodgeChance = 0.0;
    double blockChance = 0.0;
    double blockAmount = 0.0;

    int attackRange = 1;        // in hexes (1 = melee)
    double attackInterval = 1.0;// seconds between auto-attacks
    double moveSpeed = 1.0;     // move-cost units cleared per second
    int blockCount = 0;         // how many attackers this unit can physically block
    int deployCost = 5;         // deployment points to place this unit
};

// A live unit on the battlefield.
struct Unit {
    int id = -1;                // unique runtime id
    const UnitTemplate* tmpl = nullptr;
    Faction faction = Faction::Defender;

    Hex pos;
    double hp = 0.0;
    bool alive = true;

    // Timers (seconds).
    double attackCooldown = 0.0;

    // Movement state (attackers walk a path toward the goal).
    std::vector<Hex> path;
    size_t pathIndex = 0;
    double moveProgress = 0.0;  // progress into the next tile, in move-cost units

    int blockedBy = -1;         // attacker: id of the defender blocking it, or -1
    int blockingCount = 0;      // defender: how many attackers it currently blocks

    // Active buffs / debuffs / DoTs imposed by skills, tiles or weather.
    std::vector<ActiveStatus> statuses;

    // --- Effective stats (base template modified by active statuses) --------
    double slowMultiplier() const {
        double m = 1.0;
        for (const auto& s : statuses)
            if (s.def && s.def->kind == EffectKind::Slow)
                m *= (1.0 - std::min(0.95, std::max(0.0, s.def->magnitude)));
        return m;
    }
    double attackDelta() const {
        double d = 0.0;
        for (const auto& s : statuses)
            if (s.def && s.def->kind == EffectKind::AttackMod)
                d += s.def->magnitude * s.stacks;
        return d;
    }
    double armorDelta() const {
        double d = 0.0;
        for (const auto& s : statuses)
            if (s.def && s.def->kind == EffectKind::DefenseMod)
                d += s.def->magnitude * s.stacks;
        return d;
    }
    bool stunned() const {
        for (const auto& s : statuses)
            if (s.def && s.def->kind == EffectKind::Stun) return true;
        return false;
    }
    double effAttack() const { return std::max(0.0, tmpl->attack + attackDelta()); }
    double effArmor()  const { return std::max(0.0, tmpl->armor + armorDelta()); }
    double effMoveSpeed() const { return tmpl->moveSpeed * slowMultiplier(); }

    Attack makeAttack() const {
        Attack a;
        a.amount = effAttack();
        a.type = tmpl->damageType;
        a.penetration = tmpl->penetration;
        a.critChance = tmpl->critChance;
        a.critMultiplier = tmpl->critMultiplier;
        return a;
    }
    Defense makeDefense(double cover) const {
        Defense d;
        d.armor = effArmor();
        d.resist = tmpl->resist;
        d.dodgeChance = tmpl->dodgeChance;
        d.blockChance = tmpl->blockChance;
        d.blockAmount = tmpl->blockAmount;
        d.coverReduction = cover;
        return d;
    }
};

} // namespace ht
