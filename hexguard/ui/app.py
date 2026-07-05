"""Оконное приложение: меню, боевая сцена, ввод и отрисовка."""
from __future__ import annotations

import math
import sys
from pathlib import Path

import pygame

from ..content.loader import load_content
from ..core.game import Game
from ..core.hexmath import (DIRECTIONS, axial_to_pixel, hex_corners,
                            pixel_to_axial)
from ..core.units import Operator
from . import theme
from .theme import font

W, H = 1280, 800
MAP_RECT = pygame.Rect(20, 64, W - 300, H - 220)
FPS = 60


def draw_text(surf, text, size, pos, color=theme.TEXT, bold=False,
              center=False, right=False):
    img = font(size, bold).render(text, True, color)
    r = img.get_rect()
    if center:
        r.center = pos
    elif right:
        r.topright = pos
    else:
        r.topleft = pos
    surf.blit(img, r)
    return r


class Button:
    def __init__(self, rect, label, cb, color=theme.PANEL_LIGHT, size=18):
        self.rect = pygame.Rect(rect)
        self.label = label
        self.cb = cb
        self.color = color
        self.size = size

    def draw(self, surf):
        hover = self.rect.collidepoint(pygame.mouse.get_pos())
        c = tuple(min(255, x + (18 if hover else 0)) for x in self.color)
        pygame.draw.rect(surf, c, self.rect, border_radius=8)
        draw_text(surf, self.label, self.size, self.rect.center, center=True)

    def handle(self, ev):
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 1 \
                and self.rect.collidepoint(ev.pos):
            self.cb()
            return True
        return False


class BattleScene:
    def __init__(self, app, map_id: str):
        self.app = app
        self.map_id = map_id
        self.game = Game(app.content, app.content.maps[map_id])
        self.speed = 1.0
        self.paused = False
        self.sel_card: str | None = None
        self.place_tile = None            # тайл, ждущий выбора направления
        self.sel_op: Operator | None = None
        self.flashes: list[list] = []     # [x1,y1,x2,y2,ttl,color]
        self.game.events.subscribe("damage_dealt", self._on_damage)
        self._fit_map()
        self.buttons: list[Button] = []
        self.end_buttons: list[Button] = []

    # ---------- геометрия ----------

    def _fit_map(self):
        pts = [axial_to_pixel(h, 1.0) for h in self.game.map.tiles]
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        span_x = max(xs) - min(xs) + 2
        span_y = max(ys) - min(ys) + 2
        self.hex = min(MAP_RECT.w / span_x, MAP_RECT.h / span_y, 46)
        cx = (max(xs) + min(xs)) / 2
        cy = (max(ys) + min(ys)) / 2
        self.origin = (MAP_RECT.centerx - cx * self.hex,
                       MAP_RECT.centery - cy * self.hex)

    def to_px(self, h):
        x, y = axial_to_pixel(h, self.hex)
        return x + self.origin[0], y + self.origin[1]

    def px_raw(self, x, y):
        return x * self.hex + self.origin[0], y * self.hex + self.origin[1]

    def tile_at_mouse(self, pos):
        h = pixel_to_axial(pos[0] - self.origin[0], pos[1] - self.origin[1],
                           self.hex)
        return h if h in self.game.map.tiles else None

    def _on_damage(self, game, source, target, amount, dtype):
        if source is None or not hasattr(source, "tile"):
            return
        if isinstance(source, Operator):
            x1, y1 = self.to_px(source.tile)
            color = (255, 240, 160) if dtype == "physical" else (200, 140, 255)
        else:
            x1, y1 = self.px_raw(source.x, source.y)
            color = (255, 120, 100)
        if isinstance(target, Operator):
            x2, y2 = self.to_px(target.tile)
        else:
            x2, y2 = self.px_raw(target.x, target.y)
        self.flashes.append([x1, y1, x2, y2, 0.14, color])

    # ---------- ввод ----------

    def handle_event(self, ev):
        if ev.type == pygame.KEYDOWN:
            if ev.key == pygame.K_ESCAPE:
                self._clear_sel()
            elif ev.key == pygame.K_SPACE:
                self.paused = not self.paused
            elif ev.key == pygame.K_f:
                self.speed = 2.0 if self.speed == 1.0 else 1.0
            elif ev.key == pygame.K_r and self.game.finished:
                self.app.scene = BattleScene(self.app, self.map_id)
            return

        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 3:
            self._clear_sel()
            return
        if ev.type != pygame.MOUSEBUTTONDOWN or ev.button != 1:
            return

        if self.game.finished:
            for b in self.end_buttons:
                if b.handle(ev):
                    return
            return
        for b in self.buttons:
            if b.handle(ev):
                return

        # выбор направления после выбора тайла
        if self.place_tile is not None:
            cx, cy = self.to_px(self.place_tile)
            for i, d in enumerate(DIRECTIONS):
                dx, dy = axial_to_pixel(d, self.hex)
                px, py = cx + dx * 0.75, cy + dy * 0.75
                if (ev.pos[0] - px) ** 2 + (ev.pos[1] - py) ** 2 < (self.hex * 0.38) ** 2:
                    self.game.deploy(self.sel_card, self.place_tile, i)
                    self._clear_sel()
                    return
            self.place_tile = None
            return

        # клик по карточке оператора
        card = self._card_at(ev.pos)
        if card is not None:
            self.sel_card = card
            self.sel_op = None
            return

        tile = self.tile_at_mouse(ev.pos)
        if tile is None:
            self._clear_sel()
            return
        if self.sel_card and self.game.can_deploy(self.sel_card, tile):
            self.place_tile = tile
            return
        op = self.game.operator_at(tile)
        if op:
            self.sel_op = op
            self.sel_card = None
        else:
            self._clear_sel()

    def _clear_sel(self):
        self.sel_card = None
        self.place_tile = None
        self.sel_op = None

    def _card_rects(self):
        cards = self.game.cards
        avail = W - 292
        cw = max(64, min(96, avail // max(1, len(cards)) - 6))
        ch = 116
        total = len(cards) * (cw + 6) - 6
        x0 = max(8, (avail - total) // 2 + 6)
        y = H - ch - 12
        return [(c, pygame.Rect(x0 + i * (cw + 6), y, cw, ch))
                for i, c in enumerate(cards)]

    def _card_at(self, pos):
        for c, r in self._card_rects():
            if r.collidepoint(pos):
                return c.key
        return None

    # ---------- цикл ----------

    def update(self, dt):
        if not self.paused and not self.game.finished:
            self.game.update(dt * self.speed)
        if self.sel_op and self.sel_op not in self.game.operators:
            self.sel_op = None
        for f in self.flashes:
            f[4] -= dt
        self.flashes = [f for f in self.flashes if f[4] > 0]

    def draw(self, surf):
        surf.fill(theme.BG)
        self._draw_tiles(surf)
        self._draw_ranges(surf)
        self._draw_units(surf)
        for x1, y1, x2, y2, ttl, color in self.flashes:
            pygame.draw.line(surf, color, (x1, y1), (x2, y2), 2)
        self._draw_facing_picker(surf)
        self._draw_hud(surf)
        self._draw_cards(surf)
        self._draw_op_panel(surf)
        if self.game.finished:
            self._draw_end(surf)

    def _draw_tiles(self, surf):
        g = self.game
        hover = self.tile_at_mouse(pygame.mouse.get_pos())
        deploy_ok = set()
        if self.sel_card:
            odef = g.content.operators[self.sel_card]
            deploy_ok = {h for h in g.map.tiles
                         if g.map.can_deploy(h, odef.position)
                         and g.operator_at(h) is None}
        for h, t in g.map.tiles.items():
            cx, cy = self.to_px(h)
            pts = hex_corners(cx, cy, self.hex * 0.96)
            color = theme.TILE_COLORS[t]
            if h in deploy_ok:
                color = tuple(min(255, c + 36) for c in color[:2]) + (color[2],)
                color = (color[0], min(255, theme.TILE_COLORS[t][1] + 56), color[2])
            pygame.draw.polygon(surf, color, pts)
            pygame.draw.polygon(surf, theme.TILE_EDGE, pts, 2)
            if t == "B":
                r = self.hex * 0.45
                pygame.draw.polygon(surf, (168, 200, 255),
                                    [(cx, cy - r), (cx + r, cy),
                                     (cx, cy + r), (cx - r, cy)])
                pygame.draw.polygon(surf, theme.BG,
                                    [(cx, cy - r), (cx + r, cy),
                                     (cx, cy + r), (cx - r, cy)], 2)
            elif t == "S":
                r = self.hex * 0.35
                pygame.draw.polygon(surf, (255, 170, 160),
                                    [(cx - r * 0.7, cy - r), (cx + r, cy),
                                     (cx - r * 0.7, cy + r)])
        if hover:
            cx, cy = self.to_px(hover)
            pygame.draw.polygon(surf, theme.ACCENT,
                                hex_corners(cx, cy, self.hex * 0.96), 2)

    def _draw_ranges(self, surf):
        op = self.sel_op
        if op is None and self.place_tile is None:
            return
        if op:
            tiles = op.range_tiles()
        else:
            tiles = []
        for h in tiles:
            if h in self.game.map.tiles:
                cx, cy = self.to_px(h)
                s = pygame.Surface((int(self.hex * 2), int(self.hex * 2)),
                                   pygame.SRCALPHA)
                pygame.draw.polygon(
                    s, (255, 196, 64, 60),
                    hex_corners(self.hex, self.hex, self.hex * 0.96))
                surf.blit(s, (cx - self.hex, cy - self.hex))

    def _draw_units(self, surf):
        r = self.hex * 0.52
        for op in self.game.operators:
            cx, cy = self.to_px(op.tile)
            color = theme.CLASS_COLORS.get(op.odef.cls, (200, 200, 200))
            # направление
            dx, dy = axial_to_pixel(DIRECTIONS[op.facing], self.hex)
            pygame.draw.line(surf, color, (cx, cy),
                             (cx + dx * 0.45, cy + dy * 0.45), 3)
            pygame.draw.circle(surf, color, (cx, cy), r)
            pygame.draw.circle(surf, theme.BG, (cx, cy), r, 2)
            draw_text(surf, theme.CLASS_LETTERS.get(op.odef.cls, "?"),
                      int(r), (cx, cy - 1), theme.BG, bold=True, center=True)
            self._hp_bar(surf, cx, cy + r + 4, op.hp / op.max_hp, theme.HP_OP)
            if op.skill:
                frac = (1.0 if op.skill.active
                        else op.skill.sp / op.skill.sdef.sp_cost)
                self._hp_bar(surf, cx, cy + r + 9, frac, theme.SP_BAR)
                if op.skill.ready and op.skill.sdef.trigger == "manual":
                    pygame.draw.circle(surf, theme.ACCENT,
                                       (int(cx + r * 0.9), int(cy - r * 0.9)), 5)
        for e in self.game.enemies:
            cx, cy = self.px_raw(e.x, e.y)
            er = self.hex * (0.5 if e.edef.life_cost > 1 else 0.36)
            color = theme.ENEMY_FLY if e.edef.flying else theme.ENEMY_COLOR
            if e.edef.flying:
                pts = [(cx, cy - er), (cx + er, cy + er * 0.7),
                       (cx - er, cy + er * 0.7)]
                pygame.draw.polygon(surf, color, pts)
                pygame.draw.polygon(surf, theme.BG, pts, 2)
            else:
                pygame.draw.circle(surf, color, (cx, cy), er)
                pygame.draw.circle(surf, theme.BG, (cx, cy), er, 2)
            if e.stunned:
                draw_text(surf, "!", int(er * 1.4), (cx, cy - er - 10),
                          theme.ACCENT, bold=True, center=True)
            self._hp_bar(surf, cx, cy + er + 4, e.hp / e.max_hp, theme.HP_EN)

    def _hp_bar(self, surf, cx, cy, frac, color, w=None):
        w = w or self.hex * 0.9
        frac = max(0.0, min(1.0, frac))
        pygame.draw.rect(surf, theme.HP_BACK, (cx - w / 2, cy, w, 4))
        pygame.draw.rect(surf, color, (cx - w / 2, cy, w * frac, 4))

    def _draw_facing_picker(self, surf):
        if self.place_tile is None:
            return
        cx, cy = self.to_px(self.place_tile)
        for i, d in enumerate(DIRECTIONS):
            dx, dy = axial_to_pixel(d, self.hex)
            px, py = cx + dx * 0.75, cy + dy * 0.75
            pygame.draw.circle(surf, theme.ACCENT, (int(px), int(py)),
                               int(self.hex * 0.34))
            ang = math.atan2(dy, dx)
            ax = px + math.cos(ang) * self.hex * 0.16
            ay = py + math.sin(ang) * self.hex * 0.16
            bx = px - math.cos(ang) * self.hex * 0.14
            by = py - math.sin(ang) * self.hex * 0.14
            pygame.draw.line(surf, theme.BG, (bx, by), (ax, ay), 4)
        draw_text(surf, "Выберите направление", 16,
                  (cx, cy - self.hex * 1.7), theme.ACCENT, center=True)

    def _draw_hud(self, surf):
        g = self.game
        pygame.draw.rect(surf, theme.PANEL, (0, 0, W, 52))
        draw_text(surf, f"DP {int(g.dp)}", 30, (20, 8), theme.ACCENT, bold=True)
        draw_text(surf, f"Жизни: {max(0, g.life)}", 22, (170, 14),
                  theme.GOOD if g.life > 1 else theme.BAD)
        total_w = len(g.scheduler.wave_starts)
        cur_w = sum(1 for t in g.scheduler.wave_starts if t <= g.time)
        draw_text(surf, f"Волна {cur_w}/{total_w}", 22, (330, 14))
        left = g.scheduler.total_enemies - g.killed - g.leaked
        draw_text(surf, f"Врагов осталось: {left}", 22, (490, 14))
        draw_text(surf, f"{g.map.name}   {int(g.time)//60}:{int(g.time)%60:02d}",
                  20, (W - 20, 16), theme.TEXT_DIM, right=True)
        status = "ПАУЗА" if self.paused else f"x{int(self.speed)}"
        draw_text(surf, f"[Пробел] пауза  [F] скорость  [ПКМ] отмена   {status}",
                  16, (720, 18), theme.TEXT_DIM)
        for i, msg in enumerate(self.game.log[-4:]):
            draw_text(surf, msg, 15, (24, 60 + i * 18), theme.TEXT_DIM)

    def _draw_cards(self, surf):
        g = self.game
        pygame.draw.rect(surf, theme.PANEL, (0, H - 140, W - 280, 140))
        for card, r in self._card_rects():
            odef = g.content.operators[card.key]
            color = theme.CLASS_COLORS.get(odef.cls, (180, 180, 180))
            sel = self.sel_card == card.key
            pygame.draw.rect(surf, theme.PANEL_LIGHT, r, border_radius=8)
            pygame.draw.rect(surf, color, (r.x, r.y, r.w, 6))
            if sel:
                pygame.draw.rect(surf, theme.ACCENT, r, 2, border_radius=8)
            draw_text(surf, odef.name, 16, (r.centerx, r.y + 22), center=True)
            draw_text(surf, odef.cls, 13, (r.centerx, r.y + 42),
                      theme.TEXT_DIM, center=True)
            affordable = g.dp >= odef.cost and card.ready
            draw_text(surf, str(odef.cost), 26, (r.centerx, r.y + 72),
                      theme.ACCENT if affordable else theme.TEXT_DIM,
                      bold=True, center=True)
            deployed = any(o.odef.id == card.key for o in g.operators)
            if deployed:
                veil = pygame.Surface((r.w, r.h), pygame.SRCALPHA)
                veil.fill((20, 22, 28, 150))
                surf.blit(veil, r.topleft)
                draw_text(surf, "в бою", 15, (r.centerx, r.y + 96),
                          theme.TEXT_DIM, center=True)
            elif not card.ready:
                veil = pygame.Surface((r.w, r.h), pygame.SRCALPHA)
                veil.fill((20, 22, 28, 170))
                surf.blit(veil, r.topleft)
                draw_text(surf, f"{card.cooldown:.0f}с", 22, r.center,
                          theme.TEXT, bold=True, center=True)

    def _draw_op_panel(self, surf):
        panel = pygame.Rect(W - 272, 60, 260, H - 80)
        pygame.draw.rect(surf, theme.PANEL, panel, border_radius=10)
        op = self.sel_op
        self.buttons = []
        if op is None:
            if self.sel_card:
                odef = self.game.content.operators[self.sel_card]
                self._op_info(surf, panel, odef, None)
                draw_text(surf, "Кликните по подсвеченному",
                          15, (panel.x + 16, panel.bottom - 56), theme.TEXT_DIM)
                draw_text(surf, "тайлу для развёртывания",
                          15, (panel.x + 16, panel.bottom - 38), theme.TEXT_DIM)
            else:
                draw_text(surf, "Выберите оператора", 17,
                          (panel.centerx, panel.y + 24), theme.TEXT_DIM,
                          center=True)
            return
        self._op_info(surf, panel, op.odef, op)
        y = panel.bottom - 120
        if op.skill and op.skill.sdef.trigger == "manual":
            label = (f"Навык ({int(op.skill.sp)}/{op.skill.sdef.sp_cost})"
                     if not op.skill.ready else "НАВЫК ГОТОВ!")
            self.buttons.append(Button(
                (panel.x + 16, y, panel.w - 32, 40), label,
                lambda: self.game.activate_skill(op),
                theme.PANEL_LIGHT if not op.skill.ready else (150, 110, 30)))
            y += 50
        self.buttons.append(Button(
            (panel.x + 16, y, panel.w - 32, 40),
            f"Отозвать (+{op.odef.cost // 2} DP)",
            lambda: (self.game.retreat(op), self._clear_sel()),
            (110, 60, 60)))
        for b in self.buttons:
            b.draw(surf)

    def _op_info(self, surf, panel, odef, op):
        x = panel.x + 16
        y = panel.y + 14
        color = theme.CLASS_COLORS.get(odef.cls, (200, 200, 200))
        draw_text(surf, odef.name, 24, (x, y), color, bold=True)
        draw_text(surf, f"{odef.cls}  ({odef.position})", 15, (x, y + 30),
                  theme.TEXT_DIM)
        y += 56
        if op:
            rows = [f"HP {int(op.hp)}/{int(op.max_hp)}",
                    f"Атака {int(op.atk)}  ({odef.damage_type})",
                    f"Защита {int(op.defense)}   Сопр. {int(op.res)}",
                    f"Блок {op.block} (занято {len(op.blocked)})"]
        else:
            rows = [f"HP {odef.hp}", f"Атака {odef.atk} ({odef.damage_type})",
                    f"Защита {odef.defense}   Сопр. {odef.res}",
                    f"Блок {odef.block}   Цена {odef.cost} DP"]
        for row in rows:
            draw_text(surf, row, 17, (x, y))
            y += 24
        y += 8
        sdef = self.game.content.skills.get(odef.skill)
        if sdef:
            draw_text(surf, f"Навык: {sdef.name}", 16, (x, y), theme.ACCENT)
            y += 22
            words = sdef.description.split()
            line = ""
            for w_ in words:
                if len(line) + len(w_) > 26:
                    draw_text(surf, line, 14, (x, y), theme.TEXT_DIM)
                    y += 18
                    line = w_
                else:
                    line = (line + " " + w_).strip()
            if line:
                draw_text(surf, line, 14, (x, y), theme.TEXT_DIM)
                y += 18
        y += 6
        for line in _wrap(odef.description, 30):
            draw_text(surf, line, 13, (x, y), theme.TEXT_DIM)
            y += 17

    def _draw_end(self, surf):
        veil = pygame.Surface((W, H), pygame.SRCALPHA)
        veil.fill((10, 12, 16, 190))
        surf.blit(veil, (0, 0))
        g = self.game
        msg = "ПОБЕДА" if g.victory else "ПОРАЖЕНИЕ"
        color = theme.GOOD if g.victory else theme.BAD
        draw_text(surf, msg, 64, (W // 2, H // 2 - 90), color, bold=True,
                  center=True)
        draw_text(surf, f"Убито врагов: {g.killed}   Прорвалось: {g.leaked}",
                  22, (W // 2, H // 2 - 20), center=True)
        self.end_buttons = [
            Button((W // 2 - 180, H // 2 + 40, 170, 46), "Заново [R]",
                   lambda: setattr(self.app, "scene",
                                   BattleScene(self.app, self.map_id))),
            Button((W // 2 + 10, H // 2 + 40, 170, 46), "В меню",
                   lambda: setattr(self.app, "scene", MenuScene(self.app))),
        ]
        for b in self.end_buttons:
            b.draw(surf)


def _wrap(text: str, width: int) -> list[str]:
    out, line = [], ""
    for w_ in text.split():
        if len(line) + len(w_) + 1 > width:
            out.append(line)
            line = w_
        else:
            line = (line + " " + w_).strip()
    if line:
        out.append(line)
    return out


class MenuScene:
    def __init__(self, app):
        self.app = app
        self.buttons = []
        y = 220
        for mid in app.content.map_order:
            m = app.content.maps[mid]
            self.buttons.append(Button(
                (W // 2 - 280, y, 560, 74),
                f"{m.name}  —  волн: {len(m.waves)}, жизней: {m.life}",
                lambda mid=mid: setattr(app, "scene", BattleScene(app, mid)),
                theme.PANEL_LIGHT, 22))
            y += 90
        self.buttons.append(Button((W // 2 - 90, y + 20, 180, 48), "Выход",
                                   lambda: sys.exit(0), (90, 50, 50), 20))

    def handle_event(self, ev):
        for b in self.buttons:
            b.handle(ev)

    def update(self, dt):
        pass

    def draw(self, surf):
        surf.fill(theme.BG)
        draw_text(surf, "HEXGUARD", 72, (W // 2, 90), theme.ACCENT,
                  bold=True, center=True)
        draw_text(surf, "тактическая оборона на гексагональной сетке", 20,
                  (W // 2, 150), theme.TEXT_DIM, center=True)
        for b in self.buttons:
            b.draw(surf)
        c = self.app.content
        mods = ", ".join(m.get("name", m.get("id", "?")) for m in c.mods)
        draw_text(surf,
                  f"Операторов: {len(c.operators)}   Врагов: {len(c.enemies)}"
                  f"   Карт: {len(c.maps)}"
                  + (f"   Моды: {mods}" if mods else "   Моды: нет"),
                  16, (W // 2, H - 40), theme.TEXT_DIM, center=True)


class App:
    def __init__(self, mods_dir=None):
        pygame.init()
        pygame.display.set_caption("HexGuard")
        self.screen = pygame.display.set_mode((W, H))
        self.clock = pygame.time.Clock()
        if mods_dir is None:
            mods_dir = Path(getattr(sys, "_MEIPASS", Path.cwd())) / "mods"
            if not mods_dir.is_dir():
                mods_dir = Path.cwd() / "mods"
        self.content = load_content(mods_dir)
        self.scene = MenuScene(self)

    def run(self):
        while True:
            dt = self.clock.tick(FPS) / 1000.0
            for ev in pygame.event.get():
                if ev.type == pygame.QUIT:
                    pygame.quit()
                    return
                self.scene.handle_event(ev)
            self.scene.update(min(dt, 0.1))
            self.scene.draw(self.screen)
            pygame.display.flip()


def main(mods_dir=None):
    App(mods_dir).run()
