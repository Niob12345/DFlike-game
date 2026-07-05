# -*- mode: python ; coding: utf-8 -*-
# Сборка: pyinstaller hexguard.spec  (на Windows; см. .github/workflows/build-hexguard.yml)

a = Analysis(
    ["run_game.py"],
    pathex=[],
    binaries=[],
    datas=[
        ("hexguard/data", "hexguard/data"),
        ("mods", "mods"),
    ],
    hiddenimports=[],
    hookspath=[],
    excludes=[],
    noarchive=False,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name="HexGuard",
    debug=False,
    strip=False,
    upx=False,
    console=False,
)
