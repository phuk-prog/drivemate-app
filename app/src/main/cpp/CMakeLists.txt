cmake_minimum_required(VERSION 3.22)
project(drivemate_jni LANGUAGES CXX)
# The engine's headers need it here too: its own setting does not reach this file.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The shared engine lives at the repo root; the app only adds the JNI bridge.
set(DM_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(DM_BUILD_MAP_GL ON CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../engine ${CMAKE_CURRENT_BINARY_DIR}/engine)

add_library(drivemate_jni SHARED jni_engine.cpp jni_drive.cpp jni_plan.cpp jni_online.cpp map_bridge.cpp)
target_link_libraries(drivemate_jni PRIVATE dm_engine dm_map_gl log)
target_link_options(drivemate_jni PRIVATE "-Wl,-z,max-page-size=16384")
