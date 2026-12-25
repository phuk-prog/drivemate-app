#!/usr/bin/env python3
"""engine_race.py ENGINE ENGINES_FOLDER WORK_FOLDER [--first N]: another engine on our journeys and our GPS drives.

ENGINE: valhalla, osrm or graphhopper (a server on port 8989). Writes WORK/ENGINE.routes.jsonl (id, ms, metres, seconds,
points) for the 1,000 journeys of tools/routing/reference, and WORK/ENGINE.gps.tsv: where it puts the car at each fix of
engine/tests/data/traces. It is given each GPS drive whole, so it can look ahead, which DriveMate live cannot."""
import csv
import json
import math
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def metres(a, b):
    return math.hypot((a[0] - b[0]) * 111195, (a[1] - b[1]) * 111195 * math.cos(math.radians(a[0])))


def closest(path, q, start, ahead=60):
    """The nearest place on the path at or after piece `start`."""
    k, best = math.cos(math.radians(q[0])), None
    for i in range(start, min(start + ahead, len(path) - 1)):
        a, b = path[i], path[i + 1]
        ax, ay = (a[1] - q[1]) * k, a[0] - q[0]
        bx, by = (b[1] - a[1]) * k, b[0] - a[0]
        l = bx * bx + by * by
        f = max(0, min(1, -(ax * bx + ay * by) / l)) if l else 0
        d = math.hypot(ax + f * bx, ay + f * by)
        if best is None or d < best[0]:
            best = d, i, (a[0] + f * (b[0] - a[0]), a[1] + f * (b[1] - a[1]))
    return best


class Valhalla:
    def __init__(self, folder):
        import valhalla
        from valhalla.utils import decode_polyline
        self.a = valhalla.Actor(str(folder / "valhalla.json"))
        self.decode = decode_polyline

    def route(self, a, b):
        t = self.a.route({"locations": [{"lat": a[0], "lon": a[1]}, {"lat": b[0], "lon": b[1]}], "costing": "auto", "directions_type": "none"})["trip"]
        return t["summary"]["length"] * 1000, t["summary"]["time"], [(y, x) for l in t["legs"] for x, y in self.decode(l["shape"])]

    def gps(self, fixes):
        r = self.a.trace_attributes({"shape": [{"lat": f[1], "lon": f[2], "time": int(f[0]), "accuracy": int(f[3])} for f in fixes], "costing": "auto",
                                     "shape_match": "map_snap", "filters": {"attributes": ["matched.point", "matched.type"], "action": "include"}})
        return [None if p["type"] == "unmatched" else (p["lat"], p["lon"]) for p in r["matched_points"]]


class Osrm:
    def __init__(self, folder):
        import osrm
        self.m = osrm
        self.e = osrm.OSRM(storage_config=str(folder / "uk.osrm"), algorithm="MLD", use_shared_memory=False, use_mmap=True, max_locations_viaroute=-1,
                           max_locations_map_matching=-1, max_radius_map_matching=-1)

    def route(self, a, b):
        r = self.e.Route(self.m.RouteParameters(coordinates=[(a[1], a[0]), (b[1], b[0])], overview="full", geometries="geojson", generate_hints=False))["routes"][0]
        return r["distance"], r["duration"], [(p[1], p[0]) for p in r["geometry"]["coordinates"]]

    def gps(self, fixes):
        r = self.e.Match(self.m.MatchParameters(coordinates=[(f[2], f[1]) for f in fixes], timestamps=[int(f[0]) for f in fixes], radiuses=[f[3] for f in fixes],
                                                overview="false", generate_hints=False))
        return [None if p is None or not hasattr(p, "__getitem__") else (p["location"][1], p["location"][0]) for p in r["tracepoints"]]


class GraphHopper:
    def __init__(self, folder):
        self.open = urllib.request.build_opener(urllib.request.ProxyHandler({})).open

    def route(self, a, b):
        u = f"http://127.0.0.1:8989/route?profile=car&points_encoded=false&instructions=false&way_point_max_distance=0&point={a[0]},{a[1]}&point={b[0]},{b[1]}"
        p = json.load(self.open(u, timeout=120))["paths"][0]
        return p["distance"], p["time"] / 1000, [(y, x) for x, y in p["points"]["coordinates"]]

    def gps(self, fixes):
        g = '<gpx version="1.1" xmlns="http://www.topografix.com/GPX/1/1"><trk><trkseg>' + "".join(f'<trkpt lat="{f[1]}" lon="{f[2]}"></trkpt>' for f in fixes) + "</trkseg></trk></gpx>"
        r = urllib.request.Request("http://127.0.0.1:8989/match?profile=car&points_encoded=false&instructions=false&gps_accuracy=9&way_point_max_distance=0", g.encode(), {"Content-Type": "application/xml"})
        path = [(y, x) for x, y in json.load(self.open(r, timeout=300))["paths"][0]["points"]["coordinates"]]
        out, at = [], 0
        for f in fixes:
            b = closest(path, f[1:3], at)
            if b is None or b[0] * 111195 > 40:   # lost the thread: look along all that is left, then all of it
                b = min((x for x in (b, closest(path, f[1:3], at, len(path)), closest(path, f[1:3], 0, len(path))) if x), key=lambda x: x[0])
            out.append(b[2])
            at = max(0, b[1] - 1)
        return out


def main():
    name, folder, work = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    engine = {"valhalla": Valhalla, "osrm": Osrm, "graphhopper": GraphHopper}[name](folder)
    rows = [l.split("\t") for l in open(ROOT / "tools/routing/reference/journeys.tsv") if l[0] != "#"]
    if "--first" in sys.argv:
        rows = rows[:int(sys.argv[sys.argv.index("--first") + 1])]
    failed = 0
    with open(work / f"{name}.routes.jsonl", "w") as out:
        for f in rows:
            a, b = (float(f[2]), float(f[3])), (float(f[4]), float(f[5]))
            try:
                engine.route(a, b)  # once to warm it, as ours
                t = time.perf_counter()
                m, s, p = engine.route(a, b)
                out.write(json.dumps({"id": f[0], "ms": 1000 * (time.perf_counter() - t), "m": m, "s": s, "points": p}) + "\n")
            except Exception as e:  # no route
                failed += 1
                if failed < 4:
                    print(f[0], repr(e)[:200])
    print(f"{name}: {len(rows) - failed} routes, {failed} failed")
    with open(work / f"{name}.gps.tsv", "w") as out:
        for path in sorted((ROOT / "engine/tests/data/traces").glob("*.csv")):
            r = [x for x in csv.DictReader(open(path)) if x["fix"] == "1"]
            fixes = [(float(x["t"]), float(x["lat"]), float(x["lon"]), float(x["acc"])) for x in r]
            try:
                got = engine.gps(fixes)
            except Exception as e:
                print(path.stem, repr(e)[:200])
                got = [None] * len(fixes)
            for x, g in zip(r, got):
                out.write("\t".join([path.stem, x["t"], *(map(str, g) if g else ("", "")), x["true_lat"], x["true_lon"], "1"]) + "\n")


if __name__ == "__main__":
    main()
