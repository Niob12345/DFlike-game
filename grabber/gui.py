"""Tkinter desktop front-end for the grabber.

Pure-stdlib GUI (no extra dependencies) so it runs anywhere Python does and
packages cleanly with PyInstaller. The actual download runs on a worker thread;
progress events are funneled back to the UI through a queue and drained by a
periodic ``after`` poll, keeping the event loop responsive and cancellable.
"""
from __future__ import annotations

import queue
import threading

try:
    import tkinter as tk
    from tkinter import filedialog, messagebox, simpledialog, ttk
    from tkinter.scrolledtext import ScrolledText
except Exception as exc:  # pragma: no cover - headless environments
    raise SystemExit(f"Tkinter is not available: {exc}")

from .downloader import GrabOptions, grab
from .sites import load_sites
from .tagging import TAG_MODES


class GrabberGUI:
    def __init__(self, root: "tk.Tk") -> None:
        self.root = root
        self.root.title("Grabber — booru image downloader")
        self.root.geometry("760x600")
        self.root.minsize(640, 520)

        self.sites = load_sites()
        self.events: "queue.Queue[dict]" = queue.Queue()
        self.cancel = threading.Event()
        self.worker: threading.Thread | None = None

        self._build()
        self.root.after(100, self._drain)

    # ---- layout -----------------------------------------------------------
    def _build(self) -> None:
        pad = {"padx": 6, "pady": 4}
        frm = ttk.Frame(self.root, padding=10)
        frm.pack(fill="both", expand=True)
        frm.columnconfigure(1, weight=1)

        r = 0
        ttk.Label(frm, text="Site").grid(row=r, column=0, sticky="w", **pad)
        self.var_site = tk.StringVar(value="danbooru")
        ttk.Combobox(frm, textvariable=self.var_site, values=sorted(self.sites),
                     state="readonly", width=20).grid(row=r, column=1, sticky="w", **pad)

        r += 1
        ttk.Label(frm, text="Tags").grid(row=r, column=0, sticky="w", **pad)
        self.var_tags = tk.StringVar()
        ttk.Entry(frm, textvariable=self.var_tags).grid(row=r, column=1, columnspan=2,
                                                        sticky="ew", **pad)

        r += 1
        ttk.Label(frm, text="Output").grid(row=r, column=0, sticky="w", **pad)
        self.var_out = tk.StringVar(value="downloads")
        ttk.Entry(frm, textvariable=self.var_out).grid(row=r, column=1, sticky="ew", **pad)
        ttk.Button(frm, text="Browse…", command=self._browse).grid(row=r, column=2, **pad)

        # numeric / option row
        r += 1
        opts = ttk.Frame(frm)
        opts.grid(row=r, column=0, columnspan=3, sticky="ew", **pad)
        self.var_limit = tk.StringVar(value="50")
        self.var_conc = tk.StringVar(value="4")
        self.var_score = tk.StringVar(value="")
        self.var_delay = tk.StringVar(value="1.0")
        self.var_tagmode = tk.StringVar(value="none")
        for label, var, w in (("Limit", self.var_limit, 6), ("Threads", self.var_conc, 4),
                              ("Min score", self.var_score, 6), ("Delay s", self.var_delay, 5)):
            ttk.Label(opts, text=label).pack(side="left", padx=(0, 2))
            ttk.Entry(opts, textvariable=var, width=w).pack(side="left", padx=(0, 10))
        ttk.Label(opts, text="Tags →").pack(side="left", padx=(0, 2))
        ttk.Combobox(opts, textvariable=self.var_tagmode, values=list(TAG_MODES),
                     state="readonly", width=7).pack(side="left")

        # toggles row
        r += 1
        toggles = ttk.Frame(frm)
        toggles.grid(row=r, column=0, columnspan=3, sticky="ew", **pad)
        self.var_subfolder = tk.BooleanVar(value=False)
        self.var_dedup = tk.BooleanVar(value=True)
        ttk.Checkbutton(toggles, text="Subfolder per tag (artist)",
                        variable=self.var_subfolder).pack(side="left", padx=(0, 16))
        ttk.Checkbutton(toggles, text="Skip duplicates in folder",
                        variable=self.var_dedup).pack(side="left")

        # auth row
        r += 1
        auth = ttk.Frame(frm)
        auth.grid(row=r, column=0, columnspan=3, sticky="ew", **pad)
        self.var_user = tk.StringVar()
        self.var_key = tk.StringVar()
        ttk.Label(auth, text="User").pack(side="left", padx=(0, 2))
        ttk.Entry(auth, textvariable=self.var_user, width=16).pack(side="left", padx=(0, 10))
        ttk.Label(auth, text="API key / token").pack(side="left", padx=(0, 2))
        ttk.Entry(auth, textvariable=self.var_key, width=28, show="•").pack(side="left")
        ttk.Button(auth, text="Pixiv login…", command=self._pixiv_login).pack(side="left", padx=6)

        # buttons
        r += 1
        btns = ttk.Frame(frm)
        btns.grid(row=r, column=0, columnspan=3, sticky="w", **pad)
        self.btn_start = ttk.Button(btns, text="Download", command=self._start)
        self.btn_start.pack(side="left")
        self.btn_stop = ttk.Button(btns, text="Stop", command=self._stop, state="disabled")
        self.btn_stop.pack(side="left", padx=6)

        # progress + counters
        r += 1
        self.bar = ttk.Progressbar(frm, mode="determinate")
        self.bar.grid(row=r, column=0, columnspan=3, sticky="ew", **pad)
        r += 1
        self.var_status = tk.StringVar(value="idle")
        ttk.Label(frm, textvariable=self.var_status).grid(row=r, column=0, columnspan=3,
                                                          sticky="w", **pad)

        # log
        r += 1
        frm.rowconfigure(r, weight=1)
        self.log = ScrolledText(frm, height=14, state="disabled", wrap="none")
        self.log.grid(row=r, column=0, columnspan=3, sticky="nsew", **pad)

    # ---- actions ----------------------------------------------------------
    def _browse(self) -> None:
        d = filedialog.askdirectory()
        if d:
            self.var_out.set(d)

    def _pixiv_login(self) -> None:
        """Walk the user through the Pixiv OAuth flow and capture the token."""
        import webbrowser
        from .pixiv_auth import build_login_url, exchange_code

        url, verifier = build_login_url()
        try:
            webbrowser.open(url)
        except Exception:
            pass
        messagebox.showinfo(
            "Pixiv login",
            "A login page is opening in your browser.\n\n"
            "Open devtools -> Network ('Preserve log'), log in, then find the "
            "blocked request to:\n    pixiv://account/login?code=...\n\n"
            "Copy the 'code' value and paste it on the next screen.")
        code = simpledialog.askstring("Pixiv login", "Paste the 'code' value:")
        if not code:
            return
        try:
            token = exchange_code(code, verifier)
        except Exception as exc:  # noqa: BLE001
            messagebox.showerror("Pixiv login", f"Failed: {exc}")
            return
        self.var_key.set(token)
        self.var_site.set("pixiv")
        messagebox.showinfo("Pixiv login", "Got it — refresh token filled in.")

    def _log(self, text: str) -> None:
        self.log.configure(state="normal")
        self.log.insert("end", text + "\n")
        self.log.see("end")
        self.log.configure(state="disabled")

    def _int(self, var, default):
        try:
            return int(var.get())
        except ValueError:
            return default

    def _start(self) -> None:
        if self.worker and self.worker.is_alive():
            return
        tags = self.var_tags.get().split()
        if not tags:
            messagebox.showwarning("Grabber", "Enter at least one tag.")
            return
        site = self.sites[self.var_site.get()]
        score = self.var_score.get().strip()
        try:
            delay = float(self.var_delay.get())
        except ValueError:
            delay = 1.0
        opts = GrabOptions(
            tags=tags, output=self.var_out.get() or "downloads",
            limit=self._int(self.var_limit, 0), concurrency=self._int(self.var_conc, 4),
            min_score=int(score) if score else None, delay=delay,
            tag_mode=self.var_tagmode.get(),
            tag_subfolder=self.var_subfolder.get(), dedup=self.var_dedup.get(),
            auth={k: v for k, v in (("user", self.var_user.get()),
                                    ("api_key", self.var_key.get()),
                                    ("user_id", self.var_user.get())) if v},
        )

        self.cancel.clear()
        self.bar.configure(value=0, maximum=max(opts.limit, 1))
        self.var_status.set("starting…")
        self._log(f"--- {site.name}: {' '.join(tags)} ---")
        self.btn_start.configure(state="disabled")
        self.btn_stop.configure(state="normal")

        def run():
            try:
                grab(site, opts, progress=self.events.put, cancel=self.cancel)
            except Exception as exc:  # noqa: BLE001
                self.events.put({"type": "error", "message": str(exc)})

        self.worker = threading.Thread(target=run, daemon=True)
        self.worker.start()

    def _stop(self) -> None:
        self.cancel.set()
        self.var_status.set("stopping…")
        self.btn_stop.configure(state="disabled")

    # ---- event pump -------------------------------------------------------
    def _drain(self) -> None:
        try:
            while True:
                ev = self.events.get_nowait()
                self._handle(ev)
        except queue.Empty:
            pass
        self.root.after(100, self._drain)

    def _handle(self, ev: dict) -> None:
        kind = ev["type"]
        if kind == "page":
            self.var_status.set(f"fetching page {ev['page']}…")
        elif kind == "item":
            r = ev["result"]
            post = ev["post"]
            done = r.downloaded + r.skipped + r.failed + r.duplicates
            self.bar.configure(maximum=max(r.found, 1), value=done)
            self.var_status.set(
                f"found {r.found} · downloaded {r.downloaded} · "
                f"skipped {r.skipped} · dup {r.duplicates} · failed {r.failed}")
            mark = {"ok": "✓", "skip": "·", "dupe": "=", "fail": "✗"}[ev["status"]]
            self._log(f"{mark} {post.site}_{post.id}.{post.ext}")
        elif kind == "error":
            self._finish()
            messagebox.showerror("Grabber", ev["message"])
            self._log(f"ERROR: {ev['message']}")
        elif kind == "done":
            r = ev["result"]
            self._finish()
            self.bar.configure(value=self.bar["maximum"])
            self._log(f"--- done -> {r.output_dir}: downloaded {r.downloaded}, "
                      f"skipped {r.skipped}, dup {r.duplicates}, failed {r.failed} ---")
            self.var_status.set("done")

    def _finish(self) -> None:
        self.btn_start.configure(state="normal")
        self.btn_stop.configure(state="disabled")


def run() -> int:
    root = tk.Tk()
    GrabberGUI(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(run())
