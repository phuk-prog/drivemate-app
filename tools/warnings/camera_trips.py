#!/usr/bin/env python3
"""camera_trips.py CAMERAS.tsv OUT.tsv [--each N] [--seed S]: short drives past real cameras and average-speed zones.

Every kind of camera in the app's file is met: with and without a direction, with and without a limit, N of each, at
random. For each: along the road past it (cam-*-on), back the other way (cam-*-back), and across it (cam-*-across: a side
road, or a road above or below). Zones: right through, from before the start to its middle, and from its middle on.
The trips are only aimed at the camera; score.py works out from the raw map which of them it really watches.
"""
import collections
import math
import random
import sys


def move(lat, lon, bearing, m):
    b = math.radians(bearing)
    return lat + m * math.cos(b) / 111195, lon + m * math.sin(b) / (111195 * math.cos(math.radians(lat)))


def bearing(a, b):
    return math.degrees(math.atan2((b[1] - a[1]) * math.cos(math.radians(a[0])), b[0] - a[0])) % 360


def main():
    src, out = sys.argv[1:3]
    arg = lambda k, d: int(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else d
    each, rng = arg("--each", 12), random.Random(arg("--seed", 8))
    kinds, zones = collections.defaultdict(list), []
    for i, line in enumerate(open(src)):
        f = line.rstrip("\n").split("\t")
        if f[0] == "C":
            kinds[("one" if f[4] == "1" else "both") + ("-mph" if f[5] != "0" else "-none")].append((i, *map(float, f[1:4])))
        elif f[0] == "Z":
            zones.append((i, *map(float, f[1:5])))
    n = 0
    with open(out, "w") as o:
        def put(name, a, b):
            nonlocal n
            n += 1
            o.write(f"{name}\tcamera\t{a[0]:.6f}\t{a[1]:.6f}\t{b[0]:.6f}\t{b[1]:.6f}\n")
        for kind, cams in sorted(kinds.items()):
            for i, lat, lon, b in rng.sample(cams, min(each, len(cams))):
                back, on = move(lat, lon, b + 180, 1500), move(lat, lon, b, 1500)
                put(f"cam-{kind}-{i}-on", back, on)
                put(f"cam-{kind}-{i}-back", on, back)
                put(f"cam-{kind}-{i}-across", move(lat, lon, b + 90, 1000), move(lat, lon, b - 90, 1000))
        for i, a, b, c, d in zones:
            way = bearing((a, b), (c, d))
            mid = ((a + c) / 2, (b + d) / 2)
            before, after = move(a, b, way + 180, 1500), move(c, d, way, 1500)
            put(f"zone-{i}-through", before, after)
            put(f"zone-{i}-leave", before, mid)
            put(f"zone-{i}-join", mid, after)
    print(n, "trips;", ", ".join(f"{len(v)} {k}" for k, v in sorted(kinds.items())), f"cameras, {len(zones)} zones")


if __name__ == "__main__":
    main()
