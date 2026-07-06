# PyInstaller spec for the Grabber desktop app.
#   pip install pyinstaller
#   pyinstaller grabber.spec
# Produces a single self-contained executable in dist/ (Grabber.exe on Windows).
# The entry stub launches the Tkinter GUI directly.

block_cipher = None

a = Analysis(
    ["desktop_main.py"],
    pathex=["."],
    binaries=[],
    datas=[],
    hiddenimports=["PIL", "PIL.ImageTk", "PIL._tkinter_finder", "piexif"],
    hookspath=[],
    runtime_hooks=[],
    excludes=[],
    win_no_prefer_redirects=False,
    win_private_assemblies=False,
    cipher=block_cipher,
)
pyz = PYZ(a.pure, a.zipped_data, cipher=block_cipher)

exe = EXE(
    pyz, a.scripts, a.binaries, a.zipfiles, a.datas, [],
    name="Grabber",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    runtime_tmpdir=None,
    console=False,          # GUI app: no console window
    disable_windowed_traceback=False,
    target_arch=None,
    icon="grabber/icon.ico",
)
