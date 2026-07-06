// eras.hpp — two-level chronology for Worldforge.
// ───────────────────────────────────────────────────────────────────────────
// LEVEL 1 — MACRO-ERAS (strict, linear, one-way):
//
//     Creation → Gods → Myth → Heroes → Iron
//
//   * Each macro-era lasts between MIN_ERA and MAX_ERA years (1000..3500).
//   * A macro-era ends — and flows into the next — through a SIGNIFICANT GLOBAL
//     EVENT (a cataclysm, a Great War, the Fall of the Gods, a fulfilled
//     prophecy, the slaying of the last great beast, …). If the age's own
//     signature deed has not occurred by MAX_ERA, an invented world-event is
//     chosen from a per-era pool so the age never overstays 3500 years.
//   * Iron is TERMINAL: the mortal, material age, it runs to the end of the
//     world (its sub-periods keep turning — see below).
//
// LEVEL 2 — SUB-PERIODS (3..5 per macro-era, state-driven, may recur):
//
//     Golden ▸ Silver ▸ Dark ▸ Blood ▸ Discovery ▸ Oblivion ▸ Rebirth
//
//   Within a macro-era the world cycles through sub-periods chosen from its
//   current state (prosperity, health, war-load, dark age, growth). Each sub-
//   period is named thematically for its macro-era (a Dark sub-period is "the
//   Night of Monsters" in Myth but "the Long Night" in Iron). A minimum dwell
//   keeps the chronicle from flickering; a descent into a world dark age takes
//   effect at once.
//
// PURE FUNCTION of state ⇒ deterministic (no RNG). The chronology is purely
// observational: nothing in combat/economy/threats reads it, so re-pacing the
// ages relabels the timeline without touching world balance.
// ───────────────────────────────────────────────────────────────────────────
#pragma once
#include <string>
#include <cstdint>
namespace hist {

enum class Age { Creation, Gods, Myth, Heroes, Iron };
enum class SubAge { Golden, Silver, Dark, Blood, Discovery, Oblivion, Rebirth };

struct EraState {
    int    year          = 0;
    double divinePotency = 1.0; // 1→0; descent-clock                            [engine descent-clock]
    int    mythicLiving  = 0;   // active GlobalThreats                          [active globalThreats]
    int    mythicSlain   = 0;   // CUMULATIVE great beasts slain                 [defeated globalThreats]
    int    mortalRealms  = 0;   // living states                                [livingCache.size()]
    double devLevel      = 0.0; // 0..1 (mean DevLevel / 4)                      [mean devLevel]
    double prosperity    = 0.5; // 0..1 mean world prosperity                    [mean prosperity /100]
    double worldHealth   = 0.5; //                                               [worldHealth()]
    double warLoad       = 0.0; // 0..1 active wars / living realms              [active wars ratio]
    bool   inDarkAge     = false;// world thrown into night                      [worldDarkUntil active]
};

class EraResolver {
public:
    // Macro-era duration band (years). Per-era min/max are RANDOMIZED from the
    // world seed within these envelopes, so transitions never land on round
    // numbers like 1000/2000/3500. Iron is terminal and exempt from MAX.
    static constexpr int MIN_FLOOR = 850;   // a macro-era is at least this long
    static constexpr int MIN_CEIL  = 1500;  // ...the per-era minimum lands in [FLOOR,CEIL]
    static constexpr int MAX_FLOOR = 2600;  // a macro-era forces over at most this long...
    static constexpr int MAX_CEIL  = 3500;  // ...the per-era maximum lands in [FLOOR,CEIL]
    static constexpr int MIN_SUB = 120;

    void setSeed(uint64_t s){ seed_ = s ? s : 0x9E3779B97F4A7C15ULL; }

    struct Result {
        Age         macro; int macroStart; const char* macroName; const char* macroTone;
        bool        macroChanged; bool macroForced;
        SubAge      sub;   int subStart;   std::string subName;   const char* subTone;
        bool        subChanged;
    };

private:
    uint64_t seed_ = 0x9E3779B97F4A7C15ULL;
    Age    cur = Age::Creation; int curStart = 0; bool everIron = false;
    int    slainAtAgeStart = 0;
    int    prevRealms = 0;
    SubAge subCur = SubAge::Silver; int subStart = 0; bool subInit = false;

    static constexpr double POT_GODS_END = 0.66;
    static constexpr double POT_MYTH_END = 0.45;
    static constexpr double POT_HERO_END = 0.30;

    static uint64_t mix64(uint64_t x){
        x^=x>>30; x*=0xBF58476D1CE4E5B9ULL; x^=x>>27; x*=0x94D049BB133111EBULL; x^=x>>31; return x; }
    // per-era randomized minimum duration (deterministic from seed + era index)
    int eraMin(Age a) const {
        uint64_t h = mix64(seed_ ^ (0x1111u*((uint64_t)a+1)));
        return MIN_FLOOR + (int)(h % (uint64_t)(MIN_CEIL - MIN_FLOOR + 1));
    }
    // per-era randomized maximum (forced) duration
    int eraMax(Age a) const {
        uint64_t h = mix64(seed_*0x9E3779B1u ^ (0x2222u*((uint64_t)a+1)));
        int m = MAX_FLOOR + (int)(h % (uint64_t)(MAX_CEIL - MAX_FLOOR + 1));
        int mn = eraMin(a);
        return m > mn + 200 ? m : mn + 200;   // keep max safely above min
    }

    int  dwelled(const EraState& s) const { return s.year - curStart; }
    bool minMet(const EraState& s) const { return dwelled(s) >= eraMin(cur); }
    bool maxHit(const EraState& s) const { return dwelled(s) >= eraMax(cur); }

    static const char* macroNm(Age a){ switch(a){
        case Age::Creation:return "The Age of Creation"; case Age::Gods:return "The Age of the Gods";
        case Age::Myth:return "The Age of Myth";         case Age::Heroes:return "The Age of Heroes";
        default:return "The Age of Iron"; } }
    static const char* macroTn(Age a){ switch(a){
        case Age::Creation:return "creation"; case Age::Gods:return "gods"; case Age::Myth:return "myth";
        case Age::Heroes:return "heroes";     default:return "iron"; } }
    static const char* subTn(SubAge s){ switch(s){
        case SubAge::Golden:return "golden"; case SubAge::Silver:return "silver"; case SubAge::Dark:return "night";
        case SubAge::Blood:return "blood";   case SubAge::Discovery:return "discovery";
        case SubAge::Oblivion:return "oblivion"; default:return "rebirth"; } }

    static std::string subNameOf(Age m, SubAge s){
        switch(m){
        case Age::Creation: switch(s){
            case SubAge::Golden:return "the Dawn Flourishing"; case SubAge::Silver:return "the Shaping Years";
            case SubAge::Dark:return "the Primordial Chaos";   case SubAge::Blood:return "the First Wars";
            case SubAge::Discovery:return "the First Awakening";case SubAge::Oblivion:return "the Formless Dark";
            default:return "the Rekindling of the World"; }
        case Age::Gods: switch(s){
            case SubAge::Golden:return "the Divine Radiance";  case SubAge::Silver:return "the Temple Peace";
            case SubAge::Dark:return "the Wrath of the Gods";  case SubAge::Blood:return "the Wars of Faith";
            case SubAge::Discovery:return "the Age of Revelation";case SubAge::Oblivion:return "the Silence of Heaven";
            default:return "the Renewed Covenant"; }
        case Age::Myth: switch(s){
            case SubAge::Golden:return "the Wonder of Myth";   case SubAge::Silver:return "the Age of Legends";
            case SubAge::Dark:return "the Night of Monsters";  case SubAge::Blood:return "the Beast-Wars";
            case SubAge::Discovery:return "the Age of Marvels";case SubAge::Oblivion:return "the Forgotten Myths";
            default:return "the Mythic Revival"; }
        case Age::Heroes: switch(s){
            case SubAge::Golden:return "the Heroic Zenith";    case SubAge::Silver:return "the Age of Champions";
            case SubAge::Dark:return "the Fall of Heroes";     case SubAge::Blood:return "the Age of Blood";
            case SubAge::Discovery:return "the Age of Quests"; case SubAge::Oblivion:return "the Lost Sagas";
            default:return "the Return of Heroes"; }
        default: switch(s){
            case SubAge::Golden:return "the Golden Age";       case SubAge::Silver:return "the Age of Concord";
            case SubAge::Dark:return "the Long Night";         case SubAge::Blood:return "the Age of War";
            case SubAge::Discovery:return "the Age of Discovery";case SubAge::Oblivion:return "the Age of Oblivion";
            default:return "the Age of Rebirth"; }
        }
    }

    SubAge classifySub(const EraState& s) const {
        bool growing = s.mortalRealms > prevRealms + 1;
        if (s.inDarkAge)                                              return SubAge::Dark;
        if (s.worldHealth < 0.42)                                    return SubAge::Oblivion;
        if (s.warLoad > 0.45)                                        return SubAge::Blood;
        if (s.prosperity > 0.58 && s.worldHealth > 0.72 && s.warLoad < 0.22) return SubAge::Golden;
        if (s.worldHealth < 0.58)                                    return SubAge::Rebirth;
        if (growing && s.worldHealth > 0.6)                          return SubAge::Discovery;
        return SubAge::Silver;
    }

    static std::string forcedEnder(Age m, int seedYear){
        static const char* creation[] = {
            "a world-shaking cataclysm reshapes the young land",
            "the shaping-fires of creation cool at last",
            "the first mortal empires claim dominion over the world",
            "a prophecy of the ages to come is spoken and the world turns" };
        static const char* gods[] = {
            "a war among the gods scars the heavens and they withdraw",
            "the last living god passes beyond the veil",
            "a great cataclysm severs the earth from the heavens",
            "the divine fires gutter and the gods fall silent" };
        static const char* myth[] = {
            "the last great beasts retreat into legend",
            "a Great War shatters the age of monsters",
            "the myths fade from living memory as mortals multiply",
            "a fulfilled prophecy closes the age of wonders" };
        static const char* heroes[] = {
            "the heroic bloodlines wane and scatter",
            "the last great hero lays down their sword",
            "a Great War spends the age of champions",
            "the deeds of heroes pass wholly into song" };
        const char** pool; int n;
        switch(m){ case Age::Creation: pool=creation; n=4; break;
                   case Age::Gods:     pool=gods;     n=4; break;
                   case Age::Myth:     pool=myth;     n=4; break;
                   default:            pool=heroes;   n=4; break; }
        uint32_t h = (uint32_t)seedYear*2654435761u; h^=h>>15;
        return pool[h % (uint32_t)n];
    }

public:
    Age    age()         const { return cur; }
    int    eraStart()    const { return curStart; }
    bool   reachedIron() const { return everIron; }
    SubAge subAge()      const { return subCur; }
    int    subStartYear()const { return subStart; }
    int    yearOfEra(int worldYear) const { return worldYear - curStart + 1; }
    int    yearOfSub(int worldYear) const { return worldYear - subStart + 1; }
    static const char* macroName(Age a){ return macroNm(a); }
    static std::string subPeriodName(Age m, SubAge s){ return subNameOf(m,s); }
    static std::string inventedEnder(Age m, int seedYear){ return forcedEnder(m, seedYear); }

    Result update(const EraState& s){
        Age  next = cur; bool forced = false;
        if (cur != Age::Iron) {
            if (maxHit(s)) { forced = true; next = (Age)((int)cur + 1); }
            else if (minMet(s)) {
                switch(cur){
                case Age::Creation: if (s.mortalRealms >= 3)                       next = Age::Gods;   break;
                case Age::Gods:     if (s.divinePotency < POT_GODS_END)            next = Age::Myth;   break;
                case Age::Myth:     if (s.divinePotency < POT_MYTH_END &&
                                        (s.mythicSlain - slainAtAgeStart) >= 1)    next = Age::Heroes; break;
                case Age::Heroes:   if (s.divinePotency < POT_HERO_END && !s.inDarkAge &&
                                        s.mythicLiving <= 1 && s.devLevel >= 0.40 &&
                                        s.mortalRealms >= 4)                       next = Age::Iron;   break;
                default: break;
                }
            }
        }
        bool macroChanged = (next != cur);
        if (macroChanged){
            cur = next; curStart = s.year; slainAtAgeStart = s.mythicSlain;
            if (next == Age::Iron) everIron = true;
            subInit = false;
        }

        SubAge wantSub = classifySub(s);
        bool subChanged = false;
        if (!subInit){
            subCur = macroChanged ? (s.inDarkAge ? SubAge::Dark : SubAge::Silver) : wantSub;
            subStart = s.year; subInit = true; subChanged = true;
        } else if (wantSub != subCur){
            bool urgent = (wantSub == SubAge::Dark);
            if (urgent || (s.year - subStart) >= MIN_SUB){
                subCur = wantSub; subStart = s.year; subChanged = true;
            }
        }
        prevRealms = s.mortalRealms;

        return { cur, curStart, macroNm(cur), macroTn(cur), macroChanged, forced,
                 subCur, subStart, subNameOf(cur, subCur), subTn(subCur), subChanged };
    }
};

} // namespace hist
