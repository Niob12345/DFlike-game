"""Встроенный редактор юнитов игрока.

Редактировать можно и базовых операторов (создаётся переопределение),
и собственных. Всё сохраняется в мод mods/custom/ и сразу подхватывается.
"""
from __future__ import annotations

import pygame

from ..content import customs
from ..core.hexmath import axial_to_pixel, hex_corners
from . import theme
from .widgets import (Button, Check, Cycler, ListBox, Stepper, TextField,
                      draw_text)

CLASSES = ["vanguard", "guard", "defender", "sniper",
           "caster", "medic", "supporter", "specialist"]
CLASS_LABELS = {
    "vanguard": "авангард", "guard": "страж", "defender": "защитник",
    "sniper": "снайпер", "caster": "маг", "medic": "медик",
    "supporter": "саппорт", "specialist": "специалист",
}

RANGE_TEMPLATES: dict[str, list] = {
    "blade": [[0, 0], [1, 0]],
    "arc": [[0, 0], [1, 0], [1, -1], [0, 1]],
    "spear": [[0, 0], [1, 0], [2, 0]],
    "cone2": [[1, 0], [1, -1], [0, 1],
              [2, -2], [2, -1], [2, 0], [1, 1], [0, 2]],
    "cone3": [[1, 0], [1, -1], [0, 1],
              [2, -2], [2, -1], [2, 0], [1, 1], [0, 2],
              [3, -2], [3, -1], [3, 0], [2, 1], [1, 2]],
    "rad2": "radius:2",
    "rad3": "radius:3",
}
RANGE_LABELS = {
    "blade": "клинок (1 вперёд)", "arc": "дуга (3 гекса)",
    "spear": "копьё (2 вперёд)", "cone2": "конус 2", "cone3": "конус 3",
    "rad2": "радиус 2", "rad3": "радиус 3", "custom": "особый",
}

DEFAULT_REC = {
    "name": "Новый юнит", "class": "guard", "position": "melee",
    "damage_type": "physical", "cost": 12, "block": 1,
    "hp": 2000, "atk": 400, "def": 250, "res": 0,
    "attack_interval": 1.2, "redeploy_time": 40, "skill": "",
}


class UnitEditorScene:
    def __init__(self, app):
        self.app = app
        self.current_id: str | None = None
        self.rec: dict = dict(DEFAULT_REC)
        self.traits: dict = {}
        self.range_choice = {"tpl": "blade"}
        self.msg = ""
        self.widgets = []
        self.buttons = []
        self.listbox: ListBox | None = None
        self.relayout()
        self._refresh_list()

    # ---------- данные ----------

    def _refresh_list(self):
        customs_data = customs.load_entries(self.app.mods_dir, "operators")
        items = []
        for oid, od in sorted(self.app.content.operators.items(),
                              key=lambda kv: kv[1].name):
            mark = " ●" if oid in customs_data else ""
            items.append((oid, f"{od.name}{mark}"))
        self.listbox.set_items(items)

    def _load_unit(self, oid: str):
        od = self.app.content.operators[oid]
        self.current_id = oid
        self.rec = {
            "name": od.name, "class": od.cls, "position": od.position,
            "damage_type": od.damage_type, "cost": od.cost, "block": od.block,
            "hp": od.hp, "atk": od.atk, "def": od.defense, "res": od.res,
            "attack_interval": od.attack_interval,
            "redeploy_time": od.redeploy_time, "skill": od.skill or "",
            "summon_only": od.summon_only,
        }
        self.traits = {
            "dp_on_kill": bool(od.traits.get("dp_on_kill")),
            "heal_ally": bool(od.traits.get("heal_ally")),
            "anti_air_priority": bool(od.traits.get("anti_air_priority")),
            "slow_on_hit": bool(od.traits.get("slow_on_hit")),
        }
        cur = [list(t) for t in od.range]
        self.range_choice["tpl"] = "custom"
        self._custom_range = cur
        for key, tpl in RANGE_TEMPLATES.items():
            if isinstance(tpl, list) and \
                    sorted(map(tuple, tpl)) == sorted(map(tuple, cur)):
                self.range_choice["tpl"] = key
                break
        else:
            from ..core.hexmath import hex_range
            for rad, key in ((2, "rad2"), (3, "rad3")):
                if sorted(map(tuple, cur)) == sorted(hex_range((0, 0), rad)):
                    self.range_choice["tpl"] = key
                    break
        self._rebuild_widgets()
        self.msg = ""

    def _new_unit(self):
        self.current_id = None
        self.rec = dict(DEFAULT_REC)
        self.traits = {}
        self.range_choice = {"tpl": "blade"}
        self.listbox.selected = None
        self._rebuild_widgets()
        self.msg = "Новый юнит: настройте и сохраните"

    def _build_record(self) -> dict:
        rec = dict(self.rec)
        rec["rarity"] = 4
        traits = {}
        if self.traits.get("dp_on_kill"):
            traits["dp_on_kill"] = 1
        if self.traits.get("heal_ally"):
            traits["heal_ally"] = True
        if self.traits.get("anti_air_priority"):
            traits["anti_air_priority"] = True
        if self.traits.get("slow_on_hit"):
            traits["slow_on_hit"] = {"mult": 0.6, "duration": 1.2}
        rec["traits"] = traits
        tpl = self.range_choice["tpl"]
        if tpl == "custom":
            rec["range"] = getattr(self, "_custom_range", [[0, 0], [1, 0]])
        else:
            t = RANGE_TEMPLATES[tpl]
            if isinstance(t, str):
                rec["range_radius"] = int(t.split(":")[1])
            else:
                rec["range"] = t
        if not rec.get("skill"):
            rec.pop("skill", None)
        rec["description"] = "Создан в редакторе юнитов."
        return rec

    def _save(self):
        if not self.rec.get("name", "").strip():
            self.msg = "Ошибка: пустое имя"
            return
        oid = self.current_id or customs.slugify(self.rec["name"], "u")
        customs.save_entry(self.app.mods_dir, "operators", oid,
                           self._build_record())
        self.app.reload_content()
        self.current_id = oid
        self._refresh_list()
        self.listbox.selected = oid
        self.msg = f"Сохранено: {oid} (mods/custom/operators.json)"

    def _delete(self):
        if not self.current_id:
            return
        if customs.delete_entry(self.app.mods_dir, "operators",
                                self.current_id):
            self.app.reload_content()
            self.msg = "Переопределение удалено"
            if self.current_id not in self.app.content.operators:
                self._new_unit()
            else:
                self._load_unit(self.current_id)
            self._refresh_list()
        else:
            self.msg = "Это базовый юнит без изменений"

    def _test(self):
        from .app import BattleScene
        self._save()
        self.app.scene = BattleScene(self.app, "z_polygon", sandbox=True,
                                     back_scene=self)

    def _edit_skill(self):
        from .skill_editor import SkillEditorScene
        sid = self.rec.get("skill") or None

        def on_save(new_sid):
            self.rec["skill"] = new_sid
        self.app.scene = SkillEditorScene(self.app, sid, self, on_save)

    # ---------- раскладка ----------

    def relayout(self):
        w, h = self.app.size
        lx = 16
        self.list_rect = pygame.Rect(lx, 96, 250, h - 170)
        if self.listbox is None:
            self.listbox = ListBox(self.list_rect, self._load_unit)
        else:
            self.listbox.rect = self.list_rect
        self._rebuild_widgets()

    def _rebuild_widgets(self):
        w, h = self.app.size
        fx = 300
        fw = 430
        y = 100
        rh = 30
        skills = [""] + sorted(self.app.content.skills)
        skill_labels = {"": "— нет —"}
        for sid in self.app.content.skills:
            skill_labels[sid] = self.app.content.skills[sid].name[:18]
        self.widgets = [
            TextField((fx, y, fw, 26), "Имя", self.rec, "name"),
            Cycler((fx, y + rh, fw, 26), "Класс", self.rec, "class",
                   CLASSES, CLASS_LABELS),
            Cycler((fx, y + rh * 2, fw, 26), "Позиция", self.rec, "position",
                   ["melee", "ranged"],
                   {"melee": "ближний (дорога)", "ranged": "дальний (высота)"}),
            Cycler((fx, y + rh * 3, fw, 26), "Тип урона", self.rec,
                   "damage_type", ["physical", "arts", "true"],
                   {"physical": "физический", "arts": "магический",
                    "true": "чистый"}),
            Stepper((fx, y + rh * 4, fw, 26), "Цена (DP)", self.rec, "cost",
                    1, 1, 99),
            Stepper((fx, y + rh * 5, fw, 26), "HP", self.rec, "hp",
                    50, 50, 99999),
            Stepper((fx, y + rh * 6, fw, 26), "Атака", self.rec, "atk",
                    10, 0, 9999),
            Stepper((fx, y + rh * 7, fw, 26), "Защита", self.rec, "def",
                    10, 0, 9999),
            Stepper((fx, y + rh * 8, fw, 26), "Сопротивление %", self.rec,
                    "res", 5, 0, 95),
            Stepper((fx, y + rh * 9, fw, 26), "Блок", self.rec, "block",
                    1, 0, 9),
            Stepper((fx, y + rh * 10, fw, 26), "Интервал атаки, с (АСПД)",
                    self.rec, "attack_interval", 0.05, 0.2, 10),
            Stepper((fx, y + rh * 11, fw, 26), "Переразвёртывание, с",
                    self.rec, "redeploy_time", 5, 5, 200),
            Cycler((fx, y + rh * 12, fw, 26), "Зона атаки",
                   self.range_choice, "tpl",
                   list(RANGE_TEMPLATES) + ["custom"], RANGE_LABELS),
            Cycler((fx, y + rh * 13, fw, 26), "Навык", self.rec, "skill",
                   skills, skill_labels),
            Check((fx, y + rh * 14 + 6, fw, 24), "+1 DP за убийство",
                  self.traits, "dp_on_kill"),
            Check((fx, y + rh * 15 + 6, fw, 24),
                  "Атаки лечат союзников (медик)", self.traits, "heal_ally"),
            Check((fx, y + rh * 16 + 6, fw, 24), "Приоритет по воздуху",
                  self.traits, "anti_air_priority"),
            Check((fx, y + rh * 17 + 6, fw, 24), "Замедление при попадании",
                  self.traits, "slow_on_hit"),
            Check((fx, y + rh * 18 + 6, fw, 24),
                  "Только для призыва (не в отряде)", self.rec, "summon_only"),
        ]
        by = y + rh * 19 + 16
        bw2 = (fw - 10) // 2
        self.buttons = [
            Button((fx, by, bw2, 38), "Сохранить", self._save, (52, 86, 60)),
            Button((fx + bw2 + 10, by, bw2, 38), "Тест на полигоне",
                   self._test, (86, 74, 46)),
            Button((fx, by + 46, bw2, 34), "Редактор навыка",
                   self._edit_skill, (54, 60, 76)),
            Button((fx + bw2 + 10, by + 46, bw2, 34), "Сбросить к базовому",
                   self._delete, (86, 52, 52), 15),
            Button((16, 40, 120, 32), "← Меню", self._back, (60, 60, 74), 15),
            Button((146, 40, 120, 32), "+ Новый", self._new_unit,
                   (52, 76, 60), 15),
        ]

    def _back(self):
        from .app import MenuScene
        self.app.scene = MenuScene(self.app)

    # ---------- цикл ----------

    def handle_event(self, ev):
        for wgt in self.widgets:
            if wgt.handle(ev):
                return
        for b in self.buttons:
            if b.handle(ev):
                return
        self.listbox.handle(ev)
        if ev.type == pygame.KEYDOWN and ev.key == pygame.K_ESCAPE:
            self._back()

    def update(self, dt):
        pass

    def draw(self, surf):
        w, h = self.app.size
        surf.fill(theme.BG)
        draw_text(surf, "Редактор юнитов", 30, (w // 2, 22), theme.ACCENT,
                  bold=True, center=True)
        draw_text(surf, "Юниты (● — изменён):", 15, (16, 76), theme.TEXT_DIM)
        self.listbox.draw(surf)
        for wgt in self.widgets:
            wgt.draw(surf)
        for b in self.buttons:
            b.draw(surf)
        self._draw_preview(surf)
        if self.msg:
            draw_text(surf, self.msg, 16, (300, h - 36), theme.GOOD)

    def _draw_preview(self, surf):
        """Предпросмотр зоны атаки (взгляд на восток)."""
        w, h = self.app.size
        cx, cy = w - 240, 240
        size = 22
        draw_text(surf, "Зона атаки (взгляд →):", 15, (cx - 120, 96),
                  theme.TEXT_DIM)
        tpl = self.range_choice["tpl"]
        if tpl == "custom":
            tiles = getattr(self, "_custom_range", [[0, 0]])
        else:
            t = RANGE_TEMPLATES[tpl]
            if isinstance(t, str):
                from ..core.hexmath import hex_range
                tiles = hex_range((0, 0), int(t.split(":")[1]))
            else:
                tiles = t
        tset = {tuple(t) for t in tiles}
        from ..core.hexmath import hex_range as hr
        for t in hr((0, 0), 3):
            px, py = axial_to_pixel(t, size)
            px += cx
            py += cy
            pts = hex_corners(px, py, size * 0.94)
            if t == (0, 0):
                color = theme.CLASS_COLORS.get(self.rec["class"],
                                               (200, 200, 200))
            elif t in tset:
                color = (86, 150, 96)
            else:
                color = (40, 43, 52)
            pygame.draw.polygon(surf, color, pts)
            pygame.draw.polygon(surf, (28, 30, 36), pts, 2)
        cstats = (f"DPS ≈ {self.rec['atk'] / max(0.2, self.rec['attack_interval']):.0f}"
                  f"  ({self.rec['damage_type']})")
        draw_text(surf, cstats, 15, (cx - 120, 388), theme.TEXT_DIM)
