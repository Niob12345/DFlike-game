"""Встроенный редактор врагов.

Настраиваются все статы (HP, атака, защита, сопротивление, скорость по
линии, интервал и дальность атаки, тип урона), полёт, цена жизней, награда
DP, особые способности (регенерация, распад при смерти) и участие в
автоволнах (уровень 1-5 + цена в бюджете) — так созданный враг попадает
в волны генератора карт. Всё сохраняется в mods/custom/enemies.json.
"""
from __future__ import annotations

import pygame

from ..content import customs
from . import theme
from .widgets import (Button, Check, Cycler, ListBox, Stepper, TextField,
                      draw_text)

DEFAULT_REC = {
    "name": "Новый враг", "hp": 1200, "atk": 250, "def": 120, "res": 0,
    "speed": 0.5, "attack_interval": 1.5, "attack_range": 0,
    "damage_type": "physical", "life_cost": 1, "reward_dp": 0,
    "tier": 2, "wave_cost": 2,
}


class EnemyEditorScene:
    def __init__(self, app):
        self.app = app
        self.current_id: str | None = None
        self.rec: dict = dict(DEFAULT_REC)
        self.flags = {"flying": False, "regen": False, "split": False,
                      "shield": False, "invisible": False, "aura": False}
        self.extra = {"regen_hps": 20, "split_enemy": "slime",
                      "split_count": 2, "shield_hp": 800,
                      "aura_stat": "atk_mult", "aura_mult": 130,
                      "aura_radius": 2}
        self.msg = ""
        self.widgets = []
        self.buttons = []
        self.listbox: ListBox | None = None
        self.relayout()
        self._refresh_list()

    # ---------- данные ----------

    def _refresh_list(self):
        customs_data = customs.load_entries(self.app.mods_dir, "enemies")
        items = []
        for eid, ed in sorted(self.app.content.enemies.items(),
                              key=lambda kv: kv[1].name):
            mark = " ●" if eid in customs_data else ""
            fly = " ✈" if ed.flying else ""
            items.append((eid, f"{ed.name}{fly}{mark}"))
        self.listbox.set_items(items)

    def _load_enemy(self, eid: str):
        ed = self.app.content.enemies[eid]
        self.current_id = eid
        self.rec = {
            "name": ed.name, "hp": ed.hp, "atk": ed.atk, "def": ed.defense,
            "res": ed.res, "speed": ed.speed,
            "attack_interval": ed.attack_interval,
            "attack_range": ed.attack_range,
            "damage_type": ed.damage_type, "life_cost": ed.life_cost,
            "reward_dp": ed.reward_dp, "tier": ed.tier,
            "wave_cost": ed.wave_cost,
        }
        self.flags = {"flying": ed.flying, "regen": False, "split": False,
                      "shield": False, "invisible": False, "aura": False}
        for ab in ed.abilities:
            if ab.get("type") == "regen":
                self.flags["regen"] = True
                self.extra["regen_hps"] = ab.get("hps", 20)
            elif ab.get("type") == "death_spawn":
                self.flags["split"] = True
                self.extra["split_enemy"] = ab.get("enemy", "slime")
                self.extra["split_count"] = ab.get("count", 2)
            elif ab.get("type") == "shield":
                self.flags["shield"] = True
                self.extra["shield_hp"] = ab.get("hp", 800)
            elif ab.get("type") == "invisible":
                self.flags["invisible"] = True
            elif ab.get("type") == "aura":
                self.flags["aura"] = True
                self.extra["aura_stat"] = ab.get("stat", "atk_mult")
                self.extra["aura_mult"] = int(ab.get("amount", 1.3) * 100)
                self.extra["aura_radius"] = ab.get("radius", 2)
        self._rebuild_widgets()
        self.msg = ""

    def _new_enemy(self):
        self.current_id = None
        self.rec = dict(DEFAULT_REC)
        self.flags = {"flying": False, "regen": False, "split": False}
        self.listbox.selected = None
        self._rebuild_widgets()
        self.msg = "Новый враг: настройте и сохраните"

    def _build_record(self) -> dict:
        rec = dict(self.rec)
        rec["flying"] = bool(self.flags["flying"])
        abilities = []
        if self.flags["regen"]:
            abilities.append({"type": "regen",
                              "hps": int(self.extra["regen_hps"])})
        if self.flags["split"]:
            abilities.append({"type": "death_spawn",
                              "enemy": self.extra["split_enemy"],
                              "count": int(self.extra["split_count"])})
        if self.flags["shield"]:
            abilities.append({"type": "shield",
                              "hp": int(self.extra["shield_hp"])})
        if self.flags["invisible"]:
            abilities.append({"type": "invisible"})
        if self.flags["aura"]:
            abilities.append({"type": "aura",
                              "stat": self.extra["aura_stat"],
                              "amount": self.extra["aura_mult"] / 100,
                              "radius": int(self.extra["aura_radius"])})
        rec["abilities"] = abilities
        rec["description"] = "Создан в редакторе врагов."
        return rec

    def _save(self):
        if not self.rec.get("name", "").strip():
            self.msg = "Ошибка: пустое имя"
            return
        if self.flags["split"] and self.extra["split_enemy"] == \
                (self.current_id or ""):
            self.msg = "Ошибка: враг не может распадаться сам на себя"
            return
        eid = self.current_id or customs.slugify(self.rec["name"], "e")
        customs.save_entry(self.app.mods_dir, "enemies", eid,
                           self._build_record())
        self.app.reload_content()
        self.current_id = eid
        self._refresh_list()
        self.listbox.selected = eid
        self._rebuild_widgets()
        self.msg = f"Сохранено: {eid} (mods/custom/enemies.json)"

    def _delete(self):
        if not self.current_id:
            return
        if customs.delete_entry(self.app.mods_dir, "enemies",
                                self.current_id):
            self.app.reload_content()
            self.msg = "Переопределение удалено"
            if self.current_id not in self.app.content.enemies:
                self._new_enemy()
            else:
                self._load_enemy(self.current_id)
            self._refresh_list()
        else:
            self.msg = "Это базовый враг без изменений"

    def _test(self):
        from .app import BattleScene
        self._save()
        self.app.scene = BattleScene(self.app, "z_polygon", sandbox=True,
                                     back_scene=self)

    # ---------- раскладка ----------

    def relayout(self):
        w, h = self.app.size
        self.list_rect = pygame.Rect(16, 96, 250, h - 170)
        if self.listbox is None:
            self.listbox = ListBox(self.list_rect, self._load_enemy)
        else:
            self.listbox.rect = self.list_rect
        self._rebuild_widgets()

    def _rebuild_widgets(self):
        w, h = self.app.size
        fx = 300
        fw = 440
        y = 96
        rh = 29
        enemy_ids = sorted(self.app.content.enemies)
        enemy_labels = {eid: self.app.content.enemies[eid].name[:18]
                        for eid in enemy_ids}
        self.widgets = [
            TextField((fx, y, fw, 26), "Имя", self.rec, "name"),
            Stepper((fx, y + rh, fw, 26), "HP", self.rec, "hp",
                    50, 50, 999999),
            Stepper((fx, y + rh * 2, fw, 26), "Атака", self.rec, "atk",
                    10, 0, 9999),
            Stepper((fx, y + rh * 3, fw, 26), "Защита", self.rec, "def",
                    10, 0, 9999),
            Stepper((fx, y + rh * 4, fw, 26), "Сопротивление %", self.rec,
                    "res", 5, 0, 95),
            Stepper((fx, y + rh * 5, fw, 26), "Скорость (тайлов/с)",
                    self.rec, "speed", 0.05, 0.05, 3),
            Stepper((fx, y + rh * 6, fw, 26), "Интервал атаки, с", self.rec,
                    "attack_interval", 0.1, 0.3, 10),
            Stepper((fx, y + rh * 7, fw, 26), "Дальность атаки (0 — только блок)",
                    self.rec, "attack_range", 1, 0, 6),
            Cycler((fx, y + rh * 8, fw, 26), "Тип урона", self.rec,
                   "damage_type", ["physical", "arts", "true"],
                   {"physical": "физический", "arts": "магический",
                    "true": "чистый"}),
            Stepper((fx, y + rh * 9, fw, 26), "Отнимает жизней", self.rec,
                    "life_cost", 1, 1, 10),
            Stepper((fx, y + rh * 10, fw, 26), "+DP за убийство", self.rec,
                    "reward_dp", 1, 0, 20),
            Check((fx, y + rh * 11 + 4, fw, 24), "Летающий (не блокируется)",
                  self.flags, "flying"),
            Check((fx, y + rh * 12 + 6, 190, 24), "Регенерация",
                  self.flags, "regen"),
            Stepper((fx + 200, y + rh * 12 + 6, fw - 200, 24), "HP/с",
                    self.extra, "regen_hps", 5, 5, 500),
            Check((fx, y + rh * 13 + 8, 160, 24), "Распад при смерти",
                  self.flags, "split"),
            Cycler((fx + 172, y + rh * 13 + 8, 158, 24), "",
                   self.extra, "split_enemy", enemy_ids, enemy_labels),
            Stepper((fx + 340, y + rh * 13 + 8, fw - 340, 24), "x",
                    self.extra, "split_count", 1, 1, 6),
            Check((fx, y + rh * 14 + 10, 160, 24), "Щит (поглощение)",
                  self.flags, "shield"),
            Stepper((fx + 200, y + rh * 14 + 10, fw - 200, 24), "HP щита",
                    self.extra, "shield_hp", 100, 100, 20000),
            Check((fx, y + rh * 15 + 12, fw, 24),
                  "Невидимость (виден только блокирующему)",
                  self.flags, "invisible"),
            Check((fx, y + rh * 16 + 14, 100, 24), "Аура",
                  self.flags, "aura"),
            Cycler((fx + 104, y + rh * 16 + 14, 150, 24), "",
                   self.extra, "aura_stat",
                   ["atk_mult", "def_mult", "speed_mult"],
                   {"atk_mult": "атака x", "def_mult": "защита x",
                    "speed_mult": "скорость x"}),
            Stepper((fx + 262, y + rh * 16 + 14, 108, 24), "%",
                    self.extra, "aura_mult", 10, 50, 300),
            Stepper((fx + 376, y + rh * 16 + 14, fw - 376, 24), "R",
                    self.extra, "aura_radius", 1, 1, 5),
            Stepper((fx, y + rh * 17 + 18, fw // 2 - 6, 26),
                    "Ур. автоволн (0—нет)", self.rec, "tier", 1, 0, 5),
            Stepper((fx + fw // 2 + 6, y + rh * 17 + 18, fw // 2 - 6, 26),
                    "Цена в волне", self.rec, "wave_cost", 1, 1, 30),
        ]
        by = y + rh * 19 + 20
        bw2 = (fw - 10) // 2
        self.buttons = [
            Button((fx, by, bw2, 38), "Сохранить", self._save, (52, 86, 60)),
            Button((fx + bw2 + 10, by, bw2, 38), "Тест на полигоне",
                   self._test, (86, 74, 46)),
            Button((fx, by + 46, bw2, 34), "Сбросить к базовому",
                   self._delete, (86, 52, 52), 15),
            Button((16, 40, 120, 32), "← Меню", self._back, (60, 60, 74), 15),
            Button((146, 40, 120, 32), "+ Новый", self._new_enemy,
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
        draw_text(surf, "Редактор врагов", 30, (w // 2, 22), theme.BAD,
                  bold=True, center=True)
        draw_text(surf, "Враги (● — изменён, ✈ — летает):", 15, (16, 76),
                  theme.TEXT_DIM)
        self.listbox.draw(surf)
        for wgt in self.widgets:
            wgt.draw(surf)
        for b in self.buttons:
            b.draw(surf)
        self._draw_summary(surf)
        if self.msg:
            draw_text(surf, self.msg, 16, (300, h - 36),
                      theme.BAD if self.msg.startswith("Ошибка") else theme.GOOD)

    def _draw_summary(self, surf):
        """Сводка: как враг поведёт себя в бою и в автоволнах."""
        w, h = self.app.size
        x = w - 330
        y = 100
        draw_text(surf, "Сводка:", 16, (x, y), theme.TEXT_DIM)
        y += 26
        r = self.rec
        dps = r["atk"] / max(0.3, r["attack_interval"])
        rows = [
            f"DPS ≈ {dps:.0f} ({r['damage_type']})",
            ("Бьёт с дистанции " + str(r["attack_range"])
             if r["attack_range"] else "Бьёт только блокирующего"),
            f"Пройдёт 10 тайлов за {10 / max(0.05, r['speed']):.0f} с",
            "Летает над стенами" if self.flags["flying"]
            else "Идёт по дорогам",
        ]
        if self.flags["regen"]:
            rows.append(f"Регенерация {int(self.extra['regen_hps'])} HP/с")
        if self.flags["split"]:
            name = self.app.content.enemies.get(self.extra["split_enemy"])
            rows.append(f"При смерти: {name.name if name else '?'} "
                        f"x{int(self.extra['split_count'])}")
        if self.flags["shield"]:
            rows.append(f"Щит на {int(self.extra['shield_hp'])} урона")
        if self.flags["invisible"]:
            rows.append("Невидим, пока не заблокирован")
        if self.flags["aura"]:
            rows.append(f"Аура R{int(self.extra['aura_radius'])}: "
                        f"{self.extra['aura_stat']} "
                        f"{int(self.extra['aura_mult'])}%")
        if r["tier"]:
            rows.append(f"В автоволнах: уровень {int(r['tier'])}, "
                        f"цена {int(r['wave_cost'])}")
        else:
            rows.append("В автоволны не попадает")
        for row in rows:
            draw_text(surf, row, 15, (x, y))
            y += 22
        y += 10
        for line in ("Проверить в бою: «Тест на",
                     "полигоне» — там есть кнопка",
                     "спавна этого врага."):
            draw_text(surf, line, 13, (x, y), theme.TEXT_DIM)
            y += 17
