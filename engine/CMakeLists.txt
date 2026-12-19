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
)
target_include_directories(dm_engine PUBLIC include)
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
  )
  target_link_libraries(dm_engine_tests PRIVATE dm_engine)
  add_test(NAME dm_engine_tests COMMAND dm_engine_tests)
endif()
