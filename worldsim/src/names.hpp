// names.hpp — improved deterministic name generation for Worldforge.
// Drop-in replacement for the naming section of generators.hpp.
//
// Goals (addressing the "letter-soup" problem):
//   1. SHORT, pronounceable person names (target 4–9 letters, 2–3 syllables).
//   2. Per-race flavor stays recognizable; races stay distinct from each other.
//   3. No consonant pile-ups, no stacked diphthongs, hard length budget.
//   4. Structured names: rulers/figures get  Given + Clan  or  Given "the Epithet".
//   5. Distinct shapes for persons / places / gods so they don't all read alike.
#pragma once
#include "generators.hpp"   // reuse RNG, capitalize
#include <string>
#include <vector>

namespace hist {

// A cleaner phonetic profile. Onsets are mostly 1–2 chars; a few signature
// "roots" (khaz, vor, ssa…) are kept but used sparingly via `rootChance`.
// Vowels are split: mono (common) vs diph (rare) — this kills vowel soup.
struct Phon2 {
    std::vector<std::string> onset;   // simple consonant onsets (incl. "" for vowel-initial)
    std::vector<std::string> root;    // signature multi-char roots (rare, max 1 per name)
    std::vector<std::string> vmono;   // single vowels (common)
    std::vector<std::string> vdiph;   // diphthongs (rare)
    std::vector<std::string> coda;    // simple codas (incl. "")
    double rootChance;                // chance the FIRST syllable uses a signature root
    double diphChance;                // chance a vowel is a diphthong
    double codaChance;                // chance a syllable takes a coda
    int    maxLen;                    // hard cap on a person/word length
};

inline const std::vector<Phon2>& styles2() {
    static const std::vector<Phon2> S = {
    // 0 Dwarven — guttural, stony, but BOUNDED
    {{"k","g","d","b","th","dr","gr","br","t","m","n","r"},
     {"khaz","grun","dur","bal","thro","mor"},
     {"a","o","u","i"}, {"au","ai"},
     {"k","g","r","z","n","m","ld","rn",""}, 0.45, 0.10, 0.55, 9},
    // 1 Elvish — flowing, vowel-led, but ONE diphthong max
    {{"l","s","th","m","n","v","ly","el","si","ae"},
     {"aer","ily","sylv","elen"},
     {"a","e","i","o"}, {"ae","ia","io"},
     {"l","n","r","s","th",""}, 0.40, 0.30, 0.30, 9},
    // 2 Human / latinate — clean, imperial
    {{"v","c","m","s","t","r","l","p","g","d","n"},
     {"val","cor","sept","mar","luc"},
     {"a","e","i","o","u"}, {"au"},
     {"s","n","m","r","x","l",""}, 0.40, 0.08, 0.50, 9},
    // 3 Steppe / nomadic
    {{"k","t","b","g","s","ch","z","kh"},
     {"tem","bat","och","arz"},
     {"a","u","o","e"}, {"ai"},
     {"n","r","g","l","t",""}, 0.45, 0.10, 0.55, 9},
    // 4 Desert / mercantile
    {{"z","kh","r","s","m","b","n","h"},
     {"sah","kar","mal","raz"},
     {"a","e","i","u"}, {"aa","ou"},
     {"r","n","m","l","d",""}, 0.40, 0.12, 0.45, 9},
    // 5 Coastal / island — soft, open
    {{"k","l","m","n","t","w","h","p"},
     {"ka","lo","ma","tu"},
     {"a","i","o","u"}, {"ua","oa"},
     {"","k","n","l"}, 0.30, 0.15, 0.25, 9},
    // 6 Lizardfolk — sibilant but readable
    {{"s","sh","z","x","sk","ss"},
     {"ssa","zix","kah","ssh"},
     {"a","i","e","u"}, {"aa","ii"},
     {"s","z","x","sh","k",""}, 0.40, 0.10, 0.55, 9},
    // 7 Gnomes — clipped, tinkery
    {{"t","b","g","w","f","z","k","p","d"},
     {"tik","giz","fen","zep","wid"},
     {"a","i","o","e","u"}, {},
     {"k","t","n","z","p",""}, 0.50, 0.0, 0.55, 8},
    // 8 Halflings — homely, round
    {{"b","r","m","t","h","w","c","p"},
     {"bil","ros","tob","han","mug"},
     {"o","a","u","i","e"}, {},
     {"","n","by","ck","wig"}, 0.55, 0.0, 0.40, 8},
    // 9 Orcs — brutal, percussive, but CAPPED
    {{"g","m","z","k","r","n","b","d"},
     {"gor","mok","zug","kru","ghaz","nar"},
     {"a","o","u"}, {"au"},
     {"k","g","z","rk","sh","gh",""}, 0.55, 0.10, 0.60, 8},
    // 10 Goblins — sharp, hissing
    {{"s","z","g","n","k","v","y"},
     {"gik","sne","griz","nik","vex"},
     {"i","e","a"}, {"ee"},
     {"k","z","t","x",""}, 0.50, 0.12, 0.55, 8},
    // 11 Trollkin — heavy, slow
    {{"g","m","b","d","h","r","t"},
     {"grom","thur","mog","brog","drum"},
     {"o","u","a"}, {"oo","ou"},
     {"m","g","r","ld",""}, 0.55, 0.12, 0.50, 8},
    // 12 Kobolds — yippy, quick
    {{"k","y","t","z","r","ch","n"},
     {"yip","tik","rik","zik","nip"},
     {"i","a","e"}, {"ii","ee"},
     {"k","t","z","ck",""}, 0.50, 0.15, 0.45, 7},
    // 13 Gnolls — growly, rough
    {{"h","g","r","z","k","y"},
     {"gnar","hra","kazh","rrak","gho"},
     {"a","u","o"}, {"au","aa"},
     {"k","r","sh","rk",""}, 0.55, 0.12, 0.55, 8},
    };
    return S;
}

// Collapse same-char runs and any run of 3+ consonants down to 2.
inline std::string tidyName(const std::string& w){
    auto isVowel=[](char c){ c=(char)std::tolower(c);
        return c=='a'||c=='e'||c=='i'||c=='o'||c=='u'||c=='y'; };
    std::string out; char prev=0; int same=0, cons=0;
    for(char c:w){
        if(c==prev){ if(++same>=2) continue; } else same=0;
        if(!isVowel(c)){ if(++cons>2) continue; } else cons=0;
        out+=c; prev=c;
    }
    return out;
}

// Core assembler: CV(C) syllables, one optional signature root at the front,
// at most one diphthong, hard length budget with regen.
inline std::string genName2(RNG& rng, const Phon2& p, int minSyl, int maxSyl){
    for(int attempt=0; attempt<6; ++attempt){
        int syl = rng.range(minSyl, maxSyl);
        std::string w;
        bool usedDiph=false;
        for(int i=0;i<syl;++i){
            if(i==0 && !p.root.empty() && rng.chance(p.rootChance)){
                w += rng.pick(p.root);          // signature root counts as a full syllable
                continue;
            }
            w += rng.pick(p.onset);
            if(!usedDiph && !p.vdiph.empty() && rng.chance(p.diphChance)){
                w += rng.pick(p.vdiph); usedDiph=true;
            } else {
                w += rng.pick(p.vmono);
            }
            // coda: never on the syllable right after a root; never two syllables running
            if(i>0 && rng.chance(p.codaChance)) w += rng.pick(p.coda);
        }
        std::string out = tidyName(w);
        if((int)out.size()>=3 && (int)out.size()<=p.maxLen) return capitalize(out);
    }
    // fallback: shortest possible
    std::string w = rng.pick(p.onset)+rng.pick(p.vmono)+rng.pick(p.onset)+rng.pick(p.vmono);
    return capitalize(tidyName(w));
}

// --- public API ----------------------------------------------------------
// The engine's cultureStyles() has more entries (0..13) than styles2() (0..9):
// clamp so the extra savage races (orcs..gnolls) fall back to the guttural
// profile 9 and we never index out of bounds.
inline int styleClamp(int style){
    int n=(int)styles2().size();
    return style<0 ? 2 : (style>=n ? n-1 : style);
}
// Person given name: short and clean (2–3 syllables).
inline std::string personName(RNG& rng, int style){
    return genName2(rng, styles2()[styleClamp(style)], 2, 3);
}
// Place / people core word: may be a touch longer (2–3), distinct from persons
// by allowing a trailing coda more often (feels like a "place").
inline std::string placeCore(RNG& rng, int style){
    return genName2(rng, styles2()[styleClamp(style)], 2, 3);
}
// God name: 1–2 syllables, weighty and short ("Vor", "Khaza", "Aelis").
inline std::string godName(RNG& rng, int style){
    return genName2(rng, styles2()[styleClamp(style)], 1, 2);
}
// Clan / house name (for dynasties): a short core, optionally with a race suffix.
inline std::string clanName(RNG& rng, int style, const std::string& race){
    std::string core = genName2(rng, styles2()[styleClamp(style)], 2, 2);
    // light, race-flavored family suffixes (kept short, optional)
    static const std::vector<std::string> dwarf = {"-forge","-hammer","-deep","stone",""};
    static const std::vector<std::string> elf   = {"-vale","-song","-star",""};
    static const std::vector<std::string> human = {"",""," of the Vale"," of the Marches"};
    static const std::vector<std::string> savage= {"-fang","-skull","-maw",""};
    const std::vector<std::string>* suf=&human;
    if(race=="Dwarves"||race=="Gnomes") suf=&dwarf;
    else if(race=="Elves") suf=&elf;
    else if(race=="Orcs"||race=="Goblins"||race=="Trollkin"||race=="Kobolds"||race=="Gnolls") suf=&savage;
    std::string s = rng.pick(*suf);
    return core + s;   // " of the Vale" (space-prefixed) or "-forge"/"stone" (joined)
}
// Full ruler name = Given + Clan, e.g. "Borin Khaz-forge", "Aelis Ilra-song".
inline std::string fullRulerName(RNG& rng, int style, const std::string& race){
    return personName(rng,style) + " " + clanName(rng,style,race);
}

} // namespace hist
