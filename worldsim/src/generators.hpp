// generators.hpp — deterministic seed-based generators for the history engine.
// C++17. No external deps. Designed to be embeddable (later: Godot bindings).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <array>
#include <algorithm>

namespace hist {

// ---------------------------------------------------------------------------
// Deterministic RNG (SplitMix64 + xoshiro-ish). Same seed -> same world.
// ---------------------------------------------------------------------------
class RNG {
    uint64_t s_;
public:
    explicit RNG(uint64_t seed) : s_(seed ? seed : 0x9E3779B97F4A7C15ULL) {}
    uint64_t next() {
        uint64_t z = (s_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    // [0,n)
    uint32_t below(uint32_t n) { return n ? (uint32_t)(next() % n) : 0; }
    int range(int lo, int hi) { return lo + (int)below((uint32_t)(hi - lo + 1)); } // inclusive
    double real() { return (next() >> 11) * (1.0 / 9007199254740992.0); }          // [0,1)
    bool chance(double p) { return real() < p; }
    template <class T> const T& pick(const std::vector<T>& v) { return v[below((uint32_t)v.size())]; }
    // weighted pick: returns index
    size_t weighted(const std::vector<double>& w) {
        double total = 0; for (double x : w) total += x;
        double r = real() * total, acc = 0;
        for (size_t i = 0; i < w.size(); ++i) { acc += w[i]; if (r < acc) return i; }
        return w.size() - 1;
    }
    // Make a sub-generator deterministically (so subsystems don't entangle)
    RNG fork(uint64_t salt) { return RNG(next() ^ (salt * 0xD1B54A32D192ED03ULL)); }
};

// ---------------------------------------------------------------------------
// Phonetic name generator — syllable assembly per culture "flavor".
// Gives distinct feel to different peoples without hardcoded name lists.
// ---------------------------------------------------------------------------
struct Phonetics {
    std::vector<std::string> onset, vowel, coda;
    double codaChance;     // probability a syllable ends with a coda
    int minSyl, maxSyl;
};

inline std::vector<Phonetics> cultureStyles() {
    return {
        // 0: Harsh / dwarven-ish (guttural)
        {{"kr","gr","th","dr","br","kh","gn","dh","kr","vor","khaz","mor"},
         {"a","u","o","au","ar","or"}, {"k","g","r","z","th","n","m","ld"}, 0.75, 2, 3},
        // 1: Flowing / elvish-ish
        {{"ae","el","il","sy","th","ly","mi","ny","va","lo","ae","si"},
         {"a","e","i","ae","ia","io","ea"}, {"l","n","r","s","th"}, 0.35, 2, 4},
        // 2: Imperial / latinate
        {{"v","c","m","s","t","r","l","p","g","val","cor","sept"},
         {"a","e","i","o","au","u"}, {"s","n","m","r","x","l"}, 0.55, 2, 3},
        // 3: Steppe / nomadic
        {{"kh","t","b","g","s","ch","z","tem","bat","och"},
         {"a","u","o","ai","uu","aa"}, {"n","r","g","l","kh","t"}, 0.6, 2, 3},
        // 4: Desert / mercantile
        {{"z","kh","r","s","m","b","n","sah","kar","mal"},
         {"a","e","i","aa","ee","ou"}, {"r","n","m","l","d","sh"}, 0.5, 2, 3},
        // 5: Coastal / archipelago (soft, vowel-heavy)
        {{"k","l","m","n","t","w","h","p","ka","lo","ma"},
         {"a","i","o","u","ua","oa","ia"}, {"", "k","n","l"}, 0.25, 2, 4},
        // 6: Lizardfolk — sibilant, reptilian
        {{"ss","sh","z","x","ks","sk","zz","th","ssa","zix","kha","ssh"},
         {"a","i","aa","ii","ee","ish","azh"}, {"ss","z","x","sh","k","th"}, 0.7, 2, 3},
        // 7: Gnomes — tinkery, clipped, clicky
        {{"tik","bo","giz","wid","fen","zep","kli","brn","tum","pim","dwo"},
         {"a","i","o","e","u","y"}, {"k","t","n","z","p","gg","mble"}, 0.65, 2, 3},
        // 8: Halflings — homely, round, soft
        {{"bil","ros","mer","tob","han","wil","poppy","fa","hu","mug","cob"},
         {"o","a","u","i","e"}, {"","ck","n","by","ny","wig"}, 0.4, 2, 3},
        // 9: Orcs — brutal, guttural, percussive
        {{"gr","mok","zug","kru","gor","rok","nar","brak","dru","ghaz","ug"},
         {"a","o","u","au","ur","og"}, {"k","g","z","gh","rk","sh","th"}, 0.85, 2, 3},
        // 10: Goblins — sharp, snide, hissing
        {{"sk","zn","gik","sn","iz","kzz","yip","griz","nik","sszk","vex"},
         {"i","e","ik","iz","a","ee"}, {"k","z","t","sk","kt","x"}, 0.8, 2, 3},
        // 11: Trollkin — heavy, slow, lumbering
        {{"grom","thur","bol","mog","drum","hru","brog","gor","tum","mug"},
         {"o","u","a","ou","oo"}, {"m","g","r","mb","gg","ld"}, 0.7, 2, 3},
        // 12: Kobolds — yippy, quick, chittering
        {{"ki","yip","tik","zz","cha","rik","ski","tch","zik","nip","kee"},
         {"i","ii","a","ai","ee","ik"}, {"k","t","z","tch","ck"}, 0.6, 2, 3},
        // 13: Gnolls — growly, hyena-rough
        {{"hra","gnar","rok","zha","gru","yek","hru","kazh","rrak","gho"},
         {"a","aa","u","au","o"}, {"k","r","sh","rk","gh","zz"}, 0.75, 2, 3},
    };
}

// Map a fantasy race to its distinctive phonetic style index, so names and
// surnames *read* differently per race (a Dwarf is "Khazgrund", an Elf
// "Aelysia", a Goblin "Gikzznik"). Independent of where the people settle.
inline int styleForRace(const std::string& race) {
    if (race=="Humans")     return 2;
    if (race=="Dwarves")    return 0;
    if (race=="Elves")      return 1;
    if (race=="Beastkin")   return 3;
    if (race=="Catfolk")    return 5;
    if (race=="Lizardfolk") return 6;
    if (race=="Gnomes")     return 7;
    if (race=="Halflings")  return 8;
    if (race=="Orcs")       return 9;
    if (race=="Goblins")    return 10;
    if (race=="Trollkin")   return 11;
    if (race=="Kobolds")    return 12;
    if (race=="Gnolls")     return 13;
    return 2; // default: latinate
}

inline std::string capitalize(std::string s) {
    if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

inline std::string genWord(RNG& rng, const Phonetics& ph) {
    int syl = rng.range(ph.minSyl, ph.maxSyl);
    std::string w;
    for (int i = 0; i < syl; ++i) {
        w += rng.pick(ph.onset);
        w += rng.pick(ph.vowel);
        if (rng.chance(ph.codaChance)) w += rng.pick(ph.coda);
    }
    // tidy triple letters
    std::string out; char prev = 0; int run = 0;
    for (char c : w) { if (c == prev) { if (++run >= 2) continue; } else run = 0; out += c; prev = c; }
    return capitalize(out);
}

// ---------------------------------------------------------------------------
// State name generator — combines a core word with structural patterns.
// "Empire of the Celestial Flame", "Trade State of Keret", "Kingdom of Vorrak"
// ---------------------------------------------------------------------------
struct Ethos; // fwd

inline std::string politeForm(RNG& rng, int govTier) {
    // govTier: 0 tribe, 1 city-state, 2 kingdom, 3 empire
    static const std::vector<std::string> tribe   = {"Tribe","Clan","Horde","Confederation"};
    static const std::vector<std::string> city    = {"City-State","Free City","Republic","League"};
    static const std::vector<std::string> kingdom = {"Kingdom","Realm","Principality","Dominion","Duchy"};
    static const std::vector<std::string> empire  = {"Empire","Imperium","Hegemony","Sovereignty"};
    switch (govTier) { case 0: return rng.pick(tribe); case 1: return rng.pick(city);
                       case 2: return rng.pick(kingdom); default: return rng.pick(empire); }
}

// adjectives keyed loosely to ethos themes
inline std::string ethosAdjective(RNG& rng, const std::string& theme) {
    static const std::vector<std::string> celestial = {"Celestial","Radiant","Eternal","Shining","Golden"};
    static const std::vector<std::string> martial   = {"Iron","Unyielding","Crimson","Conquering","Burning"};
    static const std::vector<std::string> trade     = {"Free","Merchant","Prosperous","Open","Coined"};
    static const std::vector<std::string> dark       = {"Shadowed","Black","Dread","Forsaken","Hollow"};
    static const std::vector<std::string> nature     = {"Verdant","Wild","Ancient","Stoneborn","Tidal"};
    if (theme=="celestial") return rng.pick(celestial);
    if (theme=="martial")   return rng.pick(martial);
    if (theme=="trade")     return rng.pick(trade);
    if (theme=="dark")      return rng.pick(dark);
    return rng.pick(nature);
}

// Race-flavored noun pools for realm names: a Dwarven realm leans on stone and
// forge, an Elven one on stars and groves, a savage one on skulls and ash.
inline const std::vector<std::string>& raceNouns(const std::string& race) {
    static const std::vector<std::string> dwarf  = {"Forge","Mountain","Anvil","Vault","Deep","Hold","Hammer","Ember"};
    static const std::vector<std::string> elf    = {"Star","Vale","Grove","Moon","Dawn","Bloom","Song","Mist"};
    static const std::vector<std::string> human  = {"Throne","Crown","Sun","Realm","Banner","Spire","Gate","Dominion"};
    static const std::vector<std::string> lizard = {"Marsh","Scale","Sun","Tide","Maw","Fang","Basking-Stone","Mire"};
    static const std::vector<std::string> savage = {"Skull","Ash","Blood","Pit","Spear","Fang","Warren","Pyre"};
    static const std::vector<std::string> trade  = {"Coin","Market","Caravan","Harbor","Ledger","Road","Bazaar","Scale"};
    static const std::vector<std::string> generic= {"Flame","Sun","Throne","Vale","Tide","Forge","Wolf","Crown","Star","Mountain"};
    if (race=="Dwarves"||race=="Gnomes") return dwarf;
    if (race=="Elves")                   return elf;
    if (race=="Humans")                  return human;
    if (race=="Lizardfolk")              return lizard;
    if (race=="Orcs"||race=="Goblins"||race=="Trollkin"||race=="Kobolds"||race=="Gnolls") return savage;
    if (race=="Halflings")               return trade;
    return generic;
}

inline std::string genStateName(RNG& rng, const std::string& core, int govTier,
                                const std::string& theme, const std::string& race) {
    std::string form = politeForm(rng, govTier);
    const std::vector<std::string>& nouns = raceNouns(race);
    int pattern = rng.range(0, 4);
    switch (pattern) {
        case 0: return form + " of " + core;                                  // Kingdom of Vorrak
        case 1: return form + " of the " + ethosAdjective(rng, theme) + " " +  // Empire of the Iron Forge
                       rng.pick(nouns);
        case 2: { std::string adj = ethosAdjective(rng, theme);               // Radiant Kingdom of Keret
                  return adj + " " + form + " of " + core; }
        case 3: return core + (govTier>=3 ? "an Empire" : "");                // Vorrakan Empire
        default: return core;                                                  // bare: "Keret"
    }
}
// Backward-compatible overload (race-agnostic).
inline std::string genStateName(RNG& rng, const std::string& core, int govTier, const std::string& theme) {
    return genStateName(rng, core, govTier, theme, "");
}

} // namespace hist
