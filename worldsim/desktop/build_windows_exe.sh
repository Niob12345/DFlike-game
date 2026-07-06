#!/usr/bin/env bash
# build_windows_exe.sh — собрать САМОДОСТАТОЧНЫЙ Worldforge.exe для Windows,
# кросс-компиляцией из Linux (без Windows-машины). Нужны: MinGW-w64
# (x86_64-w64-mingw32-g++), scons, curl, unzip. Скачивает Godot 4.3 (редактор
# для headless-экспорта) и export-templates, собирает Windows-DLL расширения и
# экспортирует .exe в godot_port/worldforge/dist/.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
VER="4.3-stable"; PROJ="godot_port/worldforge"
ncpu(){ getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4; }
command -v x86_64-w64-mingw32-g++ >/dev/null || { echo "Нужен MinGW-w64 (apt install mingw-w64)"; exit 1; }
command -v scons >/dev/null || { echo "Нужен scons (pip install scons)"; exit 1; }

echo "[1/5] godot-cpp"; bash godot_port/fetch_godot_cpp.sh 4.3
echo "[2/5] Windows-DLL расширения (mingw)"
( cd godot_port/gdextension && scons platform=windows target=template_release use_mingw=yes -j"$(ncpu)" )

GB=$(ls "$ROOT/.godot/"Godot_v*_linux* 2>/dev/null | grep -v zip | head -1 || true)
if [ -z "$GB" ]; then
  echo "[3/5] скачиваю Godot $VER (linux редактор для экспорта)"
  mkdir -p "$ROOT/.godot"
  curl -sSL --fail -o "$ROOT/.godot/g.zip" "https://github.com/godotengine/godot/releases/download/${VER}/Godot_v${VER}_linux.x86_64.zip"
  unzip -o -q "$ROOT/.godot/g.zip" -d "$ROOT/.godot"; rm -f "$ROOT/.godot/g.zip"
  GB=$(ls "$ROOT/.godot/"Godot_v*_linux* | grep -v zip | head -1); chmod +x "$GB"
fi
echo "[3/5] Godot: $GB"

TPL="$HOME/.local/share/godot/export_templates/${VER/stable/stable}"; TPL="$HOME/.local/share/godot/export_templates/4.3.stable"
if [ ! -f "$TPL/windows_release_x86_64.exe" ]; then
  echo "[4/5] скачиваю export-templates (~1 ГБ)"
  curl -sSL --fail -o /tmp/templates.tpz "https://github.com/godotengine/godot/releases/download/${VER}/Godot_v${VER}_export_templates.tpz"
  unzip -o -q /tmp/templates.tpz -d /tmp/tpl; mkdir -p "$TPL"; cp /tmp/tpl/templates/* "$TPL"/; rm -rf /tmp/templates.tpz /tmp/tpl
fi
echo "[4/5] templates: $TPL"

echo "[5/5] экспорт .exe"
mkdir -p "$PROJ/dist"
"$GB" --headless --path "$PROJ" --import >/dev/null 2>&1 || true
"$GB" --headless --path "$PROJ" --export-release "Windows Desktop" dist/Worldforge.exe
echo "Готово: $PROJ/dist/Worldforge.exe (+ .dll рядом). Держите оба файла в одной папке."
