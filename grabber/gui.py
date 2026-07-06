"""Tkinter desktop front-end for the grabber.

Layout mirrors the classic imgbrd-grabber workflow:

  * a Search tab where you type tags, pick one or more sites, and see preview
    thumbnails of what will be downloaded, then push the results into a queue;
  * a Downloads tab listing each image as a row with a status symbol
    (not downloaded / downloading / done / failed) and its own progress bar,
    with a Download button that starts the queue.

Pure-stdlib except for Pillow, which is used only for the preview thumbnails
and is optional (the app degrades to text placeholders without it). Network and
file work run on worker threads; all widget updates are marshalled back to the
Tk thread through a queue drained by a periodic ``after`` poll.
"""
from __future__ import annotations

import os
import queue
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import replace

try:
    import tkinter as tk
    import tkinter.font as tkfont
    from tkinter import filedialog, messagebox, simpledialog, ttk
    from tkinter.scrolledtext import ScrolledText
except Exception as exc:  # pragma: no cover - headless environments
    raise SystemExit(f"Tkinter is not available: {exc}")

try:
    from PIL import Image, ImageTk
    _HAS_PIL = True
except Exception:  # pragma: no cover - Pillow optional
    _HAS_PIL = False

from . import __version__, credentials, dupes, logsetup, queuestore, settings, updater
from .downloader import (GrabOptions, build_session, bulk_download, download_post,
                         fetch_bytes, resolve_subfolder, route_letter, search,
                         update_library)
from .engines import filter_tokens

_log = logsetup.get()

BULK_LETTERS = [chr(c) for c in range(ord("A"), ord("Z") + 1)] + ["#"]
DEF_CONC = 4      # default per-site concurrency
DEF_DELAY = 1.0   # default per-site delay (s)
from .sites import load_sites
from .tagging import TAG_MODES

# status symbols requested: not downloaded / downloading / downloaded
SYM = {"queued": "○", "downloading": "⟳", "done": "✓", "skip": "✓", "fail": "✗"}
PREVIEW_PER_SITE = 10   # how many thumbnails to pull per site for the preview
THUMB = 130             # thumbnail box size in px
NEEDS_KEY = {"rule34", "gelbooru"}  # API returns nothing without api_key+user_id


from .util import fmt_eta as _fmt_eta, friendly_err as _friendly_err, human as _human


# --------------------------------------------------------------------------- #
# Right-click context menu (cut/copy/paste/select-all) for text inputs.
# --------------------------------------------------------------------------- #
def install_context_menu(root: "tk.Misc") -> None:
    menu = tk.Menu(root, tearoff=0)

    def do(event_name):
        w = menu.focus_widget
        if w is not None:
            try:
                w.event_generate(event_name)
            except Exception:
                pass

    menu.add_command(label="Вырезать", command=lambda: do("<<Cut>>"))
    menu.add_command(label="Копировать", command=lambda: do("<<Copy>>"))
    menu.add_command(label="Вставить", command=lambda: do("<<Paste>>"))
    menu.add_separator()
    menu.add_command(label="Выделить всё", command=lambda: do("<<SelectAll>>"))

    def popup(event):
        w = event.widget
        try:
            w.focus_set()
        except Exception:
            return
        menu.focus_widget = w
        menu.tk_popup(event.x_root, event.y_root)

    # Bind to every entry/text widget class. Button-3 = right click (Win/Linux),
    # Button-2 = right click on macOS.
    for cls in ("TEntry", "Entry", "Text", "TCombobox"):
        root.bind_class(cls, "<Button-3>", popup, add="+")
        root.bind_class(cls, "<Button-2>", popup, add="+")
    # Make Ctrl+A select-all work everywhere too.
    for cls in ("TEntry", "Entry"):
        root.bind_class(cls, "<Control-a>",
                        lambda e: (e.widget.select_range(0, "end"), "break")[1], add="+")


# --------------------------------------------------------------------------- #
# A vertically scrollable frame (used for the thumbnail grid and the queue).
# --------------------------------------------------------------------------- #
class ScrollFrame(ttk.Frame):
    def __init__(self, parent):
        super().__init__(parent)
        self.canvas = tk.Canvas(self, highlightthickness=0)
        vsb = ttk.Scrollbar(self, orient="vertical", command=self.canvas.yview)
        self.canvas.configure(yscrollcommand=vsb.set)
        vsb.pack(side="right", fill="y")
        self.canvas.pack(side="left", fill="both", expand=True)
        self.inner = ttk.Frame(self.canvas)
        self._win = self.canvas.create_window((0, 0), window=self.inner, anchor="nw")
        self.inner.bind("<Configure>",
                        lambda e: self.canvas.configure(scrollregion=self.canvas.bbox("all")))
        self.canvas.bind("<Configure>",
                         lambda e: self.canvas.itemconfigure(self._win, width=e.width))
        for w in (self.canvas, self.inner):
            w.bind("<MouseWheel>", self._wheel)
            w.bind("<Button-4>", lambda e: self.canvas.yview_scroll(-1, "units"))
            w.bind("<Button-5>", lambda e: self.canvas.yview_scroll(1, "units"))

    def _wheel(self, event):
        self.canvas.yview_scroll(int(-event.delta / 120), "units")

    def clear(self):
        for child in self.inner.winfo_children():
            child.destroy()


class GrabberGUI:
    def __init__(self, root: "tk.Tk") -> None:
        self.root = root
        self.root.title("Grabber — booru / Pixiv / Sankaku image downloader")
        self.root.geometry("1040x760")
        self.root.minsize(820, 560)

        self.sites = load_sites()
        self.creds = credentials.load()   # {site: {user, user_id, api_key}}
        self.cred_vars = {}               # site -> {field: StringVar} (logins tab)
        self.events: "queue.Queue[tuple]" = queue.Queue()
        self.cancel = threading.Event()

        self.results = []          # list[Post] from the last search
        self._thumbs = {}          # keep PhotoImage refs alive
        self.jobs = []             # download jobs: list[dict] (tag-query × site)
        self._dl_cnt = {"done": 0, "fail": 0, "active": 0, "total": 0}  # incremental
        self.pause = threading.Event()       # set => downloads pause
        self._bytes = 0                       # total bytes downloaded (for speed)
        self._bytes_lock = threading.Lock()
        self._spd_last = (time.monotonic(), 0)
        self._site_sema = {}                  # per-site concurrency limiter
        self._upd_added = self._upd_total = self._upd_done_folders = 0
        self._bulk_total = self._bulk_done = self._bulk_added = 0
        self._bulk_rows = {}
        self.clients = {}          # site name -> (HttpClient, dl_headers)
        self.dl_worker = None

        self.cfg = settings.load()
        self.theme = self.cfg.get("theme", "light")
        self.scale = int(self.cfg.get("scale", 12))
        self._make_fonts()
        self._build()
        install_context_menu(self.root)
        self._apply_settings()
        self._refresh_site_cfg()
        self._apply_theme()
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self._after_id = self.root.after(80, self._drain)
        self.root.after(500, self._tick_speed)
        self.root.after(700, self._maybe_resume_queue)

    # ---- settings persistence --------------------------------------------
    def _apply_settings(self):
        c = self.cfg
        if not c:
            return
        def setv(var, key, cast=str):
            if key in c and hasattr(self, var):
                try:
                    getattr(self, var).set(cast(c[key]))
                except Exception:
                    pass
        setv("var_tags", "tags"); setv("var_out", "output")
        setv("var_limit", "limit", str); setv("var_score", "score")
        setv("var_tagmode", "tagmode"); setv("var_blacklist", "blacklist")
        setv("var_subfolder", "subfolder", bool); setv("var_dedup", "dedup", bool)
        setv("var_recursive", "recursive", bool); setv("var_lib", "lib")
        setv("var_bulk_base", "bulk_base"); setv("var_bulk_full", "bulk_full", bool)
        setv("var_verify", "verify", bool)
        setv("var_rating", "rating"); setv("var_minw", "minw"); setv("var_minh", "minh")
        setv("var_sort", "sort"); setv("var_dupdir", "dupdir")
        sel = c.get("sites")
        if isinstance(sel, list) and getattr(self, "var_sites", None):
            for n, v in self.var_sites.items():
                v.set(n in sel)
        lf = c.get("letter_folders")
        if isinstance(lf, dict) and getattr(self, "letter_vars", None):
            for L, path in lf.items():
                if L in self.letter_vars:
                    self.letter_vars[L].set(path)
        if c.get("bulk_tags") and getattr(self, "bulk_text", None):
            self.bulk_text.delete("1.0", "end")
            self.bulk_text.insert("1.0", c["bulk_tags"])

    def _collect_settings(self):
        def g(var, default=""):
            return getattr(self, var).get() if hasattr(self, var) else default
        return {
            "tags": g("var_tags"), "output": g("var_out"), "limit": g("var_limit"),
            "score": g("var_score"), "tagmode": g("var_tagmode"),
            "blacklist": g("var_blacklist"),
            "subfolder": bool(g("var_subfolder", False)), "dedup": bool(g("var_dedup", True)),
            "recursive": bool(g("var_recursive", True)), "lib": g("var_lib"),
            "sites": [n for n, v in self.var_sites.items() if v.get()],
            "bulk_base": g("var_bulk_base"), "bulk_full": bool(g("var_bulk_full", True)),
            "letter_folders": {L: v.get().strip() for L, v in
                               getattr(self, "letter_vars", {}).items() if v.get().strip()},
            "bulk_tags": (self.bulk_text.get("1.0", "end").strip()
                          if getattr(self, "bulk_text", None) else ""),
            "verify": bool(g("var_verify", False)),
            "rating": g("var_rating", "любой"), "minw": g("var_minw"),
            "minh": g("var_minh"), "sort": g("var_sort", "по умолчанию"),
            "dupdir": g("var_dupdir"),
            "theme": self.theme, "scale": self.scale,
            "site_opts": self._collect_site_opts(),
        }

    def _collect_site_opts(self):
        out = {}
        for name, v in getattr(self, "site_opt_vars", {}).items():
            try:
                conc = int(v["concurrency"].get())
                delay = float(v["delay"].get())
            except Exception:
                continue
            if conc != DEF_CONC or delay != DEF_DELAY:
                out[name] = {"concurrency": conc, "delay": delay}
        return out

    def _save_settings(self):
        try:
            self._refresh_site_cfg()  # keep the thread-safe cache current
            settings.save(self._collect_settings())
        except Exception:
            pass

    def _on_close(self):
        self._save_settings()
        self._save_queue(sync=True)
        self.cancel.set()
        if getattr(self, "_after_id", None):
            try:
                self.root.after_cancel(self._after_id)
            except Exception:
                pass
        self.root.destroy()

    # ---- fonts (bigger everywhere) ---------------------------------------
    def _make_fonts(self):
        s = self.scale
        for name in ("TkDefaultFont", "TkTextFont", "TkMenuFont",
                     "TkHeadingFont", "TkComboboxListFont"):
            try:
                tkfont.nametofont(name).configure(size=s)
            except tk.TclError:
                pass
        style = ttk.Style()
        try:
            style.theme_use("clam")  # 'clam' takes our custom colors well
        except tk.TclError:
            pass
        self._style = style
        style.configure(".", font=("", s))
        style.configure("TButton", font=("", s))
        style.configure("Big.TButton", font=("", s + 1, "bold"), padding=6)
        style.configure("Status.TLabel", font=("", s))
        style.configure("Treeview", font=("", s - 1), rowheight=int((s - 1) * 2.2))
        style.configure("Treeview.Heading", font=("", s - 1, "bold"))
        self.symbol_font = tkfont.Font(size=s + 3)

    def _set_scale(self, delta=0, value=None):
        self.scale = max(9, min(20, value if value is not None else self.scale + delta))
        self._make_fonts()
        self._apply_theme()
        if hasattr(self, "var_scale"):
            self.var_scale.set(str(self.scale))
        self._save_settings()

    # ---- theme -----------------------------------------------------------
    def _apply_theme(self):
        dark = self.theme == "dark"
        bg = "#23272e" if dark else "#f2f2f2"
        fg = "#e6e6e6" if dark else "#1a1a1a"
        field = "#2c313a" if dark else "#ffffff"
        sel = "#3d5a80" if dark else "#cce0ff"
        st = self._style
        self.root.configure(bg=bg)
        for el in (".", "TFrame", "TLabel", "TLabelframe", "TLabelframe.Label",
                   "TCheckbutton", "TNotebook", "TNotebook.Tab", "TButton",
                   "Status.TLabel", "Big.TButton"):
            st.configure(el, background=bg, foreground=fg)
        st.map("TNotebook.Tab", background=[("selected", field)], foreground=[("selected", fg)])
        st.map("TButton", background=[("active", sel)])
        st.configure("TEntry", fieldbackground=field, foreground=fg, insertcolor=fg)
        st.configure("TCombobox", fieldbackground=field, foreground=fg)
        st.configure("Treeview", background=field, fieldbackground=field, foreground=fg)
        st.map("Treeview", background=[("selected", sel)], foreground=[("selected", fg)])
        st.configure("Treeview.Heading", background=bg, foreground=fg)
        st.configure("TProgressbar", background=sel)
        # plain tk widgets need manual colours
        for w in (getattr(self, "bulk_text", None), getattr(self, "upd_log", None),
                  getattr(self, "log", None)):
            try:
                w.configure(bg=field, fg=fg, insertbackground=fg)
            except Exception:
                pass
        for sf in getattr(self, "_scrollframes", []):
            try:
                sf.canvas.configure(bg=field)
            except Exception:
                pass

    def _toggle_theme(self):
        self.theme = "dark" if self.theme == "light" else "light"
        if hasattr(self, "var_theme"):
            self.var_theme.set("Тёмная" if self.theme == "dark" else "Светлая")
        self._apply_theme()
        self._save_settings()

    # ---- layout ----------------------------------------------------------
    def _build(self):
        self._scrollframes = []
        # header: version, update check, theme + scale
        hdr = ttk.Frame(self.root)
        hdr.pack(fill="x", padx=8, pady=(6, 0))
        ttk.Label(hdr, text=f"Grabber v{__version__}", font=("", self.scale, "bold")).pack(side="left")
        ttk.Button(hdr, text="Проверить обновления",
                   command=self._check_updates).pack(side="left", padx=10)
        self.var_theme = tk.StringVar(value="Тёмная" if self.theme == "dark" else "Светлая")
        ttk.Button(hdr, text="🌓 Тема", command=self._toggle_theme).pack(side="right")
        ttk.Label(hdr, textvariable=self.var_theme).pack(side="right", padx=(0, 6))
        ttk.Button(hdr, text="A-", width=3, command=lambda: self._set_scale(-1)).pack(side="right")
        self.var_scale = tk.StringVar(value=str(self.scale))
        ttk.Label(hdr, textvariable=self.var_scale, width=3, anchor="center").pack(side="right")
        ttk.Button(hdr, text="A+", width=3, command=lambda: self._set_scale(1)).pack(side="right")
        ttk.Label(hdr, text="Масштаб:").pack(side="right", padx=(10, 2))

        nb = ttk.Notebook(self.root)
        nb.pack(fill="both", expand=True, padx=8, pady=8)
        self.nb = nb
        self.tab_search = ttk.Frame(nb)
        self.tab_dl = ttk.Frame(nb)
        self.tab_bulk = ttk.Frame(nb)
        self.tab_update = ttk.Frame(nb)
        self.tab_dupes = ttk.Frame(nb)
        self.tab_login = ttk.Frame(nb)
        nb.add(self.tab_search, text="  Поиск  ")
        nb.add(self.tab_dl, text="  Загрузки  ")
        nb.add(self.tab_bulk, text="  Массовая загрузка  ")
        nb.add(self.tab_update, text="  Обновление  ")
        nb.add(self.tab_dupes, text="  Дубли  ")
        nb.add(self.tab_login, text="  Логины / ключи  ")
        self._build_search(self.tab_search)
        self._build_downloads(self.tab_dl)
        self._build_bulk(self.tab_bulk)
        self._build_update(self.tab_update)
        self._build_dupes(self.tab_dupes)
        self._build_logins(self.tab_login)

    def _build_search(self, frm):
        pad = {"padx": 6, "pady": 4}
        top = ttk.Frame(frm)
        top.pack(fill="x", **pad)

        ttk.Label(top, text="Теги:").grid(row=0, column=0, sticky="w")
        self.var_tags = tk.StringVar()
        ent = ttk.Entry(top, textvariable=self.var_tags)
        ent.grid(row=0, column=1, columnspan=3, sticky="ew", padx=6)
        ent.bind("<Return>", lambda e: self._do_search())
        top.columnconfigure(1, weight=1)

        ttk.Label(top, text="Папка:").grid(row=1, column=0, sticky="w", pady=(6, 0))
        self.var_out = tk.StringVar(value="downloads")
        ttk.Entry(top, textvariable=self.var_out).grid(row=1, column=1, columnspan=2,
                                                       sticky="ew", padx=6, pady=(6, 0))
        ttk.Button(top, text="Обзор…", command=self._browse).grid(row=1, column=3,
                                                                  sticky="e", pady=(6, 0))

        # numeric options
        opts = ttk.Frame(frm)
        opts.pack(fill="x", **pad)
        self.var_limit = tk.StringVar(value="0")
        self.var_score = tk.StringVar(value="")
        self.var_tagmode = tk.StringVar(value="none")
        self.var_subfolder = tk.BooleanVar(value=False)
        self.var_dedup = tk.BooleanVar(value=True)
        ttk.Label(opts, text="Лимит (0=все):").pack(side="left")
        ttk.Entry(opts, textvariable=self.var_limit, width=6).pack(side="left", padx=(2, 12))
        ttk.Label(opts, text="Мин. score:").pack(side="left")
        ttk.Entry(opts, textvariable=self.var_score, width=6).pack(side="left", padx=(2, 12))
        ttk.Label(opts, text="Теги→файл:").pack(side="left")
        ttk.Combobox(opts, textvariable=self.var_tagmode, values=list(TAG_MODES),
                     state="readonly", width=7).pack(side="left", padx=(2, 12))
        ttk.Checkbutton(opts, text="Подпапка по тегу", variable=self.var_subfolder).pack(side="left", padx=(0, 12))
        ttk.Checkbutton(opts, text="Без дублей", variable=self.var_dedup).pack(side="left", padx=(0, 12))
        self.var_verify = tk.BooleanVar(value=False)
        ttk.Checkbutton(opts, text="Проверка целостности (md5)",
                        variable=self.var_verify).pack(side="left")

        # filters
        flt = ttk.Frame(frm)
        flt.pack(fill="x", **pad)
        ttk.Label(flt, text="Рейтинг:").pack(side="left")
        self.var_rating = tk.StringVar(value="любой")
        ttk.Combobox(flt, textvariable=self.var_rating, state="readonly", width=13,
                     values=["любой", "safe", "questionable", "explicit"]).pack(side="left", padx=(2, 12))
        ttk.Label(flt, text="Мин. ширина:").pack(side="left")
        self.var_minw = tk.StringVar(value="")
        ttk.Entry(flt, textvariable=self.var_minw, width=6).pack(side="left", padx=(2, 8))
        ttk.Label(flt, text="выс.:").pack(side="left")
        self.var_minh = tk.StringVar(value="")
        ttk.Entry(flt, textvariable=self.var_minh, width=6).pack(side="left", padx=(2, 12))
        ttk.Label(flt, text="Сортировка:").pack(side="left")
        self.var_sort = tk.StringVar(value="по умолчанию")
        ttk.Combobox(flt, textvariable=self.var_sort, state="readonly", width=13,
                     values=["по умолчанию", "новые", "score", "случайно"]).pack(side="left", padx=2)

        # blacklist
        bl = ttk.Frame(frm)
        bl.pack(fill="x", **pad)
        ttk.Label(bl, text="Чёрный список тегов (через пробел):").pack(side="left")
        self.var_blacklist = tk.StringVar()
        ttk.Entry(bl, textvariable=self.var_blacklist).pack(side="left", fill="x", expand=True, padx=6)

        # auth note (actual per-site credentials live on the "Логины / ключи" tab)
        auth = ttk.Frame(frm)
        auth.pack(fill="x", **pad)
        ttk.Label(auth, text="🔑 Ключи и логины для сайтов (rule34, sankaku, pixiv …) "
                  "задаются на вкладке «Логины / ключи».").pack(side="left")

        # sites (multi-select)
        sites_box = ttk.LabelFrame(frm, text="Сайты для поиска (можно несколько)")
        sites_box.pack(fill="x", **pad)
        self.var_sites = {}
        # Default to sites that work without an API key/login.
        default_on = {"danbooru", "safebooru", "yandere"}
        cols = 5
        for i, name in enumerate(sorted(self.sites)):
            v = tk.BooleanVar(value=name in default_on)
            self.var_sites[name] = v
            ttk.Checkbutton(sites_box, text=name, variable=v).grid(
                row=i // cols, column=i % cols, sticky="w", padx=8, pady=2)

        # action buttons
        btns = ttk.Frame(frm)
        btns.pack(fill="x", **pad)
        self.btn_search = ttk.Button(btns, text="🔍 Найти / превью", style="Big.TButton",
                                     command=self._do_search)
        self.btn_search.pack(side="left")
        self.btn_stop_search = ttk.Button(btns, text="Стоп", command=self._stop, state="disabled")
        self.btn_stop_search.pack(side="left", padx=6)
        self.btn_to_dl = ttk.Button(btns, text="⬇ Добавить в загрузки", style="Big.TButton",
                                    command=self._add_to_downloads, state="disabled")
        self.btn_to_dl.pack(side="left", padx=6)
        self.var_search_status = tk.StringVar(value="готов")
        ttk.Label(btns, textvariable=self.var_search_status, style="Status.TLabel").pack(side="right")

        # per-site result summary (counts / errors), so zero results is explained
        self.var_summary = tk.StringVar(value="")
        self._summary = {}
        ttk.Label(frm, textvariable=self.var_summary, foreground="#357",
                  wraplength=1000, justify="left").pack(fill="x", padx=8)

        if not _HAS_PIL:
            ttk.Label(frm, foreground="#a60",
                      text="(Pillow не найден — превью будет текстовым; в собранном .exe оно есть)"
                      ).pack(anchor="w", padx=8)

        # preview grid
        self.preview = ScrollFrame(frm)
        self._scrollframes.append(self.preview)
        self.preview.pack(fill="both", expand=True, padx=8, pady=(2, 8))

    def _build_downloads(self, frm):
        bar = ttk.Frame(frm)
        bar.pack(fill="x", padx=8, pady=6)
        self.btn_download = ttk.Button(bar, text="⬇ Скачать всё", style="Big.TButton",
                                       command=self._start_downloads)
        self.btn_download.pack(side="left")
        self.btn_pause = ttk.Button(bar, text="⏸ Пауза", command=self._toggle_pause,
                                    state="disabled")
        self.btn_pause.pack(side="left", padx=6)
        self.btn_stop_dl = ttk.Button(bar, text="Стоп", command=self._stop, state="disabled")
        self.btn_stop_dl.pack(side="left", padx=6)
        self.btn_retry = ttk.Button(bar, text="↻ Повторить ошибки", command=self._retry_failed)
        self.btn_retry.pack(side="left", padx=6)
        ttk.Button(bar, text="Очистить", command=self._clear_downloads).pack(side="left", padx=6)

        # big live progress counter
        self.var_dl_count = tk.StringVar(value="0 / 0")
        ttk.Label(bar, textvariable=self.var_dl_count,
                  font=("", self.scale + 4, "bold")).pack(side="left", padx=16)
        self.dl_bar = ttk.Progressbar(bar, mode="determinate", length=180)
        self.dl_bar.pack(side="left")
        self.var_dl_speed = tk.StringVar(value="")
        ttk.Label(bar, textvariable=self.var_dl_speed, style="Status.TLabel").pack(side="left", padx=10)
        self.var_dl_status = tk.StringVar(value="очередь пуста")
        ttk.Label(bar, textvariable=self.var_dl_status, style="Status.TLabel").pack(side="right")

        bar2 = ttk.Frame(frm)
        bar2.pack(fill="x", padx=8)
        self.var_errors_only = tk.BooleanVar(value=False)
        ttk.Checkbutton(bar2, text="Показывать только ошибки (в выбранной загрузке)",
                        variable=self.var_errors_only,
                        command=self._refilter_images).pack(side="left")

        # Top: one row per DOWNLOAD JOB (a tag-query × site), with aggregate
        # progress. This is the compact overview that stays fast even when the
        # jobs together hold tens of thousands of images.
        ttk.Label(frm, text="Загрузки (тег × сайт):").pack(anchor="w", padx=10)
        jwrap = ttk.Frame(frm)
        jwrap.pack(fill="both", expand=True, padx=8, pady=(2, 4))
        jcols = ("st", "site", "tags", "prog")
        jt = ttk.Treeview(jwrap, columns=jcols, show="headings", height=8)
        for c, t, w, a in (("st", "", 44, "center"), ("site", "Сайт", 110, "w"),
                           ("tags", "Теги", 460, "w"), ("prog", "Готово", 150, "center")):
            jt.heading(c, text=t)
            jt.column(c, width=w, anchor=a, stretch=(c == "tags"))
        jvsb = ttk.Scrollbar(jwrap, orient="vertical", command=jt.yview)
        jt.configure(yscrollcommand=jvsb.set)
        jvsb.pack(side="right", fill="y")
        jt.pack(side="left", fill="both", expand=True)
        jt.tag_configure("done", foreground="#2a7")
        jt.tag_configure("fail", foreground="#c33")
        jt.bind("<<TreeviewSelect>>", self._on_job_select)
        self.jobtree = jt

        # Bottom: images of the SELECTED job only (capped), so this never has to
        # render all 50k rows at once.
        ttk.Label(frm, text="Картинки выбранной загрузки:").pack(anchor="w", padx=10)
        wrap = ttk.Frame(frm)
        wrap.pack(fill="both", expand=True, padx=8, pady=(2, 8))
        cols = ("st", "file")
        tv = ttk.Treeview(wrap, columns=cols, show="headings")
        tv.heading("st", text="")
        tv.heading("file", text="Файл")
        tv.column("st", width=44, anchor="center", stretch=False)
        tv.column("file", width=720, anchor="w")
        vsb = ttk.Scrollbar(wrap, orient="vertical", command=tv.yview)
        tv.configure(yscrollcommand=vsb.set)
        vsb.pack(side="right", fill="y")
        tv.pack(side="left", fill="both", expand=True)
        tv.tag_configure("done", foreground="#2a7")
        tv.tag_configure("fail", foreground="#c33")
        self.tree = tv
        self._sel_job = None
        self.IMG_CAP = 2000  # max image rows rendered for a selected job

    def _build_bulk(self, frm):
        ttk.Label(frm, wraplength=960, justify="left",
                  text="Массовая загрузка. Вставь список тегов (по одному в строке). Каждый "
                       "тег раскладывается в папку по ПЕРВОЙ БУКВЕ: задай папку каждой букве "
                       "справа (или базовую папку и «Заполнить» — тогда буква = базовая/Буква). "
                       "Внутри буквы создаётся/переиспользуется подпапка с именем тега, "
                       "сверка по содержимому (md5), качается только новое.").pack(
            fill="x", padx=8, pady=(6, 2))

        top = ttk.Frame(frm)
        top.pack(fill="x", padx=8, pady=2)
        ttk.Label(top, text="Базовая папка:").pack(side="left")
        self.var_bulk_base = tk.StringVar()
        ttk.Entry(top, textvariable=self.var_bulk_base).pack(side="left", fill="x", expand=True, padx=6)
        ttk.Button(top, text="Обзор…", command=lambda: self._browse_into(self.var_bulk_base)).pack(side="left")
        ttk.Button(top, text="Заполнить буквы из базовой",
                   command=self._bulk_autofill_letters).pack(side="left", padx=4)

        ctl = ttk.Frame(frm)
        ctl.pack(fill="x", padx=8, pady=2)
        self.var_bulk_full = tk.BooleanVar(value=True)
        ttk.Checkbutton(ctl, text="Полная проверка дублей (надёжнее, но медленнее)",
                        variable=self.var_bulk_full).pack(side="left")
        self.btn_bulk = ttk.Button(ctl, text="🚀 Старт", style="Big.TButton",
                                   command=self._start_bulk)
        self.btn_bulk.pack(side="left", padx=10)
        ttk.Button(ctl, text="Стоп", command=self._stop).pack(side="left")
        self.bulk_bar = ttk.Progressbar(ctl, length=200)
        self.bulk_bar.pack(side="left", padx=10)
        self.var_bulk_status = tk.StringVar(value="готов")
        ttk.Label(ctl, textvariable=self.var_bulk_status, style="Status.TLabel").pack(side="right")

        # Split: tags text (left) | letter→folder map (right)
        pan = ttk.PanedWindow(frm, orient="horizontal")
        pan.pack(fill="both", expand=True, padx=8, pady=4)

        left = ttk.Frame(pan)
        ttk.Label(left, text="Теги (по одному в строке):").pack(anchor="w")
        txtwrap = ttk.Frame(left)
        txtwrap.pack(fill="both", expand=True)
        self.bulk_text = tk.Text(txtwrap, wrap="word", height=12, font=("", 11))
        tvsb = ttk.Scrollbar(txtwrap, orient="vertical", command=self.bulk_text.yview)
        self.bulk_text.configure(yscrollcommand=tvsb.set)
        tvsb.pack(side="right", fill="y")
        self.bulk_text.pack(side="left", fill="both", expand=True)
        pan.add(left, weight=3)

        right = ttk.LabelFrame(pan, text="Папки по буквам")
        mapscroll = ScrollFrame(right)
        self._scrollframes.append(mapscroll)
        mapscroll.pack(fill="both", expand=True)
        self.letter_vars = {}
        for L in BULK_LETTERS:
            r = ttk.Frame(mapscroll.inner)
            r.pack(fill="x", pady=1)
            ttk.Label(r, text=L, width=2).pack(side="left")
            v = tk.StringVar()
            self.letter_vars[L] = v
            ttk.Entry(r, textvariable=v, width=30).pack(side="left", fill="x", expand=True, padx=2)
            ttk.Button(r, text="…", width=2,
                       command=lambda vv=v: self._browse_into(vv)).pack(side="left")
        pan.add(right, weight=2)

        # Per-tag progress list
        ttk.Label(frm, text="Прогресс по тегам:").pack(anchor="w", padx=10)
        bw = ttk.Frame(frm)
        bw.pack(fill="both", expand=True, padx=8, pady=(2, 8))
        bt = ttk.Treeview(bw, columns=("st", "tag", "letter", "prog", "added"),
                          show="headings", height=8)
        for c, t, w, a in (("st", "", 40, "center"), ("tag", "Тег", 320, "w"),
                           ("letter", "Буква", 55, "center"), ("prog", "Прогресс", 130, "center"),
                           ("added", "Добавлено", 150, "w")):
            bt.heading(c, text=t)
            bt.column(c, width=w, anchor=a, stretch=(c == "tag"))
        bvsb = ttk.Scrollbar(bw, orient="vertical", command=bt.yview)
        bt.configure(yscrollcommand=bvsb.set)
        bvsb.pack(side="right", fill="y")
        bt.pack(side="left", fill="both", expand=True)
        bt.tag_configure("done", foreground="#2a7")
        bt.tag_configure("fail", foreground="#c33")
        self.bulktree = bt

    def _browse_into(self, var):
        d = filedialog.askdirectory()
        if d:
            var.set(d)

    def _bulk_autofill_letters(self):
        base = self.var_bulk_base.get().strip()
        if not base:
            messagebox.showwarning("Grabber", "Сначала укажи базовую папку.")
            return
        for L, v in self.letter_vars.items():
            v.set(os.path.join(base, L))

    def _start_bulk(self):
        if getattr(self, "bulk_worker", None) and self.bulk_worker.is_alive():
            return
        tags = [t.strip() for t in self.bulk_text.get("1.0", "end").splitlines() if t.strip()]
        if not tags:
            messagebox.showwarning("Grabber", "Вставь список тегов.")
            return
        sites = self._selected_sites()
        if not sites:
            messagebox.showwarning("Grabber", "Отметь сайты на вкладке «Поиск».")
            return
        letter_folders = {L: v.get().strip() for L, v in self.letter_vars.items() if v.get().strip()}
        if not letter_folders and not self.var_bulk_base.get().strip():
            messagebox.showwarning("Grabber", "Задай папки буквам или базовую папку.")
            return
        self._save_settings()
        self.cancel.clear()
        self._bulk_total = len(tags)
        self._bulk_done = 0
        self._bulk_added = 0
        self.bulktree.delete(*self.bulktree.get_children())
        self._bulk_rows = {}
        for i, tag in enumerate(tags):
            self.bulktree.insert("", "end", iid=str(i),
                                 values=(SYM["queued"], tag, route_letter(tag), "", ""))
            self._bulk_rows[tag] = i
        self.bulk_bar.configure(maximum=len(tags), value=0)
        self.btn_bulk.configure(state="disabled")
        self.var_bulk_status.set(f"0 / {len(tags)} (0%)")
        opts = self._opts(0)
        full = self.var_bulk_full.get()
        base = self.var_bulk_base.get().strip()
        threading.Thread(target=self._bulk_worker,
                         args=(sites, tags, letter_folders, opts, base, full),
                         daemon=True).start()

    def _bulk_worker(self, sites, tags, letter_folders, opts, base, full):
        site_objs = [self.sites[n] for n in sites]

        def prog(ev):
            t = ev.get("type")
            if t == "tag_start":
                self.events.put(("bulk_tstart", ev["tag"], ev.get("count", 0)))
            elif t == "tag_progress":
                self.events.put(("bulk_tprog", ev["tag"], ev["done"], ev["total"], ev["added"]))
            elif t == "tag_done":
                self.events.put(("bulk_tdone", ev["tag"], ev.get("added", 0), ev.get("error")))
            elif t == "tag_error":
                self.events.put(("bulk_terr", ev["tag"], ev["error"]))

        try:
            bulk_download(site_objs, tags, letter_folders, opts, default_base=base,
                          full_check=full, progress=prog, cancel=self.cancel,
                          auth_for=self._auth_for, site_cfg=dict(self._site_cfg_cache))
        except Exception as exc:  # noqa: BLE001
            self.events.put(("bulk_terr", "—", str(exc)))
        self.events.put(("bulk_finish",))

    def _build_update(self, frm):
        ttk.Label(frm, wraplength=920, justify="left",
                  text="Обновление библиотеки. Выбери корневую папку с папками-тегами "
                       "(например твою папку с подпапками по художникам). Программа возьмёт "
                       "имена подпапок как теги, сверит по СОДЕРЖИМОМУ (md5) и докачает только "
                       "то, чего ещё нет — даже если файлы названы по-своему. Сайты берутся с "
                       "вкладки «Поиск» (отмеченные), ключи — с «Логины», чёрный список тоже "
                       "применяется.").pack(fill="x", padx=8, pady=6)

        row = ttk.Frame(frm)
        row.pack(fill="x", padx=8, pady=4)
        ttk.Label(row, text="Папка-библиотека:").pack(side="left")
        self.var_lib = tk.StringVar()
        ttk.Entry(row, textvariable=self.var_lib).pack(side="left", fill="x", expand=True, padx=6)
        ttk.Button(row, text="Обзор…", command=self._browse_lib).pack(side="left")

        row2 = ttk.Frame(frm)
        row2.pack(fill="x", padx=8, pady=4)
        self.var_recursive = tk.BooleanVar(value=True)
        ttk.Checkbutton(row2, variable=self.var_recursive,
                        text="Рекурсивно (конечные подпапки на всех уровнях, напр. A/Художник)"
                        ).pack(side="left")

        row3 = ttk.Frame(frm)
        row3.pack(fill="x", padx=8, pady=6)
        self.btn_update = ttk.Button(row3, text="🔄 Сканировать и обновить",
                                     style="Big.TButton", command=self._start_update)
        self.btn_update.pack(side="left")
        ttk.Button(row3, text="Стоп", command=self._stop).pack(side="left", padx=6)
        self.var_upd_status = tk.StringVar(value="готов")
        ttk.Label(row3, textvariable=self.var_upd_status, style="Status.TLabel").pack(side="right")

        self.upd_log = ScrolledText(frm, height=16, state="disabled", wrap="none")
        self.upd_log.pack(fill="both", expand=True, padx=8, pady=(2, 8))

    def _browse_lib(self):
        d = filedialog.askdirectory()
        if d:
            self.var_lib.set(d)

    def _log_upd(self, text):
        self.upd_log.configure(state="normal")
        self.upd_log.insert("end", text + "\n")
        self.upd_log.see("end")
        self.upd_log.configure(state="disabled")

    def _start_update(self):
        root = self.var_lib.get().strip()
        if not os.path.isdir(root):
            messagebox.showwarning("Grabber", "Укажи существующую папку-библиотеку.")
            return
        sites = self._selected_sites()
        if not sites:
            messagebox.showwarning("Grabber", "Отметь сайты на вкладке «Поиск».")
            return
        self._save_settings()
        self.cancel.clear()
        self._upd_added = 0
        self._upd_total = 0
        self._upd_done_folders = 0
        opts = self._opts(0)  # 0 = all per folder
        recursive = self.var_recursive.get()
        self.btn_update.configure(state="disabled")
        self.var_upd_status.set("сканирую папки…")
        self._log_upd(f"--- старт: {root} (сайты: {', '.join(sites)}) ---")
        threading.Thread(target=self._update_worker,
                         args=(sites, root, opts, recursive), daemon=True).start()

    def _update_worker(self, sites, root, opts, recursive):
        site_objs = [self.sites[n] for n in sites]

        def prog(ev):
            t = ev.get("type")
            if t == "scan":
                self.events.put(("upd_scan", ev["folders"]))
            elif t == "folder_start":
                self.events.put(("upd_fstart", ev["tag"]))
            elif t == "folder_done":
                self.events.put(("upd_fdone", ev["tag"], ev["added"]))
            elif t == "folder_error":
                self.events.put(("upd_ferr", ev["tag"], ev["error"]))
            elif t == "item" and ev["status"] == "ok":
                self.events.put(("upd_added",))

        try:
            update_library(site_objs, root, opts, recursive=recursive, progress=prog,
                           cancel=self.cancel, auth_for=self._auth_for,
                           site_cfg=dict(self._site_cfg_cache))
        except Exception as exc:  # noqa: BLE001
            self.events.put(("upd_ferr", "—", str(exc)))
        self.events.put(("upd_finish",))

    def _build_dupes(self, frm):
        ttk.Label(frm, wraplength=940, justify="left",
                  text="Поиск дублей по всей библиотеке. Выбери корневую папку — программа "
                       "пройдёт по всем подпапкам, посчитает md5 каждой картинки и найдёт "
                       "одинаковые файлы (даже в разных папках и с разными именами). Затем "
                       "можно удалить лишние, оставив по одному в каждой группе.").pack(
            fill="x", padx=8, pady=6)
        row = ttk.Frame(frm)
        row.pack(fill="x", padx=8, pady=4)
        ttk.Label(row, text="Папка:").pack(side="left")
        self.var_dupdir = tk.StringVar()
        ttk.Entry(row, textvariable=self.var_dupdir).pack(side="left", fill="x", expand=True, padx=6)
        ttk.Button(row, text="Обзор…", command=lambda: self._browse_into(self.var_dupdir)).pack(side="left")

        row2 = ttk.Frame(frm)
        row2.pack(fill="x", padx=8, pady=4)
        self.btn_dupscan = ttk.Button(row2, text="🔍 Найти дубли", style="Big.TButton",
                                      command=self._start_dupscan)
        self.btn_dupscan.pack(side="left")
        ttk.Button(row2, text="Стоп", command=self._stop).pack(side="left", padx=6)
        self.btn_dupdel = ttk.Button(row2, text="🗑 Удалить лишние (оставить по 1)",
                                     command=self._delete_dupes, state="disabled")
        self.btn_dupdel.pack(side="left", padx=12)
        self.var_dup_status = tk.StringVar(value="готов")
        ttk.Label(row2, textvariable=self.var_dup_status, style="Status.TLabel").pack(side="right")

        wrap = ttk.Frame(frm)
        wrap.pack(fill="both", expand=True, padx=8, pady=(2, 8))
        tv = ttk.Treeview(wrap, show="tree", height=16)
        vsb = ttk.Scrollbar(wrap, orient="vertical", command=tv.yview)
        tv.configure(yscrollcommand=vsb.set)
        vsb.pack(side="right", fill="y")
        tv.pack(side="left", fill="both", expand=True)
        self.duptree = tv
        self.dupgroups = []

    def _start_dupscan(self):
        root = self.var_dupdir.get().strip()
        if not os.path.isdir(root):
            messagebox.showwarning("Grabber", "Укажи папку для поиска дублей.")
            return
        self.cancel.clear()
        self.duptree.delete(*self.duptree.get_children())
        self.dupgroups = []
        self.btn_dupscan.configure(state="disabled")
        self.btn_dupdel.configure(state="disabled")
        self.var_dup_status.set("сканирую…")
        threading.Thread(target=self._dupscan_worker, args=(root,), daemon=True).start()

    def _dupscan_worker(self, root):
        def prog(scanned, dups):
            self.events.put(("dup_prog", scanned, dups))
        try:
            groups = dupes.find_duplicates(root, progress=prog, cancel=self.cancel)
        except Exception as exc:  # noqa: BLE001
            _log.warning("dupe scan failed: %s", exc)
            groups = []
        self.events.put(("dup_done", groups))

    def _delete_dupes(self):
        if not self.dupgroups:
            return
        extra = sum(len(g) - 1 for g in self.dupgroups)
        if not messagebox.askyesno("Grabber",
                                   f"Удалить {extra} лишних файлов (оставить по 1 в каждой "
                                   f"из {len(self.dupgroups)} групп)?"):
            return
        n = dupes.delete_extras(self.dupgroups)
        _log.info("deleted %d duplicate files", n)
        messagebox.showinfo("Grabber", f"Удалено файлов: {n}")
        self.duptree.delete(*self.duptree.get_children())
        self.dupgroups = []
        self.btn_dupdel.configure(state="disabled")
        self.var_dup_status.set(f"удалено {n}")

    def _build_logins(self, frm):
        top = ttk.Frame(frm)
        top.pack(fill="x", padx=8, pady=6)
        ttk.Label(top, wraplength=820, justify="left",
                  text="Логины и ключи по сайтам. Заполни нужные поля и нажми «Сохранить» — "
                       "хранится локально (~/.grabber_credentials.json) и подставляется "
                       "автоматически. Каждый сайт берёт свои поля.").pack(side="left")
        ttk.Button(top, text="💾 Сохранить", style="Big.TButton",
                   command=self._save_creds).pack(side="right")

        hdr = ttk.Frame(frm)
        hdr.pack(fill="x", padx=10)
        for txt, w in (("Сайт", 12), ("Логин", 14), ("User ID", 9),
                       ("API-ключ / токен", 26), ("Потоки", 6), ("Задержка с", 9)):
            ttk.Label(hdr, text=txt, width=w).pack(side="left", padx=2)

        sf = ScrollFrame(frm)
        self._scrollframes.append(sf)
        sf.pack(fill="both", expand=True, padx=8, pady=(2, 8))
        site_opts = self.cfg.get("site_opts", {}) if isinstance(self.cfg.get("site_opts"), dict) else {}
        self.site_opt_vars = {}
        # auth-needing sites first, then the rest
        order = ["rule34", "gelbooru", "sankaku", "pixiv", "danbooru", "e621",
                 "e926", "yandere", "konachan", "derpibooru", "furbooru"]
        ordered = [s for s in order if s in self.sites] + \
                  [s for s in sorted(self.sites) if s not in order]
        for name in ordered:
            saved = self.creds.get(name, {})
            vars_ = {f: tk.StringVar(value=saved.get(f, "")) for f in credentials.FIELDS}
            self.cred_vars[name] = vars_
            so = site_opts.get(name, {})
            self.site_opt_vars[name] = {
                "concurrency": tk.StringVar(value=str(so.get("concurrency", DEF_CONC))),
                "delay": tk.StringVar(value=str(so.get("delay", DEF_DELAY))),
            }
            rowf = ttk.Frame(sf.inner)
            rowf.pack(fill="x", pady=(4, 0))
            ttk.Label(rowf, text=name, width=12).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=vars_["user"], width=14).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=vars_["user_id"], width=9).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=vars_["api_key"], width=28, show="•").pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=self.site_opt_vars[name]["concurrency"], width=6).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=self.site_opt_vars[name]["delay"], width=9).pack(side="left", padx=2)
            if name == "pixiv":
                ttk.Button(rowf, text="Pixiv login", command=self._pixiv_login).pack(side="left", padx=4)
            hint = credentials.HINTS.get(name)
            if hint:
                ttk.Label(sf.inner, text="      " + hint, foreground="#666",
                          font=("", 9)).pack(fill="x", anchor="w")

    def _save_creds(self, silent=False):
        data = {}
        for name, vars_ in self.cred_vars.items():
            vals = {f: vars_[f].get().strip() for f in credentials.FIELDS}
            if any(vals.values()):
                data[name] = {k: v for k, v in vals.items() if v}
        self.creds = data
        ok = credentials.save(data)
        self._refresh_site_cfg()  # pick up edited threads/delay
        self._save_settings()  # also persist per-site threads/delay
        if not silent:
            if ok:
                messagebox.showinfo("Логины", f"Сохранено: {credentials.path()}")
            else:
                messagebox.showerror("Логины", "Не удалось сохранить файл.")

    # ---- small helpers ---------------------------------------------------
    def _browse(self):
        d = filedialog.askdirectory()
        if d:
            self.var_out.set(d)

    def _int(self, var, default):
        try:
            return int(var.get())
        except (ValueError, tk.TclError):
            return default

    def _auth_for(self, site_name):
        """Per-site credentials (safe to read from any thread — plain dict)."""
        return credentials.for_site(self.creds, site_name)

    def _opts(self, limit):
        # No auth here — it's injected per-site (each site has its own login).
        score = self.var_score.get().strip()
        return GrabOptions(
            tags=self.var_tags.get().split(),
            output=self.var_out.get() or "downloads",
            limit=limit, per_page=0, delay=1.0,
            min_score=int(score) if score else None,
            tag_mode=self.var_tagmode.get(),
            tag_subfolder=self.var_subfolder.get(),
            dedup=self.var_dedup.get(),
            verify_md5=getattr(self, "var_verify", None).get() if hasattr(self, "var_verify") else False,
            blacklist=self.var_blacklist.get().split(),
            filters=self._filter_dict(),
        )

    def _filter_dict(self):
        rating = self.var_rating.get() if hasattr(self, "var_rating") else "любой"
        sort_map = {"новые": "new", "score": "score", "случайно": "random"}
        return {
            "rating": "" if rating == "любой" else rating,
            "min_w": self._int(self.var_minw, 0) if hasattr(self, "var_minw") else 0,
            "min_h": self._int(self.var_minh, 0) if hasattr(self, "var_minh") else 0,
            "sort": sort_map.get(self.var_sort.get() if hasattr(self, "var_sort") else "", ""),
        }

    def _apply_filters(self, site_opts, name):
        """Append per-engine filter tokens to the tags for one site."""
        if not site_opts.filters:
            return site_opts
        eng = self.sites[name].engine_name
        toks = filter_tokens(eng, **site_opts.filters)
        if toks:
            return replace(site_opts, tags=list(site_opts.tags) + toks)
        return site_opts

    def _selected_sites(self):
        return [name for name, v in self.var_sites.items() if v.get()]

    # ---- search ----------------------------------------------------------
    def _do_search(self):
        tags = self.var_tags.get().split()
        sites = self._selected_sites()
        if not sites:
            messagebox.showwarning("Grabber", "Выбери хотя бы один сайт.")
            return
        if not tags:
            messagebox.showwarning("Grabber", "Введи хотя бы один тег.")
            return
        self._save_settings()
        self.cancel.clear()
        self.results = []
        self._thumbs.clear()
        self.clients = {}
        self._summary = {}
        self.var_summary.set("")
        self.preview.clear()
        self.btn_search.configure(state="disabled")
        self.btn_to_dl.configure(state="disabled")
        self.btn_stop_search.configure(state="normal")
        self.var_search_status.set("поиск…")
        # Build options HERE, on the Tk thread — reading Tk variables from a
        # worker thread is unsafe and was causing silent failures.
        # Preview is always a small fixed sample, regardless of the limit field.
        opts = self._opts(PREVIEW_PER_SITE)

        threading.Thread(target=self._search_worker, args=(sites, opts), daemon=True).start()

    def _search_worker(self, sites, opts):
        pool = ThreadPoolExecutor(max_workers=6)
        total = 0
        for name in sites:
            if self.cancel.is_set():
                break
            site = self.sites[name]
            site_opts = replace(opts, auth=self._auth_for(name), delay=self._site_opts(name)[1])
            site_opts = self._apply_filters(site_opts, name)
            if name in NEEDS_KEY and not site_opts.auth.get("api_key"):
                self.events.put(("site_result", name,
                                 "нужен API-ключ + User ID — вкладка «Логины / ключи»"))
                continue
            try:
                client, dl_headers = build_session(site, site_opts)
                self.clients[name] = (client, dl_headers)
            except Exception as exc:  # e.g. pixiv without token
                self.events.put(("site_result", name, f"ошибка: {_friendly_err(exc)}"))
                continue
            try:
                posts = search(site, site_opts, cancel=self.cancel)
            except Exception as exc:  # noqa: BLE001
                self.events.put(("site_result", name, f"ошибка: {_friendly_err(exc)}"))
                continue
            self.events.put(("site_result", name, f"{len(posts)} найдено"))
            for post in posts:
                if self.cancel.is_set():
                    break
                idx = len(self.results)
                self.results.append(post)
                total += 1
                self.events.put(("thumb_cell", idx, post))
                if post.preview_url and _HAS_PIL:
                    pool.submit(self._load_thumb, idx, post, name)
            self.events.put(("search_progress", total))
        pool.shutdown(wait=False)
        self.events.put(("search_done", total))

    def _load_thumb(self, idx, post, site_name):
        try:
            client, dl_headers = self.clients[site_name]
            data = fetch_bytes(client, post.preview_url, dl_headers)
            import io
            img = Image.open(io.BytesIO(data))
            img.thumbnail((THUMB, THUMB))
            self.events.put(("thumb_img", idx, img))
        except Exception:
            pass  # leave the text placeholder

    # ---- downloads -------------------------------------------------------
    def _add_to_downloads(self):
        # Full fetch (not just the 10 preview thumbnails): for each selected site
        # search up to the user's limit (0 = ALL pages) and queue everything.
        sites = self._selected_sites()
        tags = self.var_tags.get().split()
        if not sites or not tags:
            messagebox.showwarning("Grabber", "Выбери сайт(ы) и введи теги.")
            return
        self._save_settings()
        self.cancel.clear()
        opts = self._opts(self._int(self.var_limit, 0))  # 0 = all
        self.btn_to_dl.configure(state="disabled")
        self.nb.select(self.tab_dl)
        self.var_dl_status.set("сбор полного списка…")
        threading.Thread(target=self._adddl_worker, args=(sites, opts), daemon=True).start()

    def _adddl_worker(self, sites, opts):
        tagstr = " ".join(opts.tags)
        for name in sites:
            if self.cancel.is_set():
                break
            site = self.sites[name]
            site_opts = replace(opts, auth=self._auth_for(name), delay=self._site_opts(name)[1])
            site_opts = self._apply_filters(site_opts, name)
            if name in NEEDS_KEY and not site_opts.auth.get("api_key"):
                self.events.put(("site_result", name,
                                 "нужен API-ключ + User ID — вкладка «Логины / ключи»"))
                continue
            try:
                if name not in self.clients:
                    self.clients[name] = build_session(site, site_opts)
            except Exception as exc:  # noqa: BLE001
                self.events.put(("site_result", name, f"ошибка: {_friendly_err(exc)}"))
                continue
            try:
                posts = search(site, site_opts, cancel=self.cancel)
            except Exception as exc:  # noqa: BLE001
                self.events.put(("site_result", name, f"ошибка: {_friendly_err(exc)}"))
                continue
            self.events.put(("site_result", name, f"{len(posts)} в очередь"))
            if posts:
                # One job per (tag-query × site).
                self.events.put(("job_add", name, tagstr, posts))
        self.events.put(("queue_filled", 0))

    def _add_job(self, site, tags, posts):
        jidx = len(self.jobs)
        self.jobs.append({"site": site, "tags": tags, "posts": posts,
                          "statuses": ["queued"] * len(posts),
                          "done": 0, "fail": 0, "active": 0, "total": len(posts)})
        self._dl_cnt["total"] += len(posts)
        self.jobtree.insert("", "end", iid=str(jidx),
                            values=(SYM["queued"], site, tags, f"0/{len(posts)}"))

    def _on_job_select(self, _evt=None):
        sel = self.jobtree.selection()
        if not sel:
            return
        jidx = int(sel[0])
        self._sel_job = jidx
        self._render_job_images(jidx)

    def _render_job_images(self, jidx):
        self.tree.delete(*self.tree.get_children())
        job = self.jobs[jidx]
        errors_only = getattr(self, "var_errors_only", None) and self.var_errors_only.get()
        shown = 0
        for lidx in range(len(job["posts"])):
            if shown >= self.IMG_CAP:
                self.tree.insert("", "end", values=("…", "…(показаны не все)"))
                break
            st = job["statuses"][lidx]
            if errors_only and st != "fail":
                continue
            post = job["posts"][lidx]
            name = f"{post.site}_{post.name}.{post.ext}"
            tags = (st,) if st in ("done", "fail") else ()
            self.tree.insert("", "end", iid=str(lidx),
                             values=(SYM.get(st, "○"), name), tags=tags)
            shown += 1

    def _clear_downloads(self):
        if self.dl_worker and self.dl_worker.is_alive():
            messagebox.showwarning("Grabber", "Сначала останови загрузку.")
            return
        self.jobs = []
        self._sel_job = None
        self._dl_cnt = {"done": 0, "fail": 0, "active": 0, "total": 0}
        self.jobtree.delete(*self.jobtree.get_children())
        self.tree.delete(*self.tree.get_children())
        self.dl_bar.configure(value=0)
        self.var_dl_count.set("0 / 0")
        self.var_dl_speed.set("")
        self.btn_pause.configure(state="disabled", text="⏸ Пауза")
        self.var_dl_status.set("очередь пуста")
        queuestore.clear()

    def _refresh_site_cfg(self):
        """Read per-site (concurrency, delay) from the Tk vars into a plain dict.

        Must run on the Tk thread. Workers read the cached dict — reading Tk
        variables from a background thread silently kills the worker.
        """
        cache = {}
        for name, v in getattr(self, "site_opt_vars", {}).items():
            try:
                conc = max(1, int(v["concurrency"].get()))
            except Exception:
                conc = DEF_CONC
            try:
                delay = max(0.0, float(v["delay"].get()))
            except Exception:
                delay = DEF_DELAY
            cache[name] = (conc, delay)
        self._site_cfg_cache = cache

    def _site_opts(self, name):
        """Per-site (concurrency, delay); thread-safe (reads a cached dict)."""
        return getattr(self, "_site_cfg_cache", {}).get(name, (DEF_CONC, DEF_DELAY))

    def _start_downloads(self):
        if self.dl_worker and self.dl_worker.is_alive():
            return
        if not self.jobs:
            messagebox.showinfo("Grabber", "Список пуст. Сначала найди и добавь картинки.")
            return
        self.cancel.clear()
        self.pause.clear()
        with self._bytes_lock:
            self._bytes = 0
        self._spd_last = (time.monotonic(), 0)
        # Read per-site (concurrency, delay) HERE on the Tk thread (reading Tk
        # vars off-thread silently kills the worker) and pass plain values down.
        self._site_cfg = {}
        self._site_sema = {}
        for job in self.jobs:
            name = job["site"]
            if name not in self._site_cfg:
                self._site_cfg[name] = self._site_opts(name)
                self._site_sema[name] = threading.Semaphore(self._site_cfg[name][0])
        self.btn_download.configure(state="disabled")
        self.btn_pause.configure(state="normal", text="⏸ Пауза")
        self.btn_stop_dl.configure(state="normal")
        opts = self._opts(0)
        self.dl_worker = threading.Thread(target=self._download_worker, args=(opts,), daemon=True)
        self.dl_worker.start()

    def _download_worker(self, opts):
        total_workers = sum(self._site_cfg.get(j["site"], (DEF_CONC, DEF_DELAY))[0]
                            for j in self.jobs)
        pool = ThreadPoolExecutor(max_workers=max(min(total_workers, 32), 4))
        futures = []
        for jidx, job in enumerate(self.jobs):
            for lidx, post in enumerate(job["posts"]):
                if job["statuses"][lidx] in ("done", "skip"):
                    continue
                futures.append(pool.submit(self._download_one_job, jidx, lidx,
                                           post, job["site"], opts))
        for f in futures:
            f.result()
        pool.shutdown(wait=True)
        self.events.put(("dl_done",))

    def _download_one_job(self, jidx, lidx, post, site_name, opts):
        if self.cancel.is_set():
            return
        # honor pause
        while self.pause.is_set() and not self.cancel.is_set():
            time.sleep(0.2)
        if self.cancel.is_set():
            return
        site = self.sites[site_name]
        client, dl_headers = self.clients.get(site_name, (None, None))
        if client is None:
            try:
                _, delay = self._site_cfg.get(site_name, (DEF_CONC, DEF_DELAY))
                client, dl_headers = build_session(
                    site, replace(opts, auth=self._auth_for(site_name), delay=delay))
                self.clients[site_name] = (client, dl_headers)
            except Exception:  # noqa: BLE001
                self.events.put(("job_status", jidx, lidx, "fail"))
                return
        out = opts.output
        if opts.tag_subfolder:
            tag = opts.subfolder_tag or (opts.tags[0] if opts.tags else "")
            out = resolve_subfolder(out, tag)
        dest = os.path.join(out, post.filename(opts.filename))
        self.events.put(("job_status", jidx, lidx, "downloading"))

        # count bytes for the speed meter (cheap, no Tk events)
        seen = [0]
        def on_progress(done, total):
            d = done - seen[0]
            seen[0] = done
            if d > 0:
                with self._bytes_lock:
                    self._bytes += d

        sema = self._site_sema.get(site_name)
        if sema:
            sema.acquire()
        try:
            status = download_post(client, post, dest, dl_headers, cancel=self.cancel,
                                   on_progress=on_progress, tag_mode=opts.tag_mode,
                                   verify=opts.verify_md5)
        finally:
            if sema:
                sema.release()
        self.events.put(("job_status", jidx, lidx, status))

    def _toggle_pause(self):
        if self.pause.is_set():
            self.pause.clear()
            self.btn_pause.configure(text="⏸ Пауза")
            self.var_dl_status.set("продолжаю…")
        else:
            self.pause.set()
            self.btn_pause.configure(text="▶ Продолжить")
            self.var_dl_status.set("пауза")

    def _retry_failed(self):
        if self.dl_worker and self.dl_worker.is_alive():
            messagebox.showinfo("Grabber", "Дождись окончания или останови текущую загрузку.")
            return
        n = 0
        for jidx, job in enumerate(self.jobs):
            for lidx, st in enumerate(job["statuses"]):
                if st == "fail":
                    job["statuses"][lidx] = "queued"
                    n += 1
            job["fail"] = 0
        if not n:
            messagebox.showinfo("Grabber", "Нет ошибок для повтора.")
            return
        # recompute counters
        self._dl_cnt["fail"] = 0
        self._dl_cnt["done"] = sum(1 for j in self.jobs for s in j["statuses"]
                                   if s in ("done", "skip"))
        if self._sel_job is not None:
            self._render_job_images(self._sel_job)
        self.var_dl_status.set(f"повтор {n} ошибок…")
        self._start_downloads()

    def _refilter_images(self):
        if self._sel_job is not None:
            self._render_job_images(self._sel_job)

    def _tick_speed(self):
        now = time.monotonic()
        with self._bytes_lock:
            cur = self._bytes
        t0, b0 = self._spd_last
        dt = now - t0
        if dt >= 0.8:
            speed = (cur - b0) / dt  # bytes/s
            self._spd_last = (now, cur)
            running = self.dl_worker and self.dl_worker.is_alive()
            if running and speed > 1:
                c = self._dl_cnt
                remaining = max(c["total"] - c["done"] - c["fail"], 0)
                done = max(c["done"], 1)
                avg = cur / done if done else 0
                eta = (remaining * avg / speed) if speed > 0 and avg > 0 else 0
                self.var_dl_speed.set(f"{_human(speed)}/с · ETA {_fmt_eta(eta)}")
            elif not running:
                self.var_dl_speed.set("")
        # periodic queue autosave so a crash mid-download loses little progress
        if self.dl_worker and self.dl_worker.is_alive():
            if now - getattr(self, "_last_qsave", 0) > 30:
                self._last_qsave = now
                self._save_queue()
        try:
            self.root.after(1000, self._tick_speed)
        except tk.TclError:
            pass

    # ---- queue persistence / resume --------------------------------------
    def _save_queue(self, sync=False):
        # Debounced background save: coalesce rapid calls and never block the UI
        # (a 50k-post queue is a big JSON write). sync=True forces an immediate
        # blocking write (used on close).
        if sync:
            try:
                queuestore.save(self.jobs) if self.jobs else queuestore.clear()
            except Exception as exc:  # noqa: BLE001
                _log.warning("queue save failed: %s", exc)
            return
        self._qdirty = True
        if not getattr(self, "_qsaving", False):
            self._qsaving = True
            threading.Thread(target=self._qsave_loop, daemon=True).start()

    def _qsave_loop(self):
        while getattr(self, "_qdirty", False):
            self._qdirty = False
            try:
                snapshot = list(self.jobs)  # shallow snapshot of the job list
                queuestore.save(snapshot) if snapshot else queuestore.clear()
            except Exception as exc:  # noqa: BLE001
                _log.warning("queue save failed: %s", exc)
            time.sleep(3)  # coalesce further changes into one write
        self._qsaving = False

    def _maybe_resume_queue(self):
        try:
            saved = queuestore.load()
        except Exception:
            saved = []
        if not saved:
            return
        unfinished = queuestore.unfinished_count(saved)
        if not unfinished:
            queuestore.clear()
            return
        total = sum(j["total"] for j in saved)
        if messagebox.askyesno(
                "Grabber",
                f"Найдена незавершённая очередь: {total} картинок, не скачано {unfinished}.\n"
                "Продолжить эту очередь?"):
            self.jobs = saved
            self._dl_cnt = {
                "done": sum(j["done"] for j in saved),
                "fail": sum(j["fail"] for j in saved),
                "active": 0, "total": total}
            self.jobtree.delete(*self.jobtree.get_children())
            for jidx, job in enumerate(saved):
                fin = job["done"] + job["fail"]
                sym = "✓" if fin >= job["total"] else SYM["queued"]
                self.jobtree.insert("", "end", iid=str(jidx),
                                    values=(sym, job["site"], job["tags"],
                                            f"{job['done']}/{job['total']}"))
            self._refresh_dl_counts()
            self.nb.select(self.tab_dl)
        else:
            queuestore.clear()

    # ---- update check ----------------------------------------------------
    def _check_updates(self):
        def work():
            res = updater.check(__version__)
            self.events.put(("update_result", res))
        threading.Thread(target=work, daemon=True).start()

    def _show_update_result(self, res):
        if not res.get("ok"):
            messagebox.showwarning("Обновление",
                                   f"Не удалось проверить: {res.get('error', '?')}")
            return
        if res.get("newer"):
            import webbrowser
            if messagebox.askyesno(
                    "Обновление",
                    f"Доступна новая версия {res['latest']} (у тебя v{__version__}).\n"
                    "Открыть страницу загрузки?"):
                try:
                    webbrowser.open(res.get("url") or "")
                except Exception:
                    pass
        else:
            messagebox.showinfo("Обновление", f"У тебя последняя версия (v{__version__}).")

    # ---- pixiv login -----------------------------------------------------
    def _pixiv_login(self):
        import webbrowser
        from .pixiv_auth import build_login_url, exchange_code
        url, verifier = build_login_url()
        try:
            webbrowser.open(url)
        except Exception:
            pass
        messagebox.showinfo(
            "Pixiv login",
            "Открывается страница входа Pixiv.\n\n"
            "Открой инструменты разработчика (F12) → вкладка Network, включи "
            "'Preserve log', войди в аккаунт, найди запрос вида\n"
            "    pixiv://account/login?code=...\n"
            "и скопируй значение 'code'. Затем вставь его на следующем шаге.")
        code = simpledialog.askstring("Pixiv login", "Вставь значение 'code':")
        if not code:
            return
        try:
            token = exchange_code(code, verifier)
        except Exception as exc:  # noqa: BLE001
            messagebox.showerror("Pixiv login", f"Не получилось: {exc}")
            return
        # Fill the pixiv api_key field on the logins tab and persist it.
        if "pixiv" in self.cred_vars:
            self.cred_vars["pixiv"]["api_key"].set(token)
        self._save_creds(silent=True)
        if "pixiv" in self.var_sites:
            self.var_sites["pixiv"].set(True)
        messagebox.showinfo("Pixiv login", "Готово — refresh-токен сохранён на вкладке «Логины».")

    # ---- shared ----------------------------------------------------------
    def _stop(self):
        self.cancel.set()
        self.var_search_status.set("остановка…")
        self.var_dl_status.set("остановка…")

    # ---- event pump (runs on Tk thread) ----------------------------------
    def _drain(self):
        try:
            while True:
                ev = self.events.get_nowait()
                self._handle(ev)
        except queue.Empty:
            pass
        except tk.TclError:
            return  # window is being torn down
        try:
            self._after_id = self.root.after(80, self._drain)
        except tk.TclError:
            pass

    def _handle(self, ev):
        kind = ev[0]
        if kind == "thumb_cell":
            self._place_cell(ev[1], ev[2])
        elif kind == "thumb_img":
            self._set_thumb(ev[1], ev[2])
        elif kind == "search_progress":
            self.var_search_status.set(f"найдено: {ev[1]}")
        elif kind == "search_done":
            self.btn_search.configure(state="normal")
            self.btn_stop_search.configure(state="disabled")
            self.btn_to_dl.configure(state=("normal" if ev[1] else "disabled"))
            self.var_search_status.set(f"найдено: {ev[1]} (можно добавить в загрузки)")
        elif kind == "job_add":
            self._add_job(ev[1], ev[2], ev[3])
            self.var_dl_count.set(f"0 / {self._dl_cnt['total']}")
            self.var_dl_status.set(f"загрузок: {len(self.jobs)} · картинок: {self._dl_cnt['total']}")
        elif kind == "queue_filled":
            self.btn_to_dl.configure(state="normal")
            self.var_dl_count.set(f"0 / {self._dl_cnt['total']}")
            self.var_dl_status.set(
                f"загрузок: {len(self.jobs)} · картинок: {self._dl_cnt['total']} — жми «Скачать всё»")
            self._save_queue()
        elif kind == "job_status":
            self._set_job_status(ev[1], ev[2], ev[3])
        elif kind == "dl_done":
            self.btn_download.configure(state="normal")
            self.btn_stop_dl.configure(state="disabled")
            self.btn_pause.configure(state="disabled", text="⏸ Пауза")
            self.var_dl_speed.set("")
            self._refresh_dl_counts()
            self._save_queue()
        elif kind == "update_result":
            self._show_update_result(ev[1])
        elif kind == "dup_prog":
            self.var_dup_status.set(f"проверено {ev[1]} файлов · дублей {ev[2]}")
        elif kind == "dup_done":
            self._dup_done(ev[1])
        elif kind == "bulk_tstart":
            i = self._bulk_rows.get(ev[1])
            if i is not None:
                self.bulktree.set(str(i), "st", SYM["downloading"])
                self.bulktree.set(str(i), "prog", f"0% (0/{ev[2]})")
            self.var_bulk_status.set(f"{self._bulk_done}/{self._bulk_total} — {ev[1]}")
        elif kind == "bulk_tprog":
            i = self._bulk_rows.get(ev[1])
            if i is not None:
                done, total, added = ev[2], ev[3], ev[4]
                pct = int(done / max(total, 1) * 100)
                self.bulktree.set(str(i), "prog", f"{pct}% ({done}/{total})")
                self.bulktree.set(str(i), "added", f"+{added}")
        elif kind == "bulk_tdone":
            tag, added, err = ev[1], ev[2], ev[3]
            self._bulk_done += 1
            self._bulk_added += added
            i = self._bulk_rows.get(tag)
            if i is not None:
                if err:
                    self.bulktree.set(str(i), "st", SYM["fail"])
                    self.bulktree.set(str(i), "added", f"ошибка: {err}")
                    self.bulktree.item(str(i), tags=("fail",))
                else:
                    self.bulktree.set(str(i), "st", SYM["done"])
                    self.bulktree.set(str(i), "prog", "100%")
                    self.bulktree.set(str(i), "added", f"+{added} новых" if added else "0 (всё есть)")
                    self.bulktree.item(str(i), tags=("done",))
            pct = int(self._bulk_done / max(self._bulk_total, 1) * 100)
            self.bulk_bar.configure(value=self._bulk_done)
            self.var_bulk_status.set(
                f"{self._bulk_done} / {self._bulk_total} ({pct}%) · добавлено {self._bulk_added}")
        elif kind == "bulk_terr":
            print(f"[bulk] {ev[1]}: {ev[2]}")
        elif kind == "bulk_finish":
            self.btn_bulk.configure(state="normal")
            self.var_bulk_status.set(
                f"готово: {self._bulk_done}/{self._bulk_total} (100%) · добавлено {self._bulk_added}")
        elif kind == "upd_scan":
            self._upd_total = ev[1]
            self.var_upd_status.set(f"папок найдено: {ev[1]}")
            self._log_upd(f"папок-тегов найдено: {ev[1]}")
        elif kind == "upd_fstart":
            self.var_upd_status.set(
                f"[{self._upd_done_folders + 1}/{self._upd_total}] обновляю: {ev[1]} …")
        elif kind == "upd_added":
            self._upd_added += 1
        elif kind == "upd_fdone":
            self._upd_done_folders += 1
            if ev[2]:
                self._log_upd(f"  {ev[1]}: +{ev[2]} новых")
        elif kind == "upd_ferr":
            self._log_upd(f"  {ev[1]}: ошибка — {ev[2]}")
        elif kind == "upd_finish":
            self.btn_update.configure(state="normal")
            self.var_upd_status.set(
                f"готово: добавлено {self._upd_added} (папок {self._upd_done_folders})")
            self._log_upd(f"--- готово: всего добавлено {self._upd_added} ---")
        elif kind == "site_result":
            self._summary[ev[1]] = ev[2]
            self.var_summary.set("   ".join(f"{k}: {v}" for k, v in self._summary.items()))
            print(f"[{ev[1]}] {ev[2]}")
        elif kind == "log":
            print(ev[1])
            self.var_search_status.set(ev[1])

    # preview grid placement (4 columns)
    def _place_cell(self, idx, post):
        cols = 6
        cell = ttk.Frame(self.preview.inner, relief="groove", borderwidth=1)
        cell.grid(row=idx // cols, column=idx % cols, padx=4, pady=4, sticky="n")
        ph = tk.Label(cell, text=f"{post.site}\n{post.id}", width=16, height=8,
                      anchor="center", justify="center")
        ph.pack()
        ttk.Label(cell, text=f"{post.site} · {post.score}▲",
                  font=("", 9)).pack()
        self._thumbs[idx] = {"label": ph, "photo": None}

    def _set_thumb(self, idx, pil_img):
        ref = self._thumbs.get(idx)
        if not ref:
            return
        photo = ImageTk.PhotoImage(pil_img)
        ref["photo"] = photo  # keep alive
        ref["label"].configure(image=photo, text="", width=THUMB, height=THUMB)

    def _set_job_status(self, jidx, lidx, status):
        job = self.jobs[jidx]
        old = job["statuses"][lidx]
        if old in ("done", "skip", "fail"):
            return  # already finalized
        # normalize the stored value: ok/skip -> "done" (consistent with resume,
        # retry, and queue persistence which look for "done"/"skip").
        norm = "done" if status in ("ok", "skip") else status
        job["statuses"][lidx] = norm
        c = self._dl_cnt
        if status == "downloading":
            job["active"] += 1
            c["active"] += 1
        else:  # done | skip | fail
            if old == "downloading":
                job["active"] -= 1
                c["active"] -= 1
            if status == "fail":
                job["fail"] += 1
                c["fail"] += 1
            else:
                job["done"] += 1
                c["done"] += 1
            # update the job row
            finished = job["done"] + job["fail"]
            sym = "✓" if finished >= job["total"] else SYM["downloading"]
            jtags = ("fail",) if job["fail"] and finished >= job["total"] else (
                ("done",) if finished >= job["total"] else ())
            self.jobtree.set(str(jidx), "st", sym)
            self.jobtree.set(str(jidx), "prog", f"{job['done']}/{job['total']}")
            if jtags:
                self.jobtree.item(str(jidx), tags=jtags)
            # update the per-image row only if this job is on screen and shown
            if self._sel_job == jidx and lidx < self.IMG_CAP:
                iid = str(lidx)
                if self.tree.exists(iid):
                    self.tree.set(iid, "st", SYM.get(norm, "○"))
                    self.tree.item(iid, tags=("done",) if status != "fail" else ("fail",))
        self._refresh_dl_counts()

    def _dup_done(self, groups):
        self.dupgroups = groups
        self.btn_dupscan.configure(state="normal")
        for gi, group in enumerate(groups):
            parent = self.duptree.insert("", "end", text=f"Группа {gi + 1} — {len(group)} копий")
            for path in group:
                self.duptree.insert(parent, "end", text=path)
        extra = sum(len(g) - 1 for g in groups)
        self.btn_dupdel.configure(state=("normal" if groups else "disabled"))
        self.var_dup_status.set(f"найдено групп: {len(groups)}, лишних файлов: {extra}")

    def _refresh_dl_counts(self):
        c = self._dl_cnt
        self.var_dl_count.set(f"{c['done']} / {c['total']}")
        self.dl_bar.configure(maximum=max(c["total"], 1), value=c["done"] + c["fail"])
        self.var_dl_status.set(
            f"скачано {c['done']} · качается {c['active']} · ошибок {c['fail']}")


def run() -> int:
    logsetup.setup()
    logsetup.get().info("Grabber %s starting", __version__)
    root = tk.Tk()
    GrabberGUI(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(run())
