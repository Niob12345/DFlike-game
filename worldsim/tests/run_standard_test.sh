#!/usr/bin/env bash
# Standard test runner. BASE: a random seed AND a random map (baked by the
# project's own Tectonic Worldforge generator, run headless via tools/genworld.js).
#
#   ./tests/run_standard_test.sh [SEED] [SIZE] [DATES] [OUTDIR]
#
# SEED  : integer; omit or 0 → a fresh random seed is drawn and printed.
# SIZE  : small|medium|large   (default large = 500x300)
# DATES : comma list for the 5-date analysis (default: 5 reproducible dates)
# The same SEED drives BOTH the map (generator) and the history (engine), so a
# single number reproduces the whole world.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.."&&pwd)"
cd "$ROOT"
SEED="${1:-0}"; SIZE="${2:-large}"; DATES="${3:-}"; OUT="${4:-/tmp/wf_std}"
mkdir -p "$OUT"
if [ "$SEED" = "0" ]; then SEED=$(node -e 'process.stdout.write(String((BigInt(Math.floor(Math.random()*2**31))<<32n|BigInt(Math.floor(Math.random()*2**32))).toString()))'); fi
echo "SEED = $SEED   SIZE = $SIZE"
# build if needed
[ -x ./chronicle ] || g++ -std=c++17 -O2 -Wno-unused-variable -Wno-sign-compare src/chronicle.cpp -Isrc -o chronicle
[ -x ./tools/worldreport ] || g++ -std=c++17 -O2 -Wno-unused-variable -Wno-sign-compare tools/worldreport.cpp -Isrc -o tools/worldreport
MAP="$OUT/world_${SEED}.world"
# 1) BAKE A RANDOM MAP with the project's own generator (headless)
node tools/genworld.js "$SEED" "$SIZE" "$MAP"
# 2) pick 5 dates if not given (reproducible from seed)
if [ -z "$DATES" ]; then
  DATES=$(node -e "const s=BigInt('$SEED');let x=s; const r=()=>{x=(x*6364136223846793005n+1442695040888963407n)&((1n<<64n)-1n);return Number((x>>33n)%10000n)+1;};const d=[...Array(5)].map(r).sort((a,b)=>a-b);process.stdout.write(d.join(','))")
fi
echo "DATES = $DATES"
# 3) 5-date analysis + full history JSON
./tools/worldreport "$MAP" "$SEED" --years 10000 --dates "$DATES" --out "$OUT/report_${SEED}.json"
# 4) full text chronicle (the complete narrative)
./chronicle "$MAP" "$SEED" --years 10000 --random 0 > "$OUT/chronicle_${SEED}.txt"
echo "wrote: $OUT/report_${SEED}.json  $OUT/chronicle_${SEED}.txt  (map: $MAP)"
