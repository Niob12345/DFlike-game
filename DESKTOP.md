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
