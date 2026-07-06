# Desktop build

The grabber ships with a Tkinter GUI. There are two ways to run it as a
desktop app: directly from Python, or as a packaged standalone executable.

## Run from source

```bash
pip install -r requirements.txt
python -m grabber --gui          # or: python desktop_main.py
```

Tkinter ships with the standard CPython installers on Windows and macOS. On
Linux install it via the system package manager, e.g.
`sudo apt install python3-tk`.

## Download a prebuilt Windows .exe

Every push of a `v*` tag triggers the **Build Windows EXE** GitHub Actions
workflow (`.github/workflows/build-windows.yml`), which compiles the app on a
Windows runner and produces two things:

* **`Grabber-Setup.exe`** — a proper **Inno Setup installer** (Start-menu and
  optional desktop shortcuts, uninstaller). This is the recommended download.
* **`Grabber-windows-x64.zip`** — the bare `Grabber.exe` if you'd rather not
  install.

Both are attached to the matching
[GitHub Release](https://github.com/Niob12345/DFlike-game/releases) and pushed
to the `dist-build` branch. (For a private repo you must be signed in to GitHub
to download.) You can also run the workflow manually from the Actions tab.

> **SmartScreen note:** the build is unsigned unless a code-signing certificate
> is configured (repo secrets `SIGNING_PFX_BASE64` + `SIGNING_PASSWORD`).
> Without a cert Windows SmartScreen may warn on first run — click *More info →
> Run anyway*. There is no way around this warning without a paid certificate.

The in-app **update check** reads `version.json`, which the workflow also
publishes to the `dist-build` branch; the tokenless check only works if the
repository is public.

## Package a standalone executable (PyInstaller)

This produces a single file with no Python install required on the target
machine — `Grabber.exe` on Windows, `Grabber` on macOS/Linux.

```bash
pip install pyinstaller
# optional, for --tag-mode embed:
pip install Pillow piexif

pyinstaller grabber.spec
# -> dist/Grabber(.exe)
```

Build on the OS you want to target (PyInstaller is not a cross-compiler): build
the Windows `.exe` on Windows, the macOS app on macOS, etc.

### One-liner alternative (without the spec)

```bash
pyinstaller --noconsole --onefile --name Grabber desktop_main.py
```

## Installed console / GUI commands

Installing the project (`pip install .`) also exposes entry points:

```bash
grabber -s danbooru -l 50 landscape   # CLI
grabber-gui                           # GUI (no console window)
```

## Notes

- The GUI runs downloads on a background thread and stays responsive; the
  **Stop** button cancels cleanly (in-flight chunks abort, `.part` files are
  removed).
- Auth: put your account name in **User** and the API key / token (or Pixiv
  refresh token) in **API key / token**.
- The **Tags →** dropdown chooses how downloaded images get tagged
  (`txt` / `json` sidecars, or `embed` into image metadata).
