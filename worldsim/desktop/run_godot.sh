#!/usr/bin/env bash
# run_godot.sh — «сразу запустить» десктоп-приложение Worldforge (Godot, не HTML).
# Делает всё одной командой: находит или СКАЧИВАЕТ Godot 4.3, добывает godot-cpp,
# собирает GDExtension и запускает проект. Linux/macOS.
#
#   ./desktop/run_godot.sh            # запустить приложение
#   GODOT=/path/to/godot ./desktop/run_godot.sh   # использовать свой Godot
#   ./desktop/run_godot.sh --editor   # открыть в редакторе Godot (F5 для запуска)
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
VER="4.3-stable"
PROJ="godot_port/worldforge"
EDITOR=0; [ "${1:-}" = "--editor" ] && EDITOR=1

ncpu(){ getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4; }
have(){ command -v "$1" >/dev/null 2>&1; }

# 1) найти Godot
find_godot(){
  [ -n "${GODOT:-}" ] && { echo "$GODOT"; return; }
  for c in godot godot4 Godot; do have "$c" && { command -v "$c"; return; }; done
  local d; d=$(ls -1 "$ROOT/.godot/"Godot* 2>/dev/null | head -1 || true)
  [ -n "$d" ] && echo "$d"
}

# 2) скачать Godot, если не найден (официальные релизы GitHub, HTTPS)
download_godot(){
  local os arch asset bin
  os=$(uname -s); arch=$(uname -m)
  case "$os" in
    Linux)  [ "$arch" = "aarch64" -o "$arch" = "arm64" ] && asset="Godot_v${VER}_linux.arm64.zip" || asset="Godot_v${VER}_linux.x86_64.zip" ;;
    Darwin) asset="Godot_v${VER}_macos.universal.zip" ;;
    *) echo "  Автоскачивание не поддержано для $os — задайте GODOT=/путь/к/godot" >&2; return 1 ;;
  esac
  have curl || { echo "  Нужен curl для скачивания Godot." >&2; return 1; }
  have unzip || { echo "  Нужен unzip." >&2; return 1; }
  mkdir -p "$ROOT/.godot"
  echo "  Скачиваю Godot $VER ($asset) ..."
  curl -sSL --fail -o "$ROOT/.godot/godot.zip" \
    "https://github.com/godotengine/godot/releases/download/${VER}/${asset}"
  unzip -o -q "$ROOT/.godot/godot.zip" -d "$ROOT/.godot"; rm -f "$ROOT/.godot/godot.zip"
  if [ "$os" = "Darwin" ]; then
    bin="$ROOT/.godot/Godot.app/Contents/MacOS/Godot"
  else
    bin=$(ls -1 "$ROOT/.godot/"Godot_v*"" 2>/dev/null | grep -v '\.zip$' | head -1)
  fi
  [ -n "$bin" ] && chmod +x "$bin" && echo "$bin"
}

# 3) собрать GDExtension, если её ещё нет
build_ext(){
  if ls "$PROJ"/bin/libworldforge.*.so >/dev/null 2>&1 || \
     ls "$PROJ"/bin/libworldforge.*.dylib >/dev/null 2>&1 || \
     ls -d "$PROJ"/bin/*.framework >/dev/null 2>&1; then return 0; fi
  have scons || { echo "  Нужен SCons: pip install scons" >&2; return 1; }
  local plat; case "$(uname -s)" in Linux) plat=linux;; Darwin) plat=macos;; *) plat=linux;; esac
  echo "  Готовлю godot-cpp ..."; bash godot_port/fetch_godot_cpp.sh 4.3
  echo "  Сборка расширения ($plat, template_debug) ..."
  ( cd godot_port/gdextension && scons platform=$plat target=template_debug -j"$(ncpu)" )
}

GODOT=$(find_godot || true)
if [ -z "$GODOT" ]; then echo "[1/3] Godot не найден — скачиваю..."; GODOT=$(download_godot); fi
[ -n "$GODOT" ] || { echo "Не удалось получить Godot. Установите его или задайте GODOT=..."; exit 1; }
echo "[1/3] Godot: $GODOT"
echo "[2/3] Расширение:"; build_ext
echo "[3/3] Запуск $PROJ ..."
"$GODOT" --path "$PROJ" --import >/dev/null 2>&1 || true   # первичный импорт ассетов
if [ "$EDITOR" = "1" ]; then exec "$GODOT" --editor --path "$PROJ"; else exec "$GODOT" --path "$PROJ"; fi
