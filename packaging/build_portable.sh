#!/usr/bin/env bash
# Портативная Windows-сборка HexGuard БЕЗ Windows-машины (Linux + MinGW):
#   официальный Python для Windows (NuGet) + pygame-ce (wheel win_amd64)
#   + нативный лаунчер HexGuard.exe (packaging/launcher.c).
# Результат: dist/HexGuard-windows-x64.zip — распаковать и запустить exe.
#
# Зависимости: mingw-w64, zip, unzip, curl, pip.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="${1:-$ROOT/dist}"
PYVER="3.11.9"
APP="$WORK/HexGuard"

rm -rf "$APP"
mkdir -p "$WORK" "$APP"

echo "[1/5] Python $PYVER для Windows (NuGet)…"
curl -sL "https://api.nuget.org/v3-flatcontainer/python/$PYVER/python.$PYVER.nupkg" \
    -o "$WORK/python.nupkg"
unzip -q -o "$WORK/python.nupkg" "tools/*" -d "$WORK/pynuget"
cp -r "$WORK/pynuget/tools" "$APP/runtime"
# урезаем лишнее
(cd "$APP/runtime" && rm -rf Tools include libs \
    Lib/test Lib/idlelib Lib/tkinter Lib/turtledemo Lib/ensurepip \
    Lib/pydoc_data Lib/lib2to3 Lib/venv Lib/distutils Lib/unittest \
    Lib/site-packages Lib/turtle.py \
    DLLs/_tkinter.pyd DLLs/tcl86t.dll DLLs/tk86t.dll DLLs/_msi.pyd)

echo "[2/5] pygame-ce (win_amd64 wheel)…"
pip download pygame-ce --platform win_amd64 --python-version 311 \
    --only-binary=:all: -d "$WORK/wheels" -q
mkdir -p "$APP/runtime/Lib/site-packages"
unzip -q "$WORK"/wheels/pygame_ce-*-win_amd64.whl \
    -d "$APP/runtime/Lib/site-packages"
rm -rf "$APP/runtime/Lib/site-packages/pygame/"{examples,docs,tests}

echo "[3/5] игра и моды…"
cp -r "$ROOT/hexguard" "$APP/"
cp "$ROOT/run_game.py" "$APP/"
cp -r "$ROOT/mods" "$APP/"
rm -rf "$APP/mods/custom"
find "$APP" -name "__pycache__" -type d -exec rm -rf {} + 2>/dev/null || true

echo "[4/5] лаунчер HexGuard.exe (MinGW)…"
x86_64-w64-mingw32-gcc -municode -mwindows -O2 -s \
    -o "$APP/HexGuard.exe" "$ROOT/packaging/launcher.c"

echo "[5/5] архив…"
(cd "$WORK" && rm -f HexGuard-windows-x64.zip \
    && zip -r -9 -q HexGuard-windows-x64.zip HexGuard)
ls -la "$WORK/HexGuard-windows-x64.zip"
echo "Готово: $WORK/HexGuard-windows-x64.zip"
