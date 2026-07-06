"""GUI-logic tests.

Pure-logic helpers always run. The full GUI smoke runs only when Tkinter and a
display are available (e.g. `xvfb-run python3 grabber/tests/test_gui.py`); it is
skipped otherwise so the normal test run stays headless-safe.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(__file__))))


def test_human_and_eta():
    from grabber.util import human, fmt_eta
    assert human(512) == "512 Б"
    assert human(1536) == "1.5 КБ"
    assert human(5 * 1024 * 1024) == "5.0 МБ"
    assert fmt_eta(0) == "—"
    assert fmt_eta(45) == "45с"
    assert fmt_eta(3725).startswith("1ч")


def test_friendly_err():
    from grabber.util import friendly_err
    assert "вход" in friendly_err(Exception("403 Client Error: Forbidden"))
    assert "тег" in friendly_err(Exception("You cannot search for more than 2 tags"))


def _have_gui():
    try:
        import tkinter as tk  # noqa: F401
    except Exception:
        return False
    return bool(os.environ.get("DISPLAY"))


def test_gui_smoke():
    if not _have_gui():
        print("SKIP test_gui_smoke (no tkinter/display)")
        return
    import tkinter as tk
    import grabber.gui as g
    from grabber.models import Post

    g.build_session = lambda site, opts: (object(), {})
    g.download_post = lambda *a, **k: "ok"
    root = tk.Tk()
    app = g.GrabberGUI(root)
    app._maybe_resume_queue = lambda: None
    root.update_idletasks(); root.update()
    assert len(app.nb.tabs()) == 6  # search, downloads, bulk, update, dupes, logins

    # filters translate into query tokens
    app.var_rating.set("safe"); app.var_sort.set("score")
    f = app._filter_dict()
    assert f["rating"] == "safe" and f["sort"] == "score"

    # a job flows through the grouped download model
    posts = [Post(site="danbooru", id=i, url=f"http://x/{i}.png", md5=f"m{i}") for i in range(6)]
    app._handle(("job_add", "danbooru", "art", posts))
    app._handle(("queue_filled", 0))
    assert len(app.jobtree.get_children()) == 1
    for i in range(6):
        app._handle(("job_status", 0, i, "downloading"))
        app._handle(("job_status", 0, i, "ok"))
    assert app._dl_cnt["done"] == 6
    # statuses normalized to "done" (so resume/retry counting is correct)
    assert all(s == "done" for s in app.jobs[0]["statuses"])
    root.destroy()
    print("PASS test_gui_smoke")


def _run():
    fns = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
    failed = 0
    for fn in fns:
        try:
            fn()
            print(f"PASS {fn.__name__}")
        except Exception as exc:  # noqa: BLE001
            failed += 1
            print(f"FAIL {fn.__name__}: {exc!r}")
    print(f"\n{len(fns) - failed}/{len(fns)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(_run())
