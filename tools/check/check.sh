#!/usr/bin/env bash
# Every test, with one command. Says PASS or FAIL for each, and stops with an error if one failed.
#
#   tools/check/check.sh            the engine's tests, the app's, and the drives on the UK map that phones have now
#                                   (2 GB, fetched into build/core; delete that for a newer one)
#   tools/check/check.sh quick      without the drives: no map needed
#   ROADS=uk.osm.pbf ...            also every card and every move against OpenStreetMap itself (needs python's osmium, and osmium-tool).
#                                   ROADS=fetch: from the map the phones' data was made from, 2.3 GB
#   SAME=main ...                   also: does it still say and show, to the letter, what it does in main? (same.sh)
#   FRESH=31 ...                    also 250 drives that nobody has tuned anything to; others for each number
#
# Beside it: faults.py tests the tests, by breaking the code on purpose.
#
# CORE: another folder with uk.dmcore and uk.dmcore.ways. What each check wrote is in build/check-logs.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; HERE="$ROOT/tools/check"; REF="$HERE/reference"
B="$ROOT/build/check"; OUT="$ROOT/build/check-logs"; CORE="${CORE:-$ROOT/build/core}"
export CORE; mkdir -p "$OUT"; cd "$ROOT"; fails=0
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
roads() { # every card and every move against OpenStreetMap itself: the 60 hard drives, and for what is lawful all 265
  [ -s "$OUT/roads.osm.pbf" ] || if [ "$ROADS" = fetch ]; then "$HERE/roads.sh" "$OUT/roads.osm.pbf"; else osmium tags-filter "$ROADS" w/highway w/route=ferry r/type=restriction n/barrier -o "$OUT/roads.osm.pbf"; fi || return 1
  rm -f "$OUT"/*.map.pickle; cat "$REF/journeys.tsv" "$REF/hard-journeys.tsv" >"$OUT/all-journeys.tsv"
  "$B/dm_route_eval" "$CORE/uk.dmcore" route "$REF/hard-journeys.tsv" "$OUT/routes.tsv" &&
  "$B/dm_route_eval" "$CORE/uk.dmcore" route "$OUT/all-journeys.tsv" "$OUT/all-routes.tsv" &&
  "$B/dm_guidance_dump" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" "$REF/hard-journeys.tsv" "$SIDE" "$OUT/cards.jsonl" &&
  "$B/dm_guidance_dump" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" "$OUT/all-journeys.tsv" "$SIDE" "$OUT/all-cards.jsonl"
}
judge() { local base="$1"; shift; (cd "$OUT" && cat "$@") >"$OUT/figures-in.txt" && python3 "$HERE/check_metrics.py" "$OUT/figures-in.txt" "$HERE/$base"; }
fresh() { # drives nobody has tuned anything to: others for each number
  "$B/dm_make_journeys" "$CORE/uk.dmcore" "$FRESH" "$OUT/fresh-all.tsv" && { grep -v '^long' "$OUT/fresh-all.tsv"; grep '^long' "$OUT/fresh-all.tsv" | head -12; } >"$OUT/fresh.tsv" &&
  "$B/dm_drive_eval" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" synthetic "$OUT/fresh.tsv" --roadside "$SIDE" --log "$OUT/fresh-log.txt"
}

check "Scorecard pass/fail gate self-tests" scorecard-gate python3 "$HERE/test_check_metrics.py"
check "The engine and its tools build" build build || exit 1
check "Engine tests, and 15 recorded drives" engine ctest --test-dir "$B" --output-on-failure
check "The app's bridge to the engine" bridge env DM_ENGINE_BUILD="$B" tools/check/build_host_jni.sh "$ROOT/build/hostjni" && check "App tests: every card, button and setting" app app
check "Facts from outside, as they were looked up" facts python3 "$HERE/facts.py" && { grep "^OLD" "$OUT/facts.txt" || true; }
if [ "${1:-}" != quick ]; then
  [ -f "$CORE/uk.dmcore" ] || check "Fetch the UK map that phones have" core python3 tools/routing/fetch_core.py "$CORE" --latest || exit 1
  M=("$CORE/uk.dmcore" "$CORE/uk.dmcore.ways")
  check "205 drives across the UK" synthetic "$B/dm_drive_eval" "${M[@]}" synthetic "$REF/journeys.tsv" --roadside "$SIDE"
  check "The same with crashes, queues and closed roads" trouble "$B/dm_drive_eval" "${M[@]}" synthetic "$REF/journeys.tsv" --roadside "$SIDE" --trouble
  check "The same with no GPS for 40 seconds" dark "$B/dm_drive_eval" "${M[@]}" synthetic "$REF/journeys.tsv" --roadside "$SIDE" --dark 40
  check "15 drives with a real phone's faults" traces "$B/dm_drive_eval" "${M[@]}" traces engine/tests/data/traces "$REF/scorecard-routes.tsv"
  check "What is said, on 167 drives" lines lines && check "The same, and 9 planted faults caught" voice python3 "$HERE/voice_check.py" "$OUT/voice.jsonl" --plant
  check "Roundabouts with bad GPS, stops and misses" ring "$B/dm_ring_eval" "${M[@]}" "$SIDE" "$REF/roundabouts.txt" 8 0
  check "Motorway exits missed and taken" missed "$B/dm_exit_miss_eval" "${M[@]}" "$SIDE" "$REF/journeys.tsv" 200
  check "1,000 exits: the lane in time, never a wrong one" exits "$B/dm_exits_eval" "${M[@]}" "$SIDE" 1000
  check "Lanes from online, right and wrong" online "$B/dm_exit_lanes_eval" "${M[@]}"
  check "Every fault of a real drive still mended" learned python3 "$HERE/learned.py" "$B/dm_record_dump" "$CORE" "$SIDE" "$OUT"
  [ -z "${FRESH:-}" ] || check "New drives, number $FRESH" fresh fresh
  check "Nothing worse than the last figures" figures judge baseline.json synthetic.txt trouble.txt dark.txt traces.txt voice.txt ring.txt missed.txt exits.txt online.txt
  if [ -n "${ROADS:-}" ] && check "The roads of OpenStreetMap" roads roads; then
    check "Every card against them, 11 planted faults" cards python3 "$HERE/turns_check.py" "$OUT/roads.osm.pbf" "$OUT/cards.jsonl" "$OUT/routes.tsv" --plant
    check "Every move lawful, 3 planted faults" legal python3 "$HERE/legal.py" "$OUT/roads.osm.pbf" "$OUT/all-cards.jsonl" "$OUT/all-routes.tsv" --plant
    check "Nothing there worse than last time" roads-figures judge baseline-roads.json cards.txt legal.txt
  fi
  [ -z "${SAME:-}" ] || check "To the letter as in $SAME" same "$HERE/same.sh" "$SAME"
fi
echo; [ $fails = 0 ] && echo "ALL PASSED" || { echo "$fails FAILED"; grep -hE "WORSE|MISSING|missing from|^BACK|TARGET MISSED|^DIFFERENT" "$OUT"/{figures,roads-figures,learned,fresh,same}.txt 2>/dev/null | sort -u; }
exit $((fails > 0))
