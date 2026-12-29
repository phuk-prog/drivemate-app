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
  src/landmarks.cpp
  src/turn_count.cpp
  src/wrong_way.cpp
  src/uk_distance.cpp
  src/gnss_quality.cpp
  src/gps_filter.cpp
  src/motion_sensors.cpp
  src/route_matcher.cpp
  src/blind_tracker.cpp
  src/road_tracker.cpp
  src/routing_core.cpp
  src/timed_roads.cpp
  src/walking.cpp
  src/way_tags.cpp
  src/data_delta.cpp
  src/gzip_same.cpp
  src/guidance.cpp
  src/guidance_finish.cpp
  src/guidance_sections.cpp
  src/lanes.cpp
  src/roadside.cpp
  src/trip_time.cpp
  src/navigator.cpp
  src/free_drive.cpp
  src/terrain.cpp
  src/charging.cpp
  src/doors.cpp
  src/route_rail.cpp
  src/route_summary.cpp
  src/traffic.cpp
  src/provider.cpp
  src/bends.cpp
  src/stops.cpp
  src/road_rules.cpp
  src/sun.cpp
  src/map/pmtiles.cpp
  src/map/mvt.cpp
  src/map/tessellate.cpp
  src/map/style.cpp
  src/map/tile_geometry.cpp
  src/map/heights.cpp
  src/map/scene.cpp
  src/map/road_view.cpp
  src/map/camera.cpp
  src/map/labels.cpp
  src/map/label_frame.cpp
  src/map/follow.cpp
  src/map/lane_deck.cpp
  src/map/slim.cpp
  src/map/route_markers.cpp
  src/map/junctions.cpp
  src/search/text.cpp
  src/search/search_index.cpp
  src/search/houses.cpp
)
target_include_directories(dm_engine PUBLIC include)
# Map files are gzip-compressed: the system zlib (part of Android and every
# desktop OS) unpacks them.
find_package(ZLIB REQUIRED)
target_link_libraries(dm_engine PUBLIC ZLIB::ZLIB)
target_compile_definitions(dm_engine PUBLIC DM_ENGINE_VERSION="${PROJECT_VERSION}")
set_target_properties(dm_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(dm_engine PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# The map renderer (OpenGL ES 3). Android links it in the app; on a desktop
# it builds when GLES 3 and EGL are found, for the headless snapshot tool.
option(DM_BUILD_MAP_GL "Build the OpenGL ES map renderer" ${PROJECT_IS_TOP_LEVEL})
if(DM_BUILD_MAP_GL)
  find_path(DM_GLES3_INCLUDE GLES3/gl3.h)
  find_library(DM_GLES_LIB NAMES GLESv3 GLESv2)
  find_library(DM_EGL_LIB NAMES EGL)
  if(ANDROID OR (DM_GLES3_INCLUDE AND DM_GLES_LIB AND DM_EGL_LIB))
    add_library(dm_map_gl STATIC
      src/map/map_view.cpp src/map/map_tiles.cpp src/map/map_scene_gl.cpp src/map/map_route_gl.cpp src/map/map_frame.cpp)
    target_link_libraries(dm_map_gl PUBLIC dm_engine)
    set_target_properties(dm_map_gl PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
      target_compile_options(dm_map_gl PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    find_package(Threads REQUIRED)
    if(ANDROID)
      target_link_libraries(dm_map_gl PUBLIC GLESv3 Threads::Threads)
    else()
      target_include_directories(dm_map_gl PUBLIC ${DM_GLES3_INCLUDE})
      target_link_libraries(dm_map_gl PUBLIC ${DM_GLES_LIB} Threads::Threads)
      # Draws the map without a screen (Mesa's software GL) to a PNG.
      add_executable(dm_map_snapshot tools/map_snapshot.cpp)
      target_link_libraries(dm_map_snapshot PRIVATE dm_map_gl ${DM_EGL_LIB})
    endif()
  else()
    message(STATUS "OpenGL ES 3 / EGL not found: skipping the map renderer")
  endif()
endif()

if(DM_BUILD_TESTS)
  enable_testing()
  add_executable(dm_engine_tests
    tests/test_main.cpp
    tests/test_blind_tracker.cpp tests/test_geo.cpp tests/test_road_rules.cpp tests/test_timed_roads.cpp tests/test_walking.cpp tests/test_heights.cpp
    tests/test_uk_distance.cpp
    tests/test_other_ways.cpp
    tests/test_gnss_quality.cpp
    tests/test_gps.cpp
    tests/test_routing.cpp
    tests/test_guidance.cpp
    tests/test_roadside.cpp
    tests/test_route_rail.cpp
    tests/test_data_delta.cpp
    tests/test_map.cpp
    tests/test_traffic.cpp
    tests/test_provider.cpp
    tests/test_search.cpp
    tests/test_houses.cpp
  )
  target_link_libraries(dm_engine_tests PRIVATE dm_engine)
  add_test(NAME dm_engine_tests COMMAND dm_engine_tests)

  # Replays the scorecard's 15 recorded drives through the GPS filter and the
  # route matcher, prints the scores and fails if any target is missed.
  add_executable(dm_trace_eval tools/trace_eval.cpp)
  target_link_libraries(dm_trace_eval PRIVATE dm_engine)
  add_test(NAME dm_trace_eval COMMAND dm_trace_eval ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/traces)

  # Routing on the real UK core (2 GB): run by tools/routing/compare.py in CI,
  # not by ctest, because the core is downloaded separately.
  # Offline search: build the UK file from open data, and query it.
add_executable(dm_search_build tools/search_build.cpp)
target_link_libraries(dm_search_build PRIVATE dm_engine)
add_executable(dm_search tools/search_query.cpp)
target_link_libraries(dm_search PRIVATE dm_engine)
  add_executable(dm_search_batch tools/search_batch.cpp)
  target_link_libraries(dm_search_batch PRIVATE dm_engine)
add_executable(dm_search_eval tools/search_eval.cpp)
target_link_libraries(dm_search_eval PRIVATE dm_engine)

add_executable(dm_route_eval tools/route_eval.cpp)
  target_link_libraries(dm_route_eval PRIVATE dm_engine)
  add_executable(dm_drive_eval tools/drive_eval.cpp)
  target_link_libraries(dm_drive_eval PRIVATE dm_engine)
  # Whole journeys, search to arrival, with GPS, driver and traffic faults.
  add_executable(dm_journey_eval tools/journey_eval.cpp)
  target_link_libraries(dm_journey_eval PRIVATE dm_engine)
  add_executable(dm_guide_eval tools/guide_eval.cpp)
  target_link_libraries(dm_guide_eval PRIVATE dm_engine)
  add_executable(dm_make_journeys tools/make_journeys.cpp)
  target_link_libraries(dm_make_journeys PRIVATE dm_engine)
  add_executable(dm_track_eval tools/track_eval.cpp)
  target_link_libraries(dm_track_eval PRIVATE dm_engine)
  add_executable(dm_gps_check tools/gps_check.cpp)
  target_link_libraries(dm_gps_check PRIVATE dm_engine)
  add_executable(dm_beside_eval tools/beside_eval.cpp)
  target_link_libraries(dm_beside_eval PRIVATE dm_engine)
  add_executable(dm_section_eval tools/section_eval.cpp)
  target_link_libraries(dm_section_eval PRIVATE dm_engine)
  add_executable(dm_motion_eval tools/motion_eval.cpp)
  target_link_libraries(dm_motion_eval PRIVATE dm_engine)
  add_executable(dm_steady_eval tools/steady_eval.cpp)
  target_link_libraries(dm_steady_eval PRIVATE dm_engine)
  add_executable(dm_gps_dump tools/gps_dump.cpp)
  target_link_libraries(dm_gps_dump PRIVATE dm_engine)
  add_executable(dm_reroute_eval tools/reroute_eval.cpp)
  target_link_libraries(dm_reroute_eval PRIVATE dm_engine)
  # What a driver is warned of, second by second; judged by tools/warnings/score.py.
  add_executable(dm_roads_near tools/roads_near.cpp)
  target_link_libraries(dm_roads_near PRIVATE dm_engine)
  add_executable(dm_timed_eval tools/timed_eval.cpp)
  target_link_libraries(dm_timed_eval PRIVATE dm_engine)
  add_executable(dm_walk_eval tools/walk_eval.cpp)
  target_link_libraries(dm_walk_eval PRIVATE dm_engine)
  add_executable(dm_rules_eval tools/rules_eval.cpp)
  target_link_libraries(dm_rules_eval PRIVATE dm_engine)
  add_executable(dm_wrong_way_eval tools/wrong_way_eval.cpp)
  target_link_libraries(dm_wrong_way_eval PRIVATE dm_engine)
  add_executable(dm_warn_eval tools/warn_eval.cpp)
  target_link_libraries(dm_warn_eval PRIVATE dm_engine)
  add_executable(dm_screen_eval tools/screen_eval.cpp)
  target_link_libraries(dm_screen_eval PRIVATE dm_engine)
  add_executable(dm_view_eval tools/view_eval.cpp)
  target_link_libraries(dm_view_eval PRIVATE dm_engine)
  add_executable(dm_guidance_dump tools/guidance_dump.cpp)
  target_link_libraries(dm_guidance_dump PRIVATE dm_engine)
  add_executable(dm_voice_dump tools/voice_dump.cpp)
  target_link_libraries(dm_voice_dump PRIVATE dm_engine)
  # Average speeds against the Department for Transport's.
  add_executable(dm_plan_dump tools/plan_dump.cpp)
  target_link_libraries(dm_plan_dump PRIVATE dm_engine)
  add_executable(dm_eta_eval tools/eta_eval.cpp)
  target_link_libraries(dm_eta_eval PRIVATE dm_engine)
  add_executable(dm_data_delta tools/data_delta.cpp)
  target_link_libraries(dm_data_delta PRIVATE dm_engine)
  add_executable(dm_roadside_build tools/roadside_build.cpp)
  target_link_libraries(dm_roadside_build PRIVATE dm_engine)
  # Simulated drives on a road network given on the command line (not run by ctest; needs road data).
  add_executable(dm_simulated_drive tools/simulated_drive.cpp)
  target_link_libraries(dm_simulated_drive PRIVATE dm_engine)
endif()
