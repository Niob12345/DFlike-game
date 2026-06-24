#!/usr/bin/env bash
# build.sh — build the whole project.
# hexengine.hpp is now the single source of truth for the engine host
# (no codegen step). The unified `chronicle` reporter is the test harness.
set -e
cd "$(dirname "$0")"
CXX=${CXX:-g++}
FLAGS="-std=c++17 -O2 -Wall -Wno-unused-variable -Wno-unused-but-set-variable -Wno-sign-compare"

echo "[1/3] roundtrip test (.world format)"
$CXX $FLAGS tests/roundtrip_test.cpp -Isrc -o tests/rt && ./tests/rt | tail -1

echo "[2/3] chronicle — unified test harness"
$CXX $FLAGS src/chronicle.cpp -Isrc -o chronicle
echo "   built ./chronicle"

echo "[3/3] hexsim_test — engine smoke test"
$CXX $FLAGS src/hexsim_test.cpp -Isrc -o hs
echo "   built ./hs"

echo
echo "done. Try:"
echo "  ./chronicle map/world_medium.world 7 1200 2800 4100        # explicit dates"
echo "  ./chronicle map/world_medium.world 0 --years 10000 --random 5   # range+random, random seed"
echo "  ./chronicle map/world_medium.world 0 --range 500 8000 --random 6"
echo "  ./hs        map/world_medium.world 1500                     # quick smoke run"
