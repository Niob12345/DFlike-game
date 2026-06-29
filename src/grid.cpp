#include "hextactics/grid.hpp"
#include <array>

namespace ht {

Terrain terrainFromString(const std::string& s) {
    if (s == "forest")   return Terrain::Forest;
    if (s == "mountain") return Terrain::Mountain;
    if (s == "water")    return Terrain::Water;
    if (s == "obstacle") return Terrain::Obstacle;
    return Terrain::Plain;
}

const char* terrainToString(Terrain t) {
    switch (t) {
        case Terrain::Forest:   return "forest";
        case Terrain::Mountain: return "mountain";
        case Terrain::Water:    return "water";
        case Terrain::Obstacle: return "obstacle";
        case Terrain::Plain:    default: return "plain";
    }
}

void HexGrid::resetTerrainTable() {
    terrain_.assign(5, TerrainInfo{});
    // Plain: open, cheap, no cover.
    terrain_[(int)Terrain::Plain]    = TerrainInfo{1.0, true,  false, 0.0};
    // Forest: slower, blocks sight, gives cover.
    terrain_[(int)Terrain::Forest]   = TerrainInfo{2.0, true,  true,  0.30};
    // Mountain: expensive high ground, blocks sight, strong cover.
    terrain_[(int)Terrain::Mountain] = TerrainInfo{3.0, true,  true,  0.45};
    // Water: passable but punishing (no cover).
    terrain_[(int)Terrain::Water]    = TerrainInfo{2.5, true,  false, 0.0};
    // Obstacle: impassable and sight-blocking.
    terrain_[(int)Terrain::Obstacle] = TerrainInfo{1.0, false, true,  0.0};
}

const Tile& HexGrid::at(const Hex& h) const {
    static const Tile offMap{Terrain::Obstacle, 0, false};
    auto it = tiles_.find(h);
    return it == tiles_.end() ? offMap : it->second;
}

std::vector<Hex> HexGrid::passableNeighbors(const Hex& h) const {
    std::vector<Hex> out;
    out.reserve(6);
    for (const Hex& n : hexNeighbors(h))
        if (passable(n)) out.push_back(n);
    return out;
}

bool HexGrid::lineOfSight(const Hex& a, const Hex& b) const {
    std::vector<Hex> line = hexLine(a, b);
    for (size_t i = 1; i + 1 < line.size(); ++i) {
        const Tile& t = at(line[i]);
        if (info(t.terrain).blocksLos) return false;
    }
    return true;
}

} // namespace ht
