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

from . import credentials
from .downloader import (GrabOptions, build_session, download_post, fetch_bytes,
                         resolve_subfolder, search, update_library)
from .sites import load_sites
from .tagging import TAG_MODES

# status symbols requested: not downloaded / downloading / downloaded
SYM = {"queued": "○", "downloading": "⟳", "done": "✓", "skip": "✓", "fail": "✗"}
PREVIEW_PER_SITE = 10   # how many thumbnails to pull per site for the preview
THUMB = 130             # thumbnail box size in px
NEEDS_KEY = {"rule34", "gelbooru"}  # API returns nothing without api_key+user_id


def _friendly_err(exc) -> str:
    """Translate a raw request/engine error into a short Russian hint."""
    msg = str(exc)
    if "403" in msg or "401" in msg:
        return "доступ запрещён — нужен вход (API-ключ/User ID или токен)"
    if "2 tags" in msg or "more than" in msg:
        return "слишком много тегов для гостя (Danbooru: максимум 2)"
    if "refresh token" in msg:
        return "нужен вход в pixiv (кнопка «Pixiv login…»)"
    if "429" in msg:
        return "слишком много запросов (rate limit) — увеличь задержку"
    return msg[:120]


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
        self.dl_items = []         # queue rows: list[dict]
        self._queued_keys = set()  # site:id already in the queue (dedup)
        self._dl_cnt = {"done": 0, "fail": 0, "active": 0}  # incremental counters
        self._upd_added = self._upd_total = self._upd_done_folders = 0
        self.clients = {}          # site name -> (HttpClient, dl_headers)
        self.dl_worker = None

        self._make_fonts()
        self._build()
        install_context_menu(self.root)
        self.root.after(80, self._drain)

    # ---- fonts (bigger everywhere) ---------------------------------------
    def _make_fonts(self):
        for name in ("TkDefaultFont", "TkTextFont", "TkMenuFont",
                     "TkHeadingFont", "TkComboboxListFont"):
            try:
                tkfont.nametofont(name).configure(size=12)
            except tk.TclError:
                pass
        style = ttk.Style()
        style.configure(".", font=("", 12))
        style.configure("TButton", font=("", 12))
        style.configure("Big.TButton", font=("", 13, "bold"), padding=6)
        style.configure("Status.TLabel", font=("", 12))
        style.configure("Treeview", font=("", 11), rowheight=26)
        style.configure("Treeview.Heading", font=("", 11, "bold"))
        self.symbol_font = tkfont.Font(size=15)

    # ---- layout ----------------------------------------------------------
    def _build(self):
        nb = ttk.Notebook(self.root)
        nb.pack(fill="both", expand=True, padx=8, pady=8)
        self.nb = nb
        self.tab_search = ttk.Frame(nb)
        self.tab_dl = ttk.Frame(nb)
        self.tab_update = ttk.Frame(nb)
        self.tab_login = ttk.Frame(nb)
        nb.add(self.tab_search, text="  Поиск  ")
        nb.add(self.tab_dl, text="  Загрузки  ")
        nb.add(self.tab_update, text="  Обновление  ")
        nb.add(self.tab_login, text="  Логины / ключи  ")
        self._build_search(self.tab_search)
        self._build_downloads(self.tab_dl)
        self._build_update(self.tab_update)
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
        ttk.Checkbutton(opts, text="Без дублей", variable=self.var_dedup).pack(side="left")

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
        self.preview.pack(fill="both", expand=True, padx=8, pady=(2, 8))

    def _build_downloads(self, frm):
        bar = ttk.Frame(frm)
        bar.pack(fill="x", padx=8, pady=6)
        self.btn_download = ttk.Button(bar, text="⬇ Скачать всё", style="Big.TButton",
                                       command=self._start_downloads)
        self.btn_download.pack(side="left")
        self.btn_stop_dl = ttk.Button(bar, text="Стоп", command=self._stop, state="disabled")
        self.btn_stop_dl.pack(side="left", padx=6)
        ttk.Button(bar, text="Очистить", command=self._clear_downloads).pack(side="left", padx=6)

        # big live progress counter
        self.var_dl_count = tk.StringVar(value="0 / 0")
        ttk.Label(bar, textvariable=self.var_dl_count,
                  font=("", 16, "bold")).pack(side="left", padx=20)
        self.dl_bar = ttk.Progressbar(bar, mode="determinate", length=200)
        self.dl_bar.pack(side="left")
        self.var_dl_status = tk.StringVar(value="очередь пуста")
        ttk.Label(bar, textvariable=self.var_dl_status, style="Status.TLabel").pack(side="right")

        # A single virtualized Treeview scales to thousands of rows smoothly
        # (the old per-row Frame+Progressbar approach lagged badly past ~1k).
        wrap = ttk.Frame(frm)
        wrap.pack(fill="both", expand=True, padx=8, pady=(4, 8))
        cols = ("st", "file", "prog")
        tv = ttk.Treeview(wrap, columns=cols, show="headings")
        tv.heading("st", text="")
        tv.heading("file", text="Файл")
        tv.heading("prog", text="Прогресс")
        tv.column("st", width=44, anchor="center", stretch=False)
        tv.column("file", width=620, anchor="w")
        tv.column("prog", width=130, anchor="center", stretch=False)
        vsb = ttk.Scrollbar(wrap, orient="vertical", command=tv.yview)
        tv.configure(yscrollcommand=vsb.set)
        vsb.pack(side="right", fill="y")
        tv.pack(side="left", fill="both", expand=True)
        tv.tag_configure("done", foreground="#2a7")
        tv.tag_configure("fail", foreground="#c33")
        self.tree = tv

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
                           cancel=self.cancel, auth_for=self._auth_for)
        except Exception as exc:  # noqa: BLE001
            self.events.put(("upd_ferr", "—", str(exc)))
        self.events.put(("upd_finish",))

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
        for txt, w in (("Сайт", 12), ("Логин", 16), ("User ID", 10), ("API-ключ / токен", 30)):
            ttk.Label(hdr, text=txt, width=w).pack(side="left", padx=2)

        sf = ScrollFrame(frm)
        sf.pack(fill="both", expand=True, padx=8, pady=(2, 8))
        # auth-needing sites first, then the rest
        order = ["rule34", "gelbooru", "sankaku", "pixiv", "danbooru", "e621",
                 "e926", "yandere", "konachan", "derpibooru", "furbooru"]
        ordered = [s for s in order if s in self.sites] + \
                  [s for s in sorted(self.sites) if s not in order]
        for name in ordered:
            saved = self.creds.get(name, {})
            vars_ = {f: tk.StringVar(value=saved.get(f, "")) for f in credentials.FIELDS}
            self.cred_vars[name] = vars_
            rowf = ttk.Frame(sf.inner)
            rowf.pack(fill="x", pady=(4, 0))
            ttk.Label(rowf, text=name, width=12).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=vars_["user"], width=16).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=vars_["user_id"], width=10).pack(side="left", padx=2)
            ttk.Entry(rowf, textvariable=vars_["api_key"], width=32, show="•").pack(side="left", padx=2)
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
            blacklist=self.var_blacklist.get().split(),
        )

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
            site_opts = replace(opts, auth=self._auth_for(name))  # per-site login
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
        self.cancel.clear()
        opts = self._opts(self._int(self.var_limit, 0))  # 0 = all
        self.btn_to_dl.configure(state="disabled")
        self.nb.select(self.tab_dl)
        self.var_dl_status.set("сбор полного списка…")
        threading.Thread(target=self._adddl_worker, args=(sites, opts), daemon=True).start()

    def _adddl_worker(self, sites, opts):
        total = 0
        for name in sites:
            if self.cancel.is_set():
                break
            site = self.sites[name]
            site_opts = replace(opts, auth=self._auth_for(name))  # per-site login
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
            for post in posts:
                if self.cancel.is_set():
                    break
                self.events.put(("queue_add", post))
                total += 1
        self.events.put(("queue_filled", total))

    def _add_one(self, post):
        key = f"{post.site}:{post.id}"
        if key in self._queued_keys:
            return
        self._queued_keys.add(key)
        idx = len(self.dl_items)
        name = f"{post.site}_{post.name}.{post.ext}"
        self.dl_items.append({"post": post, "status": "queued", "name": name})
        # One row in a single virtualized Treeview — fast even with thousands.
        self.tree.insert("", "end", iid=str(idx), values=(SYM["queued"], name, ""))

    def _clear_downloads(self):
        if self.dl_worker and self.dl_worker.is_alive():
            messagebox.showwarning("Grabber", "Сначала останови загрузку.")
            return
        self.dl_items = []
        self._queued_keys = set()
        self._dl_cnt = {"done": 0, "fail": 0, "active": 0}
        self.tree.delete(*self.tree.get_children())
        self.dl_bar.configure(value=0)
        self.var_dl_count.set("0 / 0")
        self.var_dl_status.set("очередь пуста")

    def _start_downloads(self):
        if self.dl_worker and self.dl_worker.is_alive():
            return
        if not self.dl_items:
            messagebox.showinfo("Grabber", "Очередь пуста. Сначала найди и добавь картинки.")
            return
        self.cancel.clear()
        self._dl_cnt = {"done": 0, "fail": 0, "active": 0}
        self.dl_bar.configure(maximum=max(len(self.dl_items), 1), value=0)
        self.btn_download.configure(state="disabled")
        self.btn_stop_dl.configure(state="normal")
        opts = self._opts(0)
        self.dl_worker = threading.Thread(target=self._download_worker, args=(opts,), daemon=True)
        self.dl_worker.start()

    def _download_worker(self, opts):
        pool = ThreadPoolExecutor(max_workers=max(opts.concurrency, 4))
        futures = []
        for i, item in enumerate(self.dl_items):
            if item["status"] in ("done", "skip"):
                continue
            futures.append(pool.submit(self._download_item, i, item, opts))
        for f in futures:
            f.result()
        pool.shutdown(wait=True)
        self.events.put(("dl_done",))

    def _download_item(self, i, item, opts):
        if self.cancel.is_set():
            return
        post = item["post"]
        site = self.sites[post.site]
        client, dl_headers = self.clients.get(post.site, (None, None))
        if client is None:
            try:
                client, dl_headers = build_session(site, replace(opts, auth=self._auth_for(post.site)))
                self.clients[post.site] = (client, dl_headers)
            except Exception as exc:  # noqa: BLE001
                self.events.put(("dl_status", i, "fail"))
                self.events.put(("log", f"[{post.site}] {exc}"))
                return
        out = opts.output
        if opts.tag_subfolder:
            tag = opts.subfolder_tag or (opts.tags[0] if opts.tags else "")
            out = resolve_subfolder(out, tag)
        dest = os.path.join(out, post.filename(opts.filename))
        self.events.put(("dl_status", i, "downloading"))

        # Throttle progress: emit only on ~10% steps, not every 64 KB chunk
        # (per-chunk events for 1000s of files flooded the Tk thread).
        last = [-10]

        def on_progress(done, total):
            if total > 0:
                pct = done / total * 100
                if pct - last[0] >= 10 or pct >= 100:
                    last[0] = pct
                    self.events.put(("dl_progress", i, pct))

        status = download_post(client, post, dest, dl_headers, cancel=self.cancel,
                               on_progress=on_progress, tag_mode=opts.tag_mode)
        self.events.put(("dl_status", i, status))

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
        self.root.after(80, self._drain)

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
        elif kind == "queue_add":
            self._add_one(ev[1])
            self.var_dl_count.set(f"0 / {len(self.dl_items)}")
            self.var_dl_status.set(f"в очереди: {len(self.dl_items)}")
        elif kind == "queue_filled":
            self.btn_to_dl.configure(state="normal")
            self.var_dl_count.set(f"0 / {len(self.dl_items)}")
            self.var_dl_status.set(f"в очереди: {len(self.dl_items)} — жми «Скачать всё»")
        elif kind == "dl_status":
            self._set_status(ev[1], ev[2])
        elif kind == "dl_progress":
            self.tree.set(str(ev[1]), "prog", f"{int(ev[2])}%")
        elif kind == "dl_done":
            self.btn_download.configure(state="normal")
            self.btn_stop_dl.configure(state="disabled")
            self._refresh_dl_counts()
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

    def _set_status(self, i, status):
        item = self.dl_items[i]
        old = item["status"]
        item["status"] = status
        iid = str(i)
        self.tree.set(iid, "st", SYM.get(status, "○"))
        # Incremental counters (no O(n) scans): queued -> downloading -> final.
        if status == "downloading":
            self._dl_cnt["active"] += 1
        elif status in ("done", "skip"):
            if old == "downloading":
                self._dl_cnt["active"] -= 1
            self._dl_cnt["done"] += 1
            self.tree.set(iid, "prog", "100%")
            self.tree.item(iid, tags=("done",))
        elif status == "fail":
            if old == "downloading":
                self._dl_cnt["active"] -= 1
            self._dl_cnt["fail"] += 1
            self.tree.set(iid, "prog", "ошибка")
            self.tree.item(iid, tags=("fail",))
        self._refresh_dl_counts()

    def _refresh_dl_counts(self):
        c = self._dl_cnt
        total = len(self.dl_items)
        self.var_dl_count.set(f"{c['done']} / {total}")
        self.dl_bar.configure(maximum=max(total, 1), value=c["done"] + c["fail"])
        self.var_dl_status.set(
            f"скачано {c['done']} · качается {c['active']} · ошибок {c['fail']}")


def run() -> int:
    root = tk.Tk()
    GrabberGUI(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(run())
