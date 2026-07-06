// world.hpp — domain model + content tables for ethos, religion, dynasties, cataclysms.
#pragma once
#include "generators.hpp"
#include "names.hpp"        // ★ improved deterministic name generation (N1)
#include <map>
#include <memory>
#include <functional>

namespace hist {

// ---------------------------------------------------------------------------
// Ethos: a state's worldview as a spectrum, not a label. Drives behavior.
// Each axis 0..100. The "theme" is derived for naming/flavor.
// ---------------------------------------------------------------------------
struct Ethos {
    int militarism = 50;   // pacifist .. conquering
    int xenophobia = 50;   // open/multicultural .. purist
    int mercantile = 50;   // autarkic .. trade-obsessed
    int piety       = 50;  // secular .. theocratic
    int cruelty     = 50;  // benevolent .. brutal/enslaving
    int order       = 50;  // chaotic/feudal .. centralized/lawful

    std::string theme() const {
        // pick dominant flavor for naming
        if (piety > 70 && cruelty < 50) return "celestial";
        if (militarism > 70 || cruelty > 70) return "martial";
        if (mercantile > 70) return "trade";
        if (cruelty > 70 && piety > 60) return "dark";
        return "nature";
    }
    std::string descriptor() const {
        std::vector<std::string> tags;
        if (militarism > 75) tags.push_back("conquering");
        else if (militarism < 25) tags.push_back("pacifist");
        if (mercantile > 70) tags.push_back("mercantile");
        if (piety > 75) tags.push_back("theocratic");
        if (cruelty > 75) tags.push_back("brutal");
        else if (cruelty < 25) tags.push_back("benevolent");
        if (xenophobia > 75) tags.push_back("isolationist");
        else if (xenophobia < 25) tags.push_back("cosmopolitan");
        if (order > 75) tags.push_back("centralized");
        if (tags.empty()) tags.push_back("pragmatic");
        std::string s; for (size_t i=0;i<tags.size();++i){ if(i) s+=", "; s+=tags[i]; }
        return s;
    }
    static Ethos random(RNG& rng) {
        Ethos e;
        auto roll = [&]{ return rng.range(5, 95); };
        e.militarism=roll(); e.xenophobia=roll(); e.mercantile=roll();
        e.piety=roll(); e.cruelty=roll(); e.order=roll();
        return e;
    }
};

// ---------------------------------------------------------------------------
// People (ethnos/culture). Outlives states. Has a phonetic style + homeland feel.
// ---------------------------------------------------------------------------
struct People {
    int id;
    std::string name;       // demonym-ish core, e.g. "Vorrak" -> Vorrakan
    int styleIndex;         // index into cultureStyles()
    std::string race;       // dwarf/elf/human/orc/etc (fantasy flavor)
    int birthYear;          // when the people emerged in the chronicle
    bool extinct = false;   // wiped out (very rare — total catastrophe)
    int extinctYear = -1;
};

// «Цивилизованные» расы — основывают полноценные государства, могут заключать
// союзы между собой. «Дикие» расы (орки/гоблины и пр.) — всегда враждебны
// цивилизованным, тоже основывают страны, но это вечные очаги набегов и резерв
// для воинства мировой угрозы. Зверолюды (ящеролюды/кошачьи/звероподобные)
// считаются цивилизованными.
inline std::vector<std::string> civilizedRaces() {
    return {"Humans","Dwarves","Elves","Lizardfolk","Catfolk","Beastkin","Halflings","Gnomes"};
}
inline std::vector<std::string> savageRaces() {
    return {"Orcs","Goblins","Trollkin","Kobolds","Gnolls"};
}
inline bool isSavageRace(const std::string& r) {
    return r=="Orcs"||r=="Goblins"||r=="Trollkin"||r=="Kobolds"||r=="Gnolls";
}
// все расы (для совместимости)
inline std::vector<std::string> fantasyRaces() {
    auto v=civilizedRaces(); for(auto&s:savageRaces()) v.push_back(s); return v;
}

// ---------------------------------------------------------------------------
// Religion: spectrum + pantheon of gods with domains and worshippers.
// ---------------------------------------------------------------------------
struct God {
    std::string name;
    std::vector<std::string> domains;   // e.g. flame, forge, war
    std::string worshippers;            // which race/people primarily
};

struct Religion {
    int id;
    std::string name;
    std::vector<God> pantheon;
    int zeal;        // 0 tolerant .. 100 militant/converting
    int birthYear;
    int deathYear = -1;
    bool monotheist;
    bool evil = false;       // worships dark/cruel domains; provokes holy coalitions
    int followerStates = 0;  // recomputed each year; 0 for a while => forgotten
    int forgottenYear = -1;  // when it became a dead/forgotten faith
};

// Domains that mark a faith as "dark" / evil-aligned.
inline bool isDarkDomain(const std::string& d) {
    return d=="death"||d=="the dead"||d=="disease"||d=="secrets"||d=="winter";
}

inline std::vector<std::string> godDomains() {
    return {"flame","forge","the sea","war","harvest","death","the moon","trade",
            "the hunt","wisdom","storms","stone","disease","love","the dawn","secrets",
            "winter","beasts","gold","the dead"};
}

inline God genGod(RNG& rng, int style, const std::string& worshippers) {
    God g; g.name = godName(rng, style); g.worshippers = worshippers;
    auto domains = godDomains();
    int n = rng.range(1, 3);
    std::vector<std::string> chosen;
    for (int i = 0; i < n; ++i) {
        const std::string& d = rng.pick(domains);
        if (std::find(chosen.begin(), chosen.end(), d) == chosen.end()) chosen.push_back(d);
    }
    g.domains = chosen;
    return g;
}

// ---------------------------------------------------------------------------
// Ruler + Dynasty. Rulers have character traits that nudge state ethos.
// ---------------------------------------------------------------------------
struct Ruler {
    std::string name;
    int dynastyId;
    int birthYear;
    int deathYear = -1;
    std::string deathCause;
    int reignStart = -1;
    int children = 0;
    int gid = -1;          // индекс в таблице родства Kin (генеалогия)
    // character (0..100)
    int ambition;     // expansionist drive
    int cruelty;
    int piety;
    int cunning;      // resists assassination/usurpation
    int orthodoxy = 50; // C4+: религиозная позиция (0 реформатор/еретик .. 100 строгий традиционалист)
    int innovation = 50; // C4+: отношение к прогрессу (0 традиционалист .. 100 новатор)
    std::string archetype;
};

// ---------------------------------------------------------------------------
// Kin — единая плоская таблица родства (генеалогия). Каждый узел: монарх,
// супруг(а) или ребёнок. Связи father/mother/spouse/children позволяют
// строить семейные деревья и отвечать «кто кому родственник», как в реальных
// королевских генеалогиях (прямое наследование, боковые ветви, браки домов).
// gid узла == его индекс в векторе kin (присваивается при создании).
// ---------------------------------------------------------------------------
struct Kin {
    int gid = -1;
    std::string name;
    int dynastyId = -1;        // дом, к которому принадлежит (для супруги — её дом)
    int peopleId  = -1;
    int sex = 0;               // 0 муж., 1 жен. (флейвор; не ограничивает наследование)
    int birthYear = 0;
    int deathYear = -1;
    int fatherGid = -1, motherGid = -1;
    int spouseGid = -1;        // супруг(а), если в браке
    std::vector<int> childGids;
    bool reigned = false;      // правил(а) ли когда-нибудь
    int reignState = -1;       // последнее государство, которым правил(а)
    int reignStart = -1, reignEnd = -1;
    // черты (наследуются от Ruler при возведении на престол)
    int ambition = 50, cruelty = 50, piety = 50, cunning = 50;
    int orthodoxy = 50, innovation = 50; // C4+: вера-позиция и отношение к прогрессу
    bool consort = false;      // вошёл(ла) в дом через брак (не кровный потомок)
    std::vector<std::string> deeds; // C3: личная биография (ambient-судьба + деяния)
};

// Короткая характеристика родства a→b (для летописей/справок). Обходит предков
// на несколько поколений. Не претендует на полноту — покрывает обычные случаи.
inline std::string kinRelation(const std::vector<Kin>& K, int a, int b) {
    if (a < 0 || b < 0 || a >= (int)K.size() || b >= (int)K.size()) return "";
    if (a == b) return "the same person";
    if (K[a].spouseGid == b) return K[b].sex ? "wife" : "husband";
    // прямые
    if (K[a].fatherGid == b || K[a].motherGid == b) return K[b].sex ? "mother" : "father";
    if (K[b].fatherGid == a || K[b].motherGid == a) return K[a].sex ? "mother" : "father"; // a — родитель b
    auto parent = [&](int x){ return K[x].fatherGid>=0 ? K[x].fatherGid : K[x].motherGid; };
    int pa = parent(a), pb = parent(b);
    // братья/сёстры
    if (pa>=0 && (pa==K[b].fatherGid || pa==K[b].motherGid)) return K[a].sex ? "sister" : "brother";
    // дед/внук
    if (pa>=0 && (K[pa].fatherGid==b || K[pa].motherGid==b)) return K[b].sex?"grandmother":"grandfather";
    if (pb>=0 && (K[pb].fatherGid==a || K[pb].motherGid==a)) return "grandchild";
    // дядя/племянник
    if (pb>=0 && pa>=0 && (parent(pb)==pa)) return K[a].sex?"aunt":"uncle";
    if (pa>=0 && pb>=0 && (parent(pa)==pb)) return K[a].sex?"niece":"nephew";
    // двоюродные
    if (pa>=0 && pb>=0 && parent(pa)>=0 && parent(pa)==parent(pb)) return "cousin";
    // предок/потомок до 6 поколений
    int x=a; for(int d=0;d<6 && x>=0;++d){ x=parent(x); if(x==b) return "descendant"; }
    x=b; for(int d=0;d<6 && x>=0;++d){ x=parent(x); if(x==a) return "ancestor"; }
    return K[a].dynastyId>=0 && K[a].dynastyId==K[b].dynastyId ? "distant kin" : "";
}

struct Dynasty {
    int id;
    std::string name;
    bool royal;       // royal vs aristocratic
    int founded;
    int ended = -1;
    int peopleId;
    std::vector<Ruler> members; // chronicle of all named members
    int cadetOf = -1;           // parent dynasty if this is a cadet branch
    bool deposed = false;       // lost a throne it once held (eligible to restore)
    int lastThroneState = -1;   // last state this dynasty ruled (for restoration claims)
    int lastThroneLost = -1;    // year it lost that throne
};

inline std::string rulerArchetype(const Ruler& r) {
    if (r.ambition > 75 && r.cruelty > 60) return "the Conqueror";
    if (r.cruelty < 28 && r.cunning > 70)   return "the Lawgiver";   // справедливый и умелый
    if (r.ambition > 75)                    return "the Ambitious";
    if (r.cruelty > 75)                     return "the Cruel";
    if (r.piety > 70 && r.orthodoxy > 70)   return "the Defender of the Faith";
    if (r.piety > 65 && r.orthodoxy < 30)   return "the Reformer";   // набожный, но против старой веры
    if (r.piety > 75)                       return "the Devout";
    if (r.piety < 20)                       return "the Godless";
    if (r.innovation > 80)                  return "the Innovator";
    if (r.innovation < 20 && r.cruelty<55)  return "the Steadfast";  // хранитель старины
    if (r.cunning > 75)                     return "the Schemer";
    if (r.ambition < 25 && r.cruelty < 30)  return "the Peaceful";
    if (r.ambition < 30)                    return "the Builder";
    return "the Pragmatist";
}

inline std::vector<std::string> naturalDeathCauses() {
    return {"old age","fever","a wasting illness","a hunting accident","a fall from a horse"};
}

// ---------------------------------------------------------------------------
// State: the political entity living on the map (abstract here).
// ---------------------------------------------------------------------------
struct State {
    int id;
    std::string name;
    std::string core;       // root word for naming/renames
    int govTier;            // 0..3
    Ethos ethos;
    int dominantPeople;
    std::vector<int> peoples;   // multi-ethnic composition (ids)
    int religionId = -1;
    int royalDynastyId = -1;
    std::vector<int> aristocracy; // aristocratic dynasty ids

    // dynamic stats
    double power = 1.0;       // military+economic might
    double stability = 60.0;  // 0..100
    double legitimacy = 60.0; // 0..100
    double treasury = 50.0;   // liquid state coffers (short-term)
    double population = 0;    // in thousands; set at founding, grows/shrinks
    int darkAgeUntil = -1;    // recovering from catastrophe: suppressed growth
    double landScorched = 0.0;// K: blighted/scorched land — fraction of carrying
                              // capacity lost to a catastrophe; heals over decades.

    // --- economy & welfare (schematic until a map exists) ---
    double wealth = 50.0;     // accumulated national wealth (0..100+)
    double industry = 30.0;   // productive capacity / craft & infrastructure
    double prosperity = 50.0; // commoners' wellbeing / "fed-ness" (0..100)
    double peakPop = 0;       // historical max population (resilience tracking)
    bool depressed = false;   // currently below 50% of peak (war/famine/dark-age slump)
    int slumpYear = -1;       // year the current slump began
    // efficiency is DERIVED (not stored): how well the state converts
    // population+industry into power, given stability/legitimacy/order.
    double efficiency() const {
        double e = 0.4 + 0.003*stability + 0.002*legitimacy + 0.0015*(ethos.order);
        return std::max(0.2, std::min(1.2, e));
    }

    int founded;
    int ended = -1;
    std::string endCause;
    int territory = 1;        // abstract hex count (now derived = hexes.size())
    int capitalSite = -1;     // index into Site list (seat of power)

    // --- hex-map integration (v6) ---
    std::vector<int> hexes;       // owned hex indices (idx in WorldMap)
    int scanCursor = 0;           // ротация окна сканирования фронтира (производительность)
    // кэш сумм по владению (обновляется инкрементально в claimHex/killState) —
    // чтобы economyTick не суммировал по всей площади каждый тик (производительность).
    double sumFert = 0.0;         // Σ fertility владения
    double sumMineral = 0.0;      // Σ hexEconCache (статичен) владения
    int    sumProd = 0;           // число продуктивных гексов (fert>0.12)
    std::vector<int> cityIds;     // cities of this state (idx in Simulation::cities)
    int capitalCity = -1;         // index into Simulation::cities
    int homelandHex = -1;         // where the people emerged
    std::map<int,double> trust;   // diplomatic trust toward other state ids (0..100)

    // --- development & colonies (v7) ---
    int devLevel = 0;             // DevLevel: tribal..imperial (asymmetric growth)
    double devProgress = 0;       // accumulator toward next dev level
    bool isColony = false;        // founded by an expedition
    int motherland = -1;          // parent state if colony
    int colonyFoundedYear = -1;
    std::vector<int> tradePartners; // state ids connected by active routes
    double tollIncome = 0;          // T2: lifetime wealth earned from transit tolls

    // --- ARIST: аристократия и сословность ---
    std::vector<int> nobleIds;      // дворянские дома (индексы в HexEngine::nobles)
    double nobleLoyaltyAvg = 60;    // средняя верность знати (для узурпаций/летописи)
    double nobleUnrest = 0;         // 0..1 латентное давление переворота (нелояльность, не подавленная страхом)

    // --- memory / legacy (enables revivals & successor empires) ---
    int predecessorState = -1;  // the fallen state this one claims to restore
    int claimsLegacyOf = -1;    // a great fallen empire whose mantle it claims
    int foundingPeopleHomeland = -1; // (reserved) site of origin
    bool isRevival = false;

    // --- inter-state relations (parallel vectors keyed by other state id) ---
    std::vector<int> allies;    // state ids
    std::vector<int> enemies;   // state ids (rivalries / blood feuds)
    int overlord = -1;          // suzerain if this is a vassal/tributary
    std::vector<int> vassals;
    std::vector<int> marriageClaims; // D5: state ids holding a hereditary claim on this throne
    double warCas = 0; // E1/E2: cumulative battle casualties suffered (people lost)
    int peakTerritory = 0;   // E3: max hexes ever held (to detect dispossession)
    double warCasAtPeak = 0; // E3: warCas at last population peak (to detect being bled)

    // --- golden ages ---
    bool inGoldenAge = false;
    int goldenAgeEnd = -1;
    int wonders = 0;            // great works built (become rich ruins)
};

// ---------------------------------------------------------------------------
// Cataclysm: phased threats (mundane + fantasy). Affect states by region.
// ---------------------------------------------------------------------------
struct Cataclysm {
    std::string name;
    std::string kind;         // "demon","undead","sea-beasts","volcano","plague","flood","drought"
    int startYear;
    int peakYear;
    int endYear;
    double severity;          // 0..1
    bool fantasy;
    int siteHint = -1;        // a place strongly associated with it (origin/portal)
    bool escalated = false;   // became a GlobalThreat
};

// ---------------------------------------------------------------------------
// GlobalThreat: an epic, named, world-spanning menace led by a dark lord.
// (Demon King, Lich, Leviathan...) Many states unite against it; victory is
// costly and followed by a long dark age of rebuilding.
// ---------------------------------------------------------------------------
// A single contingent within a world-threat's dark host (legions, enslaved
// savages, monster packs, lieutenant-led wings). Numbers are narrative/display.
struct ThreatUnit {
    std::string kind;   // "lesser dragons","enslaved orcs","skeleton legions",...
    long count = 0;     // how many marched under the dark lord
    long slain = 0;     // how many the alliance has destroyed so far
    int  tier  = 1;     // 1 weak rabble .. 5 world-breaking apex (display)
    bool apex  = false; // an apex contingent (dragons/titans/leviathans/broodmothers)
};

struct GlobalThreat {
    int id;
    std::string name;         // "Mor'gath the Demon King", "the Lich Varnost"
    std::string kind;         // demon/undead/sea/horde
    std::string lordTitle;    // "the Demon King", "the Deathless Lich"
    int lordFigure = -1;      // the named villain Figure
    int startYear;
    int endYear = -1;
    double menace;            // grows over time; the world's danger level
    int originSite = -1;
    bool defeated = false;
    int statesDestroyed = 0;
    std::vector<int> coalition; // state ids that united against it
    int championFigure = -1;    // the hero who ended it
    bool pyrrhic = false;       // victory at catastrophic cost -> long dark age
    double healthAtStrike = 0.5;// world prosperity when the threat erupted
    std::string outcome;        // "triumphant"/"costly"/"pyrrhic"/"catastrophic"
    // --- the dark host (army of the threat) ---
    std::vector<ThreatUnit> host;     // contingents that march under the dark lord
    std::vector<int> generals;        // Figure ids of named generals (effect-while-alive)
    long hostInitial = 0;             // total monsters/soldiers that ever marched
    long hostSlain   = 0;             // total destroyed by the alliance over the war
    int  generalsSlain = 0;           // named generals cut down before the lord fell
    long coalitionFell = 0;           // mortal soldiers lost by the alliance (display)
    long coalitionRaised = 0;         // total realistic soldiers the alliance fielded (display)
    // --- display layer (WORLD_THREATS §4/§5/§6.4/§10.2; on hf/sf, never D.rng) ---
    std::vector<int> lieutenants;     // Figure ids of lieutenants under the generals
    std::vector<int> generalRoster;   // ALL named generals ever (persists; live `generals` is consumed by war)
    std::string temperament;          // reckless/patient/proud/cruel/cunning/wrathful
    std::string defeatMode;           // SLAIN/SEALED/BANISHED/BOUND/UNMADE/CAST_DOWN/SCATTERED/STARVED
    int  pageantry = 1;               // 1 sparse .. 4 full parade (scales named figures)
    int  returnYear = -1;             // when (if) the fallen lord may return (display)
    int  lineageDepth = 0;            // how many times this lineage has returned
};

// ---------------------------------------------------------------------------
// Noble: аристократический дом внутри державы, держащий удел (область) и
// связанный с короной верностью. Знать варьируется от преданной до мятежной;
// её настроение зависит от личности правителя и состояния державы (тиран с
// плохим управлением и войнами рождает запуганную, но нелояльную знать,
// готовящую переворот; справедливый и удачливый — преданную). Не отдельное
// государство — рычаг внутренней политики: давит на стабильность/легитимность и
// питает узурпации через уже существующую механику.
// ---------------------------------------------------------------------------
struct Noble {
    int id = -1;
    int stateId = -1;          // держава, которой принадлежит дом
    int peopleId = -1;
    std::string house;         // имя дома ("House ...")
    int seatHex = -1;          // престол-удел (гекс)
    double loyalty = 60;       // 0 мятеж .. 100 преданность
    double fear = 30;          // 0 .. 100 — страх перед короной (давит открытый бунт)
    double clout = 1.0;        // вес дома (доля влияния в державе)
    int foundedYear = 0;
    bool inRevolt = false;
};

// ---------------------------------------------------------------------------
// Figure: a named individual remembered by history (not a throwaway ruler).
// Heroes, villains, prophets, monster-slayers, traitors, great builders.
// ---------------------------------------------------------------------------
struct Figure {
    int id;
    std::string name;
    std::string title;        // "the Dragonslayer", "the Mad Prophet", "the Betrayer"
    std::string role;         // warrior/mage/prophet/slayer/traitor/founder/scholar
    int peopleId;
    int birthYear;
    int deathYear = -1;
    std::string deathCause;
    int allegianceState = -1; // state they served (may be -1)
    int homeSite = -1;        // where they're from / buried
    // traits 0..100
    int valor, guile, wisdom, ambition;
    bool legendary = false;   // true if tied to a world-shaking deed
    int gid = -1;             // C2: link to genealogy (Kin) — a figure can have a family/line
    std::vector<std::string> deeds; // chronicle of notable acts
};

inline std::string figureTitle(RNG& rng, const std::string& role, bool legendary) {
    if (role=="slayer")  return legendary ? rng.pick(std::vector<std::string>{
        "the Dragonslayer","the Demonbane","the Deathless","the Tideborn"}) :
        rng.pick(std::vector<std::string>{"the Bold","the Hunter","the Scarred"});
    if (role=="mage")    return rng.pick(std::vector<std::string>{
        "the Arcane","the Stormcaller","the Mad Prophet","the Seer","the Pale"});
    if (role=="prophet") return rng.pick(std::vector<std::string>{
        "the Blessed","the Voice","the Ascended","the Martyr"});
    if (role=="traitor") return rng.pick(std::vector<std::string>{
        "the Betrayer","the Usurper","the Kinslayer","the Faithless"});
    if (role=="founder") return rng.pick(std::vector<std::string>{
        "the Great","the Unifier","the Lawgiver","the First"});
    if (role=="scholar") return rng.pick(std::vector<std::string>{
        "the Wise","the Chronicler","the Learned"});
    return rng.pick(std::vector<std::string>{
        "the Conqueror","the Valiant","the Iron","the Cruel","the Just"});
}

// ---------------------------------------------------------------------------
// Site: a place on the (abstract) map. This is the spine of spatial queries.
// Ruins/tombs/catacombs in-game resolve to a Site and pull its layered history.
// ---------------------------------------------------------------------------
struct Site {
    int id;
    std::string name;
    std::string kind;         // capital/city/temple/tomb/fortress/battlefield/portal/monument
    int x, y;                 // abstract coordinates (later: hex id)
    int founded;
    int abandoned = -1;
    // layered history: who controlled it, and key events that happened here
    std::vector<int> ownerHistory;   // state ids over time (chronological)
    int foundingPeople = -1;
};

// A historical record attached to a site, with a physical medium that decays.
struct Record {
    int siteId;
    int year;                 // when the recorded event happened
    int month = 0;            // 1..12 (0 = unknown / year-only)  [calendar: 12 months]
    int day   = 0;            // 1..30 (0 = unknown)              [calendar: 30 days/month]
    std::string medium;       // bone/fresco/engraving/tablet/parchment/oral/monument
    std::string category;     // ruler/war/religion/founding/cataclysm/hero/dynasty
    std::string text;         // the "true" full fact
    int subjectFigure = -1;   // optional linked figure
    int subjectState  = -1;   // optional linked state
};

// ---------------------------------------------------------------------------
// Calendar: a fixed fantasy reckoning of 12 months × 30 days = 360-day year.
// Dates spread events within a year so the chronicle reads like a dated
// almanac instead of stamping everything on a bare year.
// ---------------------------------------------------------------------------
inline const std::vector<std::string>& monthNames() {
    static const std::vector<std::string> m = {
        "Frostwane","Thawmoon","Seedfall","Bloomtide","Highsun","Goldreap",
        "Emberfall","Duskmoon","Mistwane","Hollowtide","Snowbind","Yearsend"};
    return m;
}
inline std::string ordinal(int d){
    std::string s=std::to_string(d);
    if(d%100>=11 && d%100<=13) return s+"th";
    switch(d%10){case 1:return s+"st";case 2:return s+"nd";case 3:return s+"rd";default:return s+"th";}
}
// Human date: "the 12th of Bloomtide, 1441" (or just the year if month unknown).
inline std::string calDate(int year,int month,int day){
    if(month<1||month>12) return "year "+std::to_string(year);
    if(day<1||day>30)     return monthNames()[month-1]+", "+std::to_string(year);
    return "the "+ordinal(day)+" of "+monthNames()[month-1]+", "+std::to_string(year);
}
// Pure (RNG-free) date from a hash — keeps the simulation stream untouched, so
// stamping every Record with a month/day costs the balance nothing.
inline void dateFromHash(uint64_t h,int& mo,int& dy){
    h ^= h>>33; h *= 0xff51afd7ed558ccdULL; h ^= h>>33;
    h *= 0xc4ceb9fe1a85ec53ULL; h ^= h>>33;
    mo = 1 + (int)(h % 12u);
    dy = 1 + (int)((h/16u) % 30u);
}

} // namespace hist
