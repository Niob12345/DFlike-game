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

HexGrid loadMap(const JsonValue& root, Mission& mission) {
    HexGrid grid;

    // Optional per-terrain overrides for balance tuning.
    const JsonValue& terr = root["terrain"];
    if (terr.isObject()) {
        for (const auto& kv : terr.fields()) {
            Terrain t = terrainFromString(kv.first);
            const JsonValue& v = kv.second;
            TerrainInfo info = grid.info(t);
            info.moveCost  = v["moveCost"].asDouble(info.moveCost);
            info.passable  = v["passable"].asBool(info.passable);
            info.blocksLos = v["blocksLos"].asBool(info.blocksLos);
            info.cover     = v["cover"].asDouble(info.cover);
            grid.setInfo(t, info);
        }
    }

    // Tiles: explicit list of cells with terrain + flags.
    for (const auto& c : root["tiles"].items()) {
        Hex h = loadHex(c);
        Tile tile;
        tile.terrain = terrainFromString(c["terrain"].asString("plain"));
        tile.elevation = c["elevation"].asInt(0);
        tile.deployable = c["deployable"].asBool(false);
        grid.set(h, tile);
    }

    // Mission block.
    const JsonValue& m = root["mission"];
    mission.name = m["name"].asString("Mission");
    mission.goal = loadHex(m["goal"]);
    mission.lives = m["lives"].asInt(3);
    mission.deployPoints = m["deployPoints"].asInt(20);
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

    return grid;
}

HexGrid loadMapFile(const std::string& path, Mission& mission) {
    return loadMap(JsonValue::parseFile(path), mission);
}

} // namespace ht
