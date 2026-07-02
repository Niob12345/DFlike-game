#include "hextactics/skill.hpp"

namespace ht {

std::vector<SkillTargetCell> resolveSkillArea(const SkillDef& def, const Hex& origin, int dir) {
    std::vector<SkillTargetCell> out;
    out.reserve(def.shape.size());
    for (const auto& cell : def.shape)
        out.push_back({origin + hexRotate(cell.offset, dir), cell.multiplier,
                       cell.effect, cell.damageType});
    return out;
}

SkillCatalog SkillCatalog::defaults() {
    SkillCatalog c;

    // Lance: a 3-hex line "forward" — the head hits hardest, the tail less.
    // (The example from the brief: 120% / 80% / 80%.)
    {
        SkillDef s;
        s.id = "lance"; s.name = "Piercing Lance"; s.display = "Piercing Lance";
        s.spCost = 12; s.cooldown = 2.0; s.damageType = "piercing";
        s.shape = { {Hex(1,0), 1.2, "", ""}, {Hex(2,0), 0.8, "", ""}, {Hex(3,0), 0.8, "", ""} };
        c.add(s);
    }
    // Firestorm: the forward hex plus its flanks, leaves burning ground.
    {
        SkillDef s;
        s.id = "firestorm"; s.name = "Firestorm"; s.display = "Firestorm";
        s.spCost = 18; s.cooldown = 3.0; s.damageType = "fire";
        s.applyEffect = "burning"; s.groundEffect = "burning"; s.groundDuration = 4.0;
        s.shape = { {Hex(1,0), 1.0, "", ""}, {Hex(1,-1), 0.7, "", ""}, {Hex(2,-1), 0.7, "", ""} };
        c.add(s);
    }
    // Smite: a single heavy strike on the hex ahead.
    {
        SkillDef s;
        s.id = "smite"; s.name = "Smite"; s.display = "Smite";
        s.spCost = 10; s.cooldown = 1.0; s.damageType = "";
        s.applyEffect = "stunned"; s.effectDuration = 1.0;
        s.shape = { {Hex(1,0), 1.6, "", ""} };
        c.add(s);
    }
    // Shove: light hit that knocks the target two hexes away (into a hole, ideally).
    {
        SkillDef s;
        s.id = "shove"; s.name = "Shove"; s.display = "Shove";
        s.spCost = 8; s.cooldown = 1.5; s.damageType = "bludgeoning";
        s.push = SkillDef::Push::Away; s.pushDistance = 2;
        s.shape = { {Hex(1,0), 0.5, "", ""} };
        c.add(s);
    }
    // Provoke: taunt — force nearby enemies to attack this unit.
    {
        SkillDef s; s.id = "provoke"; s.name = "Provoke"; s.display = "Provoke";
        s.spCost = 6; s.cooldown = 4.0; s.selfEffect = "taunting";
        c.add(s);
    }
    // Vanish: become untargetable until the unit next acts.
    {
        SkillDef s; s.id = "vanish"; s.name = "Vanish"; s.display = "Vanish";
        s.spCost = 10; s.cooldown = 8.0; s.selfEffect = "hidden";
        c.add(s);
    }
    // Warcry: a toggled aura that rallies nearby allies (infinite duration).
    {
        SkillDef s; s.id = "warcry"; s.name = "Warcry"; s.display = "Warcry";
        s.spCost = 10; s.cooldown = 1.0;
        s.auraEffect = "rallied"; s.auraRadius = 2; s.auraFaction = SkillDef::AuraFaction::Allies;
        c.add(s);
    }
    // Curse: a toggled aura that weakens nearby enemies.
    {
        SkillDef s; s.id = "curse"; s.name = "Curse"; s.display = "Curse";
        s.spCost = 12; s.cooldown = 1.0;
        s.auraEffect = "weakened"; s.auraRadius = 3; s.auraFaction = SkillDef::AuraFaction::Enemies;
        c.add(s);
    }
    return c;
}

} // namespace ht
