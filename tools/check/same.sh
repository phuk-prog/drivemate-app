#!/usr/bin/env bash
# same.sh [VERSION]: does the engine still say and show exactly what it did in VERSION (a branch, tag or commit; main if not given)?
#
# Both are built and driven over the same journeys on the same map, and all that a driver would hear and see is compared to the letter:
# cards, lanes, words, sounds, timing, new routes (engine/tools/record_dump.cpp). For changes that should change nothing, such as code
# moved from one place to another, there must be no difference. For any other change it shows exactly what the driver will notice.
#
# CORE: the folder with uk.dmcore (build/core if not given). SHOW: how many differences to print (40).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$ROOT"
REF="${1:-main}"; CORE="${CORE:-$ROOT/build/core}"; W="$ROOT/build/same"; J="$ROOT/tools/check/reference"
mkdir -p "$W"
sha="$(git rev-parse --verify --quiet "origin/$REF^{commit}" || git rev-parse --verify "$REF^{commit}")"
cat "$J/journeys.tsv" "$J/hard-journeys.tsv" >"$W/journeys.tsv"

record() { # tree, build folder, output
  cmake -S "$1/engine" -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=Release -DDM_BUILD_TESTS=ON >"$2.log" 2>&1 && cmake --build "$2" --target dm_record_dump >>"$2.log" 2>&1 || { tail -20 "$2.log"; exit 2; }
  local s="$1/app/src/main/assets/roadside"
  "$2/dm_record_dump" "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" "$W/journeys.tsv" "$s/uk-cameras.tsv,$s/uk-lanes.tsv,$s/uk-lane-links.tsv,$s/uk-lanes-checked.tsv,$s/uk-lanes-reviewed.tsv" "$3"
}

mark="$sha $(stat -c '%s %Y' "$CORE/uk.dmcore" "$CORE/uk.dmcore.ways" | tr '\n' ' ')$(cat engine/tools/record_dump.cpp "$W/journeys.tsv" | sha256sum)"
if [ "$(cat "$W/was.mark" 2>/dev/null)" != "$mark" ]; then
  git worktree remove --force "$W/tree" 2>/dev/null || rm -rf "$W/tree"; git worktree prune
  git worktree add --detach --force "$W/tree" "$sha" >/dev/null 2>&1
  # Both must write their record in the same way; and versions from before this tool have none.
  cp engine/tools/record_dump.cpp engine/tools/sim.hpp "$W/tree/engine/tools/"
  grep -q record_dump "$W/tree/engine/CMakeLists.txt" || sed -i 's/plan_dump/plan_dump record_dump/' "$W/tree/engine/CMakeLists.txt"
  mkdir -p "$W/was"; record "$W/tree" "$W/was" "$W/was.txt"
  git worktree remove --force "$W/tree"
  echo "$mark" >"$W/was.mark"
fi
mkdir -p "$W/now"; record "$ROOT" "$W/now" "$W/now.txt"
python3 - "$W/was.txt" "$W/now.txt" "${SHOW:-40}" "$W/differences.txt" <<'P'
import collections, difflib, re, sys
def read(p):
    out, name = collections.OrderedDict(), None
    for l in open(p, encoding="utf-8", errors="replace"):
        if l.startswith("== "): name = l.strip(); out[name] = []
        else: out[name].append(l.rstrip("\n"))
    return out
was, now, most = read(sys.argv[1]), read(sys.argv[2]), int(sys.argv[3])
kinds, lines, trips = collections.Counter(), [], 0
for name in list(was) + [n for n in now if n not in was]:
    a, b = was.get(name, []), now.get(name, [])
    if a == b: continue
    trips += 1; lines.append(name)
    for l in difflib.unified_diff(a, b, lineterm="", n=0):
        if l[:3] in ("---", "+++") or l[:2] == "@@": continue
        m = re.match(r"[-+]\s+(?:\d+ )?(says|shows|card|pass|new route|\w+)", l)
        kinds[m[1] if m else "other"] += 1; lines.append(l)
open(sys.argv[4], "w").write("\n".join(lines) + "\n")
total = sum(map(len, now.values()))
if not trips: print(f"THE SAME: {len(now)} drives, {total} lines, to the letter"); sys.exit(0)
print(f"DIFFERENT on {trips} of {len(now)} drives: " + ", ".join(f"{k} {n}" for k, n in kinds.most_common()))
print("\n".join(lines[:most])); print(f"All of it: {sys.argv[4]}"); sys.exit(1)
P
