#!/usr/bin/env python3
"""score.py ROADS.osm.pbf FACTS.pkl CAMROADS.tsv DUMP.jsonl [--list N] [--mistake KIND]: are DriveMate's warnings right?

DUMP is from dm_warn_eval; FACTS from raw_facts.py; CAMROADS from dm_roads_near. The raw map decides, never the app's own
files. A camera counts as:
  must  it surely watches this road and side: the route goes from its "from" to its "to", or it is on or beside our
        one-way road with no other road as near
  may   it is on our road, but the map does not say which way it looks: a warning is right, silence is counted apart
  no    it is on another road, or watches the other side
--mistake plants a fault in what the app said, to prove that the check notices: no-cameras, late-cameras, all-cameras,
limit-late, limit-plus, no-lights, no-bumps, no-zones, lost-average.
"""
import collections
import json
import math
import pathlib
import pickle
import re
import sys

import osmium
from osmium.filter import IdFilter

YARD = 0.9144
MPH = 0.44704
BUMPS = re.compile(r"hump|bump|table|cushion")
AVERAGE = {"average", "average_speed"}


def dist(a, b):
    k = 111195.0
    return math.hypot((a[0] - b[0]) * k, (a[1] - b[1]) * k * math.cos(math.radians(a[0])))


def bearing(a, b):
    return math.degrees(math.atan2((b[1] - a[1]) * math.cos(math.radians(a[0])), b[0] - a[0])) % 360


def apart(a, b):
    return abs((a - b + 180) % 360 - 180)


def nearest(p, a, b):
    k = 111195.0
    kx = k * math.cos(math.radians(p[0]))
    ax, ay, dx, dy = (a[1] - p[1]) * kx, (a[0] - p[0]) * k, (b[1] - a[1]) * kx, (b[0] - a[0]) * k
    l2 = dx * dx + dy * dy
    t = min(1, max(0, -(ax * dx + ay * dy) / l2)) if l2 else 0
    return math.hypot(ax + dx * t, ay + dy * t), t


def one_way(t):
    v = t.get("oneway:motor_vehicle", t.get("oneway"))
    if v in ("yes", "1", "true"):
        return 1
    if v in ("-1", "reverse"):
        return -1
    return 0 if v else int(t.get("junction") in ("roundabout", "circular") or t.get("highway") == "motorway")


def mph(v):
    m = re.fullmatch(r"(\d+) mph", v or "")
    return int(m[1]) if m else 0


def room(v0, v1, react=2.5, gentle=1.5):
    """Metres to hear a warning and slow gently from v0 to v1 (m/s)."""
    return v0 * react + max(0.0, v0 * v0 - v1 * v1) / (2 * gentle)


def pct(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(q * (len(v) - 1) + 0.5))] if v else float("nan")


class Trip:
    def __init__(self, j):
        self.__dict__.update(j)
        self.P = j["points"]
        self.cells = collections.defaultdict(list)
        for i in range(len(self.P) - 1):
            a, b = self.P[i], self.P[i + 1]
            for y in range(int(math.floor((min(a[0], b[0]) - .0006) / .01)), int(math.floor((max(a[0], b[0]) + .0006) / .01)) + 1):
                for x in range(int(math.floor((min(a[1], b[1]) - .0009) / .01)), int(math.floor((max(a[1], b[1]) + .0009) / .01)) + 1):
                    self.cells[y, x].append(i)

    def near(self, p, reach):
        """Every separate pass of the route within reach of p: (metres off, metres along, piece)."""
        hits = []
        for i in self.cells.get((int(math.floor(p[0] / .01)), int(math.floor(p[1] / .01))), ()):
            d, t = nearest(p, self.P[i], self.P[i + 1])
            if d <= reach:
                hits.append((self.at[i] + t * (self.at[i + 1] - self.at[i]), d, i))
        out = []
        for a, d, i in sorted(hits):
            if out and a - out[-1][3] < 150:
                if d < out[-1][0]:
                    out[-1][:3] = [d, a, i]
                out[-1][3] = a
            else:
                out.append([d, a, i, a])
        return [(d, a, i) for d, a, i, _ in out]


def main():
    pbf, facts, camroads, dump = sys.argv[1:5]
    most = int(sys.argv[sys.argv.index("--list") + 1]) if "--list" in sys.argv else 6
    mistake = sys.argv[sys.argv.index("--mistake") + 1] if "--mistake" in sys.argv else ""
    F = pickle.load(open(facts, "rb"))
    nodes = F["nodes"]
    trips = [Trip(json.loads(x)) for x in open(dump)]
    roads = collections.defaultdict(list)
    for line in open(camroads):
        i, w, d, b, *_ = line.split("\t")
        roads[int(i)].append((float(d), int(w), float(b)))
    near_cam = {w for v in roads.values() for _, w, _ in v}
    kept = pathlib.Path(dump + ".raw")  # the raw roads these trips use: read once, for as long as the dump is the same
    if kept.exists() and kept.stat().st_mtime > pathlib.Path(dump).stat().st_mtime:
        ways, points = pickle.load(open(kept, "rb"))
    else:
        ways, points = {}, {}
        for o in osmium.FileProcessor(pbf, osmium.osm.WAY).with_filter(IdFilter({w for t in trips for w in t.ways} | near_cam)):
            ways[o.id] = (dict(o.tags), [n.ref for n in o.nodes])
        for n in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(IdFilter({n for w in near_cam if w in ways for n in ways[w][1]})):
            points[n.id] = (n.location.lat, n.location.lon)
        pickle.dump((ways, points), open(kept, "wb"))
    # The bearing in CAMROADS is as DriveMate's core stores the road, which need not be the way it is driven: take the raw map's.
    for i, v in roads.items():
        p = nodes[i][:2] if i in nodes else F["at"][i]
        for k, (d, w, b) in enumerate(v):
            refs = ways.get(w, ({}, []))[1]
            best = min(((nearest(p, points[a], points[c])[0], bearing(points[a], points[c])) for a, c in zip(refs, refs[1:]) if points[a] != points[c]), default=(d, b))
            v[k] = (best[0], w, best[1])

    # ---- cameras as the raw map has them
    rel_of, zones = collections.defaultdict(list), []
    for rid, t, m in F["rels"]:
        kind = t.get("enforcement")
        if kind not in ("maxspeed", "average_speed", "speed"):
            continue
        by = collections.defaultdict(list)
        for k, r, role in m:
            by[role].append((k, r))
        ends = {role: [r for k, r in by[role] if k == "n" and r in F["at"]] for role in ("from", "to", "device")}
        if kind == "average_speed":
            zones.append((rid, mph(t.get("maxspeed")), ends, {r for k, r in by["section"] if k == "w"}))
        for d in ends["device"]:
            rel_of[d].append((rid, ends["from"], ends["to"]))
    cams = {}
    for i in roads:
        t = nodes[i][2] if i in nodes else {}
        kind = "average" if t.get("speed_camera") in AVERAGE or t.get("enforcement") == "average_speed" or t.get("speed_camera:type") in AVERAGE or t.get("camera:type") in AVERAGE else "fixed"
        cams[i] = ((nodes[i][0], nodes[i][1]) if i in nodes else F["at"][i], t, kind)
    zone_devices = {d for _, _, e, _ in zones for d in e["device"]}
    grid = collections.defaultdict(list)
    for i, (p, _, _) in cams.items():
        grid[int(math.floor(p[0] / .01)), int(math.floor(p[1] / .01))].append(i)

    count, found = collections.Counter(), collections.defaultdict(list)
    lead, limit_error, drop_said, chime = [], [], [], collections.Counter()
    miles = 0.0

    def note(kind, trip, m, what):
        i = min(range(len(trip.at)), key=lambda k: abs(trip.at[k] - m))
        found[kind].append(f"{trip.id} {trip.P[i][0]:.5f},{trip.P[i][1]:.5f} at {m:.0f} m: {what}")

    def name(w):
        t = ways.get(w, ({}, []))[0]
        return f"{t.get('highway')} {t.get('ref') or t.get('name') or w}"

    def same_road(w, v):
        a, b = ways.get(w, ({}, []))[0], ways.get(v, ({}, []))[0]
        return w == v or any(a.get(k) and a.get(k) == b.get(k) for k in ("ref", "name"))

    def watches(trip, i, d, a, piece):
        """must, may or no; and why."""
        p, t, _ = cams[i]
        heading = bearing(trip.P[piece], trip.P[piece + 1])
        w = trip.ways[piece]
        order = [(f, g) for _, fs, gs in rel_of[i] for f in fs for g in gs]
        if order:
            for f, g in order:
                x = [q for q in trip.near(F["at"][f], 25) if abs(q[1] - a) < 3000]
                y = [q for q in trip.near(F["at"][g], 25) if abs(q[1] - a) < 3000]
                if any(q[1] < r[1] + 1 for q in x for r in y) and (f != g):
                    return "must", "from and to"
            on = min(roads[i])[1]
            if all(apart(bearing(F["at"][f], F["at"][g]), heading) > 120 for f, g in order if dist(F["at"][f], F["at"][g]) > 5) and same_road(on, w):
                return "no", "watches the other way"
            if not same_road(on, w):
                return "no", f"on {name(on)}, we are on {name(w)}"
            return "may", "part of its stretch"
        k = next((k for k in range(max(0, piece - 1), min(len(trip.nodes), piece + 3)) if trip.nodes[k] == i), None)
        if k is not None:
            tags = ways.get(w, ({}, []))[0]
            return ("must", "on our one-way road") if one_way(tags) else ("may", "on our two-way road")
        ranked = sorted(roads[i])
        here = [x for x in ranked if x[1] in trip.near_ways(a)]
        if not here:
            return "no", f"on {name(ranked[0][1])}, we are on {name(w)}"
        # The nearest road can be the same road and way a little further on, or a lane beside ours.
        first = ways.get(ranked[0][1], ({}, []))[0]
        if one_way(first) and same_road(ranked[0][1], here[0][1]) and apart(ranked[0][2] + (180 if one_way(first) < 0 else 0), heading) < 60:
            return "must", "beside our one-way road"
        gap = here[0][0] - ranked[0][0]
        mine = ways.get(here[0][1], ({}, []))[0]
        rivals = [x for x in ranked if x[1] not in trip.near_ways(a) and first.get("highway") not in ("service",)]
        if gap > 4 and not same_road(ranked[0][1], here[0][1]):
            return ("no" if gap > 8 else "may"), f"nearer to {name(ranked[0][1])} ({ranked[0][0]:.0f} m) than to {name(here[0][1])} ({here[0][0]:.0f} m)"
        if gap > 4:  # the same road's other carriageway is nearer
            return ("no" if gap > 8 and one_way(first) else "may"), f"the other carriageway is nearer ({ranked[0][0]:.0f} m, ours {here[0][0]:.0f} m)"
        if one_way(mine) and (not rivals or rivals[0][0] - here[0][0] > 6):
            return "must", "beside our one-way road"
        return "may", "beside our road, side not in the map"

    for trip in trips:
        def near_ways(a, trip=trip):
            return {trip.ways[k] for k in range(len(trip.ways)) if trip.at[k + 1] > a - 40 and trip.at[k] < a + 40}
        memo = {}
        trip.near_ways = lambda a: memo.setdefault(round(a), near_ways(a))
        rows, says = trip.s, trip.say
        if not rows:
            continue
        end = trip.at[-1]
        miles += rows[-1][1] / 1609.344
        count["trips"] += 1
        if mistake == "no-cameras":
            trip.cameras, says = [], [x for x in says if "camera" not in x[2]]
        if mistake == "late-cameras":
            says = [[x[0], x[1] + 220, x[2]] if "camera" in x[2] else x for x in says]
        if mistake == "all-cameras":
            trip.cameras = trip.cameras + [end * k / 10 for k in range(1, 10)]
        if mistake == "no-lights":
            trip.lights = trip.lights[::2]
        if mistake == "no-bumps":
            trip.bumps = trip.bumps[::2]
        if mistake == "no-zones":
            trip.zones, trip.zone = [], [0] * len(trip.zone)
            rows = [r[:9] + [0, 0] + r[11:] for r in rows]
        if mistake == "lost-average":
            rows = [r[:10] + [r[10] * .9] + r[11:] for r in rows]
        if mistake == "limit-late":
            rows = [r[:3] + [rows[max(0, k - 4)][3]] + r[4:] for k, r in enumerate(rows)]
        if mistake == "limit-plus":
            rows = [r[:3] + [r[3] + 10 if r[3] == 30 else r[3]] + r[4:] for r in rows]

        def row_at(m):
            lo, hi = 0, len(rows) - 1
            while lo < hi:
                mid = (lo + hi) // 2
                if rows[mid][1] < m:
                    lo = mid + 1
                else:
                    hi = mid
            return rows[lo]

        # ---- cameras
        seen = []
        cells = set(trip.cells)
        for c in cells:
            for i in grid.get(c, ()):
                for d, a, piece in trip.near(cams[i][0], 45):
                    if 30 < a < end - 5:
                        seen.append((a, i, d, *watches(trip, i, d, a, piece)))
        seen.sort()
        engine = sorted(trip.cameras)
        said = [x for x in says if "camera" in x[2]]
        for a, i, d, verdict, why in seen:
            on = [c for c in engine if abs(c - a) < 90]
            kind = cams[i][2]
            count["camera", verdict, "on" if on else "off"] += 1
            v = row_at(a)[2] * MPH
            what = f"camera {i} ({kind}, {cams[i][1].get('maxspeed', 'no limit')}) {why}"
            if verdict == "must" and not on:
                note("camera on our road not warned of", trip, a, what)
            if verdict == "may" and not on:
                note("camera on our road, side not known, not warned of", trip, a, what)
            if verdict in ("must", "may") and on:
                before = [x for x in said if a - 1200 < x[1] < a]
                # The next camera within 60 m, or one said for a neighbour just before, is the same warning.
                gap = a - before[-1][1] if before else -1
                need = room(row_at(max(0, a - 300))[2] * MPH + 10 * MPH, row_at(max(0, a - 300))[2] * MPH)
                if a < 200:
                    count["camera at the start"] += 1
                elif gap < 0:
                    count["voice", "silent"] += 1
                    note("camera shown but never said", trip, a, what)
                else:
                    lead.append((gap, need))
                    count["voice", "in time" if gap >= need else "late"] += 1
                    if gap < need:
                        near = [x for x in says if a - 700 < x[1] < a]
                        note("camera said too late to slow gently", trip, a, f"{gap:.0f} m before, needs {need:.0f} at {v / MPH:.0f} mph; {what}; {near}")
        for c in engine:
            near = [x for x in seen if abs(x[0] - c) < 90]
            good = [x for x in near if x[3] != "no"]
            zone = any(abs(z - c) < 60 for z in trip.zones)
            if good or zone:
                count["warning", "right"] += 1
            elif 30 < c < end - 5:
                count["warning", "wrong"] += 1
                note("warned of a camera that is not for us", trip, c, "; ".join(f"camera {x[1]} {x[4]}" for x in near) or "no camera there")

        # ---- average-speed zones: from the relations, and roads tagged as measured
        truth = [0] * len(trip.ways)
        whole = []  # its start and its end are both on the route
        for rid, limit, ends, section in zones:
            for k, w in enumerate(trip.ways):
                if w in section:
                    truth[k] = 1
            for f in ends["from"]:
                for g in ends["to"]:
                    for x in trip.near(F["at"][f], 20):
                        for y in trip.near(F["at"][g], 20):
                            if 100 < y[1] - x[1] < dist(F["at"][f], F["at"][g]) * 1.6 + 300:
                                whole.append((x[1], y[1]))
                                for k in range(len(trip.ways)):
                                    if trip.at[k + 1] > x[1] + 5 and trip.at[k] < y[1] - 5:
                                        truth[k] = 1
        tagged = [int(ways.get(w, ({}, []))[0].get("maxspeed:enforcement") in AVERAGE or ways.get(w, ({}, []))[0].get("enforcement") == "average_speed" or
                      ways.get(w, ({}, []))[0].get("average_speed") == "yes") for w in trip.ways]
        for label, flags in (("relation", truth), ("tagged road", [int(b and not a) for a, b in zip(truth, tagged)])):
            runs = []
            for k, on in enumerate(flags):
                if on and runs and trip.at[k] - runs[-1][1] < 300:
                    runs[-1][1] = trip.at[k + 1]
                elif on:
                    runs.append([trip.at[k], trip.at[k + 1]])
            for a, b in runs:
                if b - a < 250:
                    continue
                measured = sum(trip.at[k + 1] - trip.at[k] for k, z in enumerate(trip.zone) if z and trip.at[k] >= a - 60 and trip.at[k + 1] <= b + 60) / (b - a)
                warned = any("camera" in x[2] and a - 1300 < x[1] < a + 30 for x in says)
                inside = [r for r in rows if a + 100 < r[1] < b - 30]
                on = [r for r in inside if r[9]]
                kind = "tagged road" if label != "relation" else "whole" if any(x < a + 60 and y > b - 60 for x, y in whole) else "chained" if whole and any(a - 60 < x < b for x, _ in whole) else "joined or left part way"
                count["zone", kind] += 1
                count["zone start said", kind] += warned
                count["zone measured", kind] += measured > .9
                if not warned or measured <= .9:
                    note(f"average-speed zone ({kind}) missed", trip, a, f"{b - a:.0f} m on {name(trip.ways[next(k for k in range(len(flags)) if trip.at[k + 1] > a)])}, measured {measured:.0%}, said {warned}")
                if measured > .9 and on:
                    last = on[-1]
                    first = next(r for r in rows if r[9] and r[1] > a - 60)
                    true = (last[1] - first[1]) / max(1, last[0] - first[0]) / MPH
                    count["average", "right" if abs(true - last[10]) <= 1 else "wrong"] += 1
                    if abs(true - last[10]) > 1:
                        note("average speed wrong", trip, last[1], f"shows {last[10]}, true {true:.1f}")
                    after = [r for r in rows if r[1] > b + 60 and r[1] < b + 200]
                    count["zone end", "right" if after and not after[0][9] else "wrong" if after else "at the end"] += 1

        # ---- limits, a stretch at a time
        real = []
        for k, w in enumerate(trip.ways):
            tags, refs = ways.get(w, ({}, []))
            a, b = trip.nodes[k], trip.nodes[k + 1]
            back = any(refs[x + 1] == a and refs[x] == b for x in range(len(refs) - 1))
            fore = any(refs[x] == a and refs[x + 1] == b for x in range(len(refs) - 1))
            own = tags.get("maxspeed:backward" if back and not fore else "maxspeed:forward") if fore or back else None
            real.append(mph(own or tags.get("maxspeed")))
        runs = []
        for k, v in enumerate(real):
            if runs and runs[-1][0] == v:
                runs[-1][2] = trip.at[k + 1]
            else:
                runs.append([v, trip.at[k], trip.at[k + 1]])
        turns = trip.steps[1:]
        ri = 0
        for r in rows:
            while ri + 1 < len(runs) and r[1] >= runs[ri][2]:
                ri += 1
            if not runs[ri][0]:
                continue
            count["seconds", "right" if r[3] == runs[ri][0] else "none" if not r[3] else "high" if r[3] > runs[ri][0] else "low"] += 1
        for (v0, a0, b0), (v1, a1, b1) in zip(runs, runs[1:]):
            if not v0 or not v1 or a1 < 60 or b1 > end and end - a1 < 60:
                continue
            short = b1 - a1 < 40 or b0 - a0 < 40
            window = [r for r in rows if a1 - 250 < r[1] < min(b1, a1 + 400)]
            hit = None
            for k in range(1, len(window)):
                if window[k][3] == v1 and window[k - 1][3] != v1:
                    e = window[k][1] - a1
                    if hit is None or abs(e) < abs(hit):
                        hit = e
            if short:
                count["short change", "drop" if v1 < v0 else "rise", "hidden" if hit is None else "shown"] += 1
                if v1 < v0 and hit is None and b1 - a1 < 40:
                    after = next((x for x in runs if x[1] >= b1), None)
                    note("lower limit of under 40 m hidden", trip, a1, f"{v0} to {v1} for {b1 - a1:.0f} m, then {after[0] if after else 'the end'}")
                continue
            limit_error.append(hit)
            ok = hit is not None and abs(hit) <= 30 * YARD
            count["limit change", "ok" if ok else "late" if hit is not None and hit > 0 else "early" if hit is not None else "never"] += 1
            if not ok:
                note(f"limit change {'never shown' if hit is None else 'over 30 yards out'}", trip, a1, f"{v0} to {v1} on {name(trip.ways[next(k for k in range(len(trip.ways)) if trip.at[k + 1] > a1)])}, {'' if hit is None else f'{hit:+.0f} m at {row_at(a1)[2]:.0f} mph'}")
            if v1 < v0:
                turn = any(abs(x - a1) < 40 for x in turns)
                speed = min(v0, row_at(max(0, a1 - 250))[2]) * MPH
                need = room(max(speed, v1 * MPH), v1 * MPH)
                spoke = [x for x in says if f"Speed limit {v1} " in x[2] or f"limit {v1} miles" in x[2]]
                spoke = [a1 - x[1] for x in spoke if 0 <= a1 - x[1] < 500]
                pill = [a1 - r[1] for r in rows if a1 - 500 < r[1] < a1 and r[4] == v1 and abs(r[5] - (a1 - r[1])) < 60]
                g = ("turn" if turn else "road", "40+" if v0 >= 40 else "under 40")
                count["drop", *g] += 1
                count["drop said in time", *g] += bool(spoke) and max(spoke) >= need
                count["drop said", *g] += bool(spoke)
                count["drop shown in time", *g] += bool(pill) and max(pill) >= need
                if not turn and v0 >= 40 and not (spoke and max(spoke) >= need):
                    near = [(round(a1 - x[1]), x[2]) for x in says if a1 - 500 < x[1] < a1]
                    note("lower limit ahead " + ("never said" if not spoke else "said late"), trip, a1, f"{v0} to {v1}, needs {need:.0f} m, said {max(spoke) if spoke else 0:.0f}, shown {max(pill) if pill else 0:.0f}; {near}")

        # ---- lights and bumps on the route's own points
        lights, crossings, bumps = [], [], []
        for k, n in enumerate(trip.nodes):
            if n not in nodes:
                continue
            t = nodes[n][2]
            if t.get("highway") == "traffic_signals":
                lights.append(trip.at[k])
            elif t.get("highway") == "crossing":
                crossings.append(trip.at[k])
            if BUMPS.search(t.get("traffic_calming", "")):
                bumps.append((trip.at[k], t["traffic_calming"]))
        for k, w in enumerate(trip.ways):
            c = ways.get(w, ({}, []))[0].get("traffic_calming", "")
            if BUMPS.search(c) and (k == 0 or trip.ways[k - 1] != w) and not any(abs(trip.at[k] - b) < 40 for b, _ in bumps):
                bumps.append((trip.at[k], "road tagged " + c))
        for label, items, ours in (("lights", lights, trip.lights), ("light at a crossing", crossings, trip.lights), ("bump", bumps, trip.bumps)):
            for x in items:
                a, tag = x if isinstance(x, tuple) else (x, "")
                ok = any(abs(a - c) < 15 for c in ours)
                count[label, "on" if ok else "off"] += 1
                if not ok:
                    note(f"{label} not known", trip, a, tag)
        for a, _ in bumps:
            shown = [r for r in rows if a - 183 < r[1] < a and 0 <= r[8] <= 183]
            clear = [r for r in shown if not (0 <= r[6] <= 804.7) and not r[4] and not r[9]]
            count["bump shown", "yes" if len(clear) >= 3 else "covered" if len(shown) >= 3 else "no"] += 1
        for c in trip.lights:
            count["lights drawn", "right" if any(abs(c - x) < 15 for x in lights + crossings) else "wrong"] += 1
        for c in trip.bumps:
            count["bumps drawn", "right" if any(abs(c - x) < 15 for x, _ in bumps) else "wrong"] += 1

        # ---- what else is said, and the over-limit chime as DriveController has it
        for x in says:
            if "camera" in x[2] and "Speed limit" not in x[2]:
                count["extra", "camera"] += 1
            elif x[2].startswith("Speed limit"):
                count["extra", "limit"] += 1
        was = False
        last = -1e9
        for r in rows:
            over = r[3] > 0 and int(r[11]) > r[3] + 1
            really = r[3] > 0 and r[2] > r[3] + 2
            count["over", "right" if over == (r[3] > 0 and r[2] >= r[3] + 2) else "wrong"] += 1
            if over and not was:
                chime["all"] += 1
                chime["again within 20 s"] += r[0] - last < 20
                last = r[0]
            was = over

    print(f"{count['trips']} trips, {miles:,.0f} miles")
    for k, v in sorted(((k, v) for k, v in count.items() if isinstance(k, tuple)), key=str):
        print("  " + ", ".join(k), v)
    print("camera said ahead, metres: 5%% %.0f, median %.0f" % (pct([g for g, _ in lead], .05), pct([g for g, _ in lead], .5)))
    e = [abs(x) / YARD for x in limit_error if x is not None]
    print("limit change error, yards: median %.0f, 95%% %.0f" % (pct(e, .5), pct(e, .95)))
    print("chimes", dict(chime), " extra said per 10 miles %.2f" % (sum(v for k, v in count.items() if k[0] == "extra") / miles * 10))
    for kind, x in sorted(found.items(), key=lambda y: -len(y[1])):
        print(f"\n{kind}: {len(x)}")
        step = max(1, len(x) // most)
        for line in x[::step][:most]:
            print("  " + line)


if __name__ == "__main__":
    main()
