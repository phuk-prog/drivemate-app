#!/usr/bin/env bash
# Every test, with one command. Says PASS or FAIL for each, and stops with an error if one failed.
#
#   tools/check/check.sh            the engine's tests, the app's, and the drives on the UK map that phones have now
#                                   (2 GB, fetched into build/core; delete that for a newer one)
#   tools/check/check.sh quick      without the drives: no map needed
#   ROADS=uk.osm.pbf tools/check/check.sh   also holds every card against OpenStreetMap itself (needs python's osmium, and osmium-tool)
#
# CORE: another folder with uk.dmcore and uk.dmcore.ways. What each check wrote is in build/check-logs.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; HERE="$ROOT/tools/check"; REF="$HERE/reference"
B="$ROOT/build/check"; OUT="$ROOT/build/check-logs"; CORE="${CORE:-$ROOT/build/core}"
mkdir -p "$OUT"; cd "$ROOT"; fails=0
S="$ROOT/app/src/main/assets/roadside"; SIDE="$S/uk-cameras.tsv,$S/uk-lanes.tsv,$S/uk-lane-links.tsv,$S/uk-lanes-checked.tsv,$S/uk-lanes-reviewed.tsv"

check() { # what, log, command...
  local what="$1" log="$OUT/$2.txt"; shift 2
  local began=$SECONDS
  if "$@" >"$log" 2>&1; then printf 'PASS  %-46s %4ds\n' "$what" $((SECONDS - began))
  else printf 'FAIL  %-46s %4ds  %s\n' "$what" $((SECONDS - began)) "$log"; fails=$((fails + 1)); return 1; fi
}
build() { cmake -S engine -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DDM_BUILD_TESTS=ON && cmake --build "$B"; }
app() { DM_HOST_JNI_DIR="$ROOT/build/hostjni" ./gradlew :app:testDebugUnitTest --continue --console=plain -x fetchMapBase; }
lines() { "$B/dm_voice_dump" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" "$REF/journeys.tsv" "$SIDE" "$OUT/voice.jsonl" --max-km 120; }
cards() { # against the raw map: the roads and rules of ROADS, and the cards of the same journeys
  [ -f "$OUT/roads.osm.pbf" ] || osmium tags-filter "$ROADS" w/highway w/route=ferry r/type=restriction n/barrier -o "$OUT/roads.osm.pbf" || return 1
  "$B/dm_route_eval" "$CORE/uk.dmcore" route "$REF/hard-journeys.tsv" "$OUT/routes.tsv" &&
  "$B/dm_guidance_dump" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" "$REF/hard-journeys.tsv" "$SIDE" "$OUT/cards.jsonl" &&
  python3 "$HERE/turns_check.py" "$OUT/roads.osm.pbf" "$OUT/cards.jsonl" "$OUT/routes.tsv" --plant
}
judge() { cat "$OUT"/{synthetic,traces,ring,missed,online}.txt >"$OUT/all-drives.txt" && python3 "$HERE/check_metrics.py" "$OUT/all-drives.txt" "$HERE/baseline.json"; }

check "The engine and its tools build" build build || exit 1
check "Engine tests, and 15 recorded drives" engine ctest --test-dir "$B" --output-on-failure
check "The app's bridge to the engine" bridge env DM_ENGINE_BUILD="$B" tools/check/build_host_jni.sh "$ROOT/build/hostjni" && check "App tests: every card, button and setting" app app
if [ "${1:-}" != quick ]; then
  [ -f "$CORE/uk.dmcore" ] || check "Fetch the UK map that phones have" core python3 tools/routing/fetch_core.py "$CORE" --latest || exit 1
  M=("$CORE/uk.dmcore" "$CORE/uk.dmcore.ways")
  check "205 drives across the UK" synthetic "$B/dm_drive_eval" "${M[@]}" synthetic "$REF/journeys.tsv" --roadside "$SIDE"
  check "15 drives with a real phone's faults" traces "$B/dm_drive_eval" "${M[@]}" traces engine/tests/data/traces "$REF/scorecard-routes.tsv"
  check "What is said, on 167 drives" lines lines && check "The same, and 9 planted faults caught" voice python3 "$HERE/voice_check.py" "$OUT/voice.jsonl" --plant
  check "Roundabouts with bad GPS, stops and misses" ring "$B/dm_ring_eval" "${M[@]}" "$SIDE" "$REF/roundabouts.txt" 8 0
  check "Motorway exits missed and taken" missed "$B/dm_exit_miss_eval" "${M[@]}" "$SIDE" "$REF/journeys.tsv" 200
  check "Lanes from online, right and wrong" online "$B/dm_exit_lanes_eval" "${M[@]}"
  [ -z "${ROADS:-}" ] || check "Cards against OpenStreetMap, 11 planted faults" cards cards
  check "Nothing worse than the last figures" figures judge
fi
echo; [ $fails = 0 ] && echo "ALL PASSED" || { echo "$fails FAILED"; grep -hE "WORSE|missing from" "$OUT/figures.txt" 2>/dev/null; }
exit $((fails > 0))
