#!/usr/bin/env bash
# Builds the engine's JNI bridge for the host JVM (no Android, no GL), so JVM screen tests can load the real
# engine. Output: $1/libdrivemate_jni.so (default build/hostjni). Needs a JDK with jni.h and the engine built.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="${1:-$root/build/hostjni}"
mkdir -p "$out"
engine_lib="${DM_ENGINE_BUILD:-$root/build/check}/libdm_engine.a"
[ -f "$engine_lib" ] || { echo "build the engine first: cmake -S engine -B build/check -G Ninja -DDM_BUILD_TESTS=ON && cmake --build build/check" >&2; exit 1; }
jdk_inc="$(dirname "$(readlink -f "$(command -v javac)")")/../include"
version="$(grep -m1 'project(' "$root/engine/CMakeLists.txt" | grep -o 'VERSION [0-9.]*' | cut -d' ' -f2)"
g++ -O1 -std=c++20 -shared -fPIC -DDM_ENGINE_VERSION="\"${version:-0.0.0}\"" \
  -I"$jdk_inc" -I"$jdk_inc/linux" -I"$root/engine/include" \
  "$root"/app/src/main/cpp/jni_*.cpp "$engine_lib" -lz -lpthread -o "$out/libdrivemate_jni.so"
echo "$out/libdrivemate_jni.so"
