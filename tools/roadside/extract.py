#!/usr/bin/env python3
"""extract.py UK.osm.pbf OUT.tsv: every speed camera and average-speed zone in an OpenStreetMap extract.

Needs pyosmium. Lines out:
  C  id  lat  lon  limit_mph(0 unknown)  [from_lat from_lon to_lat to_lon]   a camera, and the stretch it enforces
  Z  from_lat  from_lon  to_lat  to_lon  limit_mph                           an average-speed zone
Then run dm_roadside_build to pin the cameras to their roads.
"""
import re
import sys

import osmium


def mph(v):
    m = re.fullmatch(r"\s*(\d+)\s*mph\s*", v or "")
    return int(m.group(1)) if m and int(m.group(1)) <= 70 else 0   # "96 mph" is a slip for 96 km/h


def main(src, out):
    cams = {}
    f = osmium.FileProcessor(src, osmium.osm.NODE).with_filter(osmium.filter.KeyFilter("highway", "enforcement"))
    for n in f:
        average = n.tags.get("enforcement") == "average_speed" or n.tags.get("speed_camera") in ("average", "average_speed")
        if n.tags.get("highway") == "speed_camera" or n.tags.get("enforcement") == "maxspeed" or average:
            cams[n.id] = [n.location.lat, n.location.lon, mph(n.tags.get("maxspeed")), None]
    rels = []
    for r in osmium.FileProcessor(src, osmium.osm.RELATION).with_filter(osmium.filter.TagFilter(("type", "enforcement"))):
        kind = r.tags.get("enforcement")
        if kind not in ("maxspeed", "average_speed"):
            continue
        nodes = {"from": [], "to": [], "device": []}
        for m in r.members:
            if m.type == "n" and m.role in nodes:
                nodes[m.role].append(m.ref)
        rels.append((kind, mph(r.tags.get("maxspeed")), nodes))
    wanted = {i for _, _, n in rels for ids in n.values() for i in ids}
    at = {}
    for n in osmium.FileProcessor(src, osmium.osm.NODE).with_filter(osmium.filter.IdFilter(wanted)):
        at[n.id] = (n.location.lat, n.location.lon)
    zones = []
    for kind, limit, n in rels:
        ends = [(f, t) for f in n["from"] for t in n["to"] if f in at and t in at]
        if kind == "average_speed":
            # With several starts and ends, the engine keeps the pair a route really drives.
            zones += [(*at[f], *at[t], limit) for f, t in ends]
        for d in n["device"]:
            if d not in at:
                continue
            cam = cams.setdefault(d, [*at[d], limit, None])
            cam[2] = cam[2] or limit
            if len(ends) == 1:
                cam[3] = (*at[ends[0][0]], *at[ends[0][1]])
    with open(out, "w") as o:
        for i, (lat, lon, limit, way) in sorted(cams.items()):
            o.write(f"C\t{i}\t{lat:.7f}\t{lon:.7f}\t{limit}" + ("" if way is None else "".join(f"\t{v:.7f}" for v in way)) + "\n")
        for z in sorted(set(zones)):
            o.write("Z\t" + "\t".join(f"{v:.6f}" for v in z[:4]) + f"\t{z[4]}\n")
    print(len(cams), "cameras,", sum(c[3] is not None for c in cams.values()), "with a direction,", len(set(zones)), "zones")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
