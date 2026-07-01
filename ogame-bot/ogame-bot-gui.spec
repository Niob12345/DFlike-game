# -*- mode: python ; coding: utf-8 -*-
"""PyInstaller-спека для десктопного приложения (GUI, windowed).

Сборка (на Windows):
    pip install -r requirements.txt pyinstaller
    pyinstaller ogame-bot-gui.spec
Результат: dist/OGame-Bot.exe (без консоли).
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
    ["app.py"],
    pathex=["."],
    binaries=binaries,
    datas=datas + [("config.example.yaml", ".")],
    hiddenimports=hiddenimports,
    excludes=["pytest"],
    noarchive=False,
)

# Встроить Chromium, если он предустановлен рядом (папка pw-browsers).
# Тогда live-режим работает без докачки браузера.
import os
if os.path.isdir("pw-browsers"):
    a.datas += Tree("pw-browsers", prefix="pw-browsers")

pyz = PYZ(a.pure)

# ВАЖНО: onedir (папка), а не onefile. С Chromium onefile ненадёжен — дочерние
# процессы браузера и crashpad не работают из временной распаковки, из-за чего
# Chrome стартует и сразу выходит. В onedir браузер лежит на диске (в _internal).
exe = EXE(
    pyz, a.scripts, [],
    exclude_binaries=True,
    name="OGame-Bot",
    debug=False, strip=False, upx=True,
    console=False,          # оконное приложение, без консоли
)
coll = COLLECT(
    exe, a.binaries, a.datas,
    strip=False, upx=True,
    name="OGame-Bot",
)
