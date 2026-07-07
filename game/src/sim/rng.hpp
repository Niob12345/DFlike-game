// Deterministic RNG so combat, galaxy and market simulations are reproducible
// from a seed (needed for tests and for save/replay later).
#pragma once
#include <cstdint>

namespace sim {

// SplitMix64 — tiny, fast, good enough for gameplay randomness.
struct Rng {
    uint64_t state;
    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ull) : state(seed) {}

    uint64_t next() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    // Float in [0, 1).
    float unit() { return (next() >> 40) * (1.0f / 16777216.0f); }
    // Float in [lo, hi).
    float range(float lo, float hi) { return lo + unit() * (hi - lo); }
    // Int in [lo, hi].
    int rangeI(int lo, int hi) {
        if (hi <= lo) return lo;
        return lo + static_cast<int>(next() % static_cast<uint64_t>(hi - lo + 1));
    }
    bool chance(float p) { return unit() < p; }
};

} // namespace sim
