// grid.hpp — the battle map: hex tiles, terrain and line-of-sight (TЗ §2.1).
#pragma once
#include "hex.hpp"
#include <string>
#include <unordered_map>
#include <vector>

namespace ht {

// Terrain kinds influence movement cost, line-of-sight and cover. The set is
// fixed in code but each kind's numbers come from data, so balance is tunable.
enum class Terrain {
    Plain,
    Forest,
    Mountain,
    Water,
    Obstacle  // impassable wall / blocker
};

Terrain terrainFromString(const std::string& s);
const char* terrainToString(Terrain t);

// Static, data-tunable properties of a terrain kind.
struct TerrainInfo {
    double moveCost = 1.0;   // multiplier added to A* path cost
    bool   passable = true;  // can ground units enter
    bool   blocksLos = false;// blocks line of sight through the tile
    double cover = 0.0;      // 0..1 damage reduction granted to occupants
};

// One map cell. Elevation feeds high-ground rules (TЗ §2.1 — height levels).
struct Tile {
    Terrain terrain = Terrain::Plain;
    int elevation = 0;
    bool deployable = false; // may the player place a unit here at start
};

class HexGrid {
public:
    HexGrid() { resetTerrainTable(); }

    // Tile access. Out-of-map hexes report as an impassable obstacle so callers
    // never need a separate bounds branch.
    bool contains(const Hex& h) const { return tiles_.count(h) > 0; }
    const Tile& at(const Hex& h) const;
    void set(const Hex& h, const Tile& t) { tiles_[h] = t; }

    const std::unordered_map<Hex, Tile, HexHash>& tiles() const { return tiles_; }

    // Per-terrain tuning (loaded from data; defaults are sensible).
    const TerrainInfo& info(Terrain t) const { return terrain_[(int)t]; }
    void setInfo(Terrain t, const TerrainInfo& i) { terrain_[(int)t] = i; }

    bool passable(const Hex& h) const { return contains(h) && info(at(h).terrain).passable; }
    double moveCost(const Hex& h) const { return info(at(h).terrain).moveCost; }
    double cover(const Hex& h) const { return contains(h) ? info(at(h).terrain).cover : 0.0; }

    // Passable neighbours of a hex (movement graph used by pathfinding).
    std::vector<Hex> passableNeighbors(const Hex& h) const;

    // True if nothing blocks sight from a to b. Terrain that blocks LOS only
    // counts at intermediate hexes, not at the two endpoints themselves.
    bool lineOfSight(const Hex& a, const Hex& b) const;

private:
    void resetTerrainTable();

    std::unordered_map<Hex, Tile, HexHash> tiles_;
    std::vector<TerrainInfo> terrain_;
};

} // namespace ht
