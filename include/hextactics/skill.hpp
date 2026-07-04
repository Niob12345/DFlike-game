// skill.hpp — player-activated abilities (TЗ §2.4 — active skills).
//
// Skills are data-driven and Arknights-like: each declares a *shape* — a set of
// hex offsets (authored facing direction 0) each with a damage multiplier — and
// is fired in a chosen direction from the caster's current hex. The per-offset
// multiplier is what a renderer shades darker for harder-hitting cells (e.g. a
// 3-hex line that hits 120% / 80% / 80%).
//
// Skills are powered by SP, which a unit accumulates over time (the 1-second
// base tick governs SP gain and cooldowns alike). Only the player casts skills;
// enemies rely on basic attacks.
#pragma once
#include "hex.hpp"
#include "effects.hpp"
#include <string>
#include <vector>
#include <unordered_map>

namespace ht {

// One cell of a skill's area, relative to the caster, in canonical facing 0.
struct SkillCell {
    Hex offset;              // (1,0) = one hex "forward"
    double multiplier = 1.0; // fraction of the caster's attack dealt here
    std::string effect;      // optional status applied to whoever stands here
    std::string damageType;  // optional per-cell damage type (multi-element skills)
};

// Immutable, data-driven definition of a skill.
struct SkillDef {
    std::string id;
    std::string name;
    double spCost = 10.0;          // SP consumed per cast
    double cooldown = 1.0;         // seconds before it can fire again
    double castTime = 0.0;         // wind-up before it resolves (telegraphed; 0 = instant)
    double levelScale = 0.06;      // per-skill-level damage bonus (TЗ §5, levels 1..10)
    std::string damageType = "";   // empty → use the caster's own damage type
    std::string applyEffect = "";  // optional status applied to those hit
    double effectDuration = 0.0;   // override duration for the applied effect
    std::string selfEffect = "";   // optional status applied to the caster (taunt/stealth/buffs)
    double selfEffectDuration = 0.0;
    std::string groundEffect = ""; // optional temporary hex status hazard left behind
    double groundDuration = 0.0;
    std::string groundElement = "";// optional hex element deposited on struck cells
    double groundAmount = 1.0;     // intensity added per struck cell
    int groundRadius = 0;          // splash radius of the element
    // Displacement (TЗ §2.4): shove targets away from / pull toward the caster.
    enum class Push { None, Away, Toward } push = Push::None;
    int pushDistance = 0;
    // MGQ-style skill texture: `hits` strikes per cell (each rolls crit/dodge
    // independently), `effectChance` gates the applied status, and
    // `drainFraction` heals the caster for that share of damage dealt.
    int hits = 1;
    double effectChance = 1.0;
    double drainFraction = 0.0;
    // Charge stacks (Arknights): the skill banks up to `charges` uses; the
    // cooldown refills one spent charge at a time.
    int charges = 1;
    // Toggled aura (TЗ §3 — infinite duration): while active, continuously applies
    // `auraEffect` to units within `auraRadius` of the caster.
    std::string auraEffect;
    int auraRadius = 0;
    enum class AuraFaction { Allies, Enemies, All } auraFaction = AuraFaction::Allies;
    std::vector<SkillCell> shape;  // cells, authored along direction 0
    std::string display;
};

// Catalogue of skills, loaded from data.
class SkillCatalog {
public:
    void add(const SkillDef& s) { defs_[s.id] = s; }
    bool has(const std::string& id) const { return defs_.count(id) > 0; }
    const SkillDef* find(const std::string& id) const {
        auto it = defs_.find(id);
        return it == defs_.end() ? nullptr : &it->second;
    }
    const std::unordered_map<std::string, SkillDef>& all() const { return defs_; }
    static SkillCatalog defaults();
private:
    std::unordered_map<std::string, SkillDef> defs_;
};

// A resolved target cell: an absolute hex plus its damage multiplier. The
// preview a renderer draws (and what execution iterates) is exactly this list.
struct SkillTargetCell {
    Hex hex;
    double multiplier;
    std::string effect;
    std::string damageType;
};

// Resolve a skill's footprint from `origin` aimed along direction index `dir`.
std::vector<SkillTargetCell> resolveSkillArea(const SkillDef& def, const Hex& origin, int dir);

} // namespace ht
