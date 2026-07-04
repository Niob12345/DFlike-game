#include "hextactics/grid.hpp"

namespace ht {

int TerrainCatalog::upsert(const TerrainType& t) {
    auto it = byId_.find(t.id);
    if (it != byId_.end()) { types_[(size_t)it->second] = t; return it->second; }
    int idx = (int)types_.size();
    types_.push_back(t);
    byId_[t.id] = idx;
    return idx;
}

void TerrainCatalog::installDefaults() {
    // The first entry (index 0) is the fallback for unknown / default tiles.
    // Each "hex type" the design calls for is a combination of flags + effects.
    auto add = [&](TerrainType t) { upsert(t); };

    // id            cost  pass  los    cover high  death  enter        aura
    add({"plain",     1.0, true,  false, 0.00, false, false, {}, {}});
    add({"forest",    2.0, true,  true,  0.30, false, false, {}, {}});
    add({"mountain",  3.0, true,  true,  0.45, true,  false, {}, {}}); // high ground + cover
    add({"highground",1.0, true,  false, 0.20, true,  false, {}, {}}); // a "high tile" for ranged
    add({"water",     2.5, true,  false, 0.00, false, false, {}, {"mired"}});   // liquid: slows
    add({"ice",       1.5, true,  false, 0.00, false, false, {}, {"chilled"}}); // liquid: chills
    add({"lava",      2.0, true,  false, 0.00, false, false, {}, {"burning"}}); // damaging hazard
    add({"sanctum",   1.0, true,  false, 0.00, false, false, {}, {"regen"}});   // healing tile
    add({"hole",      1.0, true,  false, 0.00, false, true,  {}, {}});          // instant death
    add({"obstacle",  1.0, false, true,  0.00, false, false, {}, {}});          // impassable wall
}

DeployKind deployKindFromString(const std::string& s) {
    if (s == "melee")  return DeployKind::Melee;
    if (s == "ranged") return DeployKind::Ranged;
    if (s == "any")    return DeployKind::Any;
    return DeployKind::None;
}

const char* deployKindToString(DeployKind k) {
    switch (k) {
        case DeployKind::Melee:  return "melee";
        case DeployKind::Ranged: return "ranged";
        case DeployKind::Any:    return "any";
        default:                 return "none";
    }
}

SiteType siteFromString(const std::string& s) {
    if (s == "playerBase")       return SiteType::PlayerBase;
    if (s == "enemyBase")        return SiteType::EnemyBase;
    if (s == "neutralObjective") return SiteType::NeutralObjective;
    return SiteType::None;
}

const char* siteToString(SiteType s) {
    switch (s) {
        case SiteType::PlayerBase:       return "playerBase";
        case SiteType::EnemyBase:        return "enemyBase";
        case SiteType::NeutralObjective: return "neutralObjective";
        case SiteType::None: default:    return "none";
    }
}

void HexGrid::setTile(const Hex& h, const std::string& terrainId,
                      bool deployable, int elevation, SiteType site) {
    int idx = cat_.index(terrainId);
    if (idx < 0) idx = 0; // unknown id falls back to the first default ("plain")
    Tile t;
    t.terrain = idx;
    t.deployable = deployable;
    t.deploy = deployable ? DeployKind::Any : DeployKind::None;
    t.elevation = elevation;
    t.site = site;
    tiles_[h] = t;
}

const Tile& HexGrid::at(const Hex& h) const {
    static const Tile offMap{}; // terrain 0; only reached when contains() is false
    auto it = tiles_.find(h);
    return it == tiles_.end() ? offMap : it->second;
}

const TerrainType& HexGrid::terrainAt(const Hex& h) const {
    // Off-map hexes behave as an impassable, sight-blocking wall.
    static const TerrainType wall{"<offmap>", 1.0, false, true, 0.0, false, false, {}, {}};
    auto it = tiles_.find(h);
    if (it == tiles_.end()) return wall;
    return cat_.at(it->second.terrain);
}

bool   HexGrid::passable(const Hex& h)     const { return contains(h) && terrainAt(h).passable; }
bool   HexGrid::routable(const Hex& h)     const { const auto& t = terrainAt(h); return contains(h) && t.passable && !t.instantDeath; }
double HexGrid::moveCost(const Hex& h)     const { return terrainAt(h).moveCost; }
double HexGrid::cover(const Hex& h)        const { return contains(h) ? terrainAt(h).cover : 0.0; }
bool   HexGrid::blocksLos(const Hex& h)    const { return terrainAt(h).blocksLos; }
bool   HexGrid::highGround(const Hex& h)   const { return contains(h) && terrainAt(h).highGround; }
bool   HexGrid::instantDeath(const Hex& h) const { return contains(h) && terrainAt(h).instantDeath; }

std::vector<Hex> HexGrid::routableNeighbors(const Hex& h) const {
    std::vector<Hex> out;
    out.reserve(6);
    for (const Hex& n : hexNeighbors(h))
        if (routable(n)) out.push_back(n);
    return out;
}

bool HexGrid::lineOfSight(const Hex& a, const Hex& b) const {
    std::vector<Hex> line = hexLine(a, b);
    for (size_t i = 1; i + 1 < line.size(); ++i)
        if (blocksLos(line[i])) return false;
    return true;
}

} // namespace ht
