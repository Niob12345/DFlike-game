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

# --- graphical frontend (SDL2, optional) ------------------------------------
# Built only when SDL2 is available. On Linux: find via CMake config or pkg-config.
find_package(SDL2 QUIET)
if(NOT SDL2_FOUND)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(SDL2 QUIET sdl2)
  endif()
endif()
if(SDL2_FOUND OR SDL2_LIBRARIES)
  add_executable(hextactics_game apps/game/main.cpp)
  target_include_directories(hextactics_game PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party ${SDL2_INCLUDE_DIRS})
  target_link_libraries(hextactics_game PRIVATE hextactics_core
    ${SDL2_LIBRARIES} $<TARGET_NAME_IF_EXISTS:SDL2::SDL2> $<TARGET_NAME_IF_EXISTS:SDL2::SDL2main>)
  if(SDL2_LIBRARY_DIRS)
    target_link_directories(hextactics_game PRIVATE ${SDL2_LIBRARY_DIRS})
  endif()
  if(NOT MSVC)
    target_compile_options(hextactics_game PRIVATE -Wno-missing-field-initializers -Wno-misleading-indentation)
  endif()
  message(STATUS "SDL2 found — building hextactics_game")
else()
  message(STATUS "SDL2 not found — skipping graphical frontend (hextactics_game)")
endif()

# --- tests ------------------------------------------------------------------
enable_testing()
add_executable(hextactics_tests tests/test_main.cpp)
target_link_libraries(hextactics_tests PRIVATE hextactics_core)
add_test(NAME core_tests COMMAND hextactics_tests)
