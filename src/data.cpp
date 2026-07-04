#include "hextactics/data.hpp"
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace ht {

DamageCatalog loadDamageCatalog(const JsonValue& root) {
    DamageCatalog cat;
    const JsonValue& list = root["damageTypes"];
    if (!list.isArray()) return DamageCatalog::defaults();
    for (const auto& e : list.items()) {
        DamageType t;
        t.id = e["id"].asString();
        t.physical = e["physical"].asBool(true);
        t.display = e["display"].asString(t.id);
        t.element = e["element"].asString("");
        t.elementAmount = e["elementAmount"].asDouble(0.35);
        if (!t.id.empty()) cat.add(t);
    }
    return cat;
}

DamageCatalog loadDamageCatalogFile(const std::string& path) {
    return loadDamageCatalog(JsonValue::parseFile(path));
}

StatusCatalog loadStatusCatalog(const JsonValue& root) {
    const JsonValue& list = root["effects"];
    if (!list.isArray()) return StatusCatalog::defaults();
    StatusCatalog cat;
    for (const auto& e : list.items()) {
        StatusEffectDef d;
        d.id = e["id"].asString();
        if (d.id.empty()) continue;
        d.kind = effectKindFromString(e["kind"].asString("damageOverTime"));
        d.magnitude = e["magnitude"].asDouble(0.0);
        d.damageType = e["damageType"].asString("fire");
        d.duration = e["duration"].asDouble(0.0);
        d.maxStacks = e["maxStacks"].asInt(1);
        d.display = e["display"].asString(d.id);
        cat.add(d);
    }
    return cat;
}

StatusCatalog loadStatusCatalogFile(const std::string& path) {
    return loadStatusCatalog(JsonValue::parseFile(path));
}

SkillCatalog loadSkillCatalog(const JsonValue& root) {
    const JsonValue& list = root["skills"];
    if (!list.isArray()) return SkillCatalog::defaults();
    SkillCatalog cat;
    for (const auto& e : list.items()) {
        SkillDef s;
        s.id = e["id"].asString();
        if (s.id.empty()) continue;
        s.name = e["name"].asString(s.id);
        s.display = e["display"].asString(s.name);
        s.spCost = e["spCost"].asDouble(10.0);
        s.cooldown = e["cooldown"].asDouble(1.0);
        s.castTime = e["castTime"].asDouble(0.0);
        s.levelScale = e["levelScale"].asDouble(0.06);
        s.damageType = e["damageType"].asString("");
        s.applyEffect = e["applyEffect"].asString("");
        s.effectDuration = e["effectDuration"].asDouble(0.0);
        s.selfEffect = e["selfEffect"].asString("");
        s.selfEffectDuration = e["selfEffectDuration"].asDouble(0.0);
        s.groundEffect = e["groundEffect"].asString("");
        s.groundDuration = e["groundDuration"].asDouble(0.0);
        s.groundElement = e["groundElement"].asString("");
        s.groundAmount = e["groundAmount"].asDouble(1.0);
        s.groundRadius = e["groundRadius"].asInt(0);
        std::string push = e["push"].asString("none");
        s.push = push == "away" ? SkillDef::Push::Away
               : push == "toward" ? SkillDef::Push::Toward : SkillDef::Push::None;
        s.pushDistance = e["pushDistance"].asInt(0);
        s.hits = std::max(1, e["hits"].asInt(1));
        s.charges = std::max(1, e["charges"].asInt(1));
        s.effectChance = e["effectChance"].asDouble(1.0);
        s.drainFraction = e["drainFraction"].asDouble(0.0);
        s.auraEffect = e["auraEffect"].asString("");
        s.auraRadius = e["auraRadius"].asInt(0);
        std::string af = e["auraFaction"].asString("allies");
        s.auraFaction = af == "enemies" ? SkillDef::AuraFaction::Enemies
                      : af == "all" ? SkillDef::AuraFaction::All : SkillDef::AuraFaction::Allies;
        for (const auto& c : e["shape"].items())
            s.shape.push_back(SkillCell{Hex(c["q"].asInt(), c["r"].asInt()),
                                        c["mult"].asDouble(1.0),
                                        c["effect"].asString(""),
                                        c["damageType"].asString("")});
        cat.add(s);
    }
    return cat;
}

SkillCatalog loadSkillCatalogFile(const std::string& path) {
    return loadSkillCatalog(JsonValue::parseFile(path));
}

HexFXCatalog loadHexFXCatalog(const JsonValue& root) {
    if (!root["elements"].isArray()) return HexFXCatalog::defaults();
    HexFXCatalog cat;
    for (const auto& e : root["elements"].items()) {
        HexElementDef d;
        d.id = e["id"].asString();
        if (d.id.empty()) continue;
        d.buildPerHit = e["buildPerHit"].asDouble(1.0);
        d.decayPerSec = e["decayPerSec"].asDouble(0.0);
        d.maxIntensity = e["maxIntensity"].asDouble(3.0);
        for (const auto& t : e["tiers"].items())
            d.tiers.push_back(ElementTier{t["at"].asDouble(1.0), t["tickDamage"].asDouble(0.0),
                t["damageType"].asString("fire"), t["status"].asString(""),
                t["statusDuration"].asDouble(0.0)});
        cat.addElement(d);
    }
    for (const auto& r : root["reactions"].items())
        cat.addReaction(HexReactionDef{r["existing"].asString(), r["incoming"].asString(),
            r["consumeExisting"].asBool(true), r["consumeIncoming"].asBool(true),
            r["produce"].asString(""), r["produceIntensity"].asDouble(0.0),
            r["applyStatus"].asString(""), r["statusDuration"].asDouble(0.0),
            r["burstDamage"].asDouble(0.0), r["burstType"].asString("fire")});
    return cat;
}

HexFXCatalog loadHexFXCatalogFile(const std::string& path) {
    return loadHexFXCatalog(JsonValue::parseFile(path));
}

// Load a JSON file if it exists, else return a null value (defaults kick in).
static JsonValue tryParse(const std::string& path) {
    std::ifstream f(path);
    if (!f) return JsonValue();
    return JsonValue::parseFile(path);
}

PassiveCatalog loadPassiveCatalog(const JsonValue& root) {
    if (!root["passives"].isArray()) return PassiveCatalog::defaults();
    PassiveCatalog cat;
    for (const auto& e : root["passives"].items()) {
        PassiveDef d;
        d.id = e["id"].asString();
        if (d.id.empty()) continue;
        d.trigger = passiveTriggerFromString(e["trigger"].asString("onCreate"));
        d.applyStatus = e["applyStatus"].asString("");
        d.chance = e["chance"].asDouble(1.0);
        d.duration = e["duration"].asDouble(0.0);
        d.display = e["display"].asString(d.id);
        cat.add(d);
    }
    return cat;
}

Content loadContent(const std::string& dataDir) {
    Content c;
    c.damage   = loadDamageCatalog(tryParse(dataDir + "/damage_types.json"));
    c.statuses = loadStatusCatalog(tryParse(dataDir + "/effects.json"));
    c.skills   = loadSkillCatalog(tryParse(dataDir + "/skills.json"));
    c.hexfx    = loadHexFXCatalog(tryParse(dataDir + "/hex_elements.json"));
    c.passives = loadPassiveCatalog(tryParse(dataDir + "/passives.json"));
    // Empty damage catalogue → fall back to defaults so combat still works.
    if (c.damage.all().empty()) c.damage = DamageCatalog::defaults();
    return c;
}

// --- Progression save -------------------------------------------------------
Progress loadProgress(const JsonValue& root) {
    Progress p;
    const JsonValue& units = root["units"];
    if (units.isObject())
        for (const auto& kv : units.fields()) {
            int lvl = (int)kv.second.asDouble(1.0);
            if (lvl > 0) p[kv.first] = lvl;
        }
    return p;
}

Progress loadProgressFile(const std::string& path) {
    return loadProgress(tryParse(path));
}

bool saveProgressFile(const std::string& path, const Progress& p) {
    // JsonValue has no serializer, so emit the small profile document by hand.
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    // Stable key order keeps the file diff-friendly across saves.
    std::vector<std::string> ids;
    ids.reserve(p.size());
    for (const auto& kv : p) ids.push_back(kv.first);
    std::sort(ids.begin(), ids.end());
    f << "{\n  \"units\": {";
    for (size_t i = 0; i < ids.size(); ++i) {
        f << (i ? "," : "") << "\n    \"" << ids[i] << "\": " << p.at(ids[i]);
    }
    f << (ids.empty() ? "" : "\n  ") << "}\n}\n";
    return (bool)f;
}

static std::unordered_map<std::string, double> loadResist(const JsonValue& obj) {
    std::unordered_map<std::string, double> out;
    if (obj.isObject())
        for (const auto& kv : obj.fields())
            out[kv.first] = kv.second.asDouble();
    return out;
}

UnitTemplate loadUnitTemplate(const JsonValue& o) {
    UnitTemplate t;
    t.id = o["id"].asString();
    t.name = o["name"].asString(t.id);
    t.role = roleFromString(o["role"].asString("dps"));

    t.maxHp = o["maxHp"].asDouble(100.0);
    t.attack = o["attack"].asDouble(20.0);
    t.damageType = o["damageType"].asString("slashing");
    t.penetration = o["penetration"].asDouble(0.0);
    t.critChance = o["critChance"].asDouble(0.0);
    t.critMultiplier = o["critMultiplier"].asDouble(1.5);

    t.armor = o["armor"].asDouble(0.0);
    t.armorClass = o["armorClass"].asString("");
    t.resist = loadResist(o["resist"]);
    t.dodgeChance = o["dodgeChance"].asDouble(0.0);
    t.blockChance = o["blockChance"].asDouble(0.0);
    t.blockAmount = o["blockAmount"].asDouble(0.0);

    t.weight = o["weight"].asDouble(1.0);
    t.attackRange = o["attackRange"].asInt(1);
    t.attackInterval = o["attackInterval"].asDouble(1.0);
    t.attackSplashRadius = o["attackSplashRadius"].asDouble(0.0);
    t.attackSplashMult = o["attackSplashMult"].asDouble(0.5);
    t.moveSpeed = o["moveSpeed"].asDouble(1.0);
    t.blockCount = o["blockCount"].asInt(0);
    t.deployCost = o["deployCost"].asInt(5);
    t.redeployTime = o["redeployTime"].asDouble(8.0);
    t.statusResist = loadResist(o["statusResist"]);
    t.unitClass = o["class"].asString("");
    t.deployAs = deployKindFromString(o["deployAs"].asString("any"));
    t.bonusVsFlying = o["bonusVsFlying"].asDouble(1.0);
    t.healer = o["healer"].asBool(false);
    for (const auto& p : o["passives"].items())
        if (p.isString()) t.passives.push_back(p.asString());
    t.sprite = o["sprite"].asString("");

    for (const auto& s : o["skills"].items())
        if (s.isString()) t.skills.push_back(s.asString());
    t.spMax = o["spMax"].asDouble(0.0);
    t.spStart = o["spStart"].asDouble(0.0);
    t.spRegen = o["spRegen"].asDouble(1.0);
    t.spCharge = spChargeFromString(o["spCharge"].asString("auto"));
    t.detectionRadius = o["detectionRadius"].asInt(0);
    t.flying = o["flying"].asBool(false);
    t.hpRegen = o["hpRegen"].asDouble(0.0);
    t.targetPolicy = targetPolicyFromString(o["targetPolicy"].asString("nearest"));
    t.preferRole = roleFromString(o["preferRole"].asString("support"));
    t.level = o["level"].asInt(1);
    t.levelCap = o["levelCap"].asInt(100);
    t.statsPerLevel = o["statsPerLevel"].asDouble(0.03);
    for (const auto& p : o["phases"].items())
        t.phases.push_back(UnitTemplate::Phase{p["atHp"].asDouble(0.5), p["effect"].asString("")});
    // Phases trigger as HP falls, so keep them ordered by descending threshold.
    std::sort(t.phases.begin(), t.phases.end(),
        [](const UnitTemplate::Phase& a, const UnitTemplate::Phase& b){ return a.atHpFraction > b.atHpFraction; });
    return t;
}

std::unordered_map<std::string, UnitTemplate> loadUnitDir(const std::string& dir) {
    std::unordered_map<std::string, UnitTemplate> out;
    if (!fs::exists(dir)) return out;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.is_regular_file() && entry.path().extension() == ".json")
            files.push_back(entry.path());
    // Deterministic load order so duplicate ids resolve predictably.
    std::sort(files.begin(), files.end());
    for (const auto& p : files) {
        UnitTemplate t = loadUnitTemplate(JsonValue::parseFile(p.string()));
        if (!t.id.empty()) out[t.id] = t;
    }
    return out;
}

// Armour-class matchups: class id → per-damage-type resist (TЗ §2.4 rock-paper-
// scissors). Merged into each unit's own resist, which the unit may override.
ArmorClassTable loadArmorClasses(const JsonValue& root) {
    ArmorClassTable table;
    for (const auto& c : root["classes"].items()) {
        std::string id = c["id"].asString();
        if (id.empty()) continue;
        std::unordered_map<std::string, double> r;
        for (const auto& kv : c["resist"].fields()) r[kv.first] = kv.second.asDouble();
        table[id] = std::move(r);
    }
    return table;
}

// One entry of data/classes.json: per-class defaults (Arknights-style roles).
struct UnitClassDef {
    DeployKind deployAs = DeployKind::Any;
    int blockCount = -1;                 // -1 = class does not touch it
    std::string spCharge;
    double bonusVsFlying = 1.0;
    bool healer = false;
    std::unordered_map<std::string, double> resist, statusResist;
};

static std::unordered_map<std::string, UnitClassDef> loadUnitClasses(const JsonValue& root) {
    std::unordered_map<std::string, UnitClassDef> out;
    for (const auto& e : root["classes"].items()) {
        std::string id = e["id"].asString();
        if (id.empty()) continue;
        UnitClassDef c;
        c.deployAs = deployKindFromString(e["deploy"].asString("any"));
        c.blockCount = e["blockCount"].asInt(-1);
        c.spCharge = e["spCharge"].asString("");
        c.bonusVsFlying = e["bonusVsFlying"].asDouble(1.0);
        c.healer = e["healer"].asBool(false);
        c.resist = loadResist(e["resist"]);
        c.statusResist = loadResist(e["statusResist"]);
        out[id] = c;
    }
    return out;
}

std::unordered_map<std::string, UnitTemplate> loadUnits(const std::string& dataDir) {
    auto units = loadUnitDir(dataDir + "/units");
    auto unitClasses = loadUnitClasses(tryParse(dataDir + "/classes.json"));
    for (auto& kv : units) {
        UnitTemplate& t = kv.second;
        auto ci = unitClasses.find(t.unitClass);
        if (ci == unitClasses.end()) continue;
        const UnitClassDef& c = ci->second;
        // The class fills whatever the unit file left at its default.
        if (t.deployAs == DeployKind::Any) t.deployAs = c.deployAs;
        if (t.blockCount == 0 && c.blockCount >= 0) t.blockCount = c.blockCount;
        if (t.spCharge == SpCharge::Auto && !c.spCharge.empty())
            t.spCharge = spChargeFromString(c.spCharge);
        if (t.bonusVsFlying <= 1.0) t.bonusVsFlying = c.bonusVsFlying;
        if (c.healer) t.healer = true;
        for (const auto& r : c.resist)
            if (!t.resist.count(r.first)) t.resist[r.first] = r.second;
        for (const auto& r : c.statusResist)
            if (!t.statusResist.count(r.first)) t.statusResist[r.first] = r.second;
    }
    ArmorClassTable classes = loadArmorClasses(tryParse(dataDir + "/armor_classes.json"));
    for (auto& kv : units) {
        UnitTemplate& t = kv.second;
        auto it = classes.find(t.armorClass);
        if (it == classes.end()) continue;
        for (const auto& r : it->second)          // merge class resists,
            if (!t.resist.count(r.first)) t.resist[r.first] = r.second; // unit overrides win
    }
    return units;
}

static Hex loadHex(const JsonValue& o) {
    return Hex(o["q"].asInt(), o["r"].asInt());
}

static std::vector<std::string> loadStringList(const JsonValue& arr) {
    std::vector<std::string> out;
    if (arr.isArray())
        for (const auto& e : arr.items())
            if (e.isString()) out.push_back(e.asString());
    return out;
}

HexGrid loadMap(const JsonValue& root, Mission& mission) {
    HexGrid grid;
    TerrainCatalog& cat = grid.catalog();

    // Custom / overriding terrain kinds (mods add new hex types purely in data).
    for (const auto& e : root["terrainTypes"].items()) {
        TerrainType t;
        t.id = e["id"].asString();
        if (t.id.empty()) continue;
        int existing = cat.index(t.id);
        if (existing >= 0) t = cat.at(existing); // start from current values, then override
        t.id = e["id"].asString();
        t.moveCost     = e["moveCost"].asDouble(t.moveCost);
        t.passable     = e["passable"].asBool(t.passable);
        t.blocksLos    = e["blocksLos"].asBool(t.blocksLos);
        t.cover        = e["cover"].asDouble(t.cover);
        t.highGround   = e["highGround"].asBool(t.highGround);
        t.instantDeath = e["instantDeath"].asBool(t.instantDeath);
        if (e.has("enterEffects")) t.enterEffects = loadStringList(e["enterEffects"]);
        if (e.has("auraEffects"))  t.auraEffects  = loadStringList(e["auraEffects"]);
        t.sprite = e["sprite"].asString(t.sprite);
        cat.upsert(t);
    }

    // Tiles: explicit list of cells with terrain id + flags + optional site role.
    for (const auto& c : root["tiles"].items()) {
        Hex h = loadHex(c);
        grid.setTile(h, c["terrain"].asString("plain"),
                     c["deployable"].asBool(false),
                     c["elevation"].asInt(0),
                     siteFromString(c["site"].asString("none")));
        if (c.has("deploy")) {                 // explicit melee/ranged/any slot
            Hex h = loadHex(c);
            Tile t = grid.at(h);
            t.deploy = deployKindFromString(c["deploy"].asString("any"));
            t.deployable = t.deploy != DeployKind::None;
            grid.set(h, t);
        }
    }

    // Mission block.
    const JsonValue& m = root["mission"];
    mission.name = m["name"].asString("Mission");
    mission.lives = m["lives"].asInt(3);
    // DP economy: `startDP` (or legacy `deployPoints`) seeds the pool.
    mission.startDP = m.has("startDP") ? m["startDP"].asDouble()
                                       : m["deployPoints"].asDouble(10.0);
    mission.dpRegen = m["dpRegen"].asDouble(1.0);
    mission.dpMax = m["dpMax"].asDouble(99.0);
    mission.maxWaypoints = m["maxWaypoints"].asInt(3);
    mission.deployLimit = m["deployLimit"].asInt(99);
    mission.objective = objectiveFromString(m["objective"].asString("defend"));
    mission.surviveTime = m["surviveTime"].asDouble(60.0);
    mission.holdTime = m["holdTime"].asDouble(20.0);
    if (m.has("holdAt")) mission.holdAt = loadHex(m["holdAt"]);

    // Player bases: explicit list, else every tile marked as a player-base site.
    mission.playerBases.clear();
    for (const auto& b : m["playerBases"].items())
        mission.playerBases.push_back(loadHex(b));
    if (mission.playerBases.empty())
        for (const auto& kv : grid.tiles())
            if (kv.second.site == SiteType::PlayerBase)
                mission.playerBases.push_back(kv.first);

    mission.spawns.clear();
    for (const auto& s : m["spawns"].items()) {
        SpawnEvent ev;
        ev.time = s["time"].asDouble(0.0);
        ev.unitId = s["unit"].asString();
        ev.spawn = loadHex(s["at"]);
        for (const auto& p : s["path"].items()) // optional fixed TD route
            ev.path.push_back(loadHex(p));
        mission.spawns.push_back(ev);
    }
    std::stable_sort(mission.spawns.begin(), mission.spawns.end(),
        [](const SpawnEvent& a, const SpawnEvent& b) { return a.time < b.time; });

    // Map-wide weather effects.
    mission.globalEffects.clear();
    for (const auto& g : m["globalEffects"].items()) {
        GlobalEffect ge;
        ge.effectId = g["effect"].asString();
        std::string tgt = g["target"].asString("all");
        ge.target = (tgt == "attackers") ? GlobalEffect::Attackers
                  : (tgt == "defenders") ? GlobalEffect::Defenders
                  : GlobalEffect::All;
        if (!ge.effectId.empty()) mission.globalEffects.push_back(ge);
    }

    return grid;
}

HexGrid loadMapFile(const std::string& path, Mission& mission) {
    return loadMap(JsonValue::parseFile(path), mission);
}

} // namespace ht
