#!/usr/bin/env bash
# same_map.sh [VERSION]: does the map still draw exactly what it did in VERSION (a branch, tag or commit; main if not given)?
#
# The app's own map bridge of both versions is played the same eight drives on a computer (map_play.cpp): town, motorway, country, London,
# all four colours, the close view, looking around, a finger on the map, a warm phone. Every label and every pixel must be the same.
#
# CORE: the folder with uk.dmcore (build/core if not given). MAPS: where the map files are kept (build/maps; those missing are fetched).
# PICTURES=1 keeps some of the pictures in build/same/pictures. SHOW: how many differences to print (20).
# Needs Mesa (libegl1-mesa-dev, libgles-dev) and jni.h of any JDK.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT"
REF="${1:-main}"; CORE="${CORE:-$ROOT/build/core}"; MAPS="${MAPS:-$ROOT/build/maps}"; W="$ROOT/build/same"; mkdir -p "$W" "$MAPS"
sha="$(git rev-parse --verify --quiet "origin/$REF^{commit}" || git rev-parse --verify "$REF^{commit}")"
RELEASES=https://github.com/phuk-prog/Drivemate-map/releases/download
need() { [ -s "$MAPS/$2" ] || { echo "Fetching $2"; curl -fsSL --retry 3 -o "$MAPS/$2.part" "$RELEASES/$1/$2" && mv "$MAPS/$2.part" "$MAPS/$2"; }; }
for m in north-west-england london; do need map-packs-20261229 "$m.pmtiles"; done
for m in uk-heights.dmhigh uk-terrain.dmhill; do [ -s "$MAPS/$m" ] || { need routing-20261229 "$m.000.gz"; gunzip -c "$MAPS/$m.000.gz" >"$MAPS/$m"; }; done
JNI="$(dirname "$(find "${JAVA_HOME:-/usr/lib/jvm}" /usr/lib/jvm -name jni.h 2>/dev/null | head -1)")"

play() { # tree, build folder, output
  cmake -S "$1/engine" -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=Release -DDM_BUILD_TESTS=ON >"$2.log" 2>&1 && cmake --build "$2" --target dm_engine dm_map_gl >>"$2.log" 2>&1 || { tail -20 "$2.log"; exit 2; }
  local s="$1/app/src/main/assets/roadside"
  local inside='map(h).view()'; grep -q 'DriveMap& map(jlong' "$1/app/src/main/cpp/map_bridge.cpp" || inside='holder(h)->view'
  g++ -std=c++20 -O2 -I"$1/engine/include" -I"$JNI" -I"$JNI/linux" -DBRIDGE="\"$1/app/src/main/cpp/map_bridge.cpp\"" -DINSIDE="$inside" tools/check/map_play.cpp \
    "$2/libdm_map_gl.a" "$2/libdm_engine.a" -lEGL -lGLESv2 -lz -lpthread -o "$2/map_play"
  [ -z "${PICTURES:-}" ] || mkdir -p "$3.pictures"
  "$2/map_play" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" "$s/uk-cameras.tsv,$s/uk-lanes.tsv,$s/uk-lane-links.tsv,$s/uk-lanes-checked.tsv,$s/uk-lanes-reviewed.tsv" \
    "$MAPS/north-west-england.pmtiles,$MAPS/london.pmtiles" "$MAPS/uk-heights.dmhigh" "$MAPS/uk-terrain.dmhill" "$s/uk-parks.dmpark" "$3" ${PICTURES:+"$3.pictures"}
}

mark="$sha $(sha256sum tools/check/map_play.cpp "$MAPS"/*.pmtiles | sha256sum) $(stat -c '%s %Y' "$CORE/uk.dmcore")"
if [ "$(cat "$W/map-was.mark" 2>/dev/null)" != "$mark" ]; then
  git worktree remove --force "$W/map-tree" 2>/dev/null || rm -rf "$W/map-tree"; git worktree prune
  git worktree add --detach --force "$W/map-tree" "$sha" >/dev/null 2>&1
  play "$W/map-tree" "$W/map-was" "$W/map-was.txt"
  git worktree remove --force "$W/map-tree"
  echo "$mark" >"$W/map-was.mark"
fi
play "$ROOT" "$W/map-now" "$W/map-now.txt"
pics=$(grep -c pixels "$W/map-now.txt"); labels=$(grep -c '^      ' "$W/map-now.txt")
if cmp -s "$W/map-was.txt" "$W/map-now.txt"; then echo "THE SAME: $pics pictures, $labels labels, to the pixel"; exit 0; fi
echo "DIFFERENT: $(diff <(grep pixels "$W/map-was.txt") <(grep pixels "$W/map-now.txt") | grep -c '^>') of $pics pictures"
diff "$W/map-was.txt" "$W/map-now.txt" | head -"${SHOW:-20}"; exit 1
