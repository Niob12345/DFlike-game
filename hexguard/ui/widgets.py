"""Минимальный набор виджетов для редакторов: кнопки, степперы,
циклические селекторы, текстовые поля, чекбоксы, списки."""
from __future__ import annotations

import pygame

from . import theme
from .theme import font


def draw_text(surf, text, size, pos, color=theme.TEXT, bold=False,
              center=False, right=False):
    img = font(size, bold).render(str(text), True, color)
    r = img.get_rect()
    if center:
        r.center = pos
    elif right:
        r.topright = pos
    else:
        r.topleft = pos
    surf.blit(img, r)
    return r


class Widget:
    def draw(self, surf):
        pass

    def handle(self, ev) -> bool:
        return False


class Button(Widget):
    def __init__(self, rect, label, cb, color=theme.PANEL_LIGHT, size=17,
                 text_color=theme.TEXT):
        self.rect = pygame.Rect(rect)
        self.label = label
        self.cb = cb
        self.color = color
        self.size = size
        self.text_color = text_color

    def draw(self, surf):
        hover = self.rect.collidepoint(pygame.mouse.get_pos())
        c = tuple(min(255, x + (18 if hover else 0)) for x in self.color)
        pygame.draw.rect(surf, c, self.rect, border_radius=7)
        draw_text(surf, self.label, self.size, self.rect.center,
                  self.text_color, center=True)

    def handle(self, ev):
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 1 \
                and self.rect.collidepoint(ev.pos):
            self.cb()
            return True
        return False


class Stepper(Widget):
    """label  [-] значение [+]. ЛКМ шаг, Shift — x10, ПКМ по значению — ввод."""

    def __init__(self, rect, label, obj, key, step=1, mn=0, mx=9999,
                 fmt="{:g}", scale=1.0, special=None):
        self.rect = pygame.Rect(rect)
        self.label = label
        self.obj = obj
        self.key = key
        self.step = step
        self.mn = mn
        self.mx = mx
        self.fmt = fmt
        self.scale = scale          # отображение = значение * scale
        self.special = special or {}   # особые подписи: {-1: "∞"}
        h = self.rect.h
        vw = max(40, min(74, self.rect.w - 2 * h - 36))
        self.minus = pygame.Rect(self.rect.right - 2 * h - vw, self.rect.y, h, h)
        self.plus = pygame.Rect(self.rect.right - h, self.rect.y, h, h)

    @property
    def value(self):
        return self.obj.get(self.key, 0)

    def _set(self, v):
        v = max(self.mn, min(self.mx, v))
        self.obj[self.key] = round(v, 3) if isinstance(v, float) else v

    def draw(self, surf):
        draw_text(surf, self.label, 15, (self.rect.x, self.rect.y + 3),
                  theme.TEXT_DIM)
        for r, s in ((self.minus, "–"), (self.plus, "+")):
            hover = r.collidepoint(pygame.mouse.get_pos())
            pygame.draw.rect(surf, theme.PANEL_LIGHT if not hover
                             else (66, 74, 90), r, border_radius=5)
            draw_text(surf, s, 18, r.center, center=True)
        mid = pygame.Rect(self.minus.right + 2, self.rect.y,
                          self.plus.x - self.minus.right - 4, self.rect.h)
        pygame.draw.rect(surf, (28, 30, 38), mid, border_radius=5)
        if self.value in self.special:
            text = self.special[self.value]
        else:
            text = self.fmt.format(self.value * self.scale)
        draw_text(surf, text, 15, mid.center, center=True)

    def handle(self, ev):
        if ev.type != pygame.MOUSEBUTTONDOWN:
            return False
        mult = 10 if pygame.key.get_mods() & pygame.KMOD_SHIFT else 1
        if ev.button in (1, 4, 5):
            if self.minus.collidepoint(ev.pos) or (
                    ev.button == 5 and self.rect.collidepoint(ev.pos)):
                self._set(self.value - self.step * mult)
                return True
            if self.plus.collidepoint(ev.pos) or (
                    ev.button == 4 and self.rect.collidepoint(ev.pos)):
                self._set(self.value + self.step * mult)
                return True
        return False


class Cycler(Widget):
    """label  [значение ▸] — ЛКМ вперёд, ПКМ назад."""

    def __init__(self, rect, label, obj, key, options, labels=None):
        self.rect = pygame.Rect(rect)
        self.label = label
        self.obj = obj
        self.key = key
        self.options = options
        self.labels = labels or {o: str(o) for o in options}
        bw = min(158, self.rect.w)
        self.box = pygame.Rect(self.rect.right - bw, self.rect.y,
                               bw, self.rect.h)

    def draw(self, surf):
        draw_text(surf, self.label, 15, (self.rect.x, self.rect.y + 3),
                  theme.TEXT_DIM)
        hover = self.box.collidepoint(pygame.mouse.get_pos())
        pygame.draw.rect(surf, theme.PANEL_LIGHT if not hover
                         else (66, 74, 90), self.box, border_radius=5)
        cur = self.obj.get(self.key, self.options[0])
        draw_text(surf, self.labels.get(cur, str(cur)), 14,
                  self.box.center, center=True)

    def handle(self, ev):
        if ev.type == pygame.MOUSEBUTTONDOWN and \
                self.box.collidepoint(ev.pos) and ev.button in (1, 3):
            cur = self.obj.get(self.key, self.options[0])
            i = self.options.index(cur) if cur in self.options else 0
            i = (i + (1 if ev.button == 1 else -1)) % len(self.options)
            self.obj[self.key] = self.options[i]
            return True
        return False


class TextField(Widget):
    def __init__(self, rect, label, obj, key, max_len=24):
        self.rect = pygame.Rect(rect)
        self.label = label
        self.obj = obj
        self.key = key
        self.max_len = max_len
        self.focus = False
        bw = min(220, max(120, self.rect.w - 90))
        self.box = pygame.Rect(self.rect.right - bw, self.rect.y,
                               bw, self.rect.h)

    def draw(self, surf):
        draw_text(surf, self.label, 15, (self.rect.x, self.rect.y + 3),
                  theme.TEXT_DIM)
        pygame.draw.rect(surf, (28, 30, 38), self.box, border_radius=5)
        if self.focus:
            pygame.draw.rect(surf, theme.ACCENT, self.box, 2, border_radius=5)
        txt = self.obj.get(self.key, "") + ("|" if self.focus else "")
        draw_text(surf, txt, 15, (self.box.x + 8, self.box.y + 4))

    def handle(self, ev):
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 1:
            was = self.focus
            self.focus = self.box.collidepoint(ev.pos)
            if self.focus and not was:
                pygame.key.start_text_input()
            return self.focus
        if not self.focus:
            return False
        if ev.type == pygame.TEXTINPUT:
            cur = self.obj.get(self.key, "")
            if len(cur) < self.max_len:
                self.obj[self.key] = cur + ev.text
            return True
        if ev.type == pygame.KEYDOWN:
            if ev.key == pygame.K_BACKSPACE:
                self.obj[self.key] = self.obj.get(self.key, "")[:-1]
                return True
            if ev.key in (pygame.K_RETURN, pygame.K_ESCAPE):
                self.focus = False
                return True
        return False


class Check(Widget):
    def __init__(self, rect, label, obj, key):
        self.rect = pygame.Rect(rect)
        self.label = label
        self.obj = obj
        self.key = key
        self.box = pygame.Rect(self.rect.x, self.rect.y + 2,
                               self.rect.h - 4, self.rect.h - 4)

    def draw(self, surf):
        pygame.draw.rect(surf, (28, 30, 38), self.box, border_radius=4)
        if self.obj.get(self.key):
            pygame.draw.rect(surf, theme.GOOD, self.box.inflate(-8, -8),
                             border_radius=3)
        draw_text(surf, self.label, 15,
                  (self.box.right + 8, self.rect.y + 3))

    def handle(self, ev):
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button == 1 \
                and self.rect.collidepoint(ev.pos):
            self.obj[self.key] = not self.obj.get(self.key)
            return True
        return False


class ListBox(Widget):
    """Прокручиваемый список (id, label); on_select(id)."""

    def __init__(self, rect, on_select, row_h=30):
        self.rect = pygame.Rect(rect)
        self.items: list[tuple[str, str]] = []
        self.on_select = on_select
        self.selected: str | None = None
        self.scroll = 0
        self.row_h = row_h

    def set_items(self, items):
        self.items = list(items)
        max_scroll = max(0, len(self.items) - self.rect.h // self.row_h)
        self.scroll = min(self.scroll, max_scroll)

    def draw(self, surf):
        pygame.draw.rect(surf, (28, 30, 38), self.rect, border_radius=8)
        visible = self.rect.h // self.row_h
        for i, (iid, label) in enumerate(
                self.items[self.scroll:self.scroll + visible]):
            r = pygame.Rect(self.rect.x + 4,
                            self.rect.y + 4 + i * self.row_h,
                            self.rect.w - 8, self.row_h - 4)
            if iid == self.selected:
                pygame.draw.rect(surf, (60, 66, 84), r, border_radius=5)
            elif r.collidepoint(pygame.mouse.get_pos()):
                pygame.draw.rect(surf, (44, 48, 60), r, border_radius=5)
            draw_text(surf, label, 15, (r.x + 8, r.y + 5))

    def handle(self, ev):
        if ev.type != pygame.MOUSEBUTTONDOWN or \
                not self.rect.collidepoint(ev.pos):
            return False
        if ev.button == 4:
            self.scroll = max(0, self.scroll - 1)
            return True
        if ev.button == 5:
            visible = self.rect.h // self.row_h
            self.scroll = min(max(0, len(self.items) - visible),
                              self.scroll + 1)
            return True
        if ev.button == 1:
            i = self.scroll + (ev.pos[1] - self.rect.y - 4) // self.row_h
            if 0 <= i < len(self.items):
                self.selected = self.items[i][0]
                self.on_select(self.selected)
                return True
        return False
