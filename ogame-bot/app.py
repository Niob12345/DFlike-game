#!/usr/bin/env python3
"""Десктопное приложение OGame-бота (Tkinter).

Поля логина/пароля и выбор сервера (RU/DE/EN), профили аккаунтов, старт/стоп,
живой лог. Движок — тот же, что и в CLI. Собирается в один exe без установки
Python у пользователя (см. tools/build_and_package.py / CI).
"""
from __future__ import annotations

import json
import logging
import os
import queue
import sys
import threading
import tkinter as tk
from tkinter import messagebox, ttk

from ogame_bot.config import BotConfig
from ogame_bot.logger import get_logger

APP_TITLE = "OGame Bot — десктоп"
LANGS = {"Русский": "ru", "Deutsch": "de", "English": "en"}


# Если Chromium вшит в exe — указать Playwright путь к нему (без докачки).
if getattr(sys, "frozen", False):
    _bundled = os.path.join(getattr(sys, "_MEIPASS", ""), "pw-browsers")
    if os.path.isdir(_bundled):
        os.environ.setdefault("PLAYWRIGHT_BROWSERS_PATH", _bundled)


def base_dir() -> str:
    if getattr(sys, "frozen", False):
        return os.path.dirname(sys.executable)
    return os.path.dirname(os.path.abspath(__file__))


def app_data_dir() -> str:
    """ASCII-безопасная папка данных приложения.

    Профиль браузера НЕЛЬЗЯ держать рядом с exe: путь может содержать кириллицу
    и пробелы (напр. D:\\Бот Ogame\\...), из-за чего Chromium падает сразу после
    старта. Поэтому храним данные в %LOCALAPPDATA%\\OGameBot (обычно ASCII).
    """
    root = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~")
    d = os.path.join(root, "OGameBot")
    try:
        os.makedirs(d, exist_ok=True)
    except Exception:
        d = base_dir()
    return d


def browser_profile_dir() -> str:
    d = os.path.join(app_data_dir(), "profile")
    os.makedirs(d, exist_ok=True)
    return d


PROFILES_PATH = os.path.join(app_data_dir(), "profiles.json")


# --- Логирование в очередь для GUI ------------------------------------------
class QueueLogHandler(logging.Handler):
    def __init__(self, q: "queue.Queue[str]"):
        super().__init__()
        self.q = q
        self.setFormatter(logging.Formatter("%(asctime)s [%(levelname)s] %(message)s", "%H:%M:%S"))

    def emit(self, record):
        try:
            self.q.put_nowait(self.format(record))
        except Exception:
            pass


class App:
    def __init__(self, root: tk.Tk):
        self.root = root
        root.title(APP_TITLE)
        root.geometry("820x640")
        self.log_q: "queue.Queue[str]" = queue.Queue()
        self.stop_event: threading.Event | None = None
        self.worker: threading.Thread | None = None

        self._build_ui()
        self._attach_logger()
        self.profiles = self._load_profiles()
        self._refresh_profile_combo()
        self.root.after(150, self._drain_log)
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)

    # --- UI ----------------------------------------------------------------
    def _build_ui(self):
        pad = dict(padx=6, pady=4)
        top = ttk.LabelFrame(self.root, text="Профиль аккаунта")
        top.pack(fill="x", **pad)
        self.cmb_profile = ttk.Combobox(top, state="readonly", width=28)
        self.cmb_profile.grid(row=0, column=0, **pad)
        self.cmb_profile.bind("<<ComboboxSelected>>", lambda e: self._apply_profile())
        ttk.Button(top, text="Сохранить", command=self._save_profile).grid(row=0, column=1, **pad)
        ttk.Button(top, text="Удалить", command=self._delete_profile).grid(row=0, column=2, **pad)

        acc = ttk.LabelFrame(self.root, text="Сервер и вход")
        acc.pack(fill="x", **pad)
        ttk.Label(acc, text="Язык сервера").grid(row=0, column=0, sticky="w", **pad)
        self.cmb_lang = ttk.Combobox(acc, state="readonly", values=list(LANGS), width=14)
        self.cmb_lang.set("Русский")
        self.cmb_lang.grid(row=0, column=1, sticky="w", **pad)
        self.cmb_lang.bind("<<ComboboxSelected>>", lambda e: self._hint_url())

        ttk.Label(acc, text="Адрес сервера").grid(row=1, column=0, sticky="w", **pad)
        self.ent_url = ttk.Entry(acc, width=48)
        self.ent_url.insert(0, "https://s255-ru.ogame.gameforge.com")
        self.ent_url.grid(row=1, column=1, columnspan=2, sticky="we", **pad)

        ttk.Label(acc, text="Логин (email)").grid(row=2, column=0, sticky="w", **pad)
        self.ent_login = ttk.Entry(acc, width=32)
        self.ent_login.grid(row=2, column=1, sticky="w", **pad)

        ttk.Label(acc, text="Пароль").grid(row=3, column=0, sticky="w", **pad)
        self.ent_pass = ttk.Entry(acc, width=32, show="•")
        self.ent_pass.grid(row=3, column=1, sticky="w", **pad)
        self.var_remember = tk.BooleanVar(value=False)
        ttk.Checkbutton(acc, text="Запомнить пароль (в открытом виде!)",
                        variable=self.var_remember).grid(row=3, column=2, sticky="w", **pad)

        opt = ttk.LabelFrame(self.root, text="Настройки игры / анти-бан")
        opt.pack(fill="x", **pad)
        self.var_show = tk.BooleanVar(value=True)
        ttk.Checkbutton(opt, text="Показывать браузер (для входа/капчи)",
                        variable=self.var_show).grid(row=0, column=0, sticky="w", **pad)
        self.var_sched = tk.BooleanVar(value=True)
        ttk.Checkbutton(opt, text="Планировщик активности (день/ночь)",
                        variable=self.var_sched).grid(row=0, column=1, sticky="w", **pad)
        self.var_adapt = tk.BooleanVar(value=True)
        ttk.Checkbutton(opt, text="Заходить к накоплению ресурсов (адаптивно)",
                        variable=self.var_adapt).grid(row=1, column=0, sticky="w", **pad)
        ttk.Label(opt, text="Активность, часы").grid(row=1, column=1, sticky="w", **pad)
        fr = ttk.Frame(opt); fr.grid(row=1, column=2, sticky="w")
        self.sp_start = tk.Spinbox(fr, from_=0, to=23, width=4); self.sp_start.delete(0, "end"); self.sp_start.insert(0, "8")
        self.sp_end = tk.Spinbox(fr, from_=1, to=24, width=4); self.sp_end.delete(0, "end"); self.sp_end.insert(0, "24")
        self.sp_start.pack(side="left"); ttk.Label(fr, text="–").pack(side="left"); self.sp_end.pack(side="left")
        ttk.Label(opt, text="Целевых колоний").grid(row=2, column=0, sticky="w", **pad)
        self.sp_col = tk.Spinbox(opt, from_=0, to=15, width=5); self.sp_col.delete(0, "end"); self.sp_col.insert(0, "8")
        self.sp_col.grid(row=2, column=1, sticky="w", **pad)
        self.var_early = tk.BooleanVar(value=False)
        ttk.Checkbutton(opt, text="Раннее развитие (короткий кулдаун ~20 сек)",
                        variable=self.var_early).grid(row=2, column=2, sticky="w", **pad)

        btns = ttk.Frame(self.root); btns.pack(fill="x", **pad)
        self.btn_start = ttk.Button(btns, text="▶ Старт", command=self._start)
        self.btn_start.pack(side="left", padx=6)
        self.btn_stop = ttk.Button(btns, text="■ Стоп", command=self._stop, state="disabled")
        self.btn_stop.pack(side="left", padx=6)
        ttk.Button(btns, text="Симуляция (демо)", command=self._simulate).pack(side="left", padx=6)
        self.lbl_status = ttk.Label(btns, text="Остановлен")
        self.lbl_status.pack(side="right", padx=8)

        logf = ttk.LabelFrame(self.root, text="Журнал")
        logf.pack(fill="both", expand=True, **pad)
        self.txt = tk.Text(logf, height=16, bg="#0b1622", fg="#c8d6e5",
                           insertbackground="#c8d6e5", wrap="word")
        self.txt.pack(side="left", fill="both", expand=True)
        sb = ttk.Scrollbar(logf, command=self.txt.yview); sb.pack(side="right", fill="y")
        self.txt.config(yscrollcommand=sb.set, state="disabled")

    def _hint_url(self):
        lang = LANGS[self.cmb_lang.get()]
        cur = self.ent_url.get()
        # Мягкая подсказка: подставить суффикс языка, если адрес шаблонный.
        if ".ogame.gameforge.com" in cur:
            import re
            new = re.sub(r"-(ru|de|en)\.", f"-{lang}.", cur)
            if new != cur:
                self.ent_url.delete(0, "end"); self.ent_url.insert(0, new)

    def _attach_logger(self):
        logger = get_logger()
        logger.addHandler(QueueLogHandler(self.log_q))

    def _drain_log(self):
        try:
            while True:
                line = self.log_q.get_nowait()
                self.txt.config(state="normal")
                self.txt.insert("end", line + "\n")
                self.txt.see("end")
                self.txt.config(state="disabled")
        except queue.Empty:
            pass
        self.root.after(150, self._drain_log)

    # --- Профили -----------------------------------------------------------
    def _load_profiles(self) -> dict:
        try:
            with open(PROFILES_PATH, "r", encoding="utf-8") as fh:
                return json.load(fh)
        except Exception:
            return {}

    def _save_profiles(self):
        try:
            with open(PROFILES_PATH, "w", encoding="utf-8") as fh:
                json.dump(self.profiles, fh, indent=2, ensure_ascii=False)
        except Exception as e:
            messagebox.showerror("Ошибка", f"Не удалось сохранить профили: {e}")

    def _refresh_profile_combo(self):
        self.cmb_profile["values"] = list(self.profiles)
        if self.profiles and not self.cmb_profile.get():
            self.cmb_profile.set(next(iter(self.profiles)))
            self._apply_profile()

    def _current_form(self) -> dict:
        return {
            "lang": self.cmb_lang.get(),
            "url": self.ent_url.get().strip(),
            "login": self.ent_login.get().strip(),
            "password": self.ent_pass.get() if self.var_remember.get() else "",
            "remember": self.var_remember.get(),
            "show": self.var_show.get(),
            "schedule": self.var_sched.get(),
            "adaptive": self.var_adapt.get(),
            "start": int(self.sp_start.get()),
            "end": int(self.sp_end.get()),
            "colonies": int(self.sp_col.get()),
            "early": self.var_early.get(),
        }

    def _save_profile(self):
        name = self.ent_login.get().strip() or self.ent_url.get().strip()
        if not name:
            messagebox.showwarning("Профиль", "Заполните логин или адрес сервера.")
            return
        self.profiles[name] = self._current_form()
        self._save_profiles()
        self.cmb_profile.set(name)
        self._refresh_profile_combo()
        self._log_line(f"Профиль «{name}» сохранён.")

    def _delete_profile(self):
        name = self.cmb_profile.get()
        if name in self.profiles:
            del self.profiles[name]
            self._save_profiles()
            self.cmb_profile.set("")
            self._refresh_profile_combo()

    def _apply_profile(self):
        p = self.profiles.get(self.cmb_profile.get())
        if not p:
            return
        self.cmb_lang.set(p.get("lang", "Русский"))
        self._set(self.ent_url, p.get("url", ""))
        self._set(self.ent_login, p.get("login", ""))
        self._set(self.ent_pass, p.get("password", ""))
        self.var_remember.set(p.get("remember", False))
        self.var_show.set(p.get("show", True))
        self.var_sched.set(p.get("schedule", True))
        self.var_adapt.set(p.get("adaptive", True))
        self._set_spin(self.sp_start, p.get("start", 8))
        self._set_spin(self.sp_end, p.get("end", 24))
        self._set_spin(self.sp_col, p.get("colonies", 8))
        self.var_early.set(p.get("early", False))

    @staticmethod
    def _set(entry, value):
        entry.delete(0, "end"); entry.insert(0, value or "")

    @staticmethod
    def _set_spin(spin, value):
        spin.delete(0, "end"); spin.insert(0, str(value))

    # --- Построение конфига ------------------------------------------------
    def _build_config(self, mode: str) -> BotConfig:
        f = self._current_form()
        cfg = BotConfig()
        cfg.mode = mode
        cfg.headless = not f["show"]
        cfg.account.server_url = f["url"]
        cfg.account.language = LANGS.get(f["lang"], "ru")
        cfg.account.email = f["login"]
        cfg.account.password = self.ent_pass.get()
        cfg.schedule.enabled = f["schedule"]
        cfg.schedule.adaptive = f["adaptive"]
        cfg.schedule.active_start_hour = f["start"]
        cfg.schedule.active_end_hour = f["end"]
        cfg.colonization.target_colonies = f["colonies"]
        cfg.early_game = f["early"]
        return cfg

    # --- Управление ботом --------------------------------------------------
    def _start(self):
        if self.worker and self.worker.is_alive():
            return
        cfg = self._build_config("live")
        if not cfg.account.server_url:
            messagebox.showwarning("Старт", "Укажите адрес сервера.")
            return
        self.stop_event = threading.Event()
        self.worker = threading.Thread(target=self._run_bot, args=(cfg,), daemon=True)
        self.worker.start()
        self.btn_start.config(state="disabled")
        self.btn_stop.config(state="normal")
        self.lbl_status.config(text="Работает")

    def _run_bot(self, cfg: BotConfig):
        try:
            from ogame_bot.browser import PlaywrightGameClient
            from ogame_bot.automation import Bot
            client = PlaywrightGameClient(cfg, user_data_dir=browser_profile_dir())
            bot = Bot(client, cfg)
            bot.run_forever(stop_event=self.stop_event)
        except Exception as e:
            self._log_line(f"ОШИБКА: {e}")
        finally:
            self.root.after(0, self._on_bot_stopped)

    def _stop(self):
        if self.stop_event:
            self.stop_event.set()
            self.lbl_status.config(text="Останавливаю…")
            self._log_line("Запрошена остановка…")

    def _on_bot_stopped(self):
        self.btn_start.config(state="normal")
        self.btn_stop.config(state="disabled")
        self.lbl_status.config(text="Остановлен")

    def _simulate(self):
        cfg = self._build_config("simulate")
        cfg.sim_hours = 3000
        t = threading.Thread(target=self._run_sim, args=(cfg,), daemon=True)
        t.start()

    def _run_sim(self, cfg: BotConfig):
        from ogame_bot.simulator import SimulatedGameClient, make_starter_state
        from ogame_bot.automation import Bot
        state = make_starter_state()
        client = SimulatedGameClient(state, cfg.universe_speed, cfg.research_speed, cfg.energy_tech)
        # В демо расписание мешает быстрой прокрутке — выключим.
        cfg.schedule.enabled = False
        bot = Bot(client, cfg)
        horizon = cfg.sim_hours * 3600
        self._log_line(f"=== Демо-симуляция {cfg.sim_hours:.0f} ч ===")
        safety = 0
        while client.now() < horizon and safety < 300000:
            safety += 1
            step = min(bot.tick().sleep_seconds, horizon - client.now())
            if step <= 0:
                break
            client.advance(step)
        self._log_line(f"Итог: планет {len(state.planets)}, "
                       f"металл-шахта {state.planets[0].level('metal_mine')}, "
                       f"исследований {len([v for v in state.research.values() if v])}")

    def _log_line(self, s: str):
        self.log_q.put_nowait(s)

    def _on_close(self):
        if self.worker and self.worker.is_alive() and self.stop_event:
            self.stop_event.set()
        self.root.destroy()


def main():
    root = tk.Tk()
    try:
        ttk.Style().theme_use("clam")
    except Exception:
        pass
    App(root)
    root.mainloop()


if __name__ == "__main__":
    main()
