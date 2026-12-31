#!/usr/bin/env python3
"""learned.py RECORD_DUMP CORE_FOLDER ROADSIDE.tsv,... WORK_FOLDER: is every fault found on a real drive still mended?

Drives past each place in reference/learned.tsv and looks for what has to be shown or said there, and for what must not be."""
import collections
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
tool, core, side, work = sys.argv[1:5]
rows = [l.rstrip("\n").split("\t") for l in open(os.path.join(HERE, "reference", "learned.tsv"), encoding="utf-8") if l.strip() and l[0] != "#"]
bad = [r for r in rows if len(r) != 9 or r[6] not in "+-"]
if bad:
    sys.exit(f"learned.tsv: not nine columns, or neither + nor -: {bad[0]}")
drives = {}
for r in rows:
    drives.setdefault(tuple(r[2:6]), f"d{len(drives)}")
with open(work + "/learned-journeys.tsv", "w") as f:
    for p, name in drives.items():
        f.write("\t".join([name, "learned", *p]) + "\n")
out = work + "/learned-record.txt"
subprocess.run([tool, core + "/uk.dmcore", core + "/uk.dmcore.ways", work + "/learned-journeys.tsv", side, out, "--usual"], check=True, stdout=subprocess.DEVNULL)
lines, name = collections.defaultdict(list), None
for l in open(out, encoding="utf-8"):
    if l.startswith("== "):
        name = l.split()[1]
    else:
        lines[name].append(l.rstrip("\n"))
wrong = 0
for place, day, a, b, c, d, want, what, why in rows:
    got = lines[drives[a, b, c, d]]
    if not got or "no route" in got[0]:
        ok, note = False, "no route there any more: put its two ends right"
    else:
        hit = next((l for l in got if re.search(what, l)), None)
        ok, note = (hit is not None) == (want == "+"), why
    wrong += not ok
    print(f"{'ok   ' if ok else 'BACK '} {place} ({day}): {note}")
print(f"{len(rows) - wrong} of {len(rows)} still mended")
sys.exit(wrong > 0)
