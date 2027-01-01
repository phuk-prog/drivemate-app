#!/usr/bin/env bash
# Fresh identical source probes on exact two revisions; never invoke legacy tests.
set -euo pipefail
baseline="$1"
candidate="$2"
out="$3"
mkdir -p "$out"
before_sha="$(git -C "$baseline" rev-parse HEAD)"
after_sha="$(git -C "$candidate" rev-parse HEAD)"
{
  echo "before_sha=$before_sha"
  echo "after_sha=$after_sha"
  g++ --version
  uname -a
  python3 --version
} > "$out/environment.txt"
shopt -s nullglob
root="$(cd "$(dirname "$0")/../.." && pwd)"
for role in before after; do
  if [[ "$role" == before ]]; then source_repo="$baseline"; else source_repo="$candidate"; fi
  for probe in gps_probe gps_candidate_holdout; do
    fixture="$root/audit-cleanroom/$probe.cpp"
    [[ "$probe" == gps_candidate_holdout ]] && fixture="$root/audit-cleanroom/ci/$probe.cpp"
    g++ -std=c++20 -O2 -Wall -Wextra -I "$source_repo/engine/include" "$fixture" \
      "$source_repo"/engine/src/{gps_filter,geo,gnss_quality,motion_sensors}.cpp \
      -o "$out/$role-$probe"
    status=0
    "$out/$role-$probe" > "$out/$role-$probe.tsv" || status=$?
    echo "$role $probe exit=$status" | tee -a "$out/probe-exits.txt"
    if [[ "$status" != 0 && "$status" != 1 ]]; then exit "$status"; fi
  done
done
python3 "$root/audit-cleanroom/ci/compare_gps.py" \
 --before "$out"/before-*.tsv --after "$out"/after-*.tsv \
 --before-sha "$before_sha" --after-sha "$after_sha" --output "$out/comparison.json"
