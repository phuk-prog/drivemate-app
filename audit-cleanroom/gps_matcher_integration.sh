#!/usr/bin/env bash
set -euo pipefail
before="$1"
after="$2"
out="$3"
mkdir -p "$out"
{
 g++ --version
 uname -a
 echo "before=$(git -C "$before" rev-parse HEAD)"
 echo "after=$(git -C "$after" rev-parse HEAD)"
} > "$out/environment.txt"
for role in before after; do
 if [[ "$role" == before ]]; then src="$before"; else src="$after"; fi
 g++ -std=c++20 -O2 -Wall -Wextra -I "$src/engine/include" \
  audit-cleanroom/gps_matcher_integration.cpp "$src"/engine/src/{gps_filter,geo,gnss_quality,motion_sensors,route_matcher,blind_tracker}.cpp \
  -o "$out/$role"
 rc=0
 "$out/$role" > "$out/$role.tsv" || rc=$?
 echo "$role process status: $rc"
 [[ "$rc" == 0 || "$rc" == 1 ]] || exit "$rc"
 cat "$out/$role.tsv"
done
PYTHONPATH=audit-cleanroom/ci python3 - "$out" "$before" "$after" <<'PY'
from compare_gps import compare
import json,pathlib,subprocess,sys
out=pathlib.Path(sys.argv[1]); rows=compare([out/'before.tsv'],[out/'after.tsv'])
counts={k:sum(r['change']==k for r in rows) for k in ['IMPROVED','REGRESSED','UNCHANGED_PASS','REMAINING_FAILURE']}
def sha(path):return subprocess.check_output(['git','-C',path,'rev-parse','HEAD'],text=True).strip()
d={'stage':'05.02','finding':'F-05.01-0001','scope':'native synthetic GPS filter and route matcher; not Android integration or reroute engine',
'before_sha':sha(sys.argv[2]),'after_sha':sha(sys.argv[3]),'counts':counts,'results':rows}
(out/'comparison.json').write_text(json.dumps(d,indent=2)+'\n')
print(json.dumps(counts))
sys.exit(1 if counts['REGRESSED'] or counts['REMAINING_FAILURE'] or not counts['IMPROVED'] else 0)
PY
