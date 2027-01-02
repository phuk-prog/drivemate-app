#!/usr/bin/env python3
"""open_names.py OPEN_NAMES.zip OUT.tsv

Great Britain's roads and places by Ordnance Survey's own list (OS Open Names, Open Government Licence: "Contains OS data (c) Crown
copyright and database right"). The map the rest comes from does not have every road yet, or has it as a track. dm_search_build adds what is
missing. OUT: road or the kind of place, name, easting, northing, and how many metres from there to its far corner.
"""
import csv
import io
import math
import sys
import zipfile

KINDS = {"City": "city", "Town": "town", "Village": "village", "Hamlet": "hamlet", "Suburban Area": "suburb", "Other Settlement": "hamlet"}
n = 0
with zipfile.ZipFile(sys.argv[1]) as z, open(sys.argv[2], "w", encoding="utf-8") as out:
    for name in sorted(z.namelist()):
        if not name.startswith("Data/") or not name.endswith(".csv"):
            continue
        for r in csv.reader(io.TextIOWrapper(z.open(name), "utf-8-sig")):
            kind = "road" if r[7] == "Named Road" else KINDS.get(r[7]) if r[6] == "populatedPlace" else None
            if not kind:
                continue
            x, y, *box = (float(v or 0) for v in (r[8], r[9], *r[12:16]))
            far = max(math.hypot(x - a, y - b) for a in box[0::2] for b in box[1::2]) if all(box) else 0
            # In Wales and parts of Scotland a road has two names, both on the sign.
            for called in {r[2].strip(), r[4].strip()} - {""}:
                out.write(f"{kind}\t{called}\t{x:.0f}\t{y:.0f}\t{far:.0f}\n")
                n += 1
if n < 800_000:
    sys.exit(f"Only {n} names: that is not the whole list")
print(n, "names")
