#!/usr/bin/env python3
"""Is TfL's list of road disruptions still in the shape the app reads (online/Tfl.kt)? Prints counts only.

  curl -sS https://api.tfl.gov.uk/Road/all/Disruption | python3 tools/online/tfl_shape.py

Powered by TfL Open Data.
"""
import collections
import json
import sys

raw = sys.stdin.read()
a = json.loads(raw)
c = collections.Counter()
for o in a:
    c["status " + str(o.get("status"))] += 1
    c["severity " + str(o.get("severity"))] += 1
    c["category " + str(o.get("category"))] += 1
    c["has a place"] += isinstance(json.loads(o.get("point") or "null"), list)
    for s in o.get("streets") or []:
        c[f"street {s.get('closure')}, {s.get('directions')}"] += 1
        for g in s.get("segments") or []:
            line = json.loads(g.get("lineString") or "[]")
            c["lines of two points or more"] += len(line) >= 2 and all(len(p) == 2 for p in line)
print(f"{len(a)} disruptions, {len(raw) / 1e6:.1f} MB")
for k, n in sorted(c.items()):
    print(f"{n:6} {k}")
WAYS = ("both", "all", "northbound", "eastbound", "southbound", "westbound", "north ", "south ")
strange = [k for k in c if k.startswith("street Closed") and not k.split(", ")[1].lower().startswith(WAYS)]
if strange:
    print("directions the app does not know:", strange)
ok = not strange and len(a) > 0 and c["has a place"] > 0 and any(k.startswith("status Active") for k in c)
print("PASS" if ok else "FAIL: the app would find nothing in this")
sys.exit(not ok)
