#include "hextactics/hexfx.hpp"

namespace ht {

const ElementTier* activeTier(const HexElementDef& def, double intensity) {
    const ElementTier* best = nullptr;
    for (const auto& t : def.tiers)
        if (intensity + 1e-9 >= t.at && (!best || t.at > best->at))
            best = &t;
    return best;
}

HexFXCatalog HexFXCatalog::defaults() {
    HexFXCatalog c;

    // Fire: builds with each hit, burns out over time. Level 1 just scorches
    // whoever passes; level 2 also sets them alight (the "burning" DoT status).
    {
        HexElementDef d; d.id = "fire"; d.buildPerHit = 1.0; d.decayPerSec = 0.5; d.maxIntensity = 3.0;
        d.tiers = {
            {1.0, 12.0, "fire", "",        0.0},
            {2.0, 16.0, "fire", "burning", 0.0},
        };
        c.addElement(d);
    }
    // Poison: never decays on its own (lingers to the end of the fight); the more
    // it stacks, the more damage per second.
    {
        HexElementDef d; d.id = "poison"; d.buildPerHit = 1.0; d.decayPerSec = 0.0; d.maxIntensity = 4.0;
        d.tiers = {
            {1.0,  6.0, "arcane", "", 0.0},
            {2.0, 12.0, "arcane", "", 0.0},
            {3.0, 20.0, "arcane", "", 0.0},
        };
        c.addElement(d);
    }
    // Cold: slows those on it; fades over time. Reacts with water to freeze.
    {
        HexElementDef d; d.id = "cold"; d.buildPerHit = 1.0; d.decayPerSec = 0.4; d.maxIntensity = 3.0;
        d.tiers = { {1.0, 0.0, "ice", "chilled", 0.0} };
        c.addElement(d);
    }
    // Water/wet: no direct effect, but the reagent for reactions.
    {
        HexElementDef d; d.id = "wet"; d.buildPerHit = 1.0; d.decayPerSec = 0.3; d.maxIntensity = 2.0;
        c.addElement(d);
    }
    // Oil: lingers; turns into a strong fire when ignited.
    {
        HexElementDef d; d.id = "oil"; d.buildPerHit = 1.0; d.decayPerSec = 0.05; d.maxIntensity = 3.0;
        c.addElement(d);
    }

    // Reactions.
    // Cold + water → freeze: both spent, the occupant is frozen (stunned).
    c.addReaction({"cold", "wet", true, true, "", 0.0, "stunned", 0.0});
    // Fire + water → extinguished: both spent, nothing left behind.
    c.addReaction({"fire", "wet", true, true, "", 0.0, "", 0.0});
    // Oil + fire → flare-up: oil consumed, a strong fire remains + a burst of damage.
    c.addReaction({"oil", "fire", true, true, "fire", 3.0, "", 0.0, 40.0, "fire"});
    return c;
}

} // namespace ht
