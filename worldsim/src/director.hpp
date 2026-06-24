#pragma once
// =====================================================================
//  BLOCK R — THE STORYTELLER / AI DIRECTOR
//  A soft narrative-pacing layer (in the spirit of Left 4 Dead's AI
//  Director). Each world gets a director "personality" (chosen from its
//  seed). Every year the engine feeds the director a WorldPulse and the
//  director returns a Directive: bounded NUDGE multipliers on war drive,
//  cataclysm frequency and recovery, plus a one-shot cataclysm veto and a
//  "relief beat" after major events. It never forces outcomes — it only
//  tilts probabilities within tight clamps, so determinism and the living-
//  realm balance band are preserved (verified by A/B with -DNO_DIRECTOR).
//  The director uses NO RNG of its own: its choices are pure functions of
//  the seed (style) and the world state (pulse).
// =====================================================================
#include <cstdint>
#include <algorithm>

namespace hist {

enum class DirectorStyle { Gardener, Conqueror, Tide, Dramatist, Historian };

inline const char* directorStyleName(DirectorStyle s){
    switch(s){
        case DirectorStyle::Gardener:  return "the Gardener";
        case DirectorStyle::Conqueror: return "the Conqueror";
        case DirectorStyle::Tide:      return "the Tide";
        case DirectorStyle::Dramatist: return "the Dramatist";
        default:                       return "the Historian";
    }
}
inline const char* directorStyleBlurb(DirectorStyle s){
    switch(s){
        case DirectorStyle::Gardener:  return "tends toward peace and growth, sparing the world needless ruin";
        case DirectorStyle::Conqueror: return "stirs ambition and war, and rarely stays the sword";
        case DirectorStyle::Tide:      return "moves the world in tides — storms, then long mending calms";
        case DirectorStyle::Dramatist: return "shapes the years into peaks and valleys: rising dread, then relief";
        default:                       return "keeps a light hand, letting history run much as it will";
    }
}

// A cheap snapshot of the world's mood, fed to the director each year.
struct WorldPulse {
    int    year            = 0;
    double worldHealth     = 0.5;   // 0..1 (prosperity/peace aggregate)
    double warLoad         = 0.0;   // active wars / living realms
    int    yearsSinceMajor = 9999;  // years since the last great event
    bool   threatActive    = false; // a world-threat is abroad
    bool   inGoldenAge      = false;
    int    aliveRealms     = 12;
};

// The director's gentle steering for the coming year.
struct Directive {
    double warDrive      = 1.0;     // × war-declaration drive
    double cataclysmFreq = 1.0;     // × per-year cataclysm chance
    double recovery      = 1.0;     // × post-trauma population regrowth
    bool   vetoCataclysm = false;   // suppress a new cataclysm this year
    bool   reliefBeat    = false;   // the world is being granted breathing room
    const char* beat     = "steady";// narrative label for the chronicle
};

class Director {
public:
    DirectorStyle style = DirectorStyle::Historian;
    // tallies (display / chronicle)
    long reliefBeats   = 0;
    long cataclysmVetoes = 0;
    long tensionNudges = 0;   // nudged a sleepy world toward conflict
    long restraints    = 0;   // reined in a runaway war/threat
    Directive cur;

    Director() = default;
    explicit Director(uint64_t seed){
        // personality is fixed per world (pure function of the seed)
        uint64_t h = seed * 0x9E3779B97F4A7C15ULL; h ^= h>>29;
        style = (DirectorStyle)(int)(h % 5u);
    }

    Directive decide(const WorldPulse& p){
        Directive d;
        const bool justMajor = p.yearsSinceMajor < 8;       // a great event just passed
        const bool longCalm  = (p.warLoad < 0.6 && p.worldHealth > 0.6 &&
                                p.yearsSinceMajor > 40 && !p.threatActive);
        const bool runaway   = (p.warLoad > 2.5) || (p.threatActive && p.warLoad > 1.8);

        // Universal pacing: never pile catastrophe on catastrophe; grant relief.
        if (justMajor){
            d.vetoCataclysm = true;
            d.recovery      = 1.22;
            d.reliefBeat    = true;
            d.beat          = "relief";
            ++cataclysmVetoes; ++reliefBeats;
        }

        switch(style){
        case DirectorStyle::Gardener:
            d.cataclysmFreq *= 0.88;
            if (runaway){ d.warDrive *= 0.80; d.recovery *= 1.15; ++restraints; d.beat="restraint"; }
            else if (longCalm){ d.warDrive *= 1.04; }              // barely a whisper
            break;
        case DirectorStyle::Conqueror:
            if (longCalm){ d.warDrive *= 1.20; ++tensionNudges; d.beat="rising tension"; }
            if (runaway){ d.warDrive *= 0.93; }                    // only a light brake
            break;
        case DirectorStyle::Tide:
            if (!justMajor && p.yearsSinceMajor < 16) d.recovery *= 1.18;
            if (longCalm){ d.cataclysmFreq *= 1.12; d.beat="gathering clouds"; }
            if (runaway){ d.warDrive *= 0.82; d.recovery *= 1.18; ++restraints; }
            break;
        case DirectorStyle::Dramatist:
            if (longCalm){ d.warDrive *= 1.17; d.cataclysmFreq *= 1.08; ++tensionNudges; d.beat="rising tension"; }
            if (runaway){ d.warDrive *= 0.85; d.recovery *= 1.18; d.reliefBeat=true; ++restraints; d.beat="catharsis"; }
            break;
        case DirectorStyle::Historian:
        default:
            if (runaway){ d.warDrive *= 0.90; ++restraints; }
            else if (longCalm){ d.warDrive *= 1.08; }
            break;
        }

        // The director only ever NUDGES — clamp hard so balance can't run away.
        d.warDrive      = std::clamp(d.warDrive,      0.70, 1.40);
        d.cataclysmFreq = std::clamp(d.cataclysmFreq, 0.70, 1.35);
        d.recovery      = std::clamp(d.recovery,      0.85, 1.35);
        cur = d;
        return d;
    }
};

} // namespace hist
