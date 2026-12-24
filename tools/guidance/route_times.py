#!/usr/bin/env python3
"""route_times.py LINES.tsv [--osrm uk.osrm] [--valhalla conf.json] [--worst N]

Is our route the way to go? LINES.tsv is from dm_steady_eval --lines. Two other engines with the same map each time our
route and their own best one with their own speeds. A route is suspect when every engine asked says its own is much
quicker: one engine alone may only know its speeds differently.
"""
import argparse
import sys

STEP = 400  # metres between the places that hold the other engine to our road


def via(points, at):
    out, last = [points[0]], 0.0
    for i in range(1, len(points)):
        if at[i] - last >= STEP and at[i] - at[i - 1] > 8:
            out.append(((points[i][0] + points[i - 1][0]) / 2, (points[i][1] + points[i - 1][1]) / 2))
            last = (at[i] + at[i - 1]) / 2
    if at[-1] - last < 40 and len(out) > 1:
        out.pop()
    return out + [points[-1]]


def osrm_times(engine, points, held):
    import osrm

    def ask(pts):
        q = osrm.RouteParameters(coordinates=[(b, a) for a, b in pts], steps=True, overview="false", waypoints=[0, len(pts) - 1],
                                 continue_straight=True, generate_hints=False)
        r = engine.Route(q)["routes"][0]
        turns = sum(1 for leg in r["legs"] for s in leg["steps"] if "modifier" in s["maneuver"] and s["maneuver"]["modifier"] == "uturn")
        return r["duration"], r["distance"], turns

    return ask(held), ask([points[0], points[-1]])


def valhalla_times(actor, points, held):
    def ask(pts):
        places = [{"lat": a, "lon": b, "type": "through", "radius": 5} for a, b in pts]
        places[0]["type"] = places[-1]["type"] = "break"
        r = actor.route({"locations": places, "costing": "auto", "directions_type": "maneuvers"})["trip"]
        turns = sum(1 for leg in r["legs"] for m in leg["maneuvers"] if m["type"] in (12, 13))
        return r["summary"]["time"], r["summary"]["length"] * 1000, turns

    return ask(held), ask([points[0], points[-1]])


def main():
    import math
    ap = argparse.ArgumentParser()
    ap.add_argument("lines")
    ap.add_argument("--osrm")
    ap.add_argument("--valhalla")
    ap.add_argument("--worst", type=int, default=15)
    a = ap.parse_args()
    engines = []
    if a.osrm:
        import osrm
        e = osrm.OSRM(storage_config=a.osrm, algorithm="MLD", use_shared_memory=False, use_mmap=True, max_locations_viaroute=-1)
        engines.append(("osrm", lambda p, h: osrm_times(e, p, h)))
    if a.valhalla:
        import valhalla
        v = valhalla.Actor(a.valhalla)
        engines.append(("valhalla", lambda p, h: valhalla_times(v, p, h)))
    rows, left_out = [], 0
    for line in open(a.lines):
        name, seconds, metres, text = line.rstrip("\n").split("\t")
        points = [tuple(map(float, x.split(","))) for x in text.split()]
        k = math.cos(math.radians(points[0][0]))
        at = [0.0]
        for p, q in zip(points, points[1:]):
            at.append(at[-1] + math.hypot((p[0] - q[0]) * 111195, (p[1] - q[1]) * 111195 * k))
        held, got = via(points, at), []
        for which, ask in engines:
            try:
                ours, best = ask(points, held)
            except Exception:  # a road that engine does not have
                continue
            if abs(ours[1] - float(metres)) > 0.02 * float(metres) + 150:
                continue  # it could not be held to our road
            got.append((which, ours[0], best[0], ours[2], best[2]))
        if not got:
            left_out += 1
            continue
        rows.append((min(o / max(b, 1) for _, o, b, _, _ in got), min(o - b for _, o, b, _, _ in got), name, float(seconds), len(got), got))
    for i, (which, _) in enumerate(engines):
        r = sorted(o / max(b, 1) for x in rows for w, o, b, _, _ in x[5] if w == which)
        if r:
            print(f"{which}: {len(r)} routes; ours takes {100 * r[len(r) // 2] - 100:.0f}% longer than its best at the median, {100 * r[int(.95 * len(r))] - 100:.0f}% at the 95th percentile")
        o = sum(x[3] > 0 for y in rows for x in y[5] if x[0] == which)
        b = sum(x[4] > 0 for y in rows for x in y[5] if x[0] == which)
        print(f"{which}: turning round on our route {o}, on its own {b}")
    bad = [r for r in rows if r[4] == len(engines) and r[0] > 1.25 and r[1] > 120]
    print(f"{len(rows)} routes judged, {left_out} left out; {len(bad)} suspect (over a quarter and two minutes longer to every engine)")
    for r in sorted(rows, reverse=True)[:a.worst]:
        print(f"  {r[2]}: {r[0]:.2f} " + ", ".join(f"{w} {o:.0f} s against {b:.0f}" for w, o, b, _, _ in r[5]) + f"; ours says {r[3]:.0f}")
    return 1 if len(bad) * 100 > 2 * len(rows) else 0


if __name__ == "__main__":
    sys.exit(main())
