"""Редактор карт + процедурный генератор.

Рисование: выбрали тайл в палитре — красите ЛКМ (с зажатием), ПКМ стирает.
Спавны нумеруются автоматически (1..9), баз может быть несколько.
Маршруты: выберите спавн в палитре маршрутов и кликами задайте контрольные
точки — все волны из этого спавна пойдут через них (между точками — A*).
Волны генерируются автоматически по выбранной сложности; после сохранения
их можно тонко править в mods/custom/maps/<id>.json.
"""
from __future__ import annotations

import random

import pygame

from ..content import customs
from ..core.grid import MapDef
from ..core.hexmath import (axial_to_offset, axial_to_pixel, hex_corners,
                            offset_to_axial, pixel_to_axial)
from ..core.mapgen import _make_waves, build_tiers, generate_map
from ..core.waves import WaveScheduler
from . import theme
from .widgets import Button, Stepper, TextField, draw_text

PALETTE = [
    (".", "Дорога"), ("H", "Высота"), ("O", "Яма"),
    ("#", "Пусто"), ("S", "Спавн"), ("B", "База"),
]
FLYING = {"drone", "heavy_drone"}


class MapEditorScene:
    def __init__(self, app):
        self.app = app
        self.gw, self.gh = 15, 9
        self.grid: list[list[str]] = []
        self.routes: dict[str, list[tuple[int, int]]] = {}
        self.tool = "."
        self.route_spawn: str | None = None    # режим прокладки пути
        self.painting = False
        self.meta = {"name": "Моя карта"}
        self.gen = {"lanes": 2, "difficulty": 2}
        self.stg = {"initial_dp": 14, "life": 3, "max_deployed": 8,
                    "waves_seed": 0}
        self.size_cfg = {"gw": self.gw, "gh": self.gh}
        self.msg = ""
        self.map_id: str | None = None
        self._blank()
        self.relayout()

    # ---------- данные ----------

    def _blank(self):
        self.grid = [["#"] * self.gw for _ in range(self.gh)]
        self.routes = {}
        self.map_id = None

    def _resize(self):
        ngw = int(self.size_cfg["gw"])
        ngh = int(self.size_cfg["gh"])
        new = [["#"] * ngw for _ in range(ngh)]
        for r in range(min(self.gh, ngh)):
            for c in range(min(self.gw, ngw)):
                new[r][c] = self.grid[r][c]
        self.gw, self.gh = ngw, ngh
        self.grid = new
        self.relayout()

    def _spawn_digits(self) -> dict[str, tuple[int, int]]:
        out = {}
        for r in range(self.gh):
            for c in range(self.gw):
                if self.grid[r][c].isdigit():
                    out[self.grid[r][c]] = (c, r)
        return out

    def _generate(self):
        try:
            data = generate_map(self.gw, self.gh,
                                int(self.gen["lanes"]),
                                int(self.gen["difficulty"]),
                                seed=random.randrange(1 << 30),
                                enemies=self.app.content.enemies)
        except RuntimeError as e:
            self.msg = str(e)
            return
        self.grid = [list(row) + ["#"] * (self.gw - len(row))
                     for row in data["layout"]]
        self.gh = len(self.grid)
        self.gw = max(len(r) for r in self.grid)
        self.size_cfg["gw"], self.size_cfg["gh"] = self.gw, self.gh
        self.meta["name"] = data["name"]
        self.stg["initial_dp"] = data["initial_dp"]
        self.stg["life"] = data["life"]
        self.stg["max_deployed"] = data["max_deployed"]
        self._gen_waves_cache = data["waves"]
        self.routes = {}
        self.map_id = None
        self.relayout()
        self.msg = "Карта сгенерирована — можно редактировать"

    def _build_data(self) -> dict:
        digits = self._spawn_digits()
        if not digits:
            raise ValueError("Нет ни одной точки спавна")
        if not any("B" in row for row in self.grid):
            raise ValueError("Нет базы (B)")
        waves = getattr(self, "_gen_waves_cache", None)
        if not waves:
            waves = _make_waves(len(digits), int(self.gen["difficulty"]),
                                random.Random(self.stg["waves_seed"] or None),
                                build_tiers(self.app.content.enemies))
        # выбрасываем волны из удалённых спавнов, применяем маршруты
        for wave in waves:
            wave["spawns"] = [sp for sp in wave.get("spawns", [])
                              if str(sp.get("spawn", "1")) in digits]
        waves = [wv for wv in waves if wv.get("spawns")]
        if not waves:
            raise ValueError("Нет волн — нажмите «Новые волны (реролл)»")
        for wave in waves:
            for sp in wave.get("spawns", []):
                route = self.routes.get(str(sp.get("spawn", "1")))
                if route:
                    sp["route"] = [list(p) for p in route]
                else:
                    sp.pop("route", None)
        mid = self.map_id or f"u_{random.randrange(16**6):06x}"
        return {
            "id": mid,
            "name": self.meta["name"] or mid,
            "description": "Карта из встроенного редактора.",
            "layout": ["".join(row) for row in self.grid],
            "initial_dp": int(self.stg["initial_dp"]),
            "dp_regen": 1.0,
            "life": int(self.stg["life"]),
            "max_deployed": int(self.stg["max_deployed"]),
            "waves": waves,
        }

    def _validate(self, data) -> str | None:
        try:
            m = MapDef.from_json(data)
            flying = {eid for eid, e in self.app.content.enemies.items()
                      if e.flying}
            WaveScheduler(m, flying)
        except (ValueError, KeyError) as e:
            return str(e)
        return None

    def _save(self, quiet=False) -> bool:
        try:
            data = self._build_data()
        except ValueError as e:
            self.msg = f"Ошибка: {e}"
            return False
        err = self._validate(data)
        if err:
            self.msg = f"Ошибка: {err}"
            return False
        self.map_id = data["id"]
        customs.save_map(self.app.mods_dir, data)
        self.app.reload_content()
        if not quiet:
            self.msg = f"Сохранено: mods/custom/maps/{data['id']}.json"
        return True

    def _test(self):
        if self._save(quiet=True):
            from .app import BattleScene
            self.app.scene = BattleScene(self.app, self.map_id,
                                         back_scene=self)

    def _back(self):
        from .app import MenuScene
        self.app.scene = MenuScene(self.app)

    # ---------- раскладка ----------

    def relayout(self):
        w, h = self.app.size
        panel_x = w - 320
        self.panel_x = panel_x
        self.canvas = pygame.Rect(16, 96, panel_x - 32, h - 116)
        span_x = self.gw + 1.5
        span_y = self.gh * 0.78 + 1.5
        import math
        self.hexsz = min(self.canvas.w / (span_x * math.sqrt(3)),
                         self.canvas.h / (span_y * 1.55) * 1.03, 40)
        pts = [axial_to_pixel(offset_to_axial(c, r), self.hexsz)
               for r in range(self.gh) for c in (0, self.gw - 1)]
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        self.origin = (self.canvas.centerx - (max(xs) + min(xs)) / 2,
                       self.canvas.centery - (max(ys) + min(ys)) / 2)

        y = 66
        rh = 30
        pw = 300
        self.widgets = [
            TextField((panel_x, y, pw, 26), "Название", self.meta, "name"),
            Stepper((panel_x, y + rh, pw, 26), "Ширина", self.size_cfg,
                    "gw", 1, 9, 26),
            Stepper((panel_x, y + rh * 2, pw, 26), "Высота", self.size_cfg,
                    "gh", 1, 6, 15),
            Stepper((panel_x, y + rh * 3, pw, 26), "Нач. DP", self.stg,
                    "initial_dp", 1, 5, 60),
            Stepper((panel_x, y + rh * 4, pw, 26), "Жизни", self.stg,
                    "life", 1, 1, 20),
            Stepper((panel_x, y + rh * 5, pw, 26), "Лимит юнитов", self.stg,
                    "max_deployed", 1, 2, 20),
            Stepper((panel_x, y + rh * 6, pw, 26), "Сложность волн", self.gen,
                    "difficulty", 1, 1, 5),
            Stepper((panel_x, y + rh * 7, pw, 26), "Линий (для генерации)",
                    self.gen, "lanes", 1, 1, 3),
        ]
        by = y + rh * 8 + 8
        half = (pw - 8) // 2
        self.buttons = [
            Button((panel_x, by, half, 34), "Применить размер",
                   self._resize, (54, 60, 76), 14),
            Button((panel_x + half + 8, by, half, 34), "Очистить",
                   self._blank, (86, 52, 52), 14),
            Button((panel_x, by + 42, pw, 38), "СГЕНЕРИРОВАТЬ КАРТУ",
                   self._generate, (66, 58, 86), 16),
            Button((panel_x, by + 88, half, 38), "Сохранить",
                   lambda: self._save(), (52, 86, 60), 15),
            Button((panel_x + half + 8, by + 88, half, 38), "Тест →",
                   self._test, (86, 74, 46), 15),
            Button((panel_x, by + 134, pw, 32), "Новые волны (реролл)",
                   self._reroll_waves, (60, 64, 78), 14),
            Button((16, 40, 120, 30), "← Меню", self._back, (60, 60, 74), 15),
        ]
        # палитра
        px = 150
        self.pal_buttons = []
        for i, (ch, label) in enumerate(PALETTE):
            self.pal_buttons.append((ch, pygame.Rect(px + i * 96, 38, 90, 32)))
        self.route_y = by + 180

    def _reroll_waves(self):
        self.stg["waves_seed"] = random.randrange(1 << 30)
        self._gen_waves_cache = None
        self.msg = "Волны будут пересозданы при сохранении"

    # ---------- ввод ----------

    def _cell_at(self, pos):
        t = pixel_to_axial(pos[0] - self.origin[0], pos[1] - self.origin[1],
                           self.hexsz)
        c, r = axial_to_offset(t)
        if 0 <= c < self.gw and 0 <= r < self.gh:
            return c, r
        return None

    def _paint(self, cell, erase=False):
        c, r = cell
        cur = self.grid[r][c]
        if erase:
            if cur.isdigit():
                self.routes.pop(cur, None)
            self.grid[r][c] = "#"
            return
        ch = self.tool
        if ch == "S":
            if cur.isdigit():
                return
            digits = self._spawn_digits()
            for d in "123456789":
                if d not in digits:
                    self.grid[r][c] = d
                    return
            self.msg = "Максимум 9 спавнов"
            return
        if cur.isdigit() and ch != "S":
            self.routes.pop(cur, None)
        self.grid[r][c] = ch

    def handle_event(self, ev):
        for wgt in self.widgets:
            if wgt.handle(ev):
                return
        for b in self.buttons:
            if b.handle(ev):
                return
        if ev.type == pygame.KEYDOWN and ev.key == pygame.K_ESCAPE:
            if self.route_spawn:
                self.route_spawn = None
            else:
                self._back()
            return
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 1:
            for ch, r in self.pal_buttons:
                if r.collidepoint(ev.pos):
                    self.tool = ch
                    self.route_spawn = None
                    return
            # кнопки маршрутов
            for d, r in getattr(self, "_route_btn_rects", []):
                if r.collidepoint(ev.pos):
                    if self.route_spawn == d:
                        self.route_spawn = None
                    else:
                        self.route_spawn = d
                        self.routes.setdefault(d, [])
                        self.msg = (f"Кликайте по карте — путь спавна {d}. "
                                    "ПКМ — сброс, Esc — готово")
                    return
            cell = self._cell_at(ev.pos)
            if cell:
                if self.route_spawn:
                    self.routes.setdefault(self.route_spawn, []).append(cell)
                else:
                    self.painting = True
                    self._paint(cell)
                self._gen_waves_cache = getattr(self, "_gen_waves_cache", None)
            return
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 3:
            if self.route_spawn:
                self.routes[self.route_spawn] = []
                return
            cell = self._cell_at(ev.pos)
            if cell:
                self.painting = "erase"
                self._paint(cell, erase=True)
            return
        if ev.type == pygame.MOUSEBUTTONUP:
            self.painting = False
            return
        if ev.type == pygame.MOUSEMOTION and self.painting:
            cell = self._cell_at(ev.pos)
            if cell:
                self._paint(cell, erase=self.painting == "erase")

    def update(self, dt):
        pass

    # ---------- отрисовка ----------

    def draw(self, surf):
        w, h = self.app.size
        surf.fill(theme.BG)
        draw_text(surf, "Редактор карт", 26, (w // 2, 12), theme.ACCENT,
                  bold=True, center=True)
        for ch, r in self.pal_buttons:
            label = dict(PALETTE)[ch]
            sel = self.tool == ch and not self.route_spawn
            color = theme.TILE_COLORS.get(ch, (60, 60, 70))
            pygame.draw.rect(surf, color, r, border_radius=6)
            if sel:
                pygame.draw.rect(surf, theme.ACCENT, r, 3, border_radius=6)
            draw_text(surf, label, 14, r.center,
                      theme.BG if ch in (".", "H") else theme.TEXT,
                      bold=sel, center=True)
        pygame.draw.rect(surf, (28, 30, 38), self.canvas, border_radius=10)
        self._draw_grid(surf)
        for wgt in self.widgets:
            wgt.draw(surf)
        for b in self.buttons:
            b.draw(surf)
        self._draw_route_panel(surf)
        if self.msg:
            draw_text(surf, self.msg, 15, (16, self.app.size[1] - 18),
                      theme.GOOD if not self.msg.startswith("Ошибка")
                      else theme.BAD)

    def _draw_grid(self, surf):
        sz = self.hexsz
        for r in range(self.gh):
            for c in range(self.gw):
                ch = self.grid[r][c]
                t = offset_to_axial(c, r)
                px, py = axial_to_pixel(t, sz)
                px += self.origin[0]
                py += self.origin[1]
                pts = hex_corners(px, py, sz * 0.95)
                if ch == "#":
                    pygame.draw.polygon(surf, (36, 39, 47), pts, 1)
                    continue
                color = theme.TILE_COLORS.get("S" if ch.isdigit() else ch,
                                              (90, 90, 90))
                pygame.draw.polygon(surf, color, pts)
                pygame.draw.polygon(surf, (24, 26, 32), pts, 2)
                if ch.isdigit():
                    draw_text(surf, ch, int(sz * 0.7), (px, py), theme.TEXT,
                              bold=True, center=True)
                elif ch == "B":
                    rr = sz * 0.36
                    pygame.draw.polygon(surf, (180, 208, 255),
                                        [(px, py - rr), (px + rr, py),
                                         (px, py + rr), (px - rr, py)])
        # маршруты
        for d, pts_cells in self.routes.items():
            digits = self._spawn_digits()
            if d not in digits:
                continue
            chain = [digits[d]] + list(pts_cells)
            px_pts = []
            for c, r in chain:
                x, y = axial_to_pixel(offset_to_axial(c, r), sz)
                px_pts.append((x + self.origin[0], y + self.origin[1]))
            if len(px_pts) > 1:
                pygame.draw.lines(surf, (255, 170, 90), False, px_pts, 3)
            for i, p in enumerate(px_pts[1:], 1):
                pygame.draw.circle(surf, (255, 170, 90),
                                   (int(p[0]), int(p[1])), 6)
                draw_text(surf, str(i), 12, (p[0], p[1] - 14),
                          (255, 170, 90), center=True)

    def _draw_route_panel(self, surf):
        y = self.route_y
        draw_text(surf, "Маршруты (контрольные точки):", 15,
                  (self.panel_x, y), theme.TEXT_DIM)
        self._route_btn_rects = []
        digits = sorted(self._spawn_digits())
        for i, d in enumerate(digits):
            r = pygame.Rect(self.panel_x + (i % 5) * 60, y + 24 + (i // 5) * 38,
                            54, 32)
            self._route_btn_rects.append((d, r))
            active = self.route_spawn == d
            has = bool(self.routes.get(d))
            color = (150, 110, 40) if active else \
                ((66, 80, 60) if has else theme.PANEL_LIGHT)
            pygame.draw.rect(surf, color, r, border_radius=6)
            draw_text(surf, f"{d}{'●' if has else ''}", 16, r.center,
                      center=True)
        if not digits:
            draw_text(surf, "— поставьте спавны на карту", 14,
                      (self.panel_x, y + 26), theme.TEXT_DIM)
