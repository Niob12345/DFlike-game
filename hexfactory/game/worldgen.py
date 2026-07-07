"""
Procedural, infinite world generation.

Every hex's terrain is a pure function of (q, r) and the world seed, so the map
is infinite and needs no storage — we compute deposits on demand as the camera
moves.  Deposits appear as smooth gradient "blobs" produced by layered value
noise with domain warping, so richness and purity fade naturally from a hot
core out to the edges (procedural patches, as the design asks).

Five raw deposit families plus water, each on its own noise field so they
cluster in different regions of the map:

  poly   -> polymetallic ore  (purity grade drives which metals dominate)
  coal   -> coal (lignite / bituminous / anthracite by richness band)
  vein   -> mineral veins (sulfur, limestone, silica, phosphate, saltpeter)
  oil    -> crude oil pools
  gas    -> natural gas fields
  water  -> lakes / seas (block building; a terrain feature)

Generation is fully configurable per family via a GenConfig: how FREQUENT a
family is, how BIG its blobs are, and how RICH the ore inside is.  The new-game
screen exposes these knobs.
"""

import math
from dataclasses import dataclass, field


def _hash2(ix, iy, seed):
    h = (ix * 374761393 + iy * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    h = (h ^ (h >> 13)) * 1274126177 & 0xFFFFFFFF
    h ^= h >> 16
    return (h & 0xFFFFFFFF) / 0xFFFFFFFF


def _smooth(t):
    return t * t * (3 - 2 * t)


def value_noise(x, y, seed):
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    v00 = _hash2(ix, iy, seed)
    v10 = _hash2(ix + 1, iy, seed)
    v01 = _hash2(ix, iy + 1, seed)
    v11 = _hash2(ix + 1, iy + 1, seed)
    ux, uy = _smooth(fx), _smooth(fy)
    a = v00 + (v10 - v00) * ux
    b = v01 + (v11 - v01) * ux
    return a + (b - a) * uy


def fbm(x, y, seed, octaves=4, lac=2.0, gain=0.5):
    amp, freq, total, norm = 1.0, 1.0, 0.0, 0.0
    for _ in range(octaves):
        total += amp * value_noise(x * freq, y * freq, seed)
        norm += amp
        amp *= gain
        freq *= lac
    return total / norm


@dataclass
class Deposit:
    family: str        # poly | coal | vein | oil | gas
    resource: str      # concrete resource id extracted here
    richness: float    # 0..1  -> extraction rate multiplier
    purity: float      # 0..1  -> quality (affects yield / which resource)


# Mineral-vein sub-resources chosen by a secondary field.
VEIN_KINDS = ["sulfur", "limestone", "silica", "phosphate", "saltpeter"]

FAMILIES = ["poly", "coal", "vein", "oil", "gas"]

# Per-family knobs, each 0..1:
#   freq -> how common the family is (higher = more/larger coverage)
#   size -> how big individual blobs are
#   rich -> how rich the ore inside tends to be
DEFAULT_GEN = {
    "poly":  {"freq": 0.55, "size": 0.50, "rich": 0.60},
    "coal":  {"freq": 0.50, "size": 0.50, "rich": 0.55},
    "vein":  {"freq": 0.45, "size": 0.45, "rich": 0.50},
    "oil":   {"freq": 0.38, "size": 0.55, "rich": 0.60},
    "gas":   {"freq": 0.42, "size": 0.50, "rich": 0.60},
    "water": {"freq": 0.40, "size": 0.55, "rich": 0.00},
}

# Distinct seed offsets so families don't correlate.
_SEED_OFFSET = {"poly": 11, "coal": 29, "vein": 47, "oil": 71, "gas": 97, "water": 123}


def default_config():
    return {k: dict(v) for k, v in DEFAULT_GEN.items()}


class World:
    def __init__(self, seed=1337, config=None):
        self.seed = seed & 0xFFFFFF
        self.config = default_config()
        if config:
            for fam, params in config.items():
                if fam in self.config:
                    self.config[fam].update(params)
        # precompute (seed, scale) per family from the size knob
        self.fields = {}
        for fam in _SEED_OFFSET:
            size = self.config[fam]["size"]
            scale = 0.09 - 0.06 * size          # bigger size -> lower freq -> bigger blobs
            self.fields[fam] = (self.seed + _SEED_OFFSET[fam], scale)

    # -- noise helpers ------------------------------------------------------
    def _warp(self, q, r, s):
        wx = fbm(q * 0.03 + 5.2, r * 0.03 + 1.7, s + 3, octaves=3)
        wy = fbm(q * 0.03 + 9.1, r * 0.03 + 4.4, s + 8, octaves=3)
        return q + (wx - 0.5) * 14.0, r + (wy - 0.5) * 14.0

    def _blob(self, q, r, family):
        s, scale = self.fields[family]
        wq, wr = self._warp(q, r, s)
        return fbm(wq * scale, wr * scale, s, octaves=4)  # 0..1

    def _threshold(self, family):
        # higher freq -> lower threshold -> more coverage
        return 0.80 - 0.30 * self.config[family]["freq"]

    # -- terrain queries ----------------------------------------------------
    def water_at(self, q, r):
        return self._blob(q, r, "water") > self._threshold("water")

    def deposit_at(self, q, r):
        """Return a Deposit for this hex, or None for empty ground / water."""
        if self.water_at(q, r):
            return None

        best, best_val = None, 0.0
        for fam in FAMILIES:
            v = self._blob(q, r, fam)
            thr = self._threshold(fam)
            if v > thr:
                intensity = (v - thr) / (1.0 - thr)
                if intensity > best_val:
                    best_val, best = intensity, fam
        if best is None:
            return None

        intensity = best_val
        rich_knob = self.config[best]["rich"]
        richness = (0.2 + 0.8 * intensity) * (0.5 + rich_knob)
        richness = max(0.05, min(1.0, richness))

        s = self.fields[best][0]
        purity = 0.2 + 0.8 * fbm(q * 0.12 + 2.0, r * 0.12 + 2.0, s + 100, octaves=3)
        purity = max(0.0, min(1.0, purity * (0.6 + 0.6 * intensity)))

        if best == "poly":
            res = "poly_ore"
        elif best == "coal":
            res = ("coal_anthra" if richness > 0.8 else
                   "coal_bitumin" if richness > 0.5 else "coal_lignite")
        elif best == "vein":
            idx = int(fbm(q * 0.09 + 7, r * 0.09 + 7, s + 200, octaves=2)
                      * len(VEIN_KINDS)) % len(VEIN_KINDS)
            res = VEIN_KINDS[idx]
        elif best == "oil":
            res = "crude_oil"
        else:
            res = "natural_gas"

        return Deposit(best, res, round(richness, 3), round(purity, 3))
