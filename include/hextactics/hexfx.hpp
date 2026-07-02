// hexfx.hpp — the hex-element engine: leveled tile effects that build up, decay,
// tier up and react with one another (TЗ — an *engine* for tile effects, not a
// fixed list). A hex accumulates named "elements" (fire, poison, cold, wet, …),
// each with an intensity. Intensity crosses data-driven tiers that apply damage
// and/or statuses to whoever stands there; elements decay (fire burns out) or
// persist (poison lingers, stronger = more damage); and applying one element to
// a hex that holds another can trigger a reaction (cold + water → freeze).
//
// Everything here is data-driven so new elements and reactions are added in data
// without touching engine code.
#pragma once
#include <string>
#include <vector>
#include <unordered_map>

namespace ht {

// One intensity threshold of an element. The highest tier whose `at` is met is
// the one that acts, so higher intensity = stronger effect (and, for fire, adds
// the burning status only once it is intense enough).
struct ElementTier {
    double at = 1.0;             // intensity at/above which this tier applies
    double tickDamage = 0.0;     // damage per second to occupants
    std::string damageType = "fire";
    std::string status;          // status applied to occupants at this tier ("" = none)
    double statusDuration = 0.0; // 0 = use the status def's own duration
};

// Data-driven definition of a hex element.
struct HexElementDef {
    std::string id;
    double buildPerHit = 1.0;    // intensity added per application
    double decayPerSec = 0.0;    // intensity lost per second (0 = lasts the whole battle)
    double maxIntensity = 3.0;
    std::vector<ElementTier> tiers; // ascending by `at`
};

// A reaction fires when element `incoming` is applied to a hex already holding
// `existing` (checked both orders). It can consume either element, leave a new
// one behind, and hit occupants with a status.
struct HexReactionDef {
    std::string existing;
    std::string incoming;
    bool consumeExisting = true;
    bool consumeIncoming = true;
    std::string produce;         // element left behind ("" = none)
    double produceIntensity = 0.0;
    std::string applyStatus;     // status applied to the hex's occupant ("" = none)
    double statusDuration = 0.0;
    double burstDamage = 0.0;    // one-off damage to the occupant on reaction
    std::string burstType = "fire";
};

class HexFXCatalog {
public:
    void addElement(const HexElementDef& d) { elems_[d.id] = d; }
    void addReaction(const HexReactionDef& r) { reactions_.push_back(r); }

    const HexElementDef* element(const std::string& id) const {
        auto it = elems_.find(id);
        return it == elems_.end() ? nullptr : &it->second;
    }
    // Reaction for applying `incoming` onto a hex that holds `existing`, if any.
    const HexReactionDef* reaction(const std::string& existing, const std::string& incoming) const {
        for (const auto& r : reactions_)
            if ((r.existing == existing && r.incoming == incoming) ||
                (r.existing == incoming && r.incoming == existing))
                return &r;
        return nullptr;
    }
    const std::unordered_map<std::string, HexElementDef>& elements() const { return elems_; }

    static HexFXCatalog defaults();

private:
    std::unordered_map<std::string, HexElementDef> elems_;
    std::vector<HexReactionDef> reactions_;
};

// A live element sitting on a hex.
struct ActiveElement {
    std::string id;
    double intensity = 0.0;
};

// The tier a given element+intensity is currently acting at (nullptr if none).
const ElementTier* activeTier(const HexElementDef& def, double intensity);

} // namespace ht
