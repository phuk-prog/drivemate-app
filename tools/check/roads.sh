#!/usr/bin/env bash
# roads.sh OUT.osm.pbf: the roads, turn rules and barriers of the UK, as OpenStreetMap has them, from the same map the phones' data was made
# from (kept by Drivemate-map in its release uk-source-latest). 2.3 GB to fetch. Needs osmium-tool.
# (c) OpenStreetMap contributors, ODbL 1.0, https://www.openstreetmap.org/copyright
set -euo pipefail
out=${1:?}; from=${ROADS_FROM:-https://github.com/phuk-prog/Drivemate-map/releases/download/uk-source-latest}
[ -s "$out" ] && exit 0
work=$(mktemp -d "$(dirname "$out")/roads.XXXX"); trap 'rm -rf "$work"' EXIT
get() { curl -fsSL --retry 5 --retry-delay 20 --retry-all-errors "$@"; }
get -o "$work/source.json" "$from/source.json"
python3 -c 'import json,sys; [print(p["sha256"], p["name"]) for p in json.load(open(sys.argv[1]))["parts"]]' "$work/source.json" >"$work/parts"
while read -r sha name; do
  get -o "$work/part" "$from/$name"
  echo "$sha  $work/part" | sha256sum --check --quiet
  cat "$work/part" >>"$work/uk.osm.pbf"; rm "$work/part"
done <"$work/parts"
osmium tags-filter "$work/uk.osm.pbf" w/highway w/route=ferry r/type=restriction n/barrier -o "$work/roads.osm.pbf"
mv "$work/roads.osm.pbf" "$out"
