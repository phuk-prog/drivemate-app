#!/usr/bin/env bash
# Builds the engine as the app has it, and the lab's runner. Run from the top of drivemate-app (or REPO=...).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo=${REPO:-$(cd "$here/.." && pwd)}; b=${BUILD:-$repo/build/lab}
cmake -S "$repo/engine" -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DDM_BUILD_TESTS=ON -DDM_BUILD_MAP_GL=OFF > /dev/null
cmake --build "$b" --target dm_engine dm_search_batch > /dev/null
g++ -std=c++20 -O2 -Wall -Wextra -I"$repo/engine/include" "$here/batch_drive.cpp" "$b/libdm_engine.a" -lz -o "$b/batch_drive"
for tool in junction_audit official_check; do
  g++ -std=c++20 -O2 -Wall -Wextra -I"$repo/engine/include" "$here/$tool.cpp" "$b/libdm_engine.a" -lz -o "$b/$tool"
done
echo "built $b/batch_drive"
