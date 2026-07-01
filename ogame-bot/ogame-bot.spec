# -*- mode: python ; coding: utf-8 -*-
"""PyInstaller-спека для сборки одиночного exe со всеми функциями.

Сборка (на Windows):
    pip install -r requirements.txt pyinstaller
    pyinstaller ogame-bot.spec
Результат: dist/ogame-bot.exe

Режимы simulate/plan работают полностью офлайн. Для live-режима exe при первом
запуске докачивает Chromium (playwright install), если браузер не найден.
"""
from PyInstaller.utils.hooks import collect_all, collect_submodules

datas, binaries, hiddenimports = [], [], []
for pkg in ("playwright", "yaml"):
    try:
        d, b, h = collect_all(pkg)
        datas += d
        binaries += b
        hiddenimports += h
    except Exception:
        pass
hiddenimports += collect_submodules("ogame_bot")

a = Analysis(
    ["run.py"],
    pathex=["."],
    binaries=binaries,
    datas=datas + [("config.example.yaml", ".")],
    hiddenimports=hiddenimports,
    hookspath=[],
    runtime_hooks=[],
    excludes=["pytest"],
    noarchive=False,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name="ogame-bot",
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    console=True,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
