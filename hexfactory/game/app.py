"""
Pygame front-end: rendering, camera, input and UI for the hex factory game.

Controls (also shown in-game via the H key / help panel):
  Move camera .......... WASD / arrows / middle-drag
  Zoom ................. mouse wheel
  Pick building ........ E extractor  F furnace  R refinery
                         C chemplant  A assembler  W warehouse  V conveyor
  Building tier ........ 1..5
  Inspect / recipe ..... G  (click a factory to open its recipe menu)
  Demolish ............. X
  Place ................ left click (conveyor: click source then adjacent hex)
  Conveyor filter ...... [ and ]  (which resource the belt carries)
  Upgrade budget ....... U  (+500k units, costs steel)
  Pause / speed ........ Space / - and =
  Save / load .......... F5 / F9
  Help ................. H
"""

import math
import os
import sys

import pygame

from . import hexgrid as H
from . import resources as R
from . import recipes as RC
from . import buildings as B
from . import worldgen
from . import simulation as SIM
from . import save as SAVE
from .assets import asset_path


W, Wd = 1280, 800
BG = (18, 20, 26)
GRID = (40, 44, 54)
PANEL = (26, 29, 37)
PANEL2 = (33, 37, 47)
TXT = (220, 224, 232)
TXT_DIM = (150, 156, 168)
ACCENT = (90, 200, 255)
WARN = (255, 120, 90)
GOOD = (120, 220, 140)

FAMILY_TINT = {
    "poly": (70, 62, 52), "coal": (34, 32, 34), "vein": (52, 48, 60),
    "oil": (24, 22, 30), "gas": (34, 46, 50),
}

BUILD_KEYS = {
    pygame.K_e: "extractor", pygame.K_f: "furnace", pygame.K_r: "refinery",
    pygame.K_c: "chemplant", pygame.K_a: "assembler", pygame.K_w: "warehouse",
    pygame.K_v: "conveyor",
}


class Camera:
    def __init__(self):
        self.x = -W / 2
        self.y = -Wd / 2
        self.size = 34.0

    def world_to_screen(self, q, r):
        wx, wy = H.axial_to_pixel(q, r, self.size)
        return wx - self.x, wy - self.y

    def screen_to_axial(self, sx, sy):
        return H.pixel_to_axial(sx + self.x, sy + self.y, self.size)

    def zoom(self, factor, sx, sy):
        # keep world point under cursor fixed
        wx, wy = sx + self.x, sy + self.y
        old = self.size
        self.size = max(10.0, min(70.0, self.size * factor))
        k = self.size / old
        self.x = wx * k - sx
        self.y = wy * k - sy


class GameApp:
    def __init__(self):
        pygame.init()
        pygame.display.set_caption("HexFactory — гексагональная фабрика")
        self.screen = pygame.display.set_mode((W, Wd), pygame.RESIZABLE)
        self.clock = pygame.time.Clock()
        self.font = pygame.font.Font(asset_path("DejaVuSans.ttf"), 15)
        self.font_s = pygame.font.Font(asset_path("DejaVuSans.ttf"), 12)
        self.font_b = pygame.font.Font(asset_path("DejaVuSans-Bold.ttf"), 17)
        self.font_big = pygame.font.Font(asset_path("DejaVuSans-Bold.ttf"), 24)

        self.cam = Camera()
        self.world = worldgen.World(1337)
        self.sim = SIM.Simulation(self.world)
        self.dep_cache = {}

        self.tool = "extractor"
        self.tier = 1
        self.conveyor_src = None
        self.filter_list = [r.id for r in sorted(R.all_resources(), key=lambda x: (x.tier, x.id))]
        self.filter_idx = self.filter_list.index("poly_ore")

        self.hover = None
        self.recipe_menu_hx = None
        self.show_help = True
        self.paused = False
        self.speed = 1.0
        self.msg = ""
        self.msg_t = 0.0
        self.running = True

    # -- helpers ------------------------------------------------------------
    def deposit_at(self, q, r):
        key = (q, r)
        if key not in self.dep_cache:
            self.dep_cache[key] = self.world.deposit_at(q, r)
        return self.dep_cache[key]

    @property
    def cur_filter(self):
        return self.filter_list[self.filter_idx]

    def notify(self, text):
        self.msg = text
        self.msg_t = 3.0

    # -- main loop ----------------------------------------------------------
    def run(self):
        while self.running:
            dt = self.clock.tick(60) / 1000.0
            self.handle_events()
            if not self.paused:
                # step simulation in small substeps for stability
                total = dt * self.speed
                step = 1.0 / 30.0
                while total > 1e-6:
                    s = min(step, total)
                    self.sim.tick(s)
                    total -= s
            if self.msg_t > 0:
                self.msg_t -= dt
            self.render()
        pygame.quit()

    # -- input --------------------------------------------------------------
    def handle_events(self):
        global W, Wd
        for e in pygame.event.get():
            if e.type == pygame.QUIT:
                self.running = False
            elif e.type == pygame.VIDEORESIZE:
                W, Wd = e.w, e.h
                self.screen = pygame.display.set_mode((W, Wd), pygame.RESIZABLE)
            elif e.type == pygame.KEYDOWN:
                self.on_key(e)
            elif e.type == pygame.MOUSEBUTTONDOWN:
                self.on_mouse_down(e)
            elif e.type == pygame.MOUSEMOTION:
                if e.buttons[1] or (e.buttons[2]):
                    self.cam_pan(e.rel)

        keys = pygame.key.get_pressed()
        pan = 8.0
        dx = dy = 0
        if keys[pygame.K_LEFT]:  dx += pan
        if keys[pygame.K_RIGHT]: dx -= pan
        if keys[pygame.K_UP]:    dy += pan
        if keys[pygame.K_DOWN]:  dy -= pan
        if dx or dy:
            self.cam.x -= dx
            self.cam.y -= dy

    def cam_pan(self, rel):
        self.cam.x -= rel[0]
        self.cam.y -= rel[1]

    def on_key(self, e):
        k = e.key
        if k == pygame.K_ESCAPE:
            if self.recipe_menu_hx:
                self.recipe_menu_hx = None
            else:
                self.conveyor_src = None
        elif k in BUILD_KEYS:
            self.tool = BUILD_KEYS[k]
            self.conveyor_src = None
            self.recipe_menu_hx = None
        elif k == pygame.K_g:
            self.tool = "inspect"
        elif k == pygame.K_x:
            self.tool = "demolish"
        elif pygame.K_1 <= k <= pygame.K_5:
            self.tier = k - pygame.K_0
        elif k == pygame.K_LEFTBRACKET:
            self.filter_idx = (self.filter_idx - 1) % len(self.filter_list)
        elif k == pygame.K_RIGHTBRACKET:
            self.filter_idx = (self.filter_idx + 1) % len(self.filter_list)
        elif k == pygame.K_h:
            self.show_help = not self.show_help
        elif k == pygame.K_SPACE:
            self.paused = not self.paused
        elif k == pygame.K_MINUS:
            self.speed = max(0.25, self.speed / 2)
        elif k in (pygame.K_EQUALS, pygame.K_PLUS):
            self.speed = min(16.0, self.speed * 2)
        elif k == pygame.K_u:
            self.upgrade_budget()
        elif k == pygame.K_F5:
            p = SAVE.save(self.sim)
            self.notify(f"Сохранено: {p}")
        elif k == pygame.K_F9:
            if SAVE.exists():
                self.sim = SAVE.load()
                self.world = self.sim.world
                self.dep_cache.clear()
                self.notify("Загружено")

    def upgrade_budget(self):
        cost = {"steel": 20}
        if self.sim.can_afford(cost):
            self.sim.pay(cost)
            self.sim.budget_cap += 500_000
            self.notify(f"Лимит конвейеров: {self.sim.budget_cap:,.0f} у.е.")
        else:
            self.notify("Нужно 20 стали для апгрейда лимита")

    def on_mouse_down(self, e):
        if e.button == 4:
            self.cam.zoom(1.1, *e.pos); return
        if e.button == 5:
            self.cam.zoom(1 / 1.1, *e.pos); return
        if e.button != 1:
            return
        # recipe menu click?
        if self.recipe_menu_hx and self.click_recipe_menu(e.pos):
            return
        # toolbar click?
        if self.click_toolbar(e.pos):
            return
        # world click
        if e.pos[1] < 44 or e.pos[0] < 210 and self.hover is None:
            return
        hx = self.cam.screen_to_axial(*e.pos)
        self.world_click(hx)

    def world_click(self, hx):
        t = self.tool
        if t == "demolish":
            self.sim.remove_building(hx)
            self.notify("Снесено")
        elif t == "conveyor":
            if self.conveyor_src is None:
                self.conveyor_src = hx
            else:
                ok, why = self.sim.place_conveyor(self.conveyor_src, hx, self.cur_filter)
                self.notify(f"Конвейер: {R.get(self.cur_filter).name}" if ok else why)
                self.conveyor_src = None
        elif t == "inspect":
            m = self.sim.machines.get(hx)
            if m and m.kind in ("furnace", "refinery", "chemplant", "assembler"):
                self.recipe_menu_hx = hx
        else:
            ok, why = self.sim.place_building(hx, t, self.tier)
            if not ok:
                self.notify(why)
            elif t == "extractor" and self.deposit_at(*hx) is None:
                self.notify("Добытчик стоит НЕ на месторождении")

    # -- toolbar & recipe menu ---------------------------------------------
    TOOLBAR = [("extractor", "Добытчик"), ("furnace", "Плавильня"),
               ("refinery", "Обогатитель"), ("chemplant", "Химзавод"),
               ("assembler", "Сборка"), ("warehouse", "Склад"),
               ("conveyor", "Конвейер"), ("inspect", "Рецепт"),
               ("demolish", "Снос")]

    def toolbar_rects(self):
        rects = []
        x = 8
        for tid, label in self.TOOLBAR:
            w = self.font.size(label)[0] + 20
            rects.append((pygame.Rect(x, 6, w, 32), tid, label))
            x += w + 4
        return rects

    def click_toolbar(self, pos):
        for rect, tid, _ in self.toolbar_rects():
            if rect.collidepoint(pos):
                self.tool = tid
                self.conveyor_src = None
                return True
        return False

    def recipe_menu_rects(self):
        m = self.sim.machines.get(self.recipe_menu_hx)
        if not m:
            return []
        recs = RC.recipes_for(m.kind)
        rects = []
        x, y = 220, 60
        w, h = 360, 26
        for i, rec in enumerate(recs):
            locked = m.tier < rec.unlock_tier
            rects.append((pygame.Rect(x, y + i * (h + 3), w, h), rec, locked))
        return rects

    def click_recipe_menu(self, pos):
        for rect, rec, locked in self.recipe_menu_rects():
            if rect.collidepoint(pos):
                if locked:
                    self.notify(f"Нужен уровень {rec.unlock_tier}")
                else:
                    self.sim.set_recipe(self.recipe_menu_hx, rec.id)
                    self.notify(f"Рецепт: {rec.name}")
                    self.recipe_menu_hx = None
                return True
        # click outside closes
        area = pygame.Rect(220, 60, 360, 600)
        if not area.collidepoint(pos):
            self.recipe_menu_hx = None
        return True

    # -- rendering ----------------------------------------------------------
    def render(self):
        self.screen.fill(BG)
        self.hover = self.cam.screen_to_axial(*pygame.mouse.get_pos())
        self.draw_hexes()
        self.draw_conveyors()
        self.draw_buildings()
        self.draw_hover()
        self.draw_toolbar()
        self.draw_hud()
        self.draw_sidepanel()
        if self.recipe_menu_hx:
            self.draw_recipe_menu()
        if self.show_help:
            self.draw_help()
        if self.msg_t > 0:
            self.draw_message()
        pygame.display.flip()

    def visible_hexes(self):
        corners = [(0, 0), (W, 0), (0, Wd), (W, Wd)]
        qs, rs = [], []
        for sx, sy in corners:
            q, r = self.cam.screen_to_axial(sx, sy)
            qs.append(q); rs.append(r)
        pad = 2
        for r in range(min(rs) - pad, max(rs) + pad + 1):
            for q in range(min(qs) - pad, max(qs) + pad + 1):
                yield q, r

    def draw_hexes(self):
        size = self.cam.size
        for q, r in self.visible_hexes():
            cx, cy = self.cam.world_to_screen(q, r)
            if cx < -size or cx > W + size or cy < -size or cy > Wd + size:
                continue
            dep = self.deposit_at(q, r)
            if dep:
                base = FAMILY_TINT[dep.family]
                res = R.get(dep.resource)
                # blend family tint with resource colour by richness
                col = tuple(int(base[i] + (res.color[i] - base[i]) * (0.25 + 0.5 * dep.richness))
                            for i in range(3))
            else:
                col = (26, 28, 34)
            pts = H.hex_corners(cx, cy, size - 1)
            pygame.draw.polygon(self.screen, col, pts)
            pygame.draw.polygon(self.screen, GRID, pts, 1)
            if dep and size > 22:
                # richness pips
                self.blit_center(self.font_s, f"{int(dep.richness*100)}%",
                                 cx, cy + size * 0.45, TXT_DIM)

    def draw_conveyors(self):
        for c in self.sim.conveyors:
            ax, ay = self.cam.world_to_screen(*c.a)
            bx, by = self.cam.world_to_screen(*c.b)
            col = R.get(c.resource).color
            active = c.last_flow > 0.01
            width = 4 if active else 2
            pygame.draw.line(self.screen, col, (ax, ay), (bx, by), width)
            # arrowhead toward b
            ang = math.atan2(by - ay, bx - ax)
            hx_, hy_ = (ax + bx) / 2, (ay + by) / 2
            for da in (2.6, -2.6):
                ex = hx_ - 8 * math.cos(ang + da)
                ey = hy_ - 8 * math.sin(ang + da)
                pygame.draw.line(self.screen, col, (hx_, hy_), (ex, ey), width)

    def draw_buildings(self):
        size = self.cam.size
        for hx, m in self.sim.machines.items():
            cx, cy = self.cam.world_to_screen(*hx)
            if cx < -size or cx > W + size or cy < -size or cy > Wd + size:
                continue
            kind = B.KINDS[m.kind]
            if kind.tiered:
                col = B.tier(m.tier).color
            else:
                col = kind.color
            rad = size * 0.62
            pts = H.hex_corners(cx, cy, rad)
            pygame.draw.polygon(self.screen, col, pts)
            pygame.draw.polygon(self.screen, (12, 14, 18), pts, 2)
            # icon letter
            letter = {"extractor": "⛏", "furnace": "F", "refinery": "R",
                      "chemplant": "C", "assembler": "A", "warehouse": "W"}.get(m.kind, "?")
            self.blit_center(self.font_b, letter, cx, cy - size*0.08, (15, 17, 22))
            if kind.tiered:
                self.blit_center(self.font_s, f"T{m.tier}", cx, cy + size*0.28, (15, 17, 22))
            # progress ring for factories
            if m.kind in ("furnace", "refinery", "chemplant", "assembler") and m.recipe:
                if m.progress > 0:
                    pygame.draw.arc(self.screen, GOOD,
                                    (cx - rad, cy - rad, rad*2, rad*2),
                                    math.pi/2, math.pi/2 + 2*math.pi*min(1, m.progress), 3)
            if m.kind == "extractor" and not m.active:
                self.blit_center(self.font_s, "!", cx + size*0.3, cy - size*0.3, WARN)

    def draw_hover(self):
        if not self.hover:
            return
        cx, cy = self.cam.world_to_screen(*self.hover)
        pts = H.hex_corners(cx, cy, self.cam.size - 1)
        hl = ACCENT if self.tool != "demolish" else WARN
        pygame.draw.polygon(self.screen, hl, pts, 2)
        if self.tool == "conveyor" and self.conveyor_src:
            sx, sy = self.cam.world_to_screen(*self.conveyor_src)
            pygame.draw.line(self.screen, ACCENT, (sx, sy), (cx, cy), 2)

    # -- UI panels ----------------------------------------------------------
    def draw_toolbar(self):
        pygame.draw.rect(self.screen, PANEL, (0, 0, W, 44))
        for rect, tid, label in self.toolbar_rects():
            sel = (tid == self.tool)
            pygame.draw.rect(self.screen, ACCENT if sel else PANEL2, rect, border_radius=5)
            self.blit_center(self.font, label, rect.centerx, rect.centery,
                             (15, 17, 22) if sel else TXT)
        # tier + filter on the right
        info = f"Уровень: {self.tier}   Фильтр: {R.get(self.cur_filter).name}"
        self.screen.blit(self.font.render(info, True, TXT_DIM), (W - self.font.size(info)[0] - 12, 13))

    def draw_hud(self):
        y = 50
        # budget bar
        bar = pygame.Rect(W - 320, y, 300, 22)
        pygame.draw.rect(self.screen, PANEL2, bar, border_radius=4)
        util = self.sim.budget_util
        fill = pygame.Rect(bar.x, bar.y, int(bar.w * min(1, util)), bar.h)
        col = GOOD if util < 0.75 else (WARN if util < 1 else (255, 70, 70))
        pygame.draw.rect(self.screen, col, fill, border_radius=4)
        txt = f"Конвейеры: {self.sim.budget_used:,.0f} / {self.sim.budget_cap:,.0f} у.е."
        self.screen.blit(self.font_s.render(txt, True, TXT), (bar.x + 6, bar.y + 4))
        # stats line
        val = self.sim.stock_value()
        line = f"Стоимость склада: {val:,.0f} у.е.   Крафтов: {self.sim.stats['crafts']:,}   " \
               f"Скорость: x{self.speed:g}{'  [ПАУЗА]' if self.paused else ''}"
        self.screen.blit(self.font.render(line, True, TXT), (12, y + 30))

    def draw_sidepanel(self):
        if not self.hover:
            return
        x, y, w = 8, 96, 250
        lines = []
        dep = self.deposit_at(*self.hover)
        m = self.sim.machines.get(self.hover)
        buf = self.sim.buffers.get(self.hover, {})
        lines.append(("Гекс " + str(self.hover), self.font_b, TXT))
        if dep:
            fam = {"poly": "Полиметаллы", "coal": "Уголь", "vein": "Мин. жила",
                   "oil": "Нефть", "gas": "Газ"}[dep.family]
            lines.append((f"{fam}: {R.get(dep.resource).name}", self.font, ACCENT))
            lines.append((f"Богатство {int(dep.richness*100)}%  Чистота {int(dep.purity*100)}%",
                          self.font_s, TXT_DIM))
        else:
            lines.append(("Пустая земля", self.font_s, TXT_DIM))
        if m:
            kn = B.KINDS[m.kind].name
            tinfo = f" (ур.{m.tier})" if B.KINDS[m.kind].tiered else ""
            lines.append((f"▪ {kn}{tinfo}", self.font, GOOD))
            if m.recipe:
                lines.append((f"  {RC.get(m.recipe).name}", self.font_s, TXT))
            elif m.kind in ("furnace", "refinery", "chemplant", "assembler"):
                lines.append(("  нет рецепта (G→клик)", self.font_s, WARN))
        if buf:
            lines.append(("Буфер:", self.font_s, TXT_DIM))
            for k, q in sorted(buf.items(), key=lambda kv: -kv[1])[:6]:
                if q > 0.05:
                    lines.append((f"  {R.get(k).name}: {q:.1f}", self.font_s, TXT))
        h = 12 + sum(f.get_height() + 3 for _, f, _ in lines)
        panel = pygame.Rect(x, y, w, h)
        s = pygame.Surface((w, h), pygame.SRCALPHA)
        s.fill((26, 29, 37, 225))
        self.screen.blit(s, (x, y))
        pygame.draw.rect(self.screen, GRID, panel, 1)
        cy = y + 8
        for text, font, col in lines:
            self.screen.blit(font.render(text, True, col), (x + 8, cy))
            cy += font.get_height() + 3

    def draw_recipe_menu(self):
        m = self.sim.machines.get(self.recipe_menu_hx)
        if not m:
            self.recipe_menu_hx = None
            return
        rects = self.recipe_menu_rects()
        title = pygame.Rect(220, 34, 360, 24)
        pygame.draw.rect(self.screen, PANEL, title)
        self.screen.blit(self.font_b.render(f"Рецепты — {B.KINDS[m.kind].name}", True, TXT),
                         (226, 36))
        mp = pygame.mouse.get_pos()
        for rect, rec, locked in rects:
            hovered = rect.collidepoint(mp)
            sel = (m.recipe == rec.id)
            bg = PANEL2 if not hovered else (48, 54, 66)
            if sel: bg = (40, 70, 60)
            pygame.draw.rect(self.screen, bg, rect)
            col = TXT_DIM if locked else TXT
            label = rec.name + (f"  [ур.{rec.unlock_tier}]" if locked else "")
            self.screen.blit(self.font_s.render(label, True, col), (rect.x + 6, rect.y + 6))
            # recipe io preview, right-aligned
            io = self._recipe_io_str(rec)
            r2 = self.font_s.render(io, True, TXT_DIM)
            self.screen.blit(r2, (rect.right - r2.get_width() - 8, rect.y + 6))

    def _recipe_io_str(self, rec):
        i = "+".join(f"{q:g}{R.get(k).name[:3]}" for k, q in rec.inputs.items())
        o = "+".join(f"{q:g}{R.get(k).name[:3]}" for k, q in rec.outputs.items())
        return f"{i} → {o}"

    def draw_help(self):
        lines = [
            "HexFactory — управление:",
            "Камера: стрелки / средний клик-перетаскивание • колесо = зум",
            "Здания: E добытчик  F плавильня  R обогатитель  C химзавод  A сборка  W склад  V конвейер",
            "Уровень 1..5 • G рецепт (клик по заводу) • X снос",
            "Конвейер: клик исток → соседний гекс • [ ] фильтр ресурса",
            "U апгрейд лимита конвейеров • Space пауза • -/= скорость • F5/F9 сохр/загр",
            "Цель: добудь руду → переработай цепочками → вози на склад. Следи за лимитом 1 000 000 у.е.",
            "H — скрыть эту подсказку",
        ]
        h = 12 + len(lines) * 20
        s = pygame.Surface((min(W - 16, 720), h), pygame.SRCALPHA)
        s.fill((20, 22, 28, 235))
        self.screen.blit(s, (8, Wd - h - 8))
        y = Wd - h
        for i, ln in enumerate(lines):
            f = self.font_b if i == 0 else self.font_s
            self.screen.blit(f.render(ln, True, ACCENT if i == 0 else TXT), (16, y + i * 20))

    def draw_message(self):
        s = self.font.render(self.msg, True, (15, 17, 22))
        w = s.get_width() + 20
        rect = pygame.Rect(W // 2 - w // 2, 46, w, 26)
        pygame.draw.rect(self.screen, ACCENT, rect, border_radius=5)
        self.screen.blit(s, (rect.x + 10, rect.y + 5))

    # -- small util ---------------------------------------------------------
    def blit_center(self, font, text, cx, cy, col):
        s = font.render(text, True, col)
        self.screen.blit(s, (cx - s.get_width() / 2, cy - s.get_height() / 2))


def main():
    app = GameApp()
    app.run()


if __name__ == "__main__":
    main()
