#!/usr/bin/env python3
"""race_score.py ROADS.osm.pbf WORK_FOLDER ENGINE...: every engine's routes against the map's own rules, and its GPS.

Takes engine_race.py's files (and ours in the same form). A route is only a line, so its points are first found again among
the map's own: then legal.py goes along it exactly as it does along ours."""
import collections
import json
import math
import re
import subprocess
import sys
from pathlib import Path

import osmium

from legal import NOT_ROADS


def metres(a, b):
    return math.hypot((a[0] - b[0]) * 111195, (a[1] - b[1]) * 111195 * math.cos(math.radians(a[0])))


def key(p):
    return round(p[0] * 1e6), round(p[1] * 1e6)


def main():
    pbf, work, engines = sys.argv[1], Path(sys.argv[2]), sys.argv[3:]
    routes = {e: [json.loads(l) for l in open(work / f"{e}.routes.jsonl")] for e in engines}
    want = {key(p) for rs in routes.values() for r in rs for p in r["points"]}
    at = collections.defaultdict(list)
    for n in osmium.FileProcessor(pbf, osmium.osm.NODE):
        # The map has seven decimals and a route six: a last 5 may have gone either way.
        x, y = n.location.y / 10, n.location.x / 10
        for k in {(a, b) for a in (math.floor(x), math.ceil(x)) for b in (math.floor(y), math.ceil(y)) if abs(a - x) <= 0.51 and abs(b - y) <= 0.51}:
            if k in want:
                at[k].append(n.id)
    known = {n for v in at.values() for n in v}
    pair, side = {}, {}   # a path drawn on top of a road is not what a car's route is on
    for w in osmium.FileProcessor(pbf, osmium.osm.WAY).with_filter(osmium.filter.KeyFilter("highway", "route")):
        refs = [n.ref for n in w.nodes]
        for a, b in zip(refs, refs[1:]):
            if a in known and b in known:
                into = side if w.tags.get("highway") in NOT_ROADS else pair
                into.setdefault((a, b), w.id)
                into.setdefault((b, a), w.id)
    pair = {**side, **pair}
    result = {}
    for e in engines:
        kept = lost = 0
        with open(work / f"{e}.legal.jsonl", "w") as dump, open(work / f"{e}.legal.tsv", "w") as nodes:
            for r in routes[e]:
                P, ids = [], []
                for p in r["points"][1:-1]:  # the ends lie part way along a road
                    c = at.get(key(p))
                    if not c:
                        continue
                    n = next((x for x in c if ids and (ids[-1], x) in pair), c[0])
                    if not ids or n != ids[-1]:
                        ids.append(n)
                        P.append(p)
                # Pieces that join on the map; a gap (a point left out) starts another.
                part, k = 0, 0
                while k < len(ids) - 1:
                    z = k
                    while z < len(ids) - 1 and (ids[z], ids[z + 1]) in pair:
                        z += 1
                    if z - k >= 3:
                        d = [0.0]
                        for a, b in zip(P[k:z], P[k + 1:z + 1]):
                            d.append(d[-1] + metres(a, b))
                        kept += d[-1]
                        jid = f"{r['id']}.{part}"
                        part += 1
                        json.dump({"id": jid, "points": P[k:z + 1], "at": d, "ways": [pair[ids[q], ids[q + 1]] for q in range(k, z)], "roads": [], "steps": [], "passes": []}, dump)
                        dump.write("\n")
                        nodes.write(f"{jid}\t1\t0\t0\t0\t0\t{','.join(map(str, ids[k:z + 1]))}\n")
                    k = max(z, k + 1)
                lost += r["m"]
        text = subprocess.run([sys.executable, str(Path(__file__).with_name("legal.py")), pbf, str(work / f"{e}.legal.jsonl"), str(work / f"{e}.legal.tsv"), "--list", "6"],
                              capture_output=True, text=True).stdout
        ms = {b: sorted(r["ms"] for r in routes[e] if r["id"].startswith(b)) for b in ("short", "medium", "long", "vlong")}
        print(f"\n===== {e}: {len(routes[e])} routes, {kept / 1609.344:,.0f} of {lost / 1609.344:,.0f} miles followed on the map; planning ms, middle: "
              + ", ".join(f"{b} {v[len(v) // 2]:.1f}" for b, v in ms.items() if v))
        print(text)
        try:
            err = collections.defaultdict(list)
            none = 0
            for l in open(work / f"{e}.gps.tsv"):
                d, _, a, b, c, f, fix = l.rstrip("\n").split("\t")
                if fix != "1":
                    continue
                if not a:
                    none += 1
                    continue
                err[d.split("-")[1]].append(metres((float(a), float(b)), (float(c), float(f))))
            for k in ("all", "clean", "wrong"):
                v = sorted(x for n, y in err.items() for x in y if k == "all" or n.startswith(k))
                print(f"GPS {k}: {len(v)} fixes, metres from the car: middle {v[len(v) // 2]:.1f}, 95% {v[int(.95 * len(v))]:.1f}, 99% {v[int(.99 * len(v))]:.1f}, over 15 m {100 * sum(x > 15 for x in v) / len(v):.2f}%; no place given {none}")
        except FileNotFoundError:
            print("no GPS file")


if __name__ == "__main__":
    main()
