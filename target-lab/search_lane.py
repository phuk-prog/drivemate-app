#!/usr/bin/env python3
"""search_lane.py SEARCH_TOOL uk.dmsearch ROADS.osm.pbf OUT.json SEED [COUNT]

New random street searches. The right answer is where OpenStreetMap itself has the street. Three ways of typing each: as it is, with one
slip of the finger, and its first letters. `near` is a place up to 8 km from it, as for a driver who searches where they are.
"""
import json
import math
import random
import subprocess
import sys
import tempfile

import osmium

tool, index, pbf, out, seed = sys.argv[1:6]
count = int(sys.argv[6]) if len(sys.argv) > 6 else 300
rng = random.Random(int(seed))
streets = []
with tempfile.TemporaryDirectory() as d:
    # Every 997th or so named street; the seed says which.
    picked = []
    skip = rng.randrange(1, 800)
    for w in osmium.FileProcessor(pbf, osmium.osm.WAY).with_filter(osmium.filter.KeyFilter("name")):
        t = w.tags
        if t.get("highway") in ("residential", "tertiary", "secondary", "primary", "unclassified"):
            skip -= 1
            if skip == 0:
                picked.append((t["name"], w.nodes[len(w.nodes) // 2].ref))
                skip = rng.randrange(1, 800)
    rng.shuffle(picked)
    picked = picked[:count]
    with open(d + "/ids", "w") as f:
        f.writelines(f"n{n}\n" for _, n in picked)
    subprocess.run(["osmium", "getid", "--no-progress", "-i", d + "/ids", pbf, "-o", d + "/n.osm.pbf"], check=True)
    at = {n.id: (n.location.lat, n.location.lon) for n in osmium.FileProcessor(d + "/n.osm.pbf")}


def slip(s):
    # In the middle of a word of four letters or more: nobody is asked to guess where a space went.
    spots = [k for k in range(1, len(s) - 2) if s[k - 1:k + 3].isalpha()]
    if not spots:
        return s
    k = rng.choice(spots)
    how = rng.randrange(3)
    return s[:k] + s[k + 1] + s[k] + s[k + 2:] if how == 0 and k + 1 < len(s) else s[:k] + s[k + 1:] if how == 1 else s[:k] + s[k] + s[k:]


ask, want = [], {}
for i, (name, n) in enumerate(picked):
    if n not in at:
        continue
    lat, lon = at[n]
    near = (lat + rng.uniform(-.07, .07), lon + rng.uniform(-.1, .1))
    for how, q in (("exact", name), ("slip", slip(name)), ("start", name[: max(4, len(name) * 2 // 3)])):
        want[f"{how}-{i}"] = (name, lat, lon, q)
        ask.append(f"{how}-{i}\t{q}\t{near[0]:.5f}\t{near[1]:.5f}\n")
p = subprocess.run([tool, index], input="".join(ask), capture_output=True, text=True, check=True)
ms, rank = {}, {}
for line in p.stdout.splitlines():
    f = line.split("\t")
    if f[1] == "ms":
        ms[f[0]] = float(f[2])
    else:
        name, lat, lon, _ = want[f[0]]
        far = math.hypot(float(f[4]) - lat, (float(f[5]) - lon) * math.cos(math.radians(lat))) * 111.3
        # The same street, or one of that name no farther off than the town it is in.
        if far < 3 and name.lower() in f[6].lower():
            rank.setdefault(f[0], int(f[1]))
res = {}
for how in ("exact", "slip", "start"):
    ks = [k for k in want if k.startswith(how)]
    res[how] = {"asked": len(ks), "top3": sum(rank.get(k, 99) <= 3 for k in ks), "found": sum(k in rank for k in ks)}
json.dump({"ms": list(ms.values()), "by": res, "not_in_top3": [(k, want[k][3], want[k][0], want[k][1:3]) for k in want if rank.get(k, 99) > 3][:60]}, open(out, "w"), indent=1)
print(res, "slowest ms", max(ms.values()))
