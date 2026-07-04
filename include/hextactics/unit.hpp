// unit.hpp — unit templates (data) and runtime instances (TЗ §2.3 / §2.4).
#pragma once
#include "hex.hpp"
#include "damage.hpp"
#include "effects.hpp"
#include "grid.hpp"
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

// How a unit chooses among the enemies it can hit (TЗ §4 — varied targeting).
enum class TargetPolicy {
    Nearest,       // closest (default)
    LowestHp,      // finish the wounded
    HighestHp,     // chip the toughest (also "the boss")
    MostThreat,    // whoever dealt this unit the most damage
    LowestArmor,   // softest target
    HighestArmor,  // crack the tank
    Fastest,       // stop the runners first
    PreferRole     // a chosen role first (e.g. mages), then nearest
};
TargetPolicy targetPolicyFromString(const std::string& s);

// How a unit's SP recovers (Arknights-style charge types): per second (auto),
// per basic attack landed (offensive), or per hit taken (defensive).
enum class SpCharge { Auto, Offensive, Defensive };
SpCharge spChargeFromString(const std::string& s);

// Immutable, data-driven definition of a unit kind (loaded from JSON).
struct UnitTemplate {
    std::string id;
    std::string name;
    Role role = Role::DPS;

    double maxHp = 100.0;
    double attack = 20.0;
    std::string damageType = "slashing";
    double penetration = 0.0;    // flat armour/resist ignored
    double critChance = 0.0;
    double critMultiplier = 1.5;

    double armor = 0.0;          // flat physical mitigation
    std::string armorClass;      // matchup class merged into `resist` at load (e.g. "heavy")
    // Per-type resistance: positive cuts incoming damage, negative amplifies it.
    std::unordered_map<std::string, double> resist;
    double dodgeChance = 0.0;
    double blockChance = 0.0;
    double blockAmount = 0.0;
    double weight = 1.0;         // heavier units are pushed/pulled less (TЗ §1)

    int attackRange = 1;         // in hexes (1 = melee)
    double attackInterval = 1.0; // seconds between auto-attacks (attack speed)
    double attackSplashRadius = 0; // >0 → basic attack bursts around the target (fireball)
    double attackSplashMult = 0.5; // fraction of damage dealt to splashed neighbours
    double moveSpeed = 1.0;      // move-cost units cleared per second
    // Arknights-style blocking: how many adjacent ground enemies this unit can
    // hold in melee at once (0 = enemies walk past; flyers are never blocked).
    int blockCount = 0;
    int deployCost = 5;          // DP cost to summon this unit
    double redeployTime = 8.0;   // seconds before this kind can redeploy after retreat/death

    // Unit class (data/classes.json): vanguard/defender/sniper/caster/medic/
    // support/specialist. The class seeds deploy kind, block count, SP charge,
    // resists and role perks; explicit template fields override it.
    std::string unitClass;
    DeployKind deployAs = DeployKind::Any; // which deploy tiles accept this unit
    double bonusVsFlying = 1.0;  // sniper perk: damage multiplier vs flyers
    bool healer = false;         // medic perk: "attacks" heal the most wounded ally

    // Per-status resistance: status id → 0..1 chance reduction (>= 1 = immune).
    std::unordered_map<std::string, double> statusResist;

    // Groundwork for passives (executed later; loaded and carried now).
    std::vector<std::string> passives;

    // Graphics hook: optional sprite/asset id (unused until art is added; the
    // renderer falls back to a primitive when empty).
    std::string sprite;

    // Levelling (TЗ §4): units start at `level`, gain XP in battle and grow up to
    // `levelCap` (100 for player units); enemies use a fixed level (cap 1000).
    // Each level scales hp and attack by `statsPerLevel`.
    int level = 1;
    int levelCap = 100;
    double statsPerLevel = 0.03;

    // Skills (player units) and SP economy.
    std::vector<std::string> skills;
    double spMax = 0.0;
    double spStart = 0.0;
    double spRegen = 1.0;       // SP per second (auto) or per attack/hit (offensive/defensive)
    SpCharge spCharge = SpCharge::Auto;

    // Enemy AI: hexes within this radius trigger aggro toward player units.
    int detectionRadius = 0;

    // Archetype capabilities (classic TD roles are stat combos + these flags).
    bool flying = false;   // ignores terrain (walls/holes/liquids), immune to holes
    double hpRegen = 0.0;  // self-heal per second

    // Targeting behaviour.
    TargetPolicy targetPolicy = TargetPolicy::Nearest;
    Role preferRole = Role::Support; // used when targetPolicy == PreferRole

    // Boss phases (TЗ §2.5): when HP falls to a fraction, apply a status to self
    // (enrage, reflect, …). Stored descending by threshold; triggered in order.
    struct Phase { double atHpFraction = 0.5; std::string applyStatus; };
    std::vector<Phase> phases;
};

// A queued skill activation. The player either casts immediately from the unit's
// current hex, or schedules it to fire when the unit reaches `at` along its route
// (TЗ §6 flow — plot a route, then mark where skills fire).
struct SkillOrder {
    std::string skillId;
    Hex at;                 // hex at which to fire (ignored when immediate)
    int dir = 0;            // facing direction index 0..5
    bool immediate = false; // fire as soon as ready, from wherever the unit is
    bool fired = false;
};

// Enemy movement behaviour.
enum class AIState { Advance, Aggro };

// A live unit on the battlefield.
struct Unit {
    int id = -1;                // unique runtime id
    const UnitTemplate* tmpl = nullptr;
    Faction faction = Faction::Defender;

    Hex pos;
    double hp = 0.0;
    double maxHp = 0.0;         // effective max after level scaling (set at creation)
    bool alive = true;

    // Levelling state.
    int level = 1;
    double xp = 0.0;
    std::unordered_map<std::string, int> skillLevel; // per-skill level (1..10)

    // Timers (seconds).
    double attackCooldown = 0.0;

    // Movement state. `waypoints` is the player's (or AI's) ordered intent;
    // `path` is the concrete hex route computed through them.
    std::vector<Hex> waypoints;
    std::vector<Hex> path;
    size_t pathIndex = 0;
    double moveProgress = 0.0;  // progress into the next tile, in move-cost units
    int facing = 0;             // last move direction (0..5), default skill aim

    // Skills / SP.
    std::vector<SkillOrder> skillOrders;
    std::unordered_map<std::string, double> skillCooldown; // id → seconds left
    std::unordered_map<std::string, int> skillChargeUsed;  // id → charges spent, refilled by cooldown
    double sp = 0.0;

    // Telegraphed casting: while castRemaining > 0 the unit is winding up a skill
    // (locked in place, footprint visible) and can be interrupted by a stun.
    std::string castingSkill;
    double castRemaining = 0.0;
    int castDir = 0;
    std::vector<Hex> castCells;  // telegraph footprint (for the view)
    bool casting() const { return !castingSkill.empty(); }

    // Active toggled aura (infinite duration until re-toggled or the unit dies).
    std::string auraEffect;
    int auraRadius = 0;
    int auraFaction = 0;         // 0 allies, 1 enemies, 2 all

    // Blocking (Arknights): attackers record who holds them; defenders count
    // how many they are currently holding (up to tmpl->blockCount).
    int blockedBy = -1;
    int blocking = 0;

    // Enemy AI.
    AIState ai = AIState::Advance;
    int aggroTarget = -1;       // id of the player unit being chased, or -1
    size_t wpCursor = 0;        // attacker: index into a fixed TD route
    size_t phaseIndex = 0;      // next boss phase to trigger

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
    bool stunned() const { return hasKind(EffectKind::Stun); }
    bool taunting() const { return hasKind(EffectKind::Taunt); }
    bool stealthed() const { return hasKind(EffectKind::Stealth); }
    bool hasKind(EffectKind k) const {
        for (const auto& s : statuses) if (s.def && s.def->kind == k) return true;
        return false;
    }
    // Damage-taken multiplier (armor break / stagger raise it above 1).
    double damageTakenMult() const {
        double m = 1.0;
        for (const auto& s : statuses)
            if (s.def && s.def->kind == EffectKind::DamageTakenMod) m += s.def->magnitude * s.stacks;
        return std::max(0.0, m);
    }
    // Fraction of incoming damage reflected back at the attacker.
    double reflectFraction() const {
        double f = 0.0;
        for (const auto& s : statuses)
            if (s.def && s.def->kind == EffectKind::Reflect) f += s.def->magnitude;
        return std::min(1.0, f);
    }
    // Threat: how much damage each enemy has dealt to this unit (for MostThreat).
    std::unordered_map<int, double> threatFrom;
    // Level scaling multiplier applied to hp and attack.
    double levelMult() const { return 1.0 + (level - 1) * tmpl->statsPerLevel; }
    double effAttack() const { return std::max(0.0, (tmpl->attack + attackDelta()) * levelMult()); }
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
