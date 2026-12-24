#!/usr/bin/env python3
"""valhalla_reference.py DUMP.jsonl CONFIG.json OUT.tsv: another engine's answers on the roads DriveMate chose.

Runs Valhalla (pip install pyvalhalla; tiles from Drivemate-map's valhalla release) along the very same roads and keeps
what tools/guidance/audit.py compares with. Only needed when the journeys change. Lines out, all from OpenStreetMap
data, (c) OpenStreetMap contributors, ODbL 1.0:
  journey  R  lat  lon  exit number at a roundabout
  journey  T  lat  lon  left / right / slight_left / slight_right (a turn it announces)
  journey  L  lat  lon  one digit a lane, left to right: 1 leads our way
"""
import json
import sys
from multiprocessing import Pool

actor = None
TURNS = {9: "slight_right", 10: "right", 11: "right", 14: "left", 15: "left", 16: "slight_left"}


def ask(job):
    global actor
    import valhalla
    from valhalla.utils import decode_polyline
    line, config = job
    if actor is None:
        actor = valhalla.Actor(json.load(open(config)))
    j = json.loads(line)
    shape = [{"lat": a, "lon": b} for a, b in j["points"]]
    out = []
    for match in ("edge_walk", "map_snap"):
        q = {"shape": shape, "costing": "auto", "shape_match": match, "turn_lanes": True}
        try:
            v, o = actor.trace_route(q), actor.trace_route({**q, "format": "osrm"})
            break
        except Exception:  # not the same road for it: try the looser match, else leave the journey out
            continue
    else:
        return out
    for leg in v["trip"]["legs"]:
        pts = decode_polyline(leg["shape"])
        for m in leg["maneuvers"]:
            lon, lat = pts[m["begin_shape_index"]]
            if m["type"] == 26:
                out.append((j["id"], "R", lat, lon, m.get("roundabout_exit_count", 0)))
            elif m["type"] in TURNS:
                out.append((j["id"], "T", lat, lon, TURNS[m["type"]]))
    for m in o["matchings"]:
        for leg in m["legs"]:
            for s in leg["steps"]:
                for i in s["intersections"]:
                    use = "".join("1" if x["valid"] else "0" for x in i.get("lanes", []))
                    if "0" in use and "1" in use:
                        out.append((j["id"], "L", i["location"][1], i["location"][0], use))
    return out


if __name__ == "__main__":
    jobs = [(x, sys.argv[2]) for x in open(sys.argv[1])]
    with Pool() as p, open(sys.argv[3], "w") as f:
        f.write("# Valhalla 3.9.3 on OpenStreetMap data of 22 Nov 2026, (c) OpenStreetMap contributors, ODbL 1.0. See valhalla_reference.py.\n")
        for rows in p.map(ask, jobs, chunksize=4):
            for a, k, lat, lon, x in rows:
                f.write(f"{a}\t{k}\t{lat:.6f}\t{lon:.6f}\t{x}\n")
