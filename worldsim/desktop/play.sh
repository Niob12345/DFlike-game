#!/usr/bin/env bash
# play.sh — «один клик» на Linux/macOS: собрать движок, сгенерировать мир и открыть
# политическую карту во времени в браузере (через локальный сервер — нужно для
# автозагрузки JSON). Это удобный просмотр; полноценное нативное приложение — Godot-порт
# (см. ../GODOT_BUILD_RU.md и ../docs/.. / DESKTOP_RU.md).
#
#   ./desktop/play.sh [seed] [years] [map]
#   ./desktop/play.sh 0 8000 map/world_large.world      # seed 0 = случайный
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; cd "$ROOT"
SEED="${1:-0}"; YEARS="${2:-8000}"; MAP="${3:-map/world_large.world}"
PORT="${WF_PORT:-8777}"

command -v g++      >/dev/null || { echo "Нужен g++ (C++17)."; exit 1; }
command -v python3  >/dev/null || { echo "Нужен python3 (для локального сервера)."; exit 1; }

[ -x ./chronicle ] || { echo "[1/3] сборка движка…"; bash build.sh >/dev/null; }
mkdir -p viewer/out
echo "[2/3] генерация мира: map=$MAP seed=$SEED years=$YEARS …"
./chronicle "$MAP" "$SEED" --years "$YEARS" --map-interval 50 \
            --export-json viewer/out/chronicle.json | grep -E "seed:" || true

echo "[3/3] запуск вьюера: http://localhost:$PORT …"
( cd viewer && exec python3 -m http.server "$PORT" >/dev/null 2>&1 ) &
SRV=$!; trap 'kill $SRV 2>/dev/null' EXIT
sleep 1
URL="http://localhost:$PORT/worldforge_mod.html?chronicle=out/chronicle.json"
xdg-open "$URL" 2>/dev/null || open "$URL" 2>/dev/null || echo "Откройте в браузере: $URL"
echo "В producer выберите размер мира 'large' (500×300), чтобы совпало с large-картой,"
echo "затем вкладка «Страны» (история подгрузится сама) → ⏯. Ctrl+C — остановить сервер."
wait $SRV
