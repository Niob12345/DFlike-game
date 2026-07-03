// hex.hpp — hexagonal grid coordinate math (TЗ §2.1).
//
// Uses axial coordinates (q, r) for storage and cube coordinates (x, y, z) for
// algorithms, following the standard reference at redblobgames.com/grids/hexagons.
// All map logic — distance, neighbours, line-of-sight, ranges — builds on this.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <vector>
#include <cmath>
#include <functional>
#include <limits>

namespace ht {

// Axial hex coordinate. The implicit third cube axis is s = -q - r.
struct Hex {
    int q = 0;
    int r = 0;

    constexpr Hex() = default;
    constexpr Hex(int q_, int r_) : q(q_), r(r_) {}

    constexpr int s() const { return -q - r; }

    bool operator==(const Hex& o) const { return q == o.q && r == o.r; }
    bool operator!=(const Hex& o) const { return !(*this == o); }
    Hex operator+(const Hex& o) const { return Hex(q + o.q, r + o.r); }
    Hex operator-(const Hex& o) const { return Hex(q - o.q, r - o.r); }
};

// The six axial direction vectors, ordered clockwise from "east".
inline const std::vector<Hex>& hexDirections() {
    static const std::vector<Hex> dirs = {
        Hex(+1, 0), Hex(+1, -1), Hex(0, -1),
        Hex(-1, 0), Hex(-1, +1), Hex(0, +1)
    };
    return dirs;
}

// Neighbour in one of the six directions (0..5).
inline Hex hexNeighbor(const Hex& h, int dir) {
    const auto& d = hexDirections();
    return h + d[((dir % 6) + 6) % 6];
}

// All six neighbours of a hex.
inline std::vector<Hex> hexNeighbors(const Hex& h) {
    std::vector<Hex> out;
    out.reserve(6);
    for (int d = 0; d < 6; ++d) out.push_back(hexNeighbor(h, d));
    return out;
}

// Direction index (0..5) of the step from `from` to its neighbour `to`, or -1
// if `to` is not a neighbour. Used to read a unit's facing from its last move.
inline int hexNeighborDir(const Hex& from, const Hex& to) {
    const auto& d = hexDirections();
    Hex delta = to - from;
    for (int i = 0; i < 6; ++i) if (d[i] == delta) return i;
    return -1;
}

// Rotate an axial vector/offset about the origin by `steps` × 60°. Step +1
// advances to the next direction index, so a shape authored along direction 0
// can be re-aimed along any facing. Works in cube space.
inline Hex hexRotate(const Hex& h, int steps) {
    int x = h.q, z = h.r, y = -x - z;
    steps = ((steps % 6) + 6) % 6;
    for (int i = 0; i < steps; ++i) {
        int nx = -y, ny = -z, nz = -x; // +60° (index +1) in cube space
        x = nx; y = ny; z = nz;
    }
    return Hex(x, z);
}

// Best-matching direction index (0..5) pointing from `from` toward `to`.
// Used when the player aims a skill at an arbitrary target hex.
inline int hexDirectionIndexTo(const Hex& from, const Hex& to) {
    Hex delta = to - from;
    if (delta.q == 0 && delta.r == 0) return 0;
    int dx = delta.q, dz = delta.r, dy = -dx - dz;
    const auto& dirs = hexDirections();
    int best = 0; long bestDot = std::numeric_limits<long>::min();
    for (int i = 0; i < 6; ++i) {
        int vx = dirs[i].q, vz = dirs[i].r, vy = -vx - vz;
        long dot = (long)dx * vx + (long)dy * vy + (long)dz * vz;
        if (dot > bestDot) { bestDot = dot; best = i; }
    }
    return best;
}

// How far (0..3 sixty-degree steps) an incoming direction `dir` is from where a
// unit is `facing`: 0 = dead ahead, 1 = near flank, 2 = rear flank, 3 = directly
// behind. Drives the facing-based hit/dodge/block model.
inline int hexFacingDiff(int facing, int dir) {
    int d = (((facing - dir) % 6) + 6) % 6;
    return std::min(d, 6 - d);
}

// Pixel centre of a hex for a FLAT-TOP layout (flat side down), the orientation
// the game uses. Provided for the future renderer; `size` is the hex radius.
inline void hexToPixelFlat(const Hex& h, double size, double& x, double& y) {
    x = size * (1.5 * h.q);
    y = size * (1.7320508075688772 * (h.r + h.q / 2.0)); // sqrt(3)
}

// Flat-top "odd-q" offset coordinates: laying an axial map out on a rectangular
// (col,row) grid, with odd columns nudged down half a hex — the usual "square"
// hex-map look. Adjacency/pathfinding stay in axial; this is purely layout.
inline Hex hexFromOffsetQ(int col, int row) {
    int q = col;
    int r = row - (col - (col & 1)) / 2;
    return Hex(q, r);
}
inline void hexToOffsetQ(const Hex& h, int& col, int& row) {
    col = h.q;
    row = h.r + (h.q - (h.q & 1)) / 2;
}

// Manhattan-on-cube distance between two hexes.
inline int hexDistance(const Hex& a, const Hex& b) {
    int dq = std::abs(a.q - b.q);
    int dr = std::abs(a.r - b.r);
    int ds = std::abs(a.s() - b.s());
    return (dq + dr + ds) / 2;
}

// Linear interpolation in cube space, rounded back to the nearest hex.
inline Hex hexRound(double q, double r) {
    double s = -q - r;
    long rq = std::lround(q), rr = std::lround(r), rs = std::lround(s);
    double dq = std::abs(rq - q), dr = std::abs(rr - r), ds = std::abs(rs - s);
    if (dq > dr && dq > ds) rq = -rr - rs;
    else if (dr > ds)       rr = -rq - rs;
    return Hex((int)rq, (int)rr);
}

// The hexes a straight line crosses from a to b, inclusive. Used for
// line-of-sight checks against blocking terrain (TЗ §2.1 — visibility/LOS).
inline std::vector<Hex> hexLine(const Hex& a, const Hex& b) {
    int n = hexDistance(a, b);
    std::vector<Hex> out;
    out.reserve(n + 1);
    if (n == 0) { out.push_back(a); return out; }
    // Nudge the endpoints off-lattice to avoid ambiguous edge crossings.
    for (int i = 0; i <= n; ++i) {
        double t = (double)i / (double)n;
        double q = a.q + (b.q - a.q) * t + 1e-6;
        double r = a.r + (b.r - a.r) * t + 1e-6;
        out.push_back(hexRound(q, r));
    }
    return out;
}

// All hexes within `radius` steps of the centre (inclusive).
inline std::vector<Hex> hexRange(const Hex& center, int radius) {
    std::vector<Hex> out;
    for (int dq = -radius; dq <= radius; ++dq) {
        int lo = std::max(-radius, -dq - radius);
        int hi = std::min(radius, -dq + radius);
        for (int dr = lo; dr <= hi; ++dr)
            out.push_back(Hex(center.q + dq, center.r + dr));
    }
    return out;
}

// Hash so Hex can key unordered containers.
struct HexHash {
    size_t operator()(const Hex& h) const {
        // Pack the two 32-bit coords into one 64-bit value, then mix.
        uint64_t x = (uint64_t)(uint32_t)h.q;
        uint64_t y = (uint64_t)(uint32_t)h.r;
        uint64_t k = x * 0x9E3779B97F4A7C15ull ^ (y + 0x165667B19E3779F9ull);
        k ^= k >> 29; k *= 0xBF58476D1CE4E5B9ull; k ^= k >> 32;
        return (size_t)k;
    }
};

} // namespace ht
