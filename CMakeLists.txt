cmake_minimum_required(VERSION 3.16)
project(HexTactics LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W4 /permissive-)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# --- core simulation library (no rendering / platform deps) -----------------
add_library(hextactics_core
  src/grid.cpp
  src/pathfinding.cpp
  src/damage.cpp
  src/effects.cpp
  src/skill.cpp
  src/hexfx.cpp
  src/passive.cpp
  src/unit.cpp
  src/battle.cpp
  src/data.cpp
)
target_include_directories(hextactics_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# --- headless console demo --------------------------------------------------
add_executable(hextactics_demo apps/demo/main.cpp)
target_link_libraries(hextactics_demo PRIVATE hextactics_core)

# --- sandbox / test zone for authored skills and maps -----------------------
add_executable(hextactics_sandbox apps/sandbox/main.cpp)
target_link_libraries(hextactics_sandbox PRIVATE hextactics_core)

# --- unified desktop app (seed: terminal shell over the engine) --------------
add_executable(hextactics apps/hextactics/main.cpp)
target_link_libraries(hextactics PRIVATE hextactics_core)

# --- tests ------------------------------------------------------------------
enable_testing()
add_executable(hextactics_tests tests/test_main.cpp)
target_link_libraries(hextactics_tests PRIVATE hextactics_core)
add_test(NAME core_tests COMMAND hextactics_tests)
