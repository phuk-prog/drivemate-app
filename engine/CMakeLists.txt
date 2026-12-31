cmake_minimum_required(VERSION 3.22)
project(drivemate_engine VERSION 0.1.0 LANGUAGES CXX)

# DriveMate engine: GPS, routing, guidance. Plain C++20, no third-party code,
# so the same sources build for Android (NDK), a desktop, and iOS later.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DM_BUILD_TOOLS "Build the tools that make the app's data" ${PROJECT_IS_TOP_LEVEL})
option(DM_BUILD_TESTS "Build the tests, and the tools that judge drives (tools/check)" OFF)

add_library(dm_engine STATIC
  src/geo.cpp
  src/landmarks.cpp
  src/turn_count.cpp
  src/call_timing.cpp
  src/car_parks.cpp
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
  src/guidance_junctions.cpp
  src/guidance_lanes.cpp
  src/guidance_road.cpp
  src/guidance_roundabouts.cpp
  src/guidance_finish.cpp
  src/guidance_sections.cpp
  src/lane_signs.cpp
  src/lanes.cpp
  src/ring_plan.cpp
  src/roadside.cpp
  src/trip_time.cpp
  src/navigator.cpp
  src/navigator_follow.cpp
  src/navigator_say.cpp src/spoken_line.cpp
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
# it builds when GLES 3 and EGL are found.
option(DM_BUILD_MAP_GL "Build the OpenGL ES map renderer" ${PROJECT_IS_TOP_LEVEL})
if(DM_BUILD_MAP_GL)
  find_path(DM_GLES3_INCLUDE GLES3/gl3.h)
  find_library(DM_GLES_LIB NAMES GLESv3 GLESv2)
  find_library(DM_EGL_LIB NAMES EGL)
  if(ANDROID OR (DM_GLES3_INCLUDE AND DM_GLES_LIB AND DM_EGL_LIB))
    add_library(dm_map_gl STATIC
      src/map/map_view.cpp src/map/map_tiles.cpp src/map/map_scene_gl.cpp src/map/map_route_gl.cpp src/map/map_frame.cpp
      src/map/drive_map.cpp src/map/drive_map_frame.cpp)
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
      if(DM_BUILD_TESTS)
        # Draws the map without a screen (Mesa's software GL) to a PNG.
        add_executable(dm_map_snapshot tools/map_snapshot.cpp)
        target_link_libraries(dm_map_snapshot PRIVATE dm_map_gl ${DM_EGL_LIB})
      endif()
    endif()
  else()
    message(STATUS "OpenGL ES 3 / EGL not found: skipping the map renderer")
  endif()
endif()

if(DM_BUILD_TOOLS)
  # Leaves out of a map what the app never draws; the app's build uses it.
  add_executable(dm_data_delta tools/data_delta.cpp)
  target_link_libraries(dm_data_delta PRIVATE dm_engine)
  # The offline search file, and a look at it before it is published.
  add_executable(dm_search_build tools/search_build.cpp)
  target_link_libraries(dm_search_build PRIVATE dm_engine)
  add_executable(dm_search_eval tools/search_eval.cpp)
  target_link_libraries(dm_search_eval PRIVATE dm_engine)
endif()

if(DM_BUILD_TESTS)
  enable_testing()
  add_executable(dm_engine_tests
    tests/test_blind_tracker.cpp tests/test_calls.cpp tests/test_data_delta.cpp tests/test_geo.cpp tests/test_gnss_quality.cpp tests/test_gps.cpp tests/test_guidance.cpp
    tests/test_heights.cpp tests/test_houses.cpp tests/test_main.cpp tests/test_map.cpp tests/test_other_ways.cpp tests/test_provider.cpp
    tests/test_road_rules.cpp tests/test_roadside.cpp tests/test_route_rail.cpp tests/test_routing.cpp tests/test_search.cpp tests/test_timed_roads.cpp
    tests/test_traffic.cpp tests/test_uk_distance.cpp tests/test_walking.cpp)
  target_link_libraries(dm_engine_tests PRIVATE dm_engine)
  add_test(NAME dm_engine_tests COMMAND dm_engine_tests)

  # Each says at its top what it does. They need the UK road data (tools/check/check.sh fetches it), all but trace_eval.
  foreach(tool
      beside_eval drive_eval eta_eval exit_lanes_eval exit_miss_eval exits_eval gps_check
      gps_dump guidance_dump guide_eval journey_eval make_journeys motion_eval
      plan_dump record_dump reroute_eval ring_eval roads_near roadside_build route_eval
      rules_eval screen_eval search_batch search_query section_eval simulated_drive
      steady_eval timed_eval trace_eval track_eval view_eval voice_dump
      walk_eval warn_eval)
    add_executable(dm_${tool} tools/${tool}.cpp)
    target_link_libraries(dm_${tool} PRIVATE dm_engine)
  endforeach()
  # The 15 recorded drives through the GPS filter and the route matcher: fails if a target is missed.
  add_test(NAME dm_trace_eval COMMAND dm_trace_eval ${CMAKE_CURRENT_SOURCE_DIR}/tests/data/traces)
endif()
