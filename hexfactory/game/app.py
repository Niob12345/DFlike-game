"""
Pygame front-end: rendering, camera, click-driven UI, particles and minimap.

Interaction is menu-driven:
  * Click empty land  -> build menu (available buildings + locked ones showing
    what they cost).
  * Click a building  -> context menu: upgrade / recipe / conveyor / demolish.
  * "Conveyor" starts a belt (or pipeline for fluids) FROM that building; click
    a destination hex and a routed multi-hex line is laid down.

Camera: arrows / middle-drag to pan, mouse wheel to zoom.
Global keys: Space pause, -/= speed, F5/F9 save/load, U budget upgrade,
H help, N new game, Esc cancel/close.
"""

import math
import random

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
PANEL3 = (48, 54, 66)
TXT = (220, 224, 232)
TXT_DIM = (150, 156, 168)
ACCENT = (90, 200, 255)
WARN = (255, 120, 90)
GOOD = (120, 220, 140)
GOLD = (235, 200, 110)
WATER = (30, 64, 116)

FAMILY_TINT = {
    "poly": (70, 62, 52), "coal": (34, 32, 34), "vein": (52, 48, 60),
    "oil": (24, 22, 30), "gas": (34, 46, 50),
}
FAMILY_NAME = {"poly": "Полиметаллы", "coal": "Уголь", "vein": "Мин. жила",
               "oil": "Нефть", "gas": "Газ", "water": "Вода"}

BUILDABLE = ["extractor", "furnace", "refinery", "chemplant", "assembler", "warehouse"]
ICON = {"extractor": "M", "furnace": "F", "refinery": "R",
        "chemplant": "C", "assembler": "A", "warehouse": "W"}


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
        wx, wy = sx + self.x, sy + self.y
        old = self.size
        self.size = max(7.0, min(80.0, self.size * factor))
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
        self.font_big = pygame.font.Font(asset_path("DejaVuSans-Bold.ttf"), 26)

        self.cam = Camera()
        self.dep_cache = {}

        self.state = "menu"                 # "menu" | "game"
        self.gen_config = worldgen.default_config()
        self.seed = random.randint(1, 999999)
        self.world = None
        self.sim = None

        # game-mode UI state
        self.panel = None                   # None | ("build",hx) | ("building",hx) | ("recipe",hx)
        self.conveyor_from = None           # source hx while drawing a conveyor
        self.conv_res = "poly_ore"
        self.filter_list = [r.id for r in sorted(R.all_resources(),
                                                 key=lambda x: (x.tier, x.id))]
        self.hover = None
        self.show_help = True
        self.paused = False
        self.speed = 1.0
        self.msg = ""
        self.msg_t = 0.0
        self.time = 0.0
        self.running = True
        self._widgets = []                  # clickable (rect, callback) for menu/panels

    # ================================================================= utils
    def terrain(self, q, r):
        key = (q, r)
        v = self.dep_cache.get(key)
        if v is None:
            water = self.world.water_at(q, r)
            dep = None if water else self.world.deposit_at(q, r)
            v = (water, dep)
            self.dep_cache[key] = v
        return v

    def notify(self, text):
        self.msg = text
        self.msg_t = 3.5

    def cost_str(self, cost):
        return ", ".join(f"{R.get(k).name} ×{v:g}" for k, v in cost.items()) or "—"

    def missing_str(self, cost):
        miss = {k: v - self.sim.stock.get(k, 0) for k, v in cost.items()
                if self.sim.stock.get(k, 0) < v}
        return ", ".join(f"{R.get(k).name} ×{m:g}" for k, m in miss.items())

    # ================================================================= loop
    def run(self):
        while self.running:
            dt = self.clock.tick(60) / 1000.0
            self.time += dt
            for e in pygame.event.get():
                self.handle_event(e)
            if self.state == "game" and not self.paused:
                total = dt * self.speed
                step = 1.0 / 30.0
                while total > 1e-6:
                    s = min(step, total)
                    self.sim.tick(s)
                    total -= s
            if self.msg_t > 0:
                self.msg_t -= dt
            if self.state == "menu":
                self.render_menu()
            else:
                self.render_game()
            pygame.display.flip()
        pygame.quit()

    def handle_event(self, e):
        global W, Wd
        if e.type == pygame.QUIT:
            self.running = False
        elif e.type == pygame.VIDEORESIZE:
            W, Wd = e.w, e.h
            self.screen = pygame.display.set_mode((W, Wd), pygame.RESIZABLE)
        elif self.state == "menu":
            self.menu_event(e)
        else:
            self.game_event(e)

    # ================================================================= MENU
    def start_game(self, sim=None):
        if sim is None:
            self.world = worldgen.World(self.seed, self.gen_config)
            self.sim = SIM.Simulation(self.world)
        else:
            self.sim = sim
            self.world = sim.world
        self.dep_cache.clear()
        self.cam = Camera()
        self.state = "game"
        self.panel = None
        self.conveyor_from = None

    def menu_event(self, e):
        if e.type == pygame.MOUSEBUTTONDOWN and e.button == 1:
            for rect, cb in self._widgets:
                if rect.collidepoint(e.pos):
                    cb()
                    return
        elif e.type == pygame.KEYDOWN and e.key == pygame.K_RETURN:
            self.start_game()

    def adjust(self, fam, key, delta):
        v = self.gen_config[fam][key] + delta
        self.gen_config[fam][key] = max(0.0, min(1.0, round(v, 2)))

    def render_menu(self):
        self.screen.fill(BG)
        self._widgets = []
        self.screen.blit(self.font_big.render("HexFactory — новая игра", True, ACCENT), (40, 24))
        self.screen.blit(self.font.render(
            "Настройте генерацию карты: частота, размер месторождений и богатство для каждого ресурса.",
            True, TXT_DIM), (40, 62))

        # seed row
        y = 92
        self.screen.blit(self.font_b.render(f"Сид карты: {self.seed}", True, TXT), (40, y))
        self._button(pygame.Rect(230, y - 3, 130, 26), "Случайный",
                     lambda: setattr(self, "seed", random.randint(1, 999999)))

        # family knobs
        y = 132
        for fam in worldgen.FAMILIES + ["water"]:
            self.screen.blit(self.font_b.render(FAMILY_NAME[fam], True, GOLD), (40, y))
            keys = ["freq", "size"] if fam == "water" else ["freq", "size", "rich"]
            klabel = {"freq": "частота", "size": "размер", "rich": "богатство"}
            x = 200
            for kk in keys:
                self._knob(x, y, fam, kk, klabel[kk])
                x += 300
            y += 40

        y += 10
        self._button(pygame.Rect(40, y, 220, 40), "▶  Начать игру", self.start_game, big=True)
        if SAVE.exists():
            self._button(pygame.Rect(280, y, 200, 40), "Загрузить сохранение",
                         self.load_game, big=True)
        self._button(pygame.Rect(W - 240, y, 200, 40), "Сброс настроек",
                     lambda: setattr(self, "gen_config", worldgen.default_config()), big=True)

        if self.msg_t > 0:
            self.draw_message()

    def _knob(self, x, y, fam, key, label):
        val = self.gen_config[fam][key]
        self.screen.blit(self.font_s.render(label, True, TXT_DIM), (x, y - 12))
        self._button(pygame.Rect(x, y + 2, 22, 22), "−",
                     lambda: self.adjust(fam, key, -0.05))
        bar = pygame.Rect(x + 28, y + 6, 160, 12)
        pygame.draw.rect(self.screen, PANEL2, bar, border_radius=3)
        pygame.draw.rect(self.screen, ACCENT,
                         (bar.x, bar.y, int(bar.w * val), bar.h), border_radius=3)
        self._button(pygame.Rect(x + 196, y + 2, 22, 22), "+",
                     lambda: self.adjust(fam, key, 0.05))
        self.screen.blit(self.font_s.render(f"{val:.2f}", True, TXT), (x + 224, y + 4))

    def _button(self, rect, label, cb, big=False, enabled=True, col=PANEL3):
        pygame.draw.rect(self.screen, col if enabled else PANEL2, rect, border_radius=5)
        f = self.font_b if big else self.font
        s = f.render(label, True, TXT if enabled else TXT_DIM)
        self.screen.blit(s, (rect.centerx - s.get_width() / 2,
                             rect.centery - s.get_height() / 2))
        if enabled:
            self._widgets.append((rect, cb))

    def load_game(self):
        try:
            sim = SAVE.load()
            self.start_game(sim)
            self.notify("Загружено")
        except Exception as ex:
            self.notify(f"Ошибка загрузки: {ex}")

    # ================================================================= GAME input
    def game_event(self, e):
        if e.type == pygame.KEYDOWN:
            self.game_key(e)
        elif e.type == pygame.MOUSEBUTTONDOWN:
            if e.button == 4:
                self.cam.zoom(1.12, *e.pos)
            elif e.button == 5:
                self.cam.zoom(1 / 1.12, *e.pos)
            elif e.button == 1:
                self.game_click(e.pos)
            elif e.button == 3:
                self.cancel()
        elif e.type == pygame.MOUSEMOTION:
            if e.buttons[1]:
                self.cam.x -= e.rel[0]
                self.cam.y -= e.rel[1]
        # held keys for panning
        keys = pygame.key.get_pressed()
        pan = 9.0
        if keys[pygame.K_LEFT]:  self.cam.x -= pan
        if keys[pygame.K_RIGHT]: self.cam.x += pan
        if keys[pygame.K_UP]:    self.cam.y -= pan
        if keys[pygame.K_DOWN]:  self.cam.y += pan

    def game_key(self, e):
        k = e.key
        if k == pygame.K_ESCAPE:
            self.cancel()
        elif k == pygame.K_SPACE:
            self.paused = not self.paused
        elif k == pygame.K_h:
            self.show_help = not self.show_help
        elif k == pygame.K_n:
            self.state = "menu"
        elif k == pygame.K_MINUS:
            self.speed = max(0.25, self.speed / 2)
        elif k in (pygame.K_EQUALS, pygame.K_PLUS):
            self.speed = min(16.0, self.speed * 2)
        elif k == pygame.K_u:
            self.upgrade_budget()
        elif k == pygame.K_F5:
            self.notify(f"Сохранено: {SAVE.save(self.sim)}")
        elif k == pygame.K_F9:
            if SAVE.exists():
                self.load_game()
        elif k in (pygame.K_LEFTBRACKET, pygame.K_RIGHTBRACKET) and self.conveyor_from:
            i = self.filter_list.index(self.conv_res) if self.conv_res in self.filter_list else 0
            i = (i + (1 if k == pygame.K_RIGHTBRACKET else -1)) % len(self.filter_list)
            self.conv_res = self.filter_list[i]

    def cancel(self):
        if self.conveyor_from:
            self.conveyor_from = None
        else:
            self.panel = None

    def upgrade_budget(self):
        cost = {"steel": 20}
        if self.sim.can_afford(cost):
            self.sim.pay(cost)
            self.sim.budget_cap += 500_000
            self.notify(f"Лимит конвейеров: {self.sim.budget_cap:,.0f} у.е.")
        else:
            self.notify("Нужно 20 стали для апгрейда лимита")

    def game_click(self, pos):
        # 1) top-bar buttons / panel widgets take priority
        for rect, cb in self._widgets:
            if rect.collidepoint(pos):
                cb()
                return
        # 2) clicks inside an open right panel are consumed
        if self.panel and pos[0] > W - 300 and pos[1] > 44:
            return
        if pos[1] < 40:
            return
        # 3) world click
        hx = self.cam.screen_to_axial(*pos)
        if self.conveyor_from is not None:
            self.finish_conveyor(hx)
            return
        m = self.sim.machines.get(hx)
        water, dep = self.terrain(*hx)
        if m:
            self.panel = ("building", hx)
        elif water:
            self.notify("Здесь вода — строить нельзя")
        else:
            self.panel = ("build", hx)

    # ---- building actions -------------------------------------------------
    def do_build(self, hx, kind):
        ok, why = self.sim.place_building(hx, kind, 1)
        if not ok:
            self.notify(why)
            return
        water, dep = self.terrain(*hx)
        if kind == "extractor" and dep is None:
            self.notify("Внимание: добытчик не на месторождении")
        self.panel = ("building", hx)

    def do_upgrade(self, hx):
        ok, why = self.sim.upgrade_building(hx)
        self.notify(why if ok else f"Улучшение: {why}")

    def start_conveyor(self, hx):
        self.conveyor_from = hx
        self.conv_res = self.default_conv_res(hx)
        self.panel = None
        kind = "Трубопровод" if R.get(self.conv_res).fluid else "Конвейер"
        self.notify(f"{kind} [{R.get(self.conv_res).name}]: кликните конечный гекс ([ ] сменить, Esc отмена)")

    def default_conv_res(self, hx):
        m = self.sim.machines.get(hx)
        water, dep = self.terrain(*hx)
        if m and m.kind == "extractor" and dep:
            return dep.resource
        if m and m.recipe:
            return RC.get(m.recipe).primary_output()
        buf = self.sim.buffers.get(hx)
        if buf:
            return max(buf, key=buf.get)
        return "iron"

    def finish_conveyor(self, dest):
        src = self.conveyor_from
        self.conveyor_from = None
        if dest == src:
            return
        path = H.line(src, dest)
        n = 0
        for a, b in zip(path, path[1:]):
            ok, _ = self.sim.place_conveyor(a, b, self.conv_res)
            if ok:
                n += 1
        kind = "Трубопровод" if R.get(self.conv_res).fluid else "Конвейер"
        self.notify(f"{kind} {R.get(self.conv_res).name}: {n} сегм.")

    # ================================================================= GAME render
    def render_game(self):
        self._widgets = []
        self.screen.fill(BG)
        self.hover = self.cam.screen_to_axial(*pygame.mouse.get_pos())
        self.draw_hexes()
        self.draw_conveyors()
        self.draw_particles()
        self.draw_buildings()
        self.draw_hover()
        self.draw_topbar()
        self.draw_hud()
        if self.panel:
            self.draw_panel()
        self.draw_minimap()
        if self.show_help:
            self.draw_help()
        if self.msg_t > 0:
            self.draw_message()

    def visible_hexes(self):
        qs, rs = [], []
        for sx, sy in [(0, 0), (W, 0), (0, Wd), (W, Wd)]:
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
            water, dep = self.terrain(q, r)
            if water:
                jitter = int(18 * worldgen.fbm(q * 0.3, r * 0.3, 5, octaves=2))
                col = (WATER[0], WATER[1] + jitter, WATER[2] + jitter)
            elif dep:
                base = FAMILY_TINT[dep.family]
                rc = R.get(dep.resource).color
                col = tuple(int(base[i] + (rc[i] - base[i]) * (0.25 + 0.5 * dep.richness))
                            for i in range(3))
            else:
                col = (26, 28, 34)
            pts = H.hex_corners(cx, cy, size - 1)
            pygame.draw.polygon(self.screen, col, pts)
            pygame.draw.polygon(self.screen, GRID, pts, 1)
            if dep and size > 22:
                self.blit_center(self.font_s, f"{int(dep.richness*100)}%",
                                 cx, cy + size * 0.45, TXT_DIM)

    def draw_conveyors(self):
        for c in self.sim.conveyors:
            ax, ay = self.cam.world_to_screen(*c.a)
            bx, by = self.cam.world_to_screen(*c.b)
            col = R.get(c.resource).color
            active = c.last_flow > 0.01
            if c.is_pipe:
                pygame.draw.line(self.screen, (60, 70, 85), (ax, ay), (bx, by), 6)
                pygame.draw.line(self.screen, col, (ax, ay), (bx, by), 2)
            else:
                pygame.draw.line(self.screen, col, (ax, ay), (bx, by), 4 if active else 2)

    def _dominant_conveyors(self):
        """Per source hex keep only the highest-flow conveyor, to avoid clutter
        when many belts leave one hex in different directions (feature 7)."""
        best = {}
        for c in self.sim.conveyors:
            if c.last_flow <= 0.05:
                continue
            cur = best.get(c.a)
            if cur is None or c.last_flow > cur.last_flow:
                best[c.a] = c
        return best.values()

    def draw_particles(self):
        size = self.cam.size
        for c in self._dominant_conveyors():
            ax, ay = self.cam.world_to_screen(*c.a)
            bx, by = self.cam.world_to_screen(*c.b)
            col = R.get(c.resource).color
            n = max(1, min(5, int(c.last_flow / 4)))
            rad = max(2, int(size * 0.10))
            for i in range(n):
                p = (self.time / 0.7 + i / n) % 1.0
                px = ax + (bx - ax) * p
                py = ay + (by - ay) * p
                pygame.draw.circle(self.screen, col, (int(px), int(py)), rad)
                pygame.draw.circle(self.screen, (12, 14, 18), (int(px), int(py)), rad, 1)

    def draw_buildings(self):
        size = self.cam.size
        for hx, m in self.sim.machines.items():
            cx, cy = self.cam.world_to_screen(*hx)
            if cx < -size or cx > W + size or cy < -size or cy > Wd + size:
                continue
            kind = B.KINDS[m.kind]
            col = B.tier(m.tier).color if kind.tiered else kind.color
            rad = size * 0.62
            pts = H.hex_corners(cx, cy, rad)
            pygame.draw.polygon(self.screen, col, pts)
            pygame.draw.polygon(self.screen, (12, 14, 18), pts, 2)
            self.blit_center(self.font_b, ICON.get(m.kind, "?"), cx, cy - size * 0.08, (15, 17, 22))
            if kind.tiered:
                self.blit_center(self.font_s, f"T{m.tier}", cx, cy + size * 0.28, (15, 17, 22))
            elif m.kind == "warehouse":
                self.blit_center(self.font_s, f"L{m.level}", cx, cy + size * 0.28, (15, 17, 22))
            if m.kind in ("furnace", "refinery", "chemplant", "assembler") and m.recipe and m.progress > 0:
                pygame.draw.arc(self.screen, GOOD, (cx - rad, cy - rad, rad * 2, rad * 2),
                                math.pi / 2, math.pi / 2 + 2 * math.pi * min(1, m.progress), 3)
            if m.kind == "extractor" and not m.active:
                self.blit_center(self.font_s, "!", cx + size * 0.3, cy - size * 0.3, WARN)

    def draw_hover(self):
        if not self.hover:
            return
        if self.conveyor_from is not None:
            for h in H.line(self.conveyor_from, self.hover):
                cx, cy = self.cam.world_to_screen(*h)
                pygame.draw.polygon(self.screen, ACCENT, H.hex_corners(cx, cy, self.cam.size - 2), 2)
            return
        cx, cy = self.cam.world_to_screen(*self.hover)
        pygame.draw.polygon(self.screen, ACCENT, H.hex_corners(cx, cy, self.cam.size - 1), 2)

    # ---- top bar & HUD ----------------------------------------------------
    def draw_topbar(self):
        pygame.draw.rect(self.screen, PANEL, (0, 0, W, 40))
        x = 8
        for label, cb in [("Новая (N)", lambda: setattr(self, "state", "menu")),
                          ("Сохр (F5)", lambda: self.notify(f"Сохранено: {SAVE.save(self.sim)}")),
                          ("Загр (F9)", self.load_game),
                          ("Лимит+ (U)", self.upgrade_budget),
                          (("▶ Пуск" if self.paused else "⏸ Пауза"),
                           lambda: setattr(self, "paused", not self.paused)),
                          ("Справка (H)", lambda: setattr(self, "show_help", not self.show_help))]:
            w = self.font_s.size(label)[0] + 16
            rect = pygame.Rect(x, 6, w, 28)
            self._button(rect, label, cb, col=PANEL2)
            x += w + 4

    def draw_hud(self):
        y = 46
        bar = pygame.Rect(W - 320, y, 300, 20)
        pygame.draw.rect(self.screen, PANEL2, bar, border_radius=4)
        util = self.sim.budget_util
        col = GOOD if util < 0.75 else (WARN if util < 1 else (255, 70, 70))
        pygame.draw.rect(self.screen, col, (bar.x, bar.y, int(bar.w * min(1, util)), bar.h),
                         border_radius=4)
        self.screen.blit(self.font_s.render(
            f"Конвейеры: {self.sim.budget_used:,.0f} / {self.sim.budget_cap:,.0f} у.е.",
            True, TXT), (bar.x + 6, bar.y + 3))
        line = (f"Склад: {self.sim.stock_value():,.0f} у.е.   "
                f"Крафтов: {self.sim.stats['crafts']:,}   x{self.speed:g}"
                f"{'  [ПАУЗА]' if self.paused else ''}")
        self.screen.blit(self.font.render(line, True, TXT), (12, y + 26))

    # ---- right context panel ---------------------------------------------
    def draw_panel(self):
        kind, hx = self.panel
        px, pw = W - 292, 284
        pygame.draw.rect(self.screen, PANEL, (px, 44, pw, Wd - 44))
        pygame.draw.line(self.screen, GRID, (px, 44), (px, Wd), 1)
        y = 54
        water, dep = self.terrain(*hx)
        self.screen.blit(self.font_b.render(f"Гекс {hx}", True, TXT), (px + 12, y)); y += 26
        if dep:
            self.screen.blit(self.font_s.render(
                f"{FAMILY_NAME[dep.family]}: {R.get(dep.resource).name}", True, ACCENT),
                (px + 12, y)); y += 16
            self.screen.blit(self.font_s.render(
                f"Богатство {int(dep.richness*100)}%  Чистота {int(dep.purity*100)}%",
                True, TXT_DIM), (px + 12, y)); y += 20

        if kind == "build":
            y = self.draw_build_menu(px, y, hx)
        elif kind == "building":
            y = self.draw_building_menu(px, y, hx)
        elif kind == "recipe":
            y = self.draw_recipe_menu(px, y, hx)

    def draw_build_menu(self, px, y, hx):
        self.screen.blit(self.font_b.render("Построить:", True, GOLD), (px + 12, y)); y += 26
        for k in BUILDABLE:
            cost = B.build_cost(k)
            afford = self.sim.can_afford(cost)
            rect = pygame.Rect(px + 10, y, 264, 40)
            hovered = rect.collidepoint(pygame.mouse.get_pos())
            pygame.draw.rect(self.screen, PANEL3 if hovered else PANEL2, rect, border_radius=5)
            name_col = TXT if afford else WARN
            self.screen.blit(self.font.render(B.KINDS[k].name, True, name_col), (rect.x + 8, rect.y + 4))
            self.screen.blit(self.font_s.render(self.cost_str(cost), True, TXT_DIM),
                             (rect.x + 8, rect.y + 22))
            if afford:
                self._widgets.append((rect, lambda kk=k: self.do_build(hx, kk)))
            else:
                self._widgets.append((rect, lambda c=cost: self.notify("Не хватает: " + self.missing_str(c))))
            y += 44
        return y

    def draw_building_menu(self, px, y, hx):
        m = self.sim.machines.get(hx)
        if not m:
            self.panel = None
            return y
        kn = B.KINDS[m.kind].name
        lvl = f"ур.{m.level}" if m.kind == "warehouse" else (f"T{m.tier}" if B.KINDS[m.kind].tiered else "")
        self.screen.blit(self.font_b.render(f"{kn} {lvl}", True, GOOD), (px + 12, y)); y += 26
        if m.kind == "warehouse":
            self.screen.blit(self.font_s.render(
                f"Вместимость: {B.warehouse_capacity(m.level):,}", True, TXT_DIM), (px + 12, y)); y += 18
        if m.recipe:
            self.screen.blit(self.font_s.render(RC.get(m.recipe).name, True, TXT), (px + 12, y)); y += 18

        # buffer contents
        buf = self.sim.buffers.get(hx, {})
        shown = [(k, q) for k, q in sorted(buf.items(), key=lambda kv: -kv[1]) if q > 0.05][:5]
        if shown:
            self.screen.blit(self.font_s.render("Буфер:", True, TXT_DIM), (px + 12, y)); y += 16
            for k, q in shown:
                self.screen.blit(self.font_s.render(f"  {R.get(k).name}: {q:.1f}", True, TXT),
                                 (px + 12, y)); y += 15
        y += 6

        # actions
        cur = m.level if m.kind == "warehouse" else m.tier
        mx = B.max_level(m.kind)
        if cur < mx:
            up_cost = B.upgrade_cost(m.kind, cur + 1)
            afford = self.sim.can_afford(up_cost)
            r = pygame.Rect(px + 10, y, 264, 38)
            self._button(r, f"Улучшить → {cur+1}", (lambda: self.do_upgrade(hx)) if afford
                         else (lambda c=up_cost: self.notify("Не хватает: " + self.missing_str(c))),
                         col=PANEL3 if afford else PANEL2)
            self.screen.blit(self.font_s.render(self.cost_str(up_cost),
                             True, TXT_DIM if afford else WARN), (r.x + 8, r.y + 21))
            y += 44
        else:
            self.screen.blit(self.font_s.render("Максимальный уровень", True, TXT_DIM),
                             (px + 12, y)); y += 22

        if m.kind in ("furnace", "refinery", "chemplant", "assembler"):
            self._button(pygame.Rect(px + 10, y, 264, 30), "Выбрать рецепт",
                         lambda: setattr(self, "panel", ("recipe", hx))); y += 34

        self._button(pygame.Rect(px + 10, y, 264, 30),
                     "Провести конвейер / трубу", lambda: self.start_conveyor(hx)); y += 34
        self._button(pygame.Rect(px + 10, y, 264, 30), "Снести",
                     lambda: (self.sim.remove_building(hx), setattr(self, "panel", None),
                              self.notify("Снесено")), col=(80, 40, 40)); y += 34
        return y

    def draw_recipe_menu(self, px, y, hx):
        m = self.sim.machines.get(hx)
        if not m:
            self.panel = None
            return y
        self._button(pygame.Rect(px + 10, y, 90, 24), "← Назад",
                     lambda: setattr(self, "panel", ("building", hx)), col=PANEL2)
        self.screen.blit(self.font_b.render("Рецепты", True, GOLD), (px + 112, y + 2)); y += 32
        for rec in RC.recipes_for(m.kind):
            locked = m.tier < rec.unlock_tier
            rect = pygame.Rect(px + 10, y, 264, 40)
            hovered = rect.collidepoint(pygame.mouse.get_pos())
            sel = (m.recipe == rec.id)
            bg = (40, 70, 60) if sel else (PANEL3 if hovered else PANEL2)
            pygame.draw.rect(self.screen, bg, rect, border_radius=5)
            self.screen.blit(self.font_s.render(
                rec.name + ("" if not locked else f"  [нужен T{rec.unlock_tier}]"),
                True, TXT if not locked else WARN), (rect.x + 6, rect.y + 4))
            self.screen.blit(self.font_s.render(self._recipe_io(rec), True, TXT_DIM),
                             (rect.x + 6, rect.y + 22))
            if locked:
                self._widgets.append((rect, lambda t=rec.unlock_tier: self.notify(f"Нужен уровень {t}")))
            else:
                self._widgets.append((rect, lambda rid=rec.id: (
                    self.sim.set_recipe(hx, rid), setattr(self, "panel", ("building", hx)),
                    self.notify("Рецепт назначен"))))
            y += 44
        return y

    def _recipe_io(self, rec):
        i = "+".join(f"{q:g}{R.get(k).name[:3]}" for k, q in rec.inputs.items())
        o = "+".join(f"{q:g}{R.get(k).name[:3]}" for k, q in rec.outputs.items())
        return f"{i} → {o}"

    # ---- minimap ----------------------------------------------------------
    def draw_minimap(self):
        mw, mh = 190, 150
        mx, my = W - mw - 8, Wd - mh - 8
        s = pygame.Surface((mw, mh), pygame.SRCALPHA)
        s.fill((16, 18, 24, 220))
        self.screen.blit(s, (mx, my))
        pygame.draw.rect(self.screen, GRID, (mx, my, mw, mh), 1)
        self.screen.blit(self.font_s.render("Карта построек", True, TXT_DIM), (mx + 6, my + 4))
        cq, cr = self.cam.screen_to_axial(W / 2, Wd / 2)
        scale = 3.0
        cxp, cyp = mx + mw / 2, my + mh / 2 + 8
        # viewport marker (center)
        pygame.draw.circle(self.screen, ACCENT, (int(cxp), int(cyp)), 3, 1)
        for hx, m in self.sim.machines.items():
            wx, wy = H.axial_to_pixel(hx[0] - cq, hx[1] - cr, scale)
            dx, dy = cxp + wx, cyp + wy
            if mx + 3 < dx < mx + mw - 3 and my + 16 < dy < my + mh - 3:
                col = B.tier(m.tier).color if B.KINDS[m.kind].tiered else B.KINDS[m.kind].color
                pygame.draw.circle(self.screen, col, (int(dx), int(dy)), 2)

    # ---- help & message ---------------------------------------------------
    def draw_help(self):
        lines = [
            "HexFactory:",
            "Клик по пустому гексу → меню построек. Клик по зданию → улучшение/рецепт/конвейер/снос.",
            "Конвейер идёт от здания: выберите «конвейер», затем кликните конечный гекс (путь проложится сам).",
            "Жидкости (нефть, газ, кислоты) едут по трубам. Добытчик рядом с заводом подаёт ресурс сам.",
            "Камера: стрелки / средний клик • колесо = зум • N новая игра • Space пауза • U лимит+ • H скрыть",
        ]
        h = 10 + len(lines) * 19
        s = pygame.Surface((min(W - 16, 900), h), pygame.SRCALPHA)
        s.fill((20, 22, 28, 235))
        self.screen.blit(s, (8, Wd - h - 166))
        y = Wd - h - 162
        for i, ln in enumerate(lines):
            f = self.font_b if i == 0 else self.font_s
            self.screen.blit(f.render(ln, True, ACCENT if i == 0 else TXT), (16, y + i * 19))

    def draw_message(self):
        s = self.font.render(self.msg, True, (15, 17, 22))
        w = s.get_width() + 20
        rect = pygame.Rect(W // 2 - w // 2, 44, w, 26)
        pygame.draw.rect(self.screen, GOLD, rect, border_radius=5)
        self.screen.blit(s, (rect.x + 10, rect.y + 5))

    def blit_center(self, font, text, cx, cy, col):
        s = font.render(text, True, col)
        self.screen.blit(s, (cx - s.get_width() / 2, cy - s.get_height() / 2))


def main():
    GameApp().run()


if __name__ == "__main__":
    main()
