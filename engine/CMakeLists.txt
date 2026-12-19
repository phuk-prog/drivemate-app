cmake_minimum_required(VERSION 3.22)
project(drivemate_engine VERSION 0.1.0 LANGUAGES CXX)

# DriveMate engine: GPS, routing, guidance. Plain C++20, no third-party code,
# so the same sources build for Android (NDK), iOS later, and desktop tests.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DM_BUILD_TESTS "Build the engine's unit tests" ${PROJECT_IS_TOP_LEVEL})

add_library(dm_engine STATIC
  src/geo.cpp
  src/uk_distance.cpp
  src/gps_filter.cpp
  src/route_matcher.cpp
  src/routing_core.cpp
  src/way_tags.cpp
  src/guidance.cpp
  src/navigator.cpp
  src/map_camera.cpp
  src/map_tile.cpp
)
target_include_directories(dm_engine PUBLIC include)
target_compile_features(dm_engine PUBLIC cxx_std_20)
target_compile_definitions(dm_engine PUBLIC DM_ENGINE_VERSION="${PROJECT_VERSION}")
set_target_properties(dm_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(dm_engine PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

if(DM_BUILD_TESTS)
  enable_testing()
  add_executable(dm_engine_tests
    tests/test_main.cpp
    tests/test_geo.cpp
    tests/test_uk_distance.cpp
    tests/test_gps.cpp
    tests/test_routing.cpp
    tests/test_guidance.cpp
    tests/test_map.cpp
  )
  target_link_libraries(dm_engine_tests PRIVATE dm_engine)
  target_compile_definitions(dm_engine_tests PRIVATE DM_MAP_SAMPLE="${CMAKE_CURRENT_SOURCE_DIR}/tests/data/map/bristol.mvt")
  add_test(NAME dm_engine_tests COMMAND dm_engine_tests)

  # Replays the scorecard's 15 recorded drives through the GPS filter and the
  # route matcher, prints the scores and fails if any target is missed.
  add_executable(dm_trace_eval tools/trace_eval.cpp)
  target_link_libraries(dm_trace_eval PRIVATE dm_engine)
  add_test(NAME dm_trace_eval COMMAND dm_trace_eval ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/traces)

  # Routing on the real UK core (2 GB): run by tools/routing/compare.py in CI,
  # not by ctest, because the core is downloaded separately.
  add_executable(dm_route_eval tools/route_eval.cpp)
  target_link_libraries(dm_route_eval PRIVATE dm_engine)
  add_executable(dm_drive_eval tools/drive_eval.cpp)
  target_link_libraries(dm_drive_eval PRIVATE dm_engine)
  add_executable(dm_guide_eval tools/guide_eval.cpp)
  target_link_libraries(dm_guide_eval PRIVATE dm_engine)
endif()
