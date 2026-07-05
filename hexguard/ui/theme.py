"""Цвета и шрифты интерфейса."""
import pygame

BG = (24, 26, 32)
PANEL = (34, 38, 48)
PANEL_LIGHT = (46, 52, 64)
TEXT = (225, 228, 235)
TEXT_DIM = (150, 156, 168)
ACCENT = (255, 196, 64)
GOOD = (96, 200, 120)
BAD = (226, 84, 84)

TILE_COLORS = {
    "#": (30, 32, 38),
    ".": (96, 102, 96),
    "H": (134, 128, 110),
    "O": (18, 18, 24),
    "S": (140, 70, 70),
    "B": (70, 100, 150),
}
TILE_EDGE = (52, 56, 64)

CLASS_COLORS = {
    "vanguard": (232, 152, 48),
    "guard": (212, 78, 78),
    "defender": (110, 140, 200),
    "sniper": (238, 208, 76),
    "caster": (170, 110, 220),
    "medic": (98, 200, 130),
    "supporter": (80, 190, 200),
    "specialist": (220, 100, 180),
}
CLASS_LETTERS = {
    "vanguard": "А", "guard": "С", "defender": "З", "sniper": "Л",
    "caster": "М", "medic": "В", "supporter": "П", "specialist": "Т",
}

ENEMY_COLOR = (208, 74, 64)
ENEMY_FLY = (230, 130, 90)
HP_BACK = (20, 20, 24)
HP_OP = (96, 200, 120)
HP_EN = (226, 84, 84)
SP_BAR = (255, 196, 64)

_fonts: dict = {}


def font(size: int, bold: bool = False) -> pygame.font.Font:
    key = (size, bold)
    if key not in _fonts:
        _fonts[key] = pygame.font.SysFont(
            "arial,dejavusans,liberationsans,freesans", size, bold=bold)
    return _fonts[key]
