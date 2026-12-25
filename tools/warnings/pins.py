#!/usr/bin/env python3
"""pins.py ROADS.osm.pbf CAMERAS.tsv CAMROADS.tsv RAW-CAMS.tsv [--write OUT.tsv]: does each camera in the app's file look the way the traffic goes?

For every camera pinned to one direction: the raw map's one-way road under the pin, in the way it is driven.
RAW-CAMS is tools/roadside/extract.py's output, line for line the cameras of CAMERAS.tsv.
--write: the same file with those cameras turned round, to try what it is worth (cameras with a known stretch are left).
"""
import collections
import math
import sys

import osmium
from osmium.filter import IdFilter

from score import apart, bearing, nearest, one_way


def main():
    pbf, pub, camroads, raw = sys.argv[1:5]
    ids = [x.split("\t") for x in open(raw) if x.startswith("C")]
    pins = [x.split("\t") for x in open(pub) if x.startswith("C")]
    turned = {}
    if len(ids) != len(pins):
        sys.exit(f"{len(ids)} cameras in the raw list, {len(pins)} in the app's: not line for line")
    near = collections.defaultdict(list)
    for x in open(camroads):
        f = x.split("\t")
        near[int(f[0])].append((int(f[1]), float(f[4]), float(f[5])))
    ways, nodes = {}, {}
    want = {w for v in near.values() for w, _, _ in v}
    for o in osmium.FileProcessor(pbf, osmium.osm.WAY).with_filter(IdFilter(want)):
        if one_way(dict(o.tags)):
            ways[o.id] = (one_way(dict(o.tags)), [n.ref for n in o.nodes], o.tags.get("highway"), o.tags.get("ref") or o.tags.get("name"))
    points = {n for _, r, _, _ in ways.values() for n in r}
    for n in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(IdFilter(points)):
        nodes[n.id] = (n.location.lat, n.location.lon)
    count, wrong = collections.Counter(), []
    for i, (r, p) in enumerate(zip(ids, pins)):
        if p[4] != "1":
            count["for both directions"] += 1
            continue
        at, looks = (float(p[1]), float(p[2])), float(p[3])
        best = (1e9, None)
        for w, _, _ in near[int(r[1])]:
            if w in ways:
                way, refs, *_ = ways[w]
                for a, b in zip(refs, refs[1:]):
                    d, _ = nearest(at, nodes[a], nodes[b])
                    if d < best[0]:
                        best = (d, bearing(nodes[a], nodes[b]) if way > 0 else bearing(nodes[b], nodes[a]), w)
        known = "with a known stretch" if len(r) > 5 else "one-way road only"
        if best[0] > 1.0:
            count[known, "not on a one-way road"] += 1
            continue
        ok = apart(best[1], looks) < 90
        count[known, "right" if ok else "AGAINST THE TRAFFIC"] += 1
        if not ok:
            if len(r) <= 5:
                turned[i] = f"{best[1]:.0f}"
            wrong.append(f"{r[1]} {at[0]:.5f},{at[1]:.5f} way {best[2]} {ways[best[2]][2]} {ways[best[2]][3]} traffic {best[1]:.0f}, pinned {looks:.0f}")
    for k, v in count.items():
        print(k, v)
    if "--write" in sys.argv:
        i = 0
        with open(sys.argv[sys.argv.index("--write") + 1], "w") as o:
            for x in open(pub):
                if x.startswith("C"):
                    f = x.split("\t")
                    f[3] = turned.get(i, f[3])
                    x = "\t".join(f)
                    i += 1
                o.write(x)
    print("\n".join(wrong[:: max(1, len(wrong) // 12)]))


if __name__ == "__main__":
    main()
