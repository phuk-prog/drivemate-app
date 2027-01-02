#!/usr/bin/env bash
# health.sh: the engine's tests once with the sanitisers on (memory faults, numbers out of range) and once counting which lines they reach.
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd); t=$(mktemp -d); o="-DDM_BUILD_MAP_GL=OFF -DDM_BUILD_TESTS=ON -DDM_BUILD_TOOLS=OFF -DCMAKE_BUILD_TYPE=Debug"
cmake -S "$repo/engine" -B "$t/san" -G Ninja $o -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -O1" >/dev/null
cmake -S "$repo/engine" -B "$t/cov" -G Ninja $o -DCMAKE_CXX_FLAGS="--coverage -O0" >/dev/null
ninja -C "$t/san" dm_engine_tests >/dev/null; ninja -C "$t/cov" dm_engine_tests >/dev/null
"$t/san/dm_engine_tests" > "$t/san.txt" 2>&1 || { tail -40 "$t/san.txt"; exit 1; }
if grep -E "runtime error|ERROR: " "$t/san.txt"; then exit 1; fi
tail -1 "$t/san.txt"; "$t/cov/dm_engine_tests" >/dev/null
echo "Lines reached in 100, lines, file:"; cd "$t/cov"
for f in $(find . -path '*dm_engine.dir*' -name '*.gcda'); do gcov -n "$f" 2>/dev/null | grep -A1 "engine/src" | paste - - -; done |
  sed -nE "s#.*engine/src/([^']*)'.*executed:([0-9.]+)% of ([0-9]+).*#\2 \3 \1#p" | sort -n | uniq | head -20
