#!/usr/bin/env python3
"""route_ask.py pick OUT.tsv JOURNEYS.tsv... [--size 100]      a fair share of each kind from each file
route_ask.py ends PLANS.jsonl JOURNEYS.tsv OUT.tsv             the same journeys, begun and ended exactly on the road
route_ask.py random ROADS.osm.pbf OUT.tsv [--size 40]          places on public roads that DriveMate had no say in
route_ask.py ENGINE FOLDER WORK ASKS.tsv                       valhalla or graphhopper: WORK/ENGINE.routes.jsonl
route_ask.py lines WORK ASKS_NAME                              every engine's routes as lines: WORK/NAME.lines.tsv
route_ask.py clock ENGINE FOLDER WORK NAME...                  that engine times NAME's routes: WORK/NAME.by-ENGINE.jsonl

Gets the answers that route_check.py scores. dm_make_journeys only keeps journeys that DriveMate can route, so "is a route
found where one exists" needs the random ones. Each engine's own estimate favours itself, so every route is timed by
the same clocks: DriveMate's (dm_plan_dump hold), Valhalla's and GraphHopper's, each following the route's own line.
Send the engines' chatter away: 2>/dev/null >/dev/null."""
import collections
import json
import math
import random
import sys
import time
import urllib.parse
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "guidance"))
from engine_race import GraphHopper, Valhalla, metres  # noqa: E402

CAR_ROADS = "motorway trunk primary secondary tertiary unclassified residential living_street motorway_link trunk_link primary_link secondary_link tertiary_link".split()


def option(name, default):
    return int(sys.argv[sys.argv.index(name) + 1]) if name in sys.argv else default


def pick(out, files):
    size, kinds, rows = option("--size", 100), ("long", "city", "rural"), []
    slots = [(f, k) for f in files for k in kinds]
    for i, (f, k) in enumerate(slots):
        have = [l.rstrip("\n").split("\t") for l in open(f) if l.split("\t")[1] == k]
        n = size * (i + 1) // len(slots) - size * i // len(slots)
        for j in range(min(n, len(have))):
            r = have[j * len(have) // n]
            rows.append([f"{Path(f).stem[1:]}-{r[0]}", *r[1:6]])
    open(out, "w").write("".join("\t".join(r) + "\n" for r in rows))


def ends(plans, journeys, out):
    first = {}
    for line in open(plans):
        p = json.loads(line)
        if p.get("routes"):
            r = next(x for x in p["routes"] if x["first"])["points"]
            first[p["id"]] = r[0], r[-1]
    with open(out, "w") as f:
        for line in open(journeys):
            r = line.rstrip("\n").split("\t")
            a, b = first[r[0]]
            f.write("\t".join([*r[:2], *(f"{x:.6f}" for x in (*a, *b))]) + "\n")


def on_public_roads(pbf, out):
    """Half of the pairs from anywhere to anywhere, half within 60 km."""
    import osmium
    size, rng, seen, kept = option("--size", 40), random.Random(4001), 0, []
    for w in osmium.FileProcessor(pbf, osmium.osm.WAY).with_filter(osmium.filter.KeyFilter("highway")):
        t = w.tags
        if t.get("highway") not in CAR_ROADS or any(k in t for k in ("access", "vehicle", "motor_vehicle", "motorcar", "service")):
            continue
        seen += 1
        if len(kept) < 4000:
            kept.append(w.nodes[len(w.nodes) // 2].ref)
        elif rng.random() < 4000 / seen:
            kept[rng.randrange(4000)] = w.nodes[len(w.nodes) // 2].ref
    want, at = set(kept), []
    for n in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(osmium.filter.IdFilter(want)):
        at.append((n.location.lat, n.location.lon))
    rng.shuffle(at)
    with open(out, "w") as f:
        for i in range(size):
            a = at.pop()
            b = next(p for p in at if i % 2 == 0 or 3000 < metres(a, p) < 60000)
            at.remove(b)
            f.write(f"random-{i}\trandom\t{a[0]:.6f}\t{a[1]:.6f}\t{b[0]:.6f}\t{b[1]:.6f}\n")


def lines(work, stem):
    """Each one's routes as plain lines, for the clocks: dm is the route the app shows, dm1 the router's own favourite when that is another."""
    for name in ("dm", "dm1", "valhalla", "graphhopper"):
        source = work / (f"{stem}.plans.jsonl" if name[:2] == "dm" else f"{name}.{stem}.jsonl")
        if not source.exists():
            continue
        with open(work / f"{name}.lines.tsv", "w") as out:
            for l in open(source):
                r = json.loads(l)
                p = r.get("points")
                if name[:2] == "dm" and "routes" in r:
                    p = next((x["points"] for i, x in enumerate(r["routes"]) if (i == 0 if name == "dm" else i > 0 and x["first"])), None)
                if p:
                    out.write(r["id"] + "\t" + " ".join(f"{a:.6f},{b:.6f}" for a, b in p) + "\n")


def ask(name, folder, work, asks):
    e = {"valhalla": Valhalla, "graphhopper": GraphHopper}[name](folder)
    with open(work / f"{name}.{Path(asks).stem}.jsonl", "w") as out:
        for line in open(asks):
            f = line.rstrip("\n").split("\t")
            a, b = (float(f[2]), float(f[3])), (float(f[4]), float(f[5]))
            r = {"id": f[0]}
            try:
                if metres(a, b) < 100000 or name == "valhalla":
                    e.route(a, b)  # once to warm it
                t = time.perf_counter()
                m, s, p = e.route(a, b)
                r |= {"ms": 1000 * (time.perf_counter() - t), "m": m, "s": s, "points": p}
                if name == "valhalla":  # its other routes, and whether it goes by toll or ferry
                    q = {"locations": [{"lat": a[0], "lon": a[1]}, {"lat": b[0], "lon": b[1]}], "costing": "auto", "directions_type": "none", "alternates": 2}
                    got = e.a.route(q)
                    r["others"] = [[(y, x) for l in x_["trip"]["legs"] for x, y in e.decode(l["shape"])] for x_ in got.get("alternates", [])]
                    r["toll"], r["ferry"] = got["trip"]["summary"]["has_toll"], got["trip"]["summary"]["has_ferry"]
            except Exception as x:
                r["error"] = repr(x)[:200]
            out.write(json.dumps(r) + "\n")


def thin(points, gap):
    out, last = [points[0]], 0.0
    for a, b in zip(points, points[1:]):
        last += metres(a, b)
        if last >= gap:
            out.append(b)
            last = 0.0
    return out if out[-1] == points[-1] else out + [points[-1]]


def valhalla_clock(e, p):
    """Halved where it loses the line (a road closed or changed since its map was made): then only that bit is off."""
    want = sum(metres(a, b) for a, b in zip(p, p[1:]))
    try:
        s, m = valhalla_trace(e, p)
    except Exception:
        s, m = 0, 0
    if abs(m - want) <= 0.01 * want + 40 or want < 1500 or len(p) < 6:
        return s, m
    k = len(p) // 2
    x, y = valhalla_clock(e, p[:k + 1]), valhalla_clock(e, p[k:])
    return x[0] + y[0], x[1] + y[1]


def valhalla_trace(e, p):
    t = e.a.trace_route({"shape": [{"lat": a, "lon": b} for a, b in p], "costing": "auto", "shape_match": "map_snap", "directions_type": "none",
                         "trace_options": {"search_radius": 5, "gps_accuracy": 3, "turn_penalty_factor": 0}})["trip"]
    return t["summary"]["time"], t["summary"]["length"] * 1000


def graphhopper_clock(e, p):
    g = '<gpx version="1.1" xmlns="http://www.topografix.com/GPX/1/1"><trk><trkseg>' + "".join(f'<trkpt lat="{a}" lon="{b}"></trkpt>' for a, b in thin(p, 40)) + "</trkseg></trk></gpx>"
    r = urllib.request.Request("http://127.0.0.1:8989/match?profile=car&points_encoded=false&instructions=false&gps_accuracy=4", g.encode(), {"Content-Type": "application/xml"})
    x = json.load(e.open(r, timeout=90))["paths"][0]
    return x["time"] / 1000, x["distance"]


def clock(name, folder, work, whose):
    e = {"valhalla": Valhalla, "graphhopper": GraphHopper}[name](folder)
    for who in whose:
        with open(work / f"{who}.by-{name}.jsonl", "w") as out:
            for line in open(work / f"{who}.lines.tsv"):
                jid, text = line.rstrip("\n").split("\t")
                p = [tuple(map(float, x.split(","))) for x in text.split()]
                r = {"id": jid}
                try:
                    r["s"], r["m"] = {"valhalla": valhalla_clock, "graphhopper": graphhopper_clock}[name](e, p)
                except Exception as x:
                    r["error"] = repr(x)[:200]
                out.write(json.dumps(r) + "\n")


def main():
    a = sys.argv[1:]
    if "--size" in a:
        i = a.index("--size")
        del a[i:i + 2]
    if a[0] == "pick":
        pick(a[1], a[2:])
    elif a[0] == "ends":
        ends(*a[1:])
    elif a[0] == "lines":
        lines(Path(a[1]), a[2])
    elif a[0] == "random":
        on_public_roads(a[1], a[2])
    elif a[0] == "clock":
        clock(a[1], Path(a[2]), Path(a[3]), a[4:])
    else:
        ask(a[0], Path(a[1]), Path(a[2]), a[3])


if __name__ == "__main__":
    main()
