// pathfinding.hpp — A* on the hex movement graph (TЗ §2.1 — A* on hex coords).
#pragma once
#include "hex.hpp"
#include "grid.hpp"
#include <vector>

namespace ht {

// A* from `start` to `goal` over passable hexes, weighting each step by the
// destination tile's move cost. Returns the path including both endpoints, or
// an empty vector if no route exists. `blocked` lets callers treat occupied
// hexes (e.g. by other units — zones of control) as temporarily impassable.
std::vector<Hex> findPath(
    const HexGrid& grid,
    const Hex& start,
    const Hex& goal,
    const std::function<bool(const Hex&)>& blocked = nullptr,
    bool flying = false);

// Total move cost of walking a path (sum of entered tiles' costs). The start
// tile is free; each subsequent tile contributes its move cost.
double pathCost(const HexGrid& grid, const std::vector<Hex>& path);

} // namespace ht
