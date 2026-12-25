#!/usr/bin/env python3
"""The road key with the road to each junction, for tomtom_lanes.py and Settings > Compare lanes.

  python3 tools/guidance/road_key_roads.py GUIDANCE.jsonl > app/src/main/assets/roadside/lane-compare.tsv

Each line: n, road, kind (stay or turn), total lanes, our lanes, need, DriveMate's mark, junction lat, lon, then the
road from 900 m before to 500 m after it as lat,lon;lat,lon... Rebuild when road_key.py gives different marks.
"""
import collections, json, sys
import os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from road_key import marks_of, rows_of, nearest

rows = rows_of('tools/guidance/reference/road-key.tsv'); want = collections.defaultdict(list)
for r in rows: want[r[5]].append(r)
print("# Real junctions and their lanes, read from KartaView street photos (contributors, CC BY-SA 4.0).")
print("# Roads (c) OpenStreetMap contributors, ODbL 1.0. Built by tools/guidance/road_key_roads.py.")
out = []
for l in open(sys.argv[1]):
    jid = l[7:l.index('"', 7)]
    if jid not in want: continue
    j = json.loads(l)
    for r in want.pop(jid):
        i = nearest(j, (float(r[3]), float(r[4]))); d = j['at'][i]
        path = [p for p, a in zip(j['points'], j['at']) if d-900 <= a <= d+500]
        out.append((int(r[0]), '\t'.join([r[0], r[2], 'stay' if r[1].startswith('stay') else 'turn', r[6], r[7], r[8], marks_of(j, r)[0], r[3], r[4],
                    ';'.join(f'{a:.5f},{b:.5f}' for a, b in path)])))
for _, s in sorted(out): print(s)
