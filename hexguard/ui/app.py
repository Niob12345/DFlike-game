"""Оконное приложение: меню, боевая сцена, полигон, ввод и отрисовка.

Окно изменяемого размера (по умолчанию подгоняется под монитор).
Статичная геометрия карты рисуется один раз в кэш-поверхность —
каждый кадр перерисовываются только юниты, подсветки и HUD.
"""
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
from .widgets import Button, draw_text

FPS = 60
PANEL_W = 300          # правая панель
CARDS_H = 148          # нижняя панель карточек


def shade(color, k):
    return tuple(max(0, min(255, int(c * k))) for c in color)


class BattleScene:
    def __init__(self, app, map_id: str, sandbox: bool = False,
                 back_scene=None):
        self.app = app
        self.map_id = map_id
        self.sandbox = sandbox
        self.back_scene = back_scene
        self.game = Game(app.content, app.content.maps[map_id],
                         sandbox=sandbox)
        self.speed = 1.0
        self.paused = False
        self.sel_card: str | None = None
        self.place_tile = None
        self.sel_op: Operator | None = None
        self.flashes: list[list] = []
        self.game.events.subscribe("damage_dealt", self._on_damage)
        self.buttons: list[Button] = []
        self.side_buttons: list[Button] = []
        self.end_buttons: list[Button] = []
        self.relayout()

    # ---------- геометрия и кэш карты ----------

    def relayout(self):
        w, h = self.app.size
        # наклон камеры (2.5D как в Arknights): сжатие по вертикали;
        # выключается в настройках/клавишей T — тогда честный вид сверху
        self.tk = 0.72 if self.app.settings.get("tilt", True) else 1.0
        self.map_rect = pygame.Rect(16, 60, w - PANEL_W - 32, h - CARDS_H - 76)
        pts = [axial_to_pixel(t, 1.0) for t in self.game.map.tiles]
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        span_x = max(xs) - min(xs) + 2.2
        span_y = (max(ys) - min(ys) + 2.4) * self.tk
        self.hex = min(self.map_rect.w / span_x, self.map_rect.h / span_y, 52)
        self.lift = self.hex * (0.30 if self.tk < 1.0 else 0.22)
        cx = (max(xs) + min(xs)) / 2
        cy = (max(ys) + min(ys)) / 2
        self.origin = (self.map_rect.centerx - cx * self.hex,
                       self.map_rect.centery - cy * self.hex * self.tk)
        self._build_static()
        self._build_side_buttons()

    def to_px(self, t, lifted=True):
        x, y = axial_to_pixel(t, self.hex)
        x += self.origin[0]
        y = y * self.tk + self.origin[1]
        if lifted and self.game.map.tile(t) == "H":
            y -= self.lift
        return x, y

    def px_raw(self, x, y):
        return (x * self.hex + self.origin[0],
                y * self.hex * self.tk + self.origin[1])

    def corners(self, cx, cy, k=0.97):
        """Углы гекса с учётом наклона камеры."""
        return [(x, cy + (y - cy) * self.tk)
                for x, y in hex_corners(cx, cy, self.hex * k)]

    def tile_at_mouse(self, pos):
        # учёт подъёма возвышенностей: сперва точное попадание, потом плоское
        mx = pos[0] - self.origin[0]
        my = (pos[1] - self.origin[1]) / self.tk
        flat = pixel_to_axial(mx, my, self.hex)
        raised = pixel_to_axial(mx, (pos[1] - self.origin[1] + self.lift)
                                / self.tk, self.hex)
        if self.game.map.tile(raised) == "H":
            return raised
        return flat if flat in self.game.map.tiles else None

    def _build_static(self):
        """Кэш статичной геометрии: рельеф тайлов и маршруты врагов."""
        w, h = self.app.size
        surf = pygame.Surface((w, h), pygame.SRCALPHA)
        m = self.game.map
        hx = self.hex
        rows = sorted(m.tiles.items(), key=lambda kv: (kv[0][1], kv[0][0]))
        for t, kind in rows:
            cx, cy = self.to_px(t, lifted=False)
            if kind == "#":
                pygame.draw.polygon(surf, (31, 34, 41),
                                    self.corners(cx, cy), 1)
                continue
            if kind == "O":
                # яма: тёмная заливка + утопленный внутренний гекс
                pygame.draw.polygon(surf, (14, 14, 19), self.corners(cx, cy))
                pygame.draw.polygon(surf, (8, 8, 12),
                                    self.corners(cx, cy + hx * 0.10, 0.66))
                pygame.draw.polygon(surf, (48, 50, 60),
                                    self.corners(cx, cy), 2)
                continue
            base_color = theme.TILE_COLORS[kind]
            if kind == "H":
                # возвышенность: боковая экструзия + приподнятая крышка
                top = self.corners(cx, cy - self.lift)
                bot = self.corners(cx, cy)
                side = shade(base_color, 0.55)
                for i in range(0, 4):        # видимые грани: правая и нижние
                    quad = [top[i], top[i + 1], bot[i + 1], bot[i]]
                    pygame.draw.polygon(surf, side, quad)
                pygame.draw.polygon(surf, shade(base_color, 1.12), top)
                pygame.draw.polygon(surf, shade(base_color, 0.72), top, 2)
            else:
                pts = self.corners(cx, cy)
                pygame.draw.polygon(surf, base_color, pts)
                pygame.draw.polygon(surf, shade(base_color, 0.7), pts, 2)
            if kind == "B":
                r = hx * 0.42
                ry = r * self.tk
                d = [(cx, cy - ry), (cx + r, cy), (cx, cy + ry), (cx - r, cy)]
                pygame.draw.polygon(surf, (168, 200, 255), d)
                pygame.draw.polygon(surf, theme.BG, d, 2)
            elif kind == "S":
                r = hx * 0.34
                pygame.draw.polygon(surf, (255, 150, 140),
                                    [(cx - r * 0.7, cy - r * self.tk),
                                     (cx + r, cy),
                                     (cx - r * 0.7, cy + r * self.tk)])
        # маршруты врагов — пунктир
        seen = set()
        for ev in self.game.scheduler.events:
            key = tuple(ev.route)
            if key in seen:
                continue
            seen.add(key)
            self._dash_route(surf, ev.route)
        pygame.draw.rect(surf, (60, 64, 76), self.map_rect, 1, border_radius=10)
        self.static = surf

    def _dash_route(self, surf, route):
        pts = [self.px_raw(*axial_to_pixel(t, 1.0)) for t in route]
        for i in range(len(pts) - 1):
            x1, y1 = pts[i]
            x2, y2 = pts[i + 1]
            dist = math.hypot(x2 - x1, y2 - y1)
            steps = max(1, int(dist / 10))
            for s in range(0, steps, 2):
                ax = x1 + (x2 - x1) * s / steps
                ay = y1 + (y2 - y1) * s / steps
                bx = x1 + (x2 - x1) * min(s + 1, steps) / steps
                by = y1 + (y2 - y1) * min(s + 1, steps) / steps
                pygame.draw.line(surf, (200, 120, 110, 90),
                                 (ax, ay), (bx, by), 2)

    def _build_side_buttons(self):
        """Кнопки спавна врагов на полигоне."""
        self.side_buttons = []
        if not self.sandbox:
            return
        w, h = self.app.size
        x = w - PANEL_W + 12
        y = 96
        bw = (PANEL_W - 40) // 2
        for i, (eid, edef) in enumerate(self.app.content.enemies.items()):
            r = (x + (i % 2) * (bw + 8), y + (i // 2) * 34, bw, 28)
            self.side_buttons.append(Button(
                r, edef.name, lambda eid=eid: self._sandbox_spawn(eid),
                (52, 46, 46), 13))
        rows = (len(self.app.content.enemies) + 1) // 2
        self.side_buttons.append(Button(
            (x, y + rows * 34 + 8, PANEL_W - 32, 30), "Убрать всех врагов",
            self._sandbox_clear, (70, 52, 52), 14))
        self.side_buttons.append(Button(
            (x, y + rows * 34 + 44, PANEL_W - 32, 30), "← Выйти с полигона",
            self._exit_back, (60, 60, 74), 14))

    def _sandbox_spawn(self, eid):
        spawns = list(self.game.map.spawns)
        used = getattr(self, "_spawn_rr", 0)
        self._spawn_rr = used + 1
        self.game.spawn_enemy(eid, spawns[used % len(spawns)])

    def _sandbox_clear(self):
        for e in self.game.enemies:
            if e.blocked_by:
                if e in e.blocked_by.blocked:
                    e.blocked_by.blocked.remove(e)
        self.game.enemies.clear()

    def _exit_back(self):
        self.app.scene = self.back_scene or MenuScene(self.app)
        if hasattr(self.app.scene, "relayout"):
            self.app.scene.relayout()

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
            elif ev.key == pygame.K_t:
                self.app.settings["tilt"] = \
                    not self.app.settings.get("tilt", True)
                from ..settings import save_settings
                save_settings(self.app.settings)
                self.relayout()
            elif ev.key == pygame.K_q:
                self._exit_back()
            elif ev.key == pygame.K_r and self.game.finished:
                self.app.scene = BattleScene(self.app, self.map_id,
                                             self.sandbox, self.back_scene)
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
        for b in self.buttons + self.side_buttons:
            if b.handle(ev):
                return

        if self.place_tile is not None:
            cx, cy = self.to_px(self.place_tile)
            for i, d in enumerate(DIRECTIONS):
                dx, dy = axial_to_pixel(d, self.hex)
                px, py = cx + dx * 0.75, cy + dy * 0.75 * self.tk
                if (ev.pos[0] - px) ** 2 + (ev.pos[1] - py) ** 2 \
                        < (self.hex * 0.38) ** 2:
                    self.game.deploy(self.sel_card, self.place_tile, i)
                    self._clear_sel()
                    return
            self.place_tile = None
            return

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
        w, h = self.app.size
        cards = self.game.cards
        avail = w - PANEL_W - 16
        cw = max(60, min(96, avail // max(1, len(cards)) - 6))
        ch = CARDS_H - 28
        total = len(cards) * (cw + 6) - 6
        x0 = max(8, (avail - total) // 2 + 8)
        y = h - ch - 10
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
        surf.blit(self.static, (0, 0))
        self._draw_highlights(surf)
        self._draw_units(surf)
        for x1, y1, x2, y2, ttl, color in self.flashes:
            pygame.draw.line(surf, color, (x1, y1), (x2, y2), 2)
        self._draw_facing_picker(surf)
        self._draw_hud(surf)
        self._draw_cards(surf)
        self._draw_panel(surf)
        if self.game.finished:
            self._draw_end(surf)

    def _hex_at(self, t, k=0.97):
        cx, cy = self.to_px(t)
        return self.corners(cx, cy, k)

    def _draw_highlights(self, surf):
        g = self.game
        if self.sel_card:
            odef = g.content.operators[self.sel_card]
            ok = self.hex >= 8
            for t in g.map.tiles:
                if ok and g.map.can_deploy(t, odef.position) \
                        and g.operator_at(t) is None:
                    pygame.draw.polygon(surf, (120, 220, 130),
                                        self._hex_at(t), 3)
        if self.sel_op:
            hx = self.hex
            s = pygame.Surface((int(hx * 2), int(hx * 2)), pygame.SRCALPHA)
            pts = [(x, hx + (y - hx) * self.tk)
                   for x, y in hex_corners(hx, hx, hx * 0.95)]
            pygame.draw.polygon(s, (255, 196, 64, 55), pts)
            for t in self.sel_op.range_tiles():
                if t in g.map.tiles:
                    cx, cy = self.to_px(t)
                    surf.blit(s, (cx - hx, cy - hx))
        hover = self.tile_at_mouse(pygame.mouse.get_pos())
        if hover:
            pygame.draw.polygon(surf, theme.ACCENT, self._hex_at(hover), 2)

    def _draw_units(self, surf):
        r = self.hex * 0.5
        ops = sorted(self.game.operators, key=lambda o: self.to_px(o.tile)[1])
        for op in ops:
            cx, cy = self.to_px(op.tile)
            color = theme.CLASS_COLORS.get(op.odef.cls, (200, 200, 200))
            dx, dy = axial_to_pixel(DIRECTIONS[op.facing], self.hex)
            pygame.draw.line(surf, color, (cx, cy),
                             (cx + dx * 0.45, cy + dy * 0.45 * self.tk), 3)
            pygame.draw.circle(surf, color, (cx, cy), r)
            if op.summoned:
                pygame.draw.circle(surf, (240, 240, 250), (cx, cy), r + 2, 2)
            pygame.draw.circle(surf, theme.BG, (cx, cy), r, 2)
            draw_text(surf, theme.CLASS_LETTERS.get(op.odef.cls, "?"),
                      int(r), (cx, cy - 1), theme.BG, bold=True, center=True)
            self._bar(surf, cx, cy + r + 4, op.hp / op.max_hp, theme.HP_OP)
            if op.skill:
                frac = (1.0 if op.skill.active
                        else op.skill.sp / op.skill.sdef.sp_cost)
                self._bar(surf, cx, cy + r + 9, frac, theme.SP_BAR)
                if op.skill.ready and op.skill.sdef.trigger == "manual":
                    pygame.draw.circle(surf, theme.ACCENT,
                                       (int(cx + r * 0.9), int(cy - r * 0.9)), 5)
        for e in sorted(self.game.enemies, key=lambda en: en.y):
            gx, gy = self.px_raw(e.x, e.y)
            er = self.hex * (0.48 if e.edef.life_cost > 1 else 0.34)
            invis = e.has_flag("invisible") and e.blocked_by is None
            if any(ab.get("type") == "aura" for ab in e.edef.abilities):
                pygame.draw.circle(surf, (205, 150, 255),
                                   (int(gx), int(gy)), int(er + 5), 2)
            if invis:
                # невидимка: полупрозрачный призрачный силуэт
                gs = pygame.Surface((int(er * 2.4), int(er * 2.4)),
                                    pygame.SRCALPHA)
                pygame.draw.circle(gs, (200, 220, 255, 80),
                                   (int(er * 1.2), int(er * 1.2)), int(er))
                pygame.draw.circle(gs, (220, 235, 255, 140),
                                   (int(er * 1.2), int(er * 1.2)), int(er), 2)
                surf.blit(gs, (gx - er * 1.2, gy - er * 1.2))
                self._bar(surf, gx, gy + er + 3, e.hp / e.max_hp, theme.HP_EN)
                continue
            if e.edef.flying:
                # тень на земле + приподнятый силуэт
                sh = pygame.Surface((int(er * 2.2), int(er * 1.1)),
                                    pygame.SRCALPHA)
                pygame.draw.ellipse(sh, (0, 0, 0, 90), sh.get_rect())
                surf.blit(sh, (gx - er * 1.1, gy - er * 0.4))
                cy2 = gy - self.lift * 1.8
                pts = [(gx, cy2 - er), (gx + er, cy2 + er * 0.7),
                       (gx - er, cy2 + er * 0.7)]
                pygame.draw.polygon(surf, theme.ENEMY_FLY, pts)
                pygame.draw.polygon(surf, theme.BG, pts, 2)
                bar_y = cy2 + er * 0.8
            else:
                pygame.draw.circle(surf, theme.ENEMY_COLOR, (gx, gy), er)
                pygame.draw.circle(surf, theme.BG, (gx, gy), er, 2)
                bar_y = gy + er + 3
            if e.stunned:
                draw_text(surf, "!", int(er * 1.4), (gx, bar_y - er * 2 - 12),
                          theme.ACCENT, bold=True, center=True)
            self._bar(surf, gx, bar_y, e.hp / e.max_hp, theme.HP_EN)
            if e.shield_hp > 0:
                self._bar(surf, gx, bar_y + 5, e.shield_hp / e.max_shield,
                          (150, 210, 255))

    def _bar(self, surf, cx, cy, frac, color, w=None):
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
            px, py = cx + dx * 0.75, cy + dy * 0.75 * self.tk
            pygame.draw.circle(surf, theme.ACCENT, (int(px), int(py)),
                               int(self.hex * 0.34))
            ang = math.atan2(dy, dx)
            ax = px + math.cos(ang) * self.hex * 0.16
            ay = py + math.sin(ang) * self.hex * 0.16
            bx = px - math.cos(ang) * self.hex * 0.14
            by = py - math.sin(ang) * self.hex * 0.14
            pygame.draw.line(surf, theme.BG, (bx, by), (ax, ay), 4)
        draw_text(surf, "Выберите направление", 16,
                  (cx, cy - self.hex * 1.8), theme.ACCENT, center=True)

    def _draw_hud(self, surf):
        w, h = self.app.size
        g = self.game
        pygame.draw.rect(surf, theme.PANEL, (0, 0, w, 52))
        draw_text(surf, f"DP {int(g.dp)}", 30, (20, 8), theme.ACCENT, bold=True)
        if self.sandbox:
            draw_text(surf, "ПОЛИГОН", 22, (170, 14), theme.GOOD)
            draw_text(surf, f"Убито: {g.killed}  Прошло: {g.leaked}",
                      20, (330, 16))
        else:
            draw_text(surf, f"Жизни: {max(0, g.life)}", 22, (170, 14),
                      theme.GOOD if g.life > 1 else theme.BAD)
            total_w = len(g.scheduler.wave_starts)
            cur_w = sum(1 for t in g.scheduler.wave_starts if t <= g.time)
            draw_text(surf, f"Волна {cur_w}/{total_w}", 22, (330, 14))
            left = g.scheduler.total_enemies - g.killed - g.leaked
            draw_text(surf, f"Врагов: {left}", 22, (480, 14))
        draw_text(surf,
                  f"{g.map.name}  {int(g.time) // 60}:{int(g.time) % 60:02d}",
                  20, (w - 16, 16), theme.TEXT_DIM, right=True)
        status = "ПАУЗА" if self.paused else f"x{int(self.speed)}"
        draw_text(surf,
                  f"[Пробел] пауза [F] скорость [T] вид [Q] выход  {status}",
                  15, (620, 18), theme.TEXT_DIM)
        for i, msg in enumerate(self.game.log[-4:]):
            draw_text(surf, msg, 14, (24, 58 + i * 17), theme.TEXT_DIM)

    def _draw_cards(self, surf):
        w, h = self.app.size
        g = self.game
        pygame.draw.rect(surf, theme.PANEL, (0, h - CARDS_H, w - PANEL_W, CARDS_H))
        for card, r in self._card_rects():
            odef = g.content.operators[card.key]
            color = theme.CLASS_COLORS.get(odef.cls, (180, 180, 180))
            pygame.draw.rect(surf, theme.PANEL_LIGHT, r, border_radius=8)
            pygame.draw.rect(surf, color, (r.x, r.y, r.w, 6))
            if self.sel_card == card.key:
                pygame.draw.rect(surf, theme.ACCENT, r, 2, border_radius=8)
            draw_text(surf, odef.name[:9], 15, (r.centerx, r.y + 20),
                      center=True)
            draw_text(surf, odef.cls[:10], 12, (r.centerx, r.y + 39),
                      theme.TEXT_DIM, center=True)
            affordable = g.dp >= odef.cost and card.ready
            draw_text(surf, str(odef.cost), 24, (r.centerx, r.y + 66),
                      theme.ACCENT if affordable else theme.TEXT_DIM,
                      bold=True, center=True)
            deployed = any(o.odef.id == card.key for o in g.operators)
            if deployed or not card.ready:
                veil = pygame.Surface((r.w, r.h), pygame.SRCALPHA)
                veil.fill((20, 22, 28, 160))
                surf.blit(veil, r.topleft)
                label = "в бою" if deployed else f"{card.cooldown:.0f}с"
                draw_text(surf, label, 16, (r.centerx, r.y + 92),
                          theme.TEXT, bold=True, center=True)

    def _draw_panel(self, surf):
        w, h = self.app.size
        panel = pygame.Rect(w - PANEL_W + 4, 60, PANEL_W - 16, h - 76)
        pygame.draw.rect(surf, theme.PANEL, panel, border_radius=10)
        self.buttons = []
        if self.sandbox:
            draw_text(surf, "Спавн врагов:", 16, (panel.x + 10, panel.y + 10),
                      theme.TEXT_DIM)
            for b in self.side_buttons:
                b.draw(surf)
            y0 = self.side_buttons[-1].rect.bottom + 14 if self.side_buttons \
                else panel.y + 40
        else:
            y0 = panel.y + 8
        op = self.sel_op
        if op is None:
            if self.sel_card:
                odef = self.game.content.operators[self.sel_card]
                self._op_info(surf, panel.x + 12, y0, odef, None)
            elif not self.sandbox:
                draw_text(surf, "Выберите оператора", 16,
                          (panel.centerx, y0 + 12), theme.TEXT_DIM, center=True)
            return
        bottom = self._op_info(surf, panel.x + 12, y0, op.odef, op)
        y = max(bottom + 10, panel.bottom - 112)
        if op.skill and op.skill.sdef.trigger == "manual":
            label = (f"Навык ({int(op.skill.sp)}/{op.skill.sdef.sp_cost})"
                     if not op.skill.ready else "НАВЫК ГОТОВ!")
            self.buttons.append(Button(
                (panel.x + 12, y, panel.w - 24, 38), label,
                lambda: self.game.activate_skill(op),
                theme.PANEL_LIGHT if not op.skill.ready else (150, 110, 30)))
            y += 46
        self.buttons.append(Button(
            (panel.x + 12, y, panel.w - 24, 38),
            f"Отозвать (+{op.odef.cost // 2} DP)",
            lambda: (self.game.retreat(op), self._clear_sel()),
            (110, 60, 60)))
        for b in self.buttons:
            b.draw(surf)

    def _op_info(self, surf, x, y, odef, op) -> int:
        color = theme.CLASS_COLORS.get(odef.cls, (200, 200, 200))
        draw_text(surf, odef.name, 22, (x, y), color, bold=True)
        draw_text(surf, f"{odef.cls} ({odef.position})", 14, (x, y + 27),
                  theme.TEXT_DIM)
        y += 50
        if op:
            rows = [f"HP {int(op.hp)}/{int(op.max_hp)}",
                    f"Атака {int(op.atk)} ({odef.damage_type})",
                    f"Защита {int(op.defense)}  Сопр. {int(op.res)}",
                    f"Блок {op.block} (занято {len(op.blocked)})"]
        else:
            rows = [f"HP {odef.hp}",
                    f"Атака {odef.atk} ({odef.damage_type})",
                    f"Защита {odef.defense}  Сопр. {odef.res}",
                    f"Блок {odef.block}  Цена {odef.cost} DP",
                    f"Интервал {odef.attack_interval}с"]
        for row in rows:
            draw_text(surf, row, 16, (x, y))
            y += 22
        sdef = self.game.content.skills.get(odef.skill)
        if sdef:
            y += 6
            draw_text(surf, f"Навык: {sdef.name}", 15, (x, y), theme.ACCENT)
            y += 20
            for line in _wrap(sdef.description, 32):
                draw_text(surf, line, 13, (x, y), theme.TEXT_DIM)
                y += 16
        return y

    def _draw_end(self, surf):
        w, h = self.app.size
        veil = pygame.Surface((w, h), pygame.SRCALPHA)
        veil.fill((10, 12, 16, 190))
        surf.blit(veil, (0, 0))
        g = self.game
        msg = "ПОБЕДА" if g.victory else "ПОРАЖЕНИЕ"
        color = theme.GOOD if g.victory else theme.BAD
        draw_text(surf, msg, 64, (w // 2, h // 2 - 90), color, bold=True,
                  center=True)
        draw_text(surf, f"Убито: {g.killed}   Прорвалось: {g.leaked}",
                  22, (w // 2, h // 2 - 20), center=True)
        self.end_buttons = [
            Button((w // 2 - 180, h // 2 + 40, 170, 46), "Заново [R]",
                   lambda: setattr(self.app, "scene",
                                   BattleScene(self.app, self.map_id,
                                               self.sandbox, self.back_scene))),
            Button((w // 2 + 10, h // 2 + 40, 170, 46), "В меню",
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
        self.buttons: list[Button] = []
        self.relayout()

    def relayout(self):
        from .unit_editor import UnitEditorScene
        from .enemy_editor import EnemyEditorScene
        from .map_editor import MapEditorScene
        app = self.app
        w, h = app.size
        self.buttons = []
        y = 190
        maps = [m for m in app.content.map_order if m != "z_polygon"]
        for mid in maps:
            m = app.content.maps[mid]
            gen = " [сгенер.]" if mid.startswith("gen_") else ""
            self.buttons.append(Button(
                (w // 2 - 300, y, 600, 52),
                f"{m.name}{gen}  —  волн: {len(m.waves)}, жизней: {m.life}",
                lambda mid=mid: setattr(app, "scene", BattleScene(app, mid)),
                theme.PANEL_LIGHT, 20))
            y += 60
        y += 14
        entries = [
            ("Редактор юнитов и навыков",
             lambda: setattr(app, "scene", UnitEditorScene(app)), (54, 66, 58)),
            ("Редактор врагов",
             lambda: setattr(app, "scene", EnemyEditorScene(app)), (70, 54, 54)),
            ("Редактор карт и генератор",
             lambda: setattr(app, "scene", MapEditorScene(app)), (54, 60, 70)),
            ("Полигон (тест юнитов)",
             lambda: setattr(app, "scene",
                             BattleScene(app, "z_polygon", sandbox=True)),
             (66, 60, 50)),
        ]
        for label, cb, color in entries:
            self.buttons.append(Button((w // 2 - 300, y, 600, 46), label, cb,
                                       color, 19))
            y += 54

        def toggle_view():
            app.settings["tilt"] = not app.settings.get("tilt", True)
            from ..settings import save_settings
            save_settings(app.settings)
            self.relayout()
        tilt = app.settings.get("tilt", True)
        self.buttons.append(Button(
            (w // 2 - 300, y + 8, 380, 40),
            f"Вид карты: {'наклон 2.5D' if tilt else 'плоский 2D'} (сменить)",
            toggle_view, (58, 58, 66), 16))
        self.buttons.append(Button((w // 2 + 100, y + 8, 200, 40), "Выход",
                                   lambda: sys.exit(0), (90, 50, 50), 17))

    def handle_event(self, ev):
        for b in self.buttons:
            b.handle(ev)

    def update(self, dt):
        pass

    def draw(self, surf):
        w, h = self.app.size
        surf.fill(theme.BG)
        draw_text(surf, "HEXGUARD", 68, (w // 2, 80), theme.ACCENT,
                  bold=True, center=True)
        draw_text(surf, "тактическая оборона на гексагональной сетке", 19,
                  (w // 2, 136), theme.TEXT_DIM, center=True)
        for b in self.buttons:
            b.draw(surf)
        c = self.app.content
        mods = ", ".join(m.get("name", m.get("id", "?")) for m in c.mods)
        draw_text(surf,
                  f"Операторов: {len(c.operators)}  Врагов: {len(c.enemies)}"
                  f"  Карт: {len(c.maps)}"
                  + (f"  Моды: {mods}" if mods else ""),
                  15, (w // 2, h - 30), theme.TEXT_DIM, center=True)


class App:
    def __init__(self, mods_dir=None):
        pygame.init()
        pygame.display.set_caption("HexGuard")
        from ..settings import load_settings
        self.settings = load_settings()
        info = pygame.display.Info()
        w = min(1720, max(1100, info.current_w - 120))
        h = min(1000, max(720, info.current_h - 140))
        self.screen = pygame.display.set_mode((w, h), pygame.RESIZABLE)
        self.clock = pygame.time.Clock()
        if mods_dir is None:
            mods_dir = Path(getattr(sys, "_MEIPASS", Path.cwd())) / "mods"
            if not mods_dir.is_dir():
                mods_dir = Path.cwd() / "mods"
        self.mods_dir = Path(mods_dir)
        self.content = load_content(self.mods_dir)
        self.scene = MenuScene(self)

    @property
    def size(self):
        return self.screen.get_size()

    def reload_content(self):
        self.content = load_content(self.mods_dir)

    def run(self):
        while True:
            dt = self.clock.tick(FPS) / 1000.0
            for ev in pygame.event.get():
                if ev.type == pygame.QUIT:
                    pygame.quit()
                    return
                if ev.type == pygame.VIDEORESIZE:
                    self.screen = pygame.display.set_mode(
                        (max(1024, ev.w), max(680, ev.h)), pygame.RESIZABLE)
                    if hasattr(self.scene, "relayout"):
                        self.scene.relayout()
                    continue
                self.scene.handle_event(ev)
            self.scene.update(min(dt, 0.1))
            self.scene.draw(self.screen)
            pygame.display.flip()


def main(mods_dir=None):
    App(mods_dir).run()
