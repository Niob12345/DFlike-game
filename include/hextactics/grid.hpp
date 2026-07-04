// grid.hpp — the battle map: data-driven hex tiles, terrain and sites (TЗ §2.1).
//
// Terrain kinds are NOT a fixed enum: they live in a data-driven catalogue keyed
// by string id, so content and mods can add new tile kinds (holes, liquids,
// high ground, hazards that heal/damage/slow, …) without changing engine code.
// Each tile also carries a *site* role (player/enemy base, neutral objective).
#pragma once
#include "hex.hpp"
#include <string>
#include <unordered_map>
#include <vector>

namespace ht {

// Static, data-tunable properties of a terrain kind. Behaviour that the user
// described as distinct "hex types" is expressed as combinations of these flags
// plus the effect lists — e.g. a "hole" is instantDeath, a "liquid" carries a
// slow aura, a "high tile" is highGround.
struct TerrainType {
    std::string id = "plain";
    double moveCost = 1.0;     // multiplier added to A* path cost
    bool   passable = true;    // can a unit occupy this tile at all
    bool   blocksLos = false;  // blocks line of sight through the tile
    double cover = 0.0;        // 0..1 damage reduction granted to occupants
    bool   highGround = false; // ranged units here gain range and shoot over LOS blockers
    bool   instantDeath = false; // a "hole": any unit standing here dies (pathing avoids it)

    // Status effects (by id) the terrain imposes. `enterEffects` fire once when a
    // unit steps in; `auraEffects` are continuously refreshed while it stays.
    std::vector<std::string> enterEffects;
    std::vector<std::string> auraEffects;

    std::string sprite = "";  // graphics hook: optional tile art id (unused for now)
};

// Catalogue of terrain kinds. Tiles reference entries by index for cheap access.
class TerrainCatalog {
public:
    TerrainCatalog() { installDefaults(); }

    int index(const std::string& id) const {
        auto it = byId_.find(id);
        return it == byId_.end() ? -1 : it->second;
    }
    // Adds a new kind or overwrites an existing one with the same id; returns index.
    int upsert(const TerrainType& t);
    const TerrainType& at(int idx) const { return types_[(size_t)idx]; }
    size_t size() const { return types_.size(); }

private:
    void installDefaults();
    std::vector<TerrainType> types_;
    std::unordered_map<std::string, int> byId_;
};

// Site role of a tile (TЗ §2.5 — bases / objectives).
enum class SiteType { None, PlayerBase, EnemyBase, NeutralObjective };
SiteType siteFromString(const std::string& s);
const char* siteToString(SiteType s);

// Deploy slot kind (Arknights melee/ranged tiles). `Any` accepts every class.
enum class DeployKind { None, Melee, Ranged, Any };
DeployKind deployKindFromString(const std::string& s);
const char* deployKindToString(DeployKind k);

// One map cell. `terrain` indexes the grid's catalogue.
struct Tile {
    int terrain = 0;          // catalogue index (0 = first default = "plain")
    int elevation = 0;
    bool deployable = false;  // kept in sync with deploy != None (legacy reads)
    DeployKind deploy = DeployKind::None;
    SiteType site = SiteType::None;
};

class HexGrid {
public:
    HexGrid() = default;

    TerrainCatalog& catalog() { return cat_; }
    const TerrainCatalog& catalog() const { return cat_; }

    // --- Tile access --------------------------------------------------------
    bool contains(const Hex& h) const { return tiles_.count(h) > 0; }
    const Tile& at(const Hex& h) const;
    void set(const Hex& h, const Tile& t) { tiles_[h] = t; }
    // Convenience: place a tile by terrain id (resolves to plain if unknown).
    void setTile(const Hex& h, const std::string& terrainId,
                 bool deployable = false, int elevation = 0,
                 SiteType site = SiteType::None);

    const std::unordered_map<Hex, Tile, HexHash>& tiles() const { return tiles_; }

    // --- Terrain queries (off-map reads as an impassable, sight-blocking wall) -
    const TerrainType& terrainAt(const Hex& h) const;
    bool passable(const Hex& h) const;        // can be occupied
    bool routable(const Hex& h) const;        // pathfinding may route through it
    double moveCost(const Hex& h) const;
    double cover(const Hex& h) const;
    bool blocksLos(const Hex& h) const;
    bool highGround(const Hex& h) const;
    bool instantDeath(const Hex& h) const;
    int  elevation(const Hex& h) const { return at(h).elevation; }

    // Routable neighbours of a hex (the movement graph used by pathfinding).
    std::vector<Hex> routableNeighbors(const Hex& h) const;

    // True if nothing blocks sight from a to b (endpoints never block).
    bool lineOfSight(const Hex& a, const Hex& b) const;

private:
    TerrainCatalog cat_;
    std::unordered_map<Hex, Tile, HexHash> tiles_;
};

} // namespace ht
