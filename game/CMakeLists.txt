cmake_minimum_required(VERSION 3.16)
project(dflike_game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# --- Headless simulation tests (no external dependencies) -----------------
# This target must build and run anywhere, including CI sandboxes without a GUI.
add_executable(dflike_tests src/tests/test_main.cpp)
enable_testing()
add_test(NAME sim_tests COMMAND dflike_tests)

# --- Playable game (raylib front-end) -------------------------------------
# Skip with -DDFLIKE_BUILD_GAME=OFF to build only the headless tests.
option(DFLIKE_BUILD_GAME "Build the raylib game client" ON)

if(DFLIKE_BUILD_GAME)
  include(FetchContent)
  set(FETCHCONTENT_QUIET OFF)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_GAMES OFF CACHE BOOL "" FORCE)

  FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
  )
  FetchContent_MakeAvailable(raylib)

  add_executable(dflike src/app/main.cpp)
  target_link_libraries(dflike PRIVATE raylib)

  if(APPLE)
    target_link_libraries(dflike PRIVATE "-framework IOKit" "-framework Cocoa" "-framework OpenGL")
  endif()
endif()
