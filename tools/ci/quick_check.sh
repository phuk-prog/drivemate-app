#!/usr/bin/env bash
# One command for the whole test set: engine tests, route eval, both drive evals, metric check.
# Usage: tools/ci/quick_check.sh [CORE_DIR]   (CORE_DIR holds uk.dmcore and uk.dmcore.ways)
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
CORE="${1:-$ROOT/../core}"
OUT="$(mktemp -d)"
BUILD="$OUT/build"
fails=0
step() { printf '%-40s' "$1"; }
ok()   { echo "PASS"; }
bad()  { echo "FAIL ($1)"; fails=$((fails+1)); }

step "Build engine (Release)"
if cmake -S "$ROOT/engine" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release >"$OUT/cfg.log" 2>&1 \
   && cmake --build "$BUILD" -j"$(nproc)" >"$OUT/build.log" 2>&1; then ok; else bad "see $OUT/build.log"; fi

step "Engine tests"
if ctest --test-dir "$BUILD" >"$OUT/ctest.log" 2>&1; then ok; else bad "see $OUT/ctest.log"; fi

step "Synthetic drives (205 journeys)"
if "$BUILD/dm_drive_eval" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" synthetic \
     "$ROOT/tools/guidance/reference/journeys.tsv" >"$OUT/synthetic.out" 2>&1 \
   && grep -q "^PASS" "$OUT/synthetic.out"; then ok; else bad "see $OUT/synthetic.out"; fi

step "Traces drives (15 simulated GPS)"
if "$BUILD/dm_drive_eval" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" traces \
     "$ROOT/engine/tests/data/traces" "$ROOT/tools/guidance/reference/scorecard-routes.tsv" >"$OUT/traces.out" 2>&1 \
   && grep -q "^PASS" "$OUT/traces.out"; then ok; else bad "see $OUT/traces.out"; fi

step "Metrics against baseline"
cat "$OUT/synthetic.out" "$OUT/traces.out" > "$OUT/drives.out"
if python3 "$ROOT/tools/ci/check_metrics.py" "$OUT/drives.out" "$ROOT/tools/ci/baselines/drive.json" >"$OUT/metrics.log" 2>&1; then ok; else bad "see $OUT/metrics.log"; fi

echo
if [ "$fails" -eq 0 ]; then
  echo "ALL CHECKS PASSED"
else
  echo "$fails CHECK(S) FAILED. Logs: $OUT"
  cat "$OUT/metrics.log" 2>/dev/null | grep -E "WORSE|MISSING" | head -10
fi
exit "$fails"
