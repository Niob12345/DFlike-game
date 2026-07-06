# Makefile — нативная сборка Worldforge под ПК (Linux/macOS/Windows-MinGW).
#   make            → ./chronicle, ./hs, tests/rt
#   make run        → демо-прогон
#   make report     → tools/worldreport (JSON-срезы для PDF)
#   make clean
CXX   ?= g++
FLAGS := -std=c++17 -O2 -Wno-unused-variable -Wno-unused-but-set-variable -Wno-sign-compare
HDRS  := $(wildcard src/*.hpp)

all: chronicle hs tests/rt

chronicle: src/chronicle.cpp $(HDRS)
	$(CXX) $(FLAGS) src/chronicle.cpp -Isrc -o chronicle

hs: src/hexsim_test.cpp $(HDRS)
	$(CXX) $(FLAGS) src/hexsim_test.cpp -Isrc -o hs

tests/rt: tests/roundtrip_test.cpp $(HDRS)
	$(CXX) $(FLAGS) tests/roundtrip_test.cpp -Isrc -o tests/rt

report: tools/worldreport.cpp $(HDRS)
	$(CXX) $(FLAGS) tools/worldreport.cpp -Isrc -o tools/worldreport

run: chronicle
	./chronicle map/world_medium.world 7 1200 2800 4100

clean:
	rm -f chronicle hs tests/rt tools/worldreport

.PHONY: all run report clean
