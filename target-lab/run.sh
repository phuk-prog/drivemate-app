#!/usr/bin/env bash
# run.sh DATA_DIR SEED OUT_DIR
# One batch: four drives with the app's own engine, then every move judged against raw OpenStreetMap.
set -euo pipefail
data=$1 seed=$2 out=$3; here=$(cd "$(dirname "$0")" && pwd)
repo=${REPO:-$(cd "$here/.." && pwd)}; b=${BUILD:-$repo/build/lab}
mkdir -p "$out/judged" "$out/small" "$out/work"; bad=0
# The map in memory first: with so few drives the times would else be those of this machine's disk.
cat "$data/uk.dmcore" "$data/uk.dmcore.ways" > /dev/null
"$b/batch_drive" "$data/uk.dmcore" "$data/uk.dmcore.ways" "$("$here/side.sh")" "$seed" "$out/work/$seed.jsonl"
python3 "$here/judge.py" "$data/roads.osm.pbf" "$out/judged/$seed.json" "$out/work/$seed.jsonl" | tee "$out/judged/$seed.txt" || bad=1
python3 "$here/shrink.py" "$out/small" "$out/work/$seed.jsonl" && rm -r "$out/work"
exit $bad
