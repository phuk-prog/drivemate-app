#!/usr/bin/env python3
"""raw_facts.py ROADS.osm.pbf OUT.pkl POINTS.tsv: what the raw map says of cameras, zones, lights and bumps.

Read straight from OpenStreetMap, not from DriveMate's own files. POINTS.tsv: every camera (for dm_roads_near).
"""
import pickle
import sys

import osmium
from osmium.filter import IdFilter, KeyFilter, TagFilter

SIGNAL_CROSSING = {"traffic_signals", "toucan", "pelican", "puffin", "pegasus"}


def main():
    pbf, out, points = sys.argv[1:4]
    f = {"nodes": {}, "rels": [], "at": {}}
    keys = KeyFilter("highway", "enforcement", "traffic_calming", "speed_camera")
    for n in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(keys):
        t = n.tags
        h = t.get("highway")
        crossing = h == "crossing" and (t.get("crossing") in SIGNAL_CROSSING or t.get("crossing:signals") == "yes")
        if h in ("speed_camera", "traffic_signals") or crossing or t.get("enforcement") or t.get("traffic_calming") or t.get("speed_camera"):
            f["nodes"][n.id] = (n.location.lat, n.location.lon, dict(t))
    want = set()
    for r in osmium.FileProcessor(pbf, osmium.osm.RELATION).with_filter(TagFilter(("type", "enforcement"))):
        m = [(x.type, x.ref, x.role) for x in r.members]
        f["rels"].append((r.id, dict(r.tags), m))
        want.update(i for k, i, _ in m if k == "n")
    for n in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(IdFilter(want)):
        f["at"][n.id] = (n.location.lat, n.location.lon)
    cams = {i for i, (_, _, t) in f["nodes"].items() if t.get("highway") == "speed_camera" or t.get("enforcement") in ("maxspeed", "average_speed")}
    for _, t, m in f["rels"]:
        if t.get("enforcement") in ("maxspeed", "average_speed"):
            cams.update(i for k, i, role in m if role == "device" and i in f["at"])
    with open(points, "w") as o:
        for i in sorted(cams):
            a = f["nodes"].get(i) or f["at"][i]
            o.write(f"{i}\t{a[0]:.7f}\t{a[1]:.7f}\n")
    pickle.dump(f, open(out, "wb"))


if __name__ == "__main__":
    main()
