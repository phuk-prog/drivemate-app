#!/usr/bin/env python3
"""spots.py UK-places.osm.pbf OUT.tsv: what to look out for on the road, from OpenStreetMap: level crossings, red-light cameras, schools, bumps and more.

Needs pyosmium. The file must hold railway=level_crossing nodes, enforcement relations, speed_camera nodes, amenity=school
and the roads, with all their nodes (osmium tags-filter does that; see .github/workflows/spots-data.yml).
Lines out, (c) OpenStreetMap contributors, ODbL 1.0:
  X  lat  lon   where a railway crosses a road on the level
  R  lat  lon   a camera that watches traffic lights
  S  lat  lon   a road within 25 m of a school's grounds, at the place nearest to it: one for each road and school
  Y  kind  lat  lon  value  bearing   the rest. kind: the number in engine/include/dm/roadside.hpp (Spot::Kind); value: metres,
     tonnes or per cent, else 0; bearing: only for those who drive that way, or -1 for both. What is mapped on a stretch of
     road, such as a height limit, is put where the stretch begins, once from each side.
"""
import math
import re
import sys

import osmium

NEAR_M = 25.0
CELL = 0.0004                     # about 44 m north to south; east to west it is at least 21 m in the UK
M_LAT = 111195.0
HUMP, PEDESTRIAN, NARROWING, RUMBLE, FORD, GRID, STEEP, HUMP_BRIDGE, ANIMALS, HEIGHT, WIDTH, WEIGHT = range(3, 15)
# Limits: the tags, and the most that is worth telling anybody.
LIMITS = ((HEIGHT, ("maxheight", "maxheight:physical"), 5.0), (WIDTH, ("maxwidth", "maxwidth:physical"), 3.2), (WEIGHT, ("maxweight", "maxweightrating"), 44.0))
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


def number(text):
    """Metres or tonnes from what mappers write: 4.2, 4.2 m, 13'9", 7.5 t. None: not a number."""
    t = text.strip().lower().replace("\u2019", "'").replace("\u2033", '"').replace("\u2032", "'")
    m = re.fullmatch(r"(\d+)\s*(?:'|ft|feet)\s*(?:(\d+(?:\.\d+)?)\s*(?:\"|''|in)?)?", t)
    if m:
        return round(int(m[1]) * 0.3048 + float(m[2] or 0) * 0.0254, 2)
    m = re.fullmatch(r"(\d+(?:\.\d+)?)\s*(m|t|kg|tonnes?|mgw)?", t)
    return None if not m else float(m[1]) / 1000 if m[2] == "kg" else float(m[1])


def slope(text):
    """Per cent, up in the direction the road is drawn. None: not given as a number."""
    m = re.fullmatch(r"([+-]?\d+(?:\.\d+)?)\s*(%|\u00b0)", text.strip())
    if not m:
        return None
    return float(m[1]) if m[2] == "%" else 100 * math.tan(math.radians(float(m[1])))


def limits(t):
    for kind, keys, most in LIMITS:
        found = [v for v in (number(t[k]) for k in keys if k in t) if v is not None and 1.0 <= v <= most]
        if found:
            yield kind, min(found)


def on_node(t):
    """What a point on a road is to look out for: kind and value."""
    calming = t.get("traffic_calming", "")
    if any(w in calming for w in ("hump", "bump", "table", "cushion")):
        yield HUMP, 0
    if "choker" in calming or "chicane" in calming or "narrow" in calming:
        yield NARROWING, 0
    if "rumble" in calming:
        yield RUMBLE, 0
    if t.get("highway") == "crossing" and t.get("crossing") not in ("unmarked", "no", "informal"):
        yield PEDESTRIAN, 0
    if t.get("ford") in ("yes", "stream"):
        yield FORD, 0
    if t.get("barrier") == "cattle_grid":
        yield GRID, 0
    if t.get("hazard") in ("animal_crossing", "horse_riders"):
        yield ANIMALS, 0
    if t.get("hazard") in ("hump_bridge", "humpback_bridge"):
        yield HUMP_BRIDGE, 0
    if t.get("barrier") == "height_restrictor":
        yield from ((k, v) for k, v in limits(t) if k == HEIGHT)


def on_way(t):
    """The same for a stretch of road; the third says it has another value for those who come from the far end."""
    calming = t.get("traffic_calming", "")
    if any(w in calming for w in ("hump", "bump", "table", "cushion")):
        yield HUMP, 0, 0
    if "choker" in calming or "chicane" in calming or "narrow" in calming:
        yield NARROWING, 0, 0
    if "rumble" in calming:
        yield RUMBLE, 0, 0
    if t.get("ford") in ("yes", "stream"):
        yield FORD, 0, 0
    if t.get("hazard") in ("animal_crossing", "horse_riders"):
        yield ANIMALS, 0, 0
    if "humpback" in t.get("bridge:structure", "") or t.get("hazard") in ("hump_bridge", "humpback_bridge"):
        yield HUMP_BRIDGE, 0, 0
    s = slope(t.get("incline", ""))
    if s is not None and 10 <= abs(s) <= 40:
        yield STEEP, round(s), round(-s)
    for kind, value in limits(t):
        yield kind, value, value


def inward(pts):
    """A place a little way into the stretch, and the way on from there."""
    k = math.cos(math.radians(pts[0][0]))
    a, b = pts[0], pts[1]
    y, x = (b[0] - a[0]) * M_LAT, (b[1] - a[1]) * M_LAT * k
    d = math.hypot(y, x)
    f = 0 if d == 0 else min(8.0, d / 2) / d
    return a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, round(math.degrees(math.atan2(x, y))) % 360


def main(src, out):
    crossings, red, devices = {}, {}, set()
    more = set()
    count = {}

    def add(kind, lat, lon, value, bearing):
        more.add(f"Y\t{kind}\t{lat:.5f}\t{lon:.5f}\t{value:g}\t{bearing}")
        count[kind] = count.get(kind, 0) + 1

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

    for n in osmium.FileProcessor(src, osmium.osm.NODE).with_filter(osmium.filter.KeyFilter("railway", "enforcement", "highway", "traffic_calming", "ford", "barrier", "hazard")):
        t, at = n.tags, (n.location.lat, n.location.lon)
        if t.get("railway") == "level_crossing":
            crossings[n.id] = at
        if t.get("enforcement") == "traffic_signals" or (t.get("highway") == "speed_camera" and "traffic_signals" in t.get("camera:type", "")):
            red[n.id] = at
        for kind, value in on_node(t):
            add(kind, *at, value, -1)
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
        if "highway" not in t or t.get("access") in ("no", "private"):
            continue
        for kind, value, back in on_way(t):
            pts = line_of(o)
            if len(pts) < 2:
                continue
            one_way = t.get("oneway", "") in ("yes", "1", "true") or t["highway"] in ("motorway", "motorway_link") or t.get("junction") == "roundabout"
            if t.get("oneway") != "-1":
                add(kind, *inward(pts)[:2], value, inward(pts)[2])
            if not one_way:
                far = inward(pts[::-1])
                add(kind, *far[:2], back, far[2])
        if t["highway"] not in ROADS:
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
    lines = sorted({f"{k}\t{lat:.5f}\t{lon:.5f}" for k, lat, lon in lines}) + sorted(more)
    with open(out, "w") as f:
        f.write("# What to look out for on the road, (c) OpenStreetMap contributors, ODbL 1.0. Built by tools/roadside/spots.py.\n")
        f.write("\n".join(lines) + "\n")
    print(len(crossings), "level crossings,", len(red), "red-light cameras,", len(best), "roads past", len({s for s, _ in best}), "schools")
    print("by kind:", dict(sorted(count.items())))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
