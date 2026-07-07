"""
Pointy-top hexagonal grid math using axial coordinates (q, r).

Reference: https://www.redblobgames.com/grids/hexagons/
The world is infinite; hexes are addressed by integer (q, r) with no bounds.
"""

import math

SQRT3 = math.sqrt(3.0)

# The six neighbour directions in axial coords, ordered clockwise starting
# from the east-ish edge.  Index 0..5 doubles as an "edge id" for conveyors.
DIRECTIONS = [
    (1, 0), (1, -1), (0, -1), (-1, 0), (-1, 1), (0, 1),
]


def neighbor(q, r, d):
    dq, dr = DIRECTIONS[d % 6]
    return (q + dq, r + dr)


def neighbors(q, r):
    return [(q + dq, r + dr) for dq, dr in DIRECTIONS]


def direction_between(a, b):
    """Return edge id 0..5 if b is a direct neighbour of a, else None."""
    dq, dr = b[0] - a[0], b[1] - a[1]
    for i, (ddq, ddr) in enumerate(DIRECTIONS):
        if (ddq, ddr) == (dq, dr):
            return i
    return None


def axial_to_pixel(q, r, size):
    """Pointy-top layout. `size` is the hex circumradius in pixels."""
    x = size * (SQRT3 * q + SQRT3 / 2.0 * r)
    y = size * (1.5 * r)
    return x, y


def pixel_to_axial(x, y, size):
    q = (SQRT3 / 3.0 * x - 1.0 / 3.0 * y) / size
    r = (2.0 / 3.0 * y) / size
    return axial_round(q, r)


def axial_round(qf, rf):
    # convert to cube, round, fix the largest-drift coordinate
    xf, zf = qf, rf
    yf = -xf - zf
    rx, ry, rz = round(xf), round(yf), round(zf)
    dx, dy, dz = abs(rx - xf), abs(ry - yf), abs(rz - zf)
    if dx > dy and dx > dz:
        rx = -ry - rz
    elif dy > dz:
        ry = -rx - rz
    else:
        rz = -rx - ry
    return int(rx), int(rz)


def hex_corners(cx, cy, size):
    """Screen-space corners of a pointy-top hex centred at (cx, cy)."""
    pts = []
    for i in range(6):
        ang = math.pi / 180.0 * (60 * i - 90)
        pts.append((cx + size * math.cos(ang), cy + size * math.sin(ang)))
    return pts


def distance(a, b):
    return (abs(a[0] - b[0]) + abs(a[0] + a[1] - b[0] - b[1]) + abs(a[1] - b[1])) // 2


def line(a, b):
    """List of hexes along a straight line from a to b (inclusive), via cube
    interpolation.  Used to lay a multi-hex conveyor route between two points."""
    n = distance(a, b)
    if n == 0:
        return [a]
    ax, az = a
    ay = -ax - az
    bx, bz = b
    by = -bx - bz
    out = []
    for i in range(n + 1):
        t = i / n
        x = ax + (bx - ax) * t
        y = ay + (by - ay) * t
        z = az + (bz - az) * t
        rx, ry, rz = round(x), round(y), round(z)
        dx, dy, dz = abs(rx - x), abs(ry - y), abs(rz - z)
        if dx > dy and dx > dz:
            rx = -ry - rz
        elif dy > dz:
            ry = -rx - rz
        else:
            rz = -rx - ry
        out.append((int(rx), int(rz)))
    return out
