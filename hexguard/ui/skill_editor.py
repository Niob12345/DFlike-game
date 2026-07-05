"""Редактор навыков в стиле Arknights.

Юнит стоит в центре пустой серой карты. Вы задаёте направление взгляда,
кликами выделяете гексы зоны действия: 1-й клик — зелёный (уровень 1),
2-й клик — тёмно-зелёный (уровень 2, «внутренняя» зона с доп. механиками),
3-й клик — снятие. Эффекты уровня 1 действуют на всю выделенную зону,
эффекты уровня 2 — только на тёмные гексы. Зона хранится для взгляда
на восток и поворачивается вместе с юнитом в бою.
"""
from __future__ import annotations

import pygame

from ..content import customs
from ..core.hexmath import (DIRECTIONS, axial_to_pixel, hex_corners,
                            hex_range, pixel_to_axial, rotate)
from . import theme
from .widgets import Button, Check, Cycler, Stepper, TextField, draw_text

CANVAS_R = 4          # радиус серого поля

STAT_OPTS = ["atk_mult", "def_mult", "aspd_mult"]
STAT_LABELS = {"atk_mult": "атака x", "def_mult": "защита x",
               "aspd_mult": "скор. атаки x"}

DTYPES = ["physical", "arts", "true"]
DTYPE_LABELS = {"physical": "физ.", "arts": "маг.", "true": "чист."}


def _default_zone():
    return {
        "dmg_on": False, "dmg_type": "physical", "dmg_mult": 150,
        "dmg_hits": 1, "dmg_targets": 99,
        "heal_on": False, "heal_mult": 150, "heal_targets": 99,
        "stun_on": False, "stun_sec": 2.0,
        "slow_on": False, "slow_mult": 50, "slow_sec": 2.0,
        "weak_on": False, "weak_mult": 70, "weak_sec": 5.0,
        "ally_on": False, "ally_stat": "atk_mult", "ally_mult": 130,
        "ally_sec": 10.0,
    }


class SkillEditorScene:
    def __init__(self, app, skill_id: str | None, back_scene, on_save=None):
        self.app = app
        self.skill_id = skill_id
        self.back_scene = back_scene
        self.on_save = on_save
        self.facing = 0
        self.cells: dict[tuple, int] = {}     # смещение (взгляд E) -> 1|2
        self.params = {"name": "Новый навык", "sp_cost": 20, "initial_sp": 0,
                       "duration": 0.0, "trigger": "manual",
                       "sp_regen": "time"}
        self.selfbuff = {"on": False, "stat": "atk_mult", "mult": 150,
                         "sec": 10.0, "dp": 0}
        summonable = sorted(app.content.operators)
        self.summon = {"on": False, "unit": summonable[0] if summonable
                       else "", "count": 1, "sec": 20}
        self.zones = [_default_zone(), _default_zone()]
        self.msg = ""
        if skill_id and skill_id in app.content.skills:
            self._load(app.content.skills[skill_id])
        self.relayout()

    # ---------- загрузка/сборка ----------

    def _load(self, sdef):
        self.params = {"name": sdef.name, "sp_cost": sdef.sp_cost,
                       "initial_sp": sdef.initial_sp,
                       "duration": sdef.duration, "trigger": sdef.trigger,
                       "sp_regen": sdef.sp_regen}
        all_tiles, dark_tiles = set(), set()
        for fx in sdef.effects:
            t = fx.get("type", "")
            tiles = {tuple(x) for x in fx.get("tiles", [])}
            zi = None
            if t.startswith("zone_"):
                if dark_tiles or (all_tiles and tiles < all_tiles):
                    zi = 1
                    dark_tiles |= tiles
                else:
                    zi = 0
                    all_tiles |= tiles
            z = self.zones[zi] if zi is not None else None
            if t == "zone_damage" and z:
                z.update(dmg_on=True, dmg_type=fx.get("dtype", "physical"),
                         dmg_mult=int(fx.get("mult", 1.5) * 100),
                         dmg_hits=fx.get("hits", 1),
                         dmg_targets=fx.get("max_targets", 99))
            elif t == "zone_heal" and z:
                z.update(heal_on=True, heal_mult=int(fx.get("mult", 1.5) * 100),
                         heal_targets=fx.get("max_targets", 99))
            elif t == "zone_stun" and z:
                z.update(stun_on=True, stun_sec=fx.get("duration", 2.0))
            elif t == "zone_slow" and z:
                z.update(slow_on=True, slow_mult=int(fx.get("mult", 0.5) * 100),
                         slow_sec=fx.get("duration", 2.0))
            elif t == "zone_debuff" and z:
                z.update(weak_on=True, weak_mult=int(fx.get("amount", 0.7) * 100),
                         weak_sec=fx.get("duration", 5.0))
            elif t == "zone_buff_allies" and z:
                z.update(ally_on=True, ally_stat=fx.get("stat", "atk_mult"),
                         ally_mult=int(fx.get("amount", 1.3) * 100),
                         ally_sec=fx.get("duration", 10.0))
            elif t == "buff_self":
                self.selfbuff.update(on=True, stat=fx.get("stat", "atk_mult"),
                                     mult=int(fx.get("amount", 1.5) * 100),
                                     sec=fx.get("duration",
                                                sdef.duration or 10.0))
            elif t == "gain_dp":
                self.selfbuff["dp"] = fx.get("amount", 0)
            elif t == "summon":
                self.summon.update(on=True, unit=fx.get("unit", ""),
                                   count=fx.get("count", 1),
                                   sec=fx.get("duration", 0))
                all_tiles |= tiles
        for t in all_tiles - dark_tiles:
            self.cells[t] = 1
        for t in dark_tiles:
            self.cells[t] = 2

    def _zone_effects(self, z, tiles) -> list[dict]:
        out = []
        tl = [list(t) for t in sorted(tiles)]
        if not tl:
            return out
        if z["dmg_on"]:
            out.append({"type": "zone_damage", "tiles": tl,
                        "dtype": z["dmg_type"],
                        "mult": z["dmg_mult"] / 100,
                        "hits": int(z["dmg_hits"]),
                        "max_targets": int(z["dmg_targets"])})
        if z["heal_on"]:
            out.append({"type": "zone_heal", "tiles": tl,
                        "mult": z["heal_mult"] / 100,
                        "max_targets": int(z["heal_targets"])})
        if z["stun_on"]:
            out.append({"type": "zone_stun", "tiles": tl,
                        "duration": z["stun_sec"]})
        if z["slow_on"]:
            out.append({"type": "zone_slow", "tiles": tl,
                        "mult": z["slow_mult"] / 100,
                        "duration": z["slow_sec"]})
        if z["weak_on"]:
            out.append({"type": "zone_debuff", "tiles": tl,
                        "stat": "atk_mult", "amount": z["weak_mult"] / 100,
                        "duration": z["weak_sec"]})
        if z["ally_on"]:
            out.append({"type": "zone_buff_allies", "tiles": tl,
                        "stat": z["ally_stat"],
                        "amount": z["ally_mult"] / 100,
                        "duration": z["ally_sec"]})
        return out

    def _build(self) -> dict:
        all_tiles = set(self.cells)
        dark = {t for t, lvl in self.cells.items() if lvl == 2}
        effects = []
        if self.selfbuff["on"]:
            effects.append({"type": "buff_self", "stat": self.selfbuff["stat"],
                            "amount": self.selfbuff["mult"] / 100,
                            "duration": self.selfbuff["sec"]})
        if self.selfbuff["dp"]:
            effects.append({"type": "gain_dp",
                            "amount": int(self.selfbuff["dp"])})
        if self.summon["on"] and self.summon["unit"]:
            fx = {"type": "summon", "unit": self.summon["unit"],
                  "count": int(self.summon["count"]),
                  "duration": self.summon["sec"]}
            if all_tiles:
                fx["tiles"] = [list(t) for t in sorted(all_tiles)]
            effects.append(fx)
        effects += self._zone_effects(self.zones[0], all_tiles)
        effects += self._zone_effects(self.zones[1], dark)
        desc = self._describe(all_tiles, dark)
        return {"name": self.params["name"],
                "description": desc,
                "sp_cost": int(self.params["sp_cost"]),
                "initial_sp": int(self.params["initial_sp"]),
                "duration": self.params["duration"],
                "trigger": self.params["trigger"],
                "sp_regen": self.params["sp_regen"],
                "effects": effects}

    def _describe(self, all_tiles, dark) -> str:
        bits = []
        z1, z2 = self.zones
        if z1["dmg_on"]:
            bits.append(f"урон {z1['dmg_mult']}%x{int(z1['dmg_hits'])}")
        if z1["heal_on"]:
            bits.append(f"лечение {z1['heal_mult']}%")
        if z1["stun_on"]:
            bits.append(f"стан {z1['stun_sec']:g}с")
        if z1["slow_on"]:
            bits.append("замедление")
        if dark and any(z2[k] for k in
                        ("dmg_on", "heal_on", "stun_on", "slow_on",
                         "weak_on", "ally_on")):
            bits.append("усиление во внутренней зоне")
        if self.selfbuff["on"]:
            bits.append(f"бафф себя {self.selfbuff['mult']}%")
        if self.selfbuff["dp"]:
            bits.append(f"+{self.selfbuff['dp']} DP")
        if self.summon["on"] and self.summon["unit"]:
            uname = self.app.content.operators[self.summon["unit"]].name
            bits.append(f"призыв: {uname} x{int(self.summon['count'])}")
        if self.params["duration"] < 0:
            bits.append("длится бесконечно")
        return ("Навык из редактора: " + ", ".join(bits)) if bits \
            else "Навык из редактора."

    def _save(self):
        data = self._build()
        if not data["effects"]:
            self.msg = "Ошибка: ни одного эффекта не включено"
            return
        sid = self.skill_id or customs.slugify(self.params["name"], "sk")
        customs.save_entry(self.app.mods_dir, "skills", sid, data)
        self.app.reload_content()
        self.skill_id = sid
        if self.on_save:
            self.on_save(sid)
        self.msg = f"Сохранено: {sid} (mods/custom/skills.json)"

    def _back(self):
        self.app.scene = self.back_scene
        if hasattr(self.back_scene, "relayout"):
            self.back_scene.relayout()
        if hasattr(self.back_scene, "_rebuild_widgets"):
            self.back_scene._rebuild_widgets()

    # ---------- раскладка ----------

    def relayout(self):
        w, h = self.app.size
        px = int(max(560, w * 0.47))
        self.px_ = px
        pw = w - px - 24
        self.hexsz = min(44.0, (h - 210) / (3 * CANVAS_R + 3),
                         (px - 50) / ((2 * CANVAS_R + 3) * 1.74))
        self.canvas_c = (px // 2,
                         96 + (CANVAS_R * 1.5 + 1.2) * self.hexsz)

        def col(f):
            return px + int(pw * f)

        def cw(f):
            return int(pw * f) - 6

        y = 56
        rh = 27
        self.widgets = [
            TextField((px, y, pw, 24), "Название", self.params, "name"),
            Stepper((px, y + rh, cw(0.5), 24), "Стоимость SP", self.params,
                    "sp_cost", 1, 1, 99),
            Stepper((col(0.5), y + rh, cw(0.5), 24), "Начальный SP",
                    self.params, "initial_sp", 1, 0, 99),
            Stepper((px, y + rh * 2, cw(0.5), 24), "Длит. баффов, с",
                    self.params, "duration", 1, -1, 120,
                    special={-1: "∞ бесконечно"}),
            Cycler((col(0.5), y + rh * 2, cw(0.5), 24), "SP", self.params,
                   "sp_regen", ["time", "attack"],
                   {"time": "1 SP/сек", "attack": "1 SP/атаку"}),
            Cycler((px, y + rh * 3, cw(0.5), 24), "Активация", self.params,
                   "trigger", ["manual", "auto"],
                   {"manual": "вручную", "auto": "автоматически"}),
            Check((col(0.52), y + rh * 3 + 2, 24, 20), "Бафф себе",
                  self.selfbuff, "on"),
            Cycler((px, y + rh * 4, cw(0.34), 24), "", self.selfbuff,
                   "stat", STAT_OPTS, STAT_LABELS),
            Stepper((col(0.35), y + rh * 4, cw(0.23), 24), "%",
                    self.selfbuff, "mult", 10, 10, 500),
            Stepper((col(0.58), y + rh * 4, cw(0.21), 24), "сек",
                    self.selfbuff, "sec", 1, 1, 60),
            Stepper((col(0.79), y + rh * 4, cw(0.21), 24), "+DP",
                    self.selfbuff, "dp", 1, 0, 30),
        ]
        # призыв юнитов в выделенные гексы (или в зону атаки, если пусто)
        ops = sorted(self.app.content.operators)
        op_labels = {oid: self.app.content.operators[oid].name[:16]
                     for oid in ops}
        self.widgets += [
            Check((px, y + rh * 5 + 2, 24, 20), "Саммон",
                  self.summon, "on"),
            Cycler((col(0.18), y + rh * 5, cw(0.34), 24), "", self.summon,
                   "unit", ops, op_labels),
            Stepper((col(0.53), y + rh * 5, cw(0.22), 24), "шт",
                    self.summon, "count", 1, 1, 4),
            Stepper((col(0.76), y + rh * 5, cw(0.24), 24), "сек",
                    self.summon, "sec", 5, 0, 120,
                    special={0: "насовсем"}),
        ]
        zy = y + rh * 6 + 10
        self.zone_offsets = []
        for zi in (0, 1):
            self.zone_offsets.append(zy)
            zy = self._zone_widgets(px, pw, zy + 22, self.zones[zi]) + 10
        by = zy + 2
        self.buttons = [
            Button((px, by, cw(0.34), 36), "Сохранить", self._save,
                   (52, 86, 60), 16),
            Button((col(0.34), by, cw(0.33), 36), "← Назад", self._back,
                   (60, 60, 74), 16),
            Button((col(0.67), by, cw(0.33), 36), "Очистить зону",
                   self.cells.clear, (86, 52, 52), 15),
        ]

    def _zone_widgets(self, px, pw, y, z) -> int:
        rh = 26

        def col(f):
            return px + int(pw * f)

        def cw(f):
            return int(pw * f) - 6

        self.widgets += [
            Check((px, y + 1, 22, 20), "Урон", z, "dmg_on"),
            Cycler((col(0.20), y, cw(0.28), 23), "", z, "dmg_type",
                   DTYPES, DTYPE_LABELS),
            Stepper((col(0.48), y, cw(0.26), 23), "%", z, "dmg_mult",
                    10, 10, 1000),
            Stepper((col(0.74), y, cw(0.26), 23), "удары", z,
                    "dmg_hits", 1, 1, 10),
            Stepper((px, y + rh, cw(0.32), 23), "макс. целей", z,
                    "dmg_targets", 1, 1, 99),
            Check((col(0.36), y + rh + 1, 22, 20), "Лечение", z, "heal_on"),
            Stepper((col(0.60), y + rh, cw(0.40), 23), "% от атаки", z,
                    "heal_mult", 10, 10, 1000),
            Check((px, y + rh * 2 + 1, 22, 20), "Стан", z, "stun_on"),
            Stepper((col(0.16), y + rh * 2, cw(0.22), 23), "сек", z,
                    "stun_sec", 0.5, 0.5, 15),
            Check((col(0.40), y + rh * 2 + 1, 22, 20), "Замедл.", z,
                  "slow_on"),
            Stepper((col(0.58), y + rh * 2, cw(0.20), 23), "%", z,
                    "slow_mult", 10, 10, 90),
            Stepper((col(0.78), y + rh * 2, cw(0.22), 23), "сек", z,
                    "slow_sec", 0.5, 0.5, 15),
            Check((px, y + rh * 3 + 1, 22, 20), "Осл. атаки", z, "weak_on"),
            Stepper((col(0.24), y + rh * 3, cw(0.36), 23), "%", z,
                    "weak_mult", 10, 10, 100),
            Stepper((col(0.62), y + rh * 3, cw(0.38), 23), "сек", z,
                    "weak_sec", 1, 1, 60),
            Check((px, y + rh * 4 + 1, 22, 20), "Бафф союз.", z, "ally_on"),
            Cycler((col(0.20), y + rh * 4, cw(0.30), 23), "", z, "ally_stat",
                   STAT_OPTS, STAT_LABELS),
            Stepper((col(0.52), y + rh * 4, cw(0.24), 23), "%", z,
                    "ally_mult", 10, 100, 300),
            Stepper((col(0.76), y + rh * 4, cw(0.24), 23), "сек", z,
                    "ally_sec", 1, 1, 60),
        ]
        return y + rh * 5

    # ---------- канва ----------

    def _canvas_tile(self, pos):
        t = pixel_to_axial(pos[0] - self.canvas_c[0],
                           pos[1] - self.canvas_c[1], self.hexsz)
        if t == (0, 0):
            return None
        from ..core.hexmath import hex_distance
        if hex_distance((0, 0), t) > CANVAS_R:
            return None
        return t

    def handle_event(self, ev):
        for wgt in self.widgets:
            if wgt.handle(ev):
                return
        for b in self.buttons:
            if b.handle(ev):
                return
        if ev.type == pygame.KEYDOWN and ev.key == pygame.K_ESCAPE:
            self._back()
            return
        if ev.type == pygame.MOUSEBUTTONDOWN and ev.button in (1, 3):
            # клик по стрелкам направления вокруг юнита
            for i, d in enumerate(DIRECTIONS):
                dx, dy = axial_to_pixel(d, self.hexsz)
                px = self.canvas_c[0] + dx * (CANVAS_R + 1.15) / 1.0
                py = self.canvas_c[1] + dy * (CANVAS_R + 1.15) / 1.0
                if (ev.pos[0] - px) ** 2 + (ev.pos[1] - py) ** 2 < 18 ** 2:
                    self.facing = i
                    return
            t = self._canvas_tile(ev.pos)
            if t is None:
                return
            base = rotate(t, -self.facing)     # хранение для взгляда E
            cur = self.cells.get(base, 0)
            if ev.button == 1:
                nxt = (cur + 1) % 3
            else:
                nxt = 0
            if nxt:
                self.cells[base] = nxt
            else:
                self.cells.pop(base, None)

    def update(self, dt):
        pass

    def draw(self, surf):
        w, h = self.app.size
        surf.fill(theme.BG)
        draw_text(surf, "Редактор навыков", 26, (self.px_ // 2, 14),
                  theme.ACCENT, bold=True, center=True)
        self._draw_canvas(surf)
        pygame.draw.line(surf, (50, 54, 66), (self.px_ - 24, 60),
                         (self.px_ - 24, h - 20), 2)
        for zi, zy in enumerate(self.zone_offsets):
            label = ("ЗОНА 1 — вся выделенная область" if zi == 0
                     else "ЗОНА 2 — только тёмные гексы (доп. уровень)")
            color = (120, 220, 130) if zi == 0 else (52, 140, 70)
            draw_text(surf, label, 15, (self.px_, zy), color, bold=True)
        for wgt in self.widgets:
            wgt.draw(surf)
        for b in self.buttons:
            b.draw(surf)
        if self.msg:
            draw_text(surf, self.msg, 15, (self.px_, h - 26), theme.GOOD)

    def _draw_canvas(self, surf):
        cx0, cy0 = self.canvas_c
        sz = self.hexsz
        for t in hex_range((0, 0), CANVAS_R):
            px, py = axial_to_pixel(t, sz)
            px += cx0
            py += cy0
            pts = hex_corners(px, py, sz * 0.95)
            base = rotate(t, -self.facing)
            lvl = self.cells.get(base, 0)
            if t == (0, 0):
                color = (70, 76, 92)
            elif lvl == 1:
                color = (86, 168, 96)
            elif lvl == 2:
                color = (40, 110, 56)
            else:
                color = (58, 61, 70)
            pygame.draw.polygon(surf, color, pts)
            pygame.draw.polygon(surf, (34, 36, 44), pts, 2)
        # юнит и направление взгляда
        dx, dy = axial_to_pixel(DIRECTIONS[self.facing], sz)
        pygame.draw.line(surf, theme.ACCENT, (cx0, cy0),
                         (cx0 + dx * 0.55, cy0 + dy * 0.55), 4)
        pygame.draw.circle(surf, (210, 214, 224), (int(cx0), int(cy0)),
                           int(sz * 0.42))
        pygame.draw.circle(surf, theme.BG, (int(cx0), int(cy0)),
                           int(sz * 0.42), 2)
        # стрелки выбора направления по краям поля
        for i, d in enumerate(DIRECTIONS):
            ax, ay = axial_to_pixel(d, sz)
            px = cx0 + ax * (CANVAS_R + 1.15)
            py = cy0 + ay * (CANVAS_R + 1.15)
            act = i == self.facing
            pygame.draw.circle(surf, theme.ACCENT if act else (60, 64, 78),
                               (int(px), int(py)), 15)
            import math
            ang = math.atan2(ay, ax)
            pygame.draw.line(
                surf, theme.BG if act else theme.TEXT_DIM,
                (px - math.cos(ang) * 7, py - math.sin(ang) * 7),
                (px + math.cos(ang) * 7, py + math.sin(ang) * 7), 3)
        hy = cy0 + (CANVAS_R + 1.75) * sz
        draw_text(surf, "ЛКМ: пусто → зелёный → тёмный → пусто. ПКМ: снять.",
                  14, (cx0, hy), theme.TEXT_DIM, center=True)
        draw_text(surf, "Кружки вокруг поля — направление взгляда юнита.",
                  14, (cx0, hy + 18), theme.TEXT_DIM, center=True)
        n1 = sum(1 for v in self.cells.values() if v == 1)
        n2 = sum(1 for v in self.cells.values() if v == 2)
        draw_text(surf, f"Гексов: {n1 + n2} (тёмных: {n2})", 15,
                  (cx0, 46), theme.TEXT_DIM, center=True)
