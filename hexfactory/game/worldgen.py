"""
Procedural, infinite world generation.

Every hex's terrain is a pure function of (q, r) and the world seed, so the map
is infinite and needs no storage — we compute deposits on demand as the camera
moves.  Deposits appear as smooth gradient "blobs" produced by layered value
noise with domain warping, so richness and purity fade naturally from a hot
core out to the edges (procedural patches, as the design asks).

Five raw deposit families, each on its own noise field so they cluster in
different regions of the map:

  poly   -> polymetallic ore  (purity grade drives which metals dominate)
  coal   -> coal (lignite / bituminous / anthracite by richness band)
  vein   -> mineral veins (sulfur, limestone, silica, phosphate, saltpeter)
  oil    -> crude oil pools
  gas    -> natural gas fields
"""

import math
from dataclasses import dataclass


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


class World:
    def __init__(self, seed=1337):
        self.seed = seed & 0xFFFFFF
        # each family gets a distinct seed offset & spatial scale
        self.fields = {
            "poly": (self.seed + 11, 0.055),
            "coal": (self.seed + 29, 0.060),
            "vein": (self.seed + 47, 0.070),
            "oil":  (self.seed + 71, 0.045),
            "gas":  (self.seed + 97, 0.050),
        }

    def _warp(self, q, r, s):
        # domain warp for organic blob shapes
        wx = fbm(q * 0.03 + 5.2, r * 0.03 + 1.7, s + 3, octaves=3)
        wy = fbm(q * 0.03 + 9.1, r * 0.03 + 4.4, s + 8, octaves=3)
        return q + (wx - 0.5) * 14.0, r + (wy - 0.5) * 14.0

    def _blob(self, q, r, family):
        s, scale = self.fields[family]
        wq, wr = self._warp(q, r, s)
        n = fbm(wq * scale, wr * scale, s, octaves=4)
        return n  # 0..1

    def deposit_at(self, q, r):
        """Return a Deposit for this hex, or None for empty ground.

        Different families use different thresholds so the map isn't crowded;
        the strongest family at a hex wins if several overlap.
        """
        best = None
        best_val = 0.0
        vals = {fam: self._blob(q, r, fam) for fam in self.fields}

        # Family-specific "core" thresholds; value above threshold = inside a
        # deposit, and (value-thr)/(1-thr) gives a 0..1 intensity that peaks at
        # the blob core -> natural richness/purity gradient.
        thr = {"poly": 0.62, "coal": 0.64, "vein": 0.66, "oil": 0.70, "gas": 0.68}
        for fam, v in vals.items():
            if v > thr[fam]:
                intensity = (v - thr[fam]) / (1.0 - thr[fam])
                if intensity > best_val:
                    best_val = intensity
                    best = fam

        if best is None:
            return None

        intensity = best_val
        richness = 0.25 + 0.75 * intensity
        # purity uses a second, finer field so within one blob quality varies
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
