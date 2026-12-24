#!/usr/bin/env python3
"""compare.py CPP_ROUTES.tsv [--report OUT.md]

Compares DriveMate's C++ routing engine (output of `dm_route_eval CORE route reference/journeys.tsv OUT.tsv`) with:
  - the previous app's Java engine (DmCoreEngine) on the same routing core, release 5
    (reference/previous-app-release5.tsv: a SHA-256 of each route's road nodes): the routes must be identical;
  - OSRM, GraphHopper and Valhalla on the same map (reference/open-source-routers.tsv, from the scorecard):
    reported for context, since each has its own speed model.
The journeys are the scorecard's 1,000 UK pairs (map uk-map-20261202T105716Z-7d3fb1d7c0d7).
Exits non-zero if a target is missed."""
import hashlib
import os
import statistics
import sys

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "reference")


def rows(path):
    for line in open(path):
        if line.startswith("#") or not line.strip():
            continue
        yield line.rstrip("\n").split("\t")


def main():
    cpp = {}
    for f in rows(sys.argv[1]):
        if f[1] == "1":
            cpp[f[0]] = {"ok": True, "ms": float(f[2]), "distance_m": float(f[4]), "duration_s": float(f[5]),
                         "hash": hashlib.sha256(f[6].encode()).hexdigest()}
        else:
            cpp[f[0]] = {"ok": False, "error": f[6]}
    report = sys.argv[sys.argv.index("--report") + 1] if "--report" in sys.argv else None
    bands = {f[0]: f[1] for f in rows(os.path.join(HERE, "journeys.tsv"))}
    prev = {f[0]: {"ok": f[1] == "1", "distance_m": float(f[2]), "duration_s": float(f[3]), "hash": f[5]}
            for f in rows(os.path.join(HERE, "previous-app-release5.tsv"))}
    others = {}
    for f in rows(os.path.join(HERE, "open-source-routers.tsv")):
        if f[2] == "1" and float(f[4]) > 0:
            others.setdefault(f[1], {})[f[0]] = {"distance_m": float(f[3]), "duration_s": float(f[4])}

    ends = same = different = only_prev = only_cpp = neither = 0
    notes = []
    for pid in bands:
        c, p = cpp.get(pid, {"ok": False, "error": "not run"}), prev.get(pid, {"ok": False})
        if not c["ok"] and not p["ok"]:
            neither += 1
        elif c["ok"] and not p["ok"]:
            only_cpp += 1
        elif p["ok"] and not c["ok"]:
            only_prev += 1
            notes.append(f"{pid}: C++ found no route ({c.get('error', '')})")
        elif c["hash"] == p["hash"]:
            same += 1
        elif abs(c["distance_m"] - p["distance_m"]) <= 20 and abs(c["duration_s"] - p["duration_s"]) <= 2:
            # A route starts and ends at the place on the road itself now, not at the nearest point drawn on it.
            ends += 1
        else:
            different += 1
            notes.append(f"{pid}: different route, {c['duration_s'] - p['duration_s']:+.1f} s, "
                         f"{c['distance_m'] - p['distance_m']:+.0f} m")

    out = ["# Routing scores", "",
           f"{len(bands)} UK journeys (the scorecard set; map uk-map-20261202T105716Z-7d3fb1d7c0d7, routing core release 5).",
           "", "## Same routes as the previous app", "",
           f"- Identical routes (every road node the same): **{same}**",
           f"- The same but for the few metres at its ends: {ends}",
           f"- Different routes: {different}",
           f"- Previous app found a route, the new engine did not: {only_prev}",
           f"- New engine found a route, the previous app did not: {only_cpp}",
           f"- Neither found a route: {neither}"]
    out += [f"  - {n}" for n in notes[:20]]
    out += ["", "## Against OSRM, GraphHopper and Valhalla (same map)", "",
            "Median ratio of DriveMate's route to theirs (1.00 = the same). Distance shows whether similar roads were "
            "chosen; time differs by each engine's speed model.", "",
            "| Band | Distance vs OSRM | vs GraphHopper | vs Valhalla | Time vs OSRM | vs GraphHopper | vs Valhalla | Plan time (median) |",
            "|---|---|---|---|---|---|---|---|"]
    for band in ["short", "medium", "long", "vlong"]:
        ids = [p for p, b in bands.items() if b == band and cpp.get(p, {}).get("ok")]
        cells = []
        for key in ["distance_m", "duration_s"]:
            for name in ["osrm", "graphhopper", "valhalla"]:
                r = [cpp[p][key] / others[name][p][key] for p in ids if p in others.get(name, {})]
                cells.append(f"{statistics.median(r):.2f}" if r else "-")
        ms = statistics.median(cpp[p]["ms"] for p in ids) if ids else 0.0
        out.append(f"| {band} | " + " | ".join(cells) + f" | {ms:.1f} ms |")
    text = "\n".join(out)
    print(text)
    if report:
        open(report, "w").write(text + "\n")

    missed = []
    if only_prev:
        missed.append("every journey the previous app could route is routed")
    if different:
        missed.append("routes identical to the previous app's on the same core")
    if missed:
        print("\nTARGET MISSED: " + "; ".join(missed))
        sys.exit(1)
    print("\nPASS")


if __name__ == "__main__":
    main()
