#!/usr/bin/env python3
"""other_names.py ROADS.osm.pbf OUT.tsv

What roads are called besides the name on the map: in Welsh, Scottish Gaelic, Irish or English, and the name people there use. All of them may be
on the sign, and any may be typed. OUT: name, lat, lon of the middle of each piece. Needs python's osmium.
(c) OpenStreetMap contributors, ODbL 1.0, https://www.openstreetmap.org/copyright
"""
import sys

import osmium

KEYS = ("name:cy", "name:gd", "name:ga", "name:en", "alt_name", "loc_name", "official_name")
NOT_DRIVEN = {"footway", "cycleway", "path", "steps", "bridleway", "corridor", "elevator", "platform", "proposed", "construction", "razed", "abandoned"}
n = 0
with open(sys.argv[2], "w", encoding="utf-8") as out:
    for w in osmium.FileProcessor(sys.argv[1], osmium.osm.NODE | osmium.osm.WAY).with_locations():
        if not w.is_way() or w.tags.get("highway", "footway") in NOT_DRIVEN or not any(k in w.tags for k in KEYS):
            continue
        names = {v.strip() for k in KEYS for v in w.tags.get(k, "").split(";")} - {"", w.tags.get("name", "")}
        at = w.nodes[len(w.nodes) // 2]
        if not at.location.valid():
            continue
        for name in sorted(names):
            out.write(f"{' '.join(name.split())}\t{at.lat:.6f}\t{at.lon:.6f}\n")
            n += 1
if n < 20_000:
    sys.exit(f"Only {n} names: that is not the whole map")
print(n, "other names")
