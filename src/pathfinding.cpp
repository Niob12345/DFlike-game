#include "hextactics/pathfinding.hpp"
#include <queue>
#include <unordered_map>
#include <algorithm>

namespace ht {

std::vector<Hex> findPath(
    const HexGrid& grid,
    const Hex& start,
    const Hex& goal,
    const std::function<bool(const Hex&)>& blocked) {

    // Routability (not mere passability) gates pathing, so routes avoid lethal
    // tiles like holes — a unit only ends up on one if it is pushed there.
    if (!grid.routable(start) || !grid.routable(goal)) return {};
    if (start == goal) return {start};

    struct Node {
        Hex h;
        double f;
        bool operator>(const Node& o) const { return f > o.f; }
    };

    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    std::unordered_map<Hex, Hex, HexHash> cameFrom;
    std::unordered_map<Hex, double, HexHash> gScore;

    gScore[start] = 0.0;
    open.push({start, (double)hexDistance(start, goal)});

    while (!open.empty()) {
        Hex cur = open.top().h;
        open.pop();

        if (cur == goal) {
            // Reconstruct the path back to the start.
            std::vector<Hex> path;
            for (Hex h = goal; ; h = cameFrom[h]) {
                path.push_back(h);
                if (h == start) break;
            }
            std::reverse(path.begin(), path.end());
            return path;
        }

        double curG = gScore[cur];
        for (const Hex& nb : grid.routableNeighbors(cur)) {
            // A blocked hex is impassable unless it's the goal itself, so a unit
            // can still path up to an enemy it intends to attack.
            if (blocked && blocked(nb) && !(nb == goal)) continue;

            double tentative = curG + grid.moveCost(nb);
            auto it = gScore.find(nb);
            if (it == gScore.end() || tentative < it->second) {
                gScore[nb] = tentative;
                cameFrom[nb] = cur;
                open.push({nb, tentative + (double)hexDistance(nb, goal)});
            }
        }
    }
    return {};
}

double pathCost(const HexGrid& grid, const std::vector<Hex>& path) {
    double cost = 0.0;
    for (size_t i = 1; i < path.size(); ++i)
        cost += grid.moveCost(path[i]);
    return cost;
}

} // namespace ht
