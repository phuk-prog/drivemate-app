#!/usr/bin/env python3
"""spots.py UK-places.osm.pbf OUT.tsv: level crossings, red-light cameras and roads past schools, from OpenStreetMap.

Needs pyosmium. The file must hold railway=level_crossing nodes, enforcement relations, speed_camera nodes, amenity=school
and the roads, with all their nodes (osmium tags-filter does that; see .github/workflows/spots-data.yml).
Lines out, (c) OpenStreetMap contributors, ODbL 1.0:
  X  lat  lon   where a railway crosses a road on the level
  R  lat  lon   a camera that watches traffic lights
  S  lat  lon   a road within 25 m of a school's grounds, at the place nearest to it: one for each road and school
"""
import math
import sys

import osmium

NEAR_M = 25.0
CELL = 0.0004                     # about 44 m north to south; east to west it is at least 21 m in the UK
M_LAT = 111195.0
ROADS = {"trunk", "primary", "secondary", "tertiary", "unclassified", "residential", "living_street"}


def cell(lat, lon):
    return (math.floor(lat / CELL), math.floor(lon / CELL))


def between(a, b, step):
    """a, then points towards b no more than `step` metres apart, without b."""
    k = math.cos(math.radians(a[0]))
    n = max(1, math.ceil(math.hypot((b[0] - a[0]) * M_LAT, (b[1] - a[1]) * M_LAT * k) / step))
    return [(a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n) for i in range(n)]


def line_of(way):
    return [(n.lat, n.lon) for n in way.nodes if n.location.valid()]


def main(src, out):
    crossings, red, devices, rings = {}, {}, set(), {}
    member_of = {}
    for r in osmium.FileProcessor(src, osmium.osm.RELATION):
        t = r.tags
        if t.get("type") == "enforcement" and t.get("enforcement") == "traffic_signals":
            devices.update(m.ref for m in r.members if m.type == "n" and m.role == "device")
        if t.get("amenity") == "school":
            for m in r.members:
                if m.type == "w" and m.role != "inner":
                    member_of[m.ref] = -r.id
    # The edge of each school's grounds, as points close together, by square.
    edge = {}

    def add_edge(school, pts):
        for a, b in zip(pts, pts[1:]):
            for p in between(a, b, 15.0):
                edge.setdefault(cell(*p), []).append((school, p[0], p[1]))

    for n in osmium.FileProcessor(src, osmium.osm.NODE).with_filter(osmium.filter.KeyFilter("railway", "enforcement", "highway")):
        t, at = n.tags, (n.location.lat, n.location.lon)
        if t.get("railway") == "level_crossing":
            crossings[n.id] = at
        if t.get("enforcement") == "traffic_signals" or (t.get("highway") == "speed_camera" and "traffic_signals" in t.get("camera:type", "")):
            red[n.id] = at
    if devices:
        for n in osmium.FileProcessor(src, osmium.osm.NODE).with_filter(osmium.filter.IdFilter(devices)):
            red[n.id] = (n.location.lat, n.location.lon)
    ways = lambda: osmium.FileProcessor(src, osmium.osm.NODE | osmium.osm.WAY).with_locations()
    for o in ways().with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)):
        if o.id in member_of or o.tags.get("amenity") == "school":
            add_edge(member_of.get(o.id, o.id), line_of(o))
    close = {(y + j, x + i) for y, x in edge for j in (-1, 0, 1) for i in (-1, 0, 1)}
    best = {}                     # (school, road's name or number) -> (metres, lat, lon)
    for o in ways().with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)):
        t = o.tags
        if t.get("highway") not in ROADS or t.get("access") in ("no", "private"):
            continue
        pts = line_of(o)
        name = t.get("name") or t.get("ref") or o.id
        for a, b in zip(pts, pts[1:]):
            for p in between(a, b, 10.0):
                y, x = cell(*p)
                if (y, x) not in close:
                    continue
                k = math.cos(math.radians(p[0]))
                for j in (-1, 0, 1):
                    for i in (-1, 0, 1):
                        for school, lat, lon in edge.get((y + j, x + i), ()):
                            d = math.hypot((lat - p[0]) * M_LAT, (lon - p[1]) * M_LAT * k)
                            if d <= NEAR_M and d < best.get((school, name), (1e9,))[0]:
                                best[(school, name)] = (d, p[0], p[1])
    lines = [("X", *p) for p in crossings.values()] + [("R", *p) for p in red.values()] + [("S", b[1], b[2]) for b in best.values()]
    lines = sorted({f"{k}\t{lat:.5f}\t{lon:.5f}" for k, lat, lon in lines})
    with open(out, "w") as f:
        f.write("# Level crossings, red-light cameras and roads past schools, (c) OpenStreetMap contributors, ODbL 1.0. Built by tools/roadside/spots.py.\n")
        f.write("\n".join(lines) + "\n")
    print(len(crossings), "level crossings,", len(red), "red-light cameras,", len(best), "roads past", len({s for s, _ in best}), "schools")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
