from hexguard.core import hexmath as hm


def test_distance():
    assert hm.hex_distance((0, 0), (0, 0)) == 0
    assert hm.hex_distance((0, 0), (3, 0)) == 3
    assert hm.hex_distance((0, 0), (2, -2)) == 2
    assert hm.hex_distance((1, 1), (-1, -1)) == 4


def test_neighbors_are_distance_one():
    for nb in hm.neighbors((4, -2)):
        assert hm.hex_distance((4, -2), nb) == 1


def test_rotate_full_circle():
    v = (3, -1)
    assert hm.rotate(v, 6) == v
    assert hm.rotate(v, 0) == v


def test_rotate_direction_cycle():
    # поворот направления E на 1 шаг даёт NE и т.д.
    for i in range(6):
        assert hm.rotate(hm.DIRECTIONS[0], i) == hm.DIRECTIONS[i]


def test_offset_roundtrip():
    for col in range(-3, 8):
        for row in range(-3, 8):
            h = hm.offset_to_axial(col, row)
            assert hm.axial_to_offset(h) == (col, row)


def test_pixel_roundtrip():
    for h in hm.hex_range((0, 0), 4):
        x, y = hm.axial_to_pixel(h, 23.0)
        assert hm.pixel_to_axial(x, y, 23.0) == h


def test_hex_range_size():
    # 1 + 6 + 12 + 18 = 37 гексов при радиусе 3
    assert len(hm.hex_range((5, 5), 3)) == 37


def test_facing_from_delta():
    assert hm.facing_from_delta((0, 0), (3, 0)) == 0    # восток
    assert hm.facing_from_delta((0, 0), (-2, 0)) == 3   # запад
