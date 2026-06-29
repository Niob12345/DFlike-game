#include "hextactics/data.hpp"
#include <filesystem>
#include <algorithm>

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
    t.resist = loadResist(o["resist"]);
    t.dodgeChance = o["dodgeChance"].asDouble(0.0);
    t.blockChance = o["blockChance"].asDouble(0.0);
    t.blockAmount = o["blockAmount"].asDouble(0.0);

    t.attackRange = o["attackRange"].asInt(1);
    t.attackInterval = o["attackInterval"].asDouble(1.0);
    t.moveSpeed = o["moveSpeed"].asDouble(1.0);
    t.blockCount = o["blockCount"].asInt(0);
    t.deployCost = o["deployCost"].asInt(5);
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
        cat.upsert(t);
    }

    // Tiles: explicit list of cells with terrain id + flags + optional site role.
    for (const auto& c : root["tiles"].items()) {
        Hex h = loadHex(c);
        grid.setTile(h, c["terrain"].asString("plain"),
                     c["deployable"].asBool(false),
                     c["elevation"].asInt(0),
                     siteFromString(c["site"].asString("none")));
    }

    // Mission block.
    const JsonValue& m = root["mission"];
    mission.name = m["name"].asString("Mission");
    mission.lives = m["lives"].asInt(3);
    mission.deployPoints = m["deployPoints"].asInt(20);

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
