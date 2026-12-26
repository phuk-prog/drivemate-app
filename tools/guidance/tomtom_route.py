#!/usr/bin/env python3
"""tomtom_route.py CORE_FOLDER TOOLS_FOLDER WORK_FOLDER [--each N]: DriveMate and TomTom, junction by junction.

TomTom works on its own map. For each journey it is asked twice: for its own best way, and to follow ours through our
points. So it judges our route by its own clock, says where its map will not go our way, and tells the same junctions we
do. Then the same after a wrong turn, from the wrong road and pointing the wrong way.

Its answers are used for the sums and not kept or printed. Places listed are ours, to be looked at by a person.
Needs TomTom's approval to compare, and TOMTOM_KEY. Prints Markdown.
"""
import bisect
import collections
import gzip
import json
import math
import os
import random
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASE = os.environ.get("TOMTOM_BASE", "https://api.tomtom.com")
SIDE = ",".join(str(ROOT / "app/src/main/assets/roadside" / f) for f in ("uk-cameras.tsv", "uk-lanes.tsv", "uk-lanes-checked.tsv", "uk-lanes-reviewed.tsv"))
LEFT, RIGHT, ROUND, UTURN = "left", "right", "roundabout", "uturn"
#        0 depart 1 continue 2 slight_left 3 slight_right 4 left 5 right 6 sharp_left 7 sharp_right 8 uturn 9 keep_left
OURS = [None, None, LEFT, RIGHT, LEFT, RIGHT, LEFT, RIGHT, UTURN, LEFT, RIGHT, ROUND, ROUND, LEFT, RIGHT, None, None]
CORNERS = {4, 5, 6, 7}  # a real turn, not a bend or a fork


def metres(a, b):
    return math.hypot((a[0] - b[0]) * 111195, (a[1] - b[1]) * 111195 * math.cos(math.radians(a[0])))


def theirs(maneuver):
    if maneuver.startswith("ROUNDABOUT"):
        return ROUND
    if "UTURN" in maneuver:
        return UTURN
    if "LEFT" in maneuver:
        return LEFT if "ARRIVE" not in maneuver and "WAYPOINT" not in maneuver else None
    if "RIGHT" in maneuver:
        return RIGHT if "ARRIVE" not in maneuver and "WAYPOINT" not in maneuver else None
    return None


class Line:
    """A route's points, with the distance along it, and the nearest place on it to any point."""
    CELL = 0.003

    def __init__(self, points):
        self.p = points
        self.at = [0.0]
        for a, b in zip(points, points[1:]):
            self.at.append(self.at[-1] + metres(a, b))
        self.grid = collections.defaultdict(list)
        for i, (a, b) in enumerate(zip(points, points[1:])):
            for x in range(int(min(a[0], b[0]) // self.CELL), int(max(a[0], b[0]) // self.CELL) + 1):
                for y in range(int(min(a[1], b[1]) // self.CELL), int(max(a[1], b[1]) // self.CELL) + 1):
                    self.grid[x, y].append(i)

    def near(self, q, about=None):
        """(metres off, metres along); `about`: prefer the place nearest that far along, where the route passes twice."""
        x, y = int(q[0] // self.CELL), int(q[1] // self.CELL)
        k = math.cos(math.radians(q[0]))
        found = []
        for i in {i for dx in (-1, 0, 1) for dy in (-1, 0, 1) for i in self.grid.get((x + dx, y + dy), ())}:
            a, b = self.p[i], self.p[i + 1]
            ax, ay = (a[1] - q[1]) * k * 111195, (a[0] - q[0]) * 111195
            bx, by = (b[1] - q[1]) * k * 111195 - ax, (b[0] - q[0]) * 111195 - ay
            l = bx * bx + by * by
            f = max(0.0, min(1.0, -(ax * bx + ay * by) / l)) if l else 0.0
            found.append((math.hypot(ax + f * bx, ay + f * by), self.at[i] + f * (self.at[i + 1] - self.at[i])))
        if not found:
            return 9999.0, 0.0
        best = min(found)[0]
        same = [f for f in found if f[0] < best + 8]
        return min(same, key=lambda f: abs(f[1] - about)) if about is not None else min(same)

    def place(self, m):
        m = min(max(m, 0.0), self.at[-1])
        i = max(1, bisect.bisect_left(self.at, m))
        a, b, gap = self.p[i - 1], self.p[i], self.at[i] - self.at[i - 1]
        f = (m - self.at[i - 1]) / gap if gap else 0
        return a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f


class Refused(Exception):
    pass


waits = []


def ask(a, b, through=None, heading=None):
    url = (f"{BASE}/routing/1/calculateRoute/{a[0]:.6f},{a[1]:.6f}:{b[0]:.6f},{b[1]:.6f}/json?travelMode=car&routeType=fastest&traffic=false"
           "&computeTravelTimeFor=all&instructionsType=text&language=en-GB&routeRepresentation=polyline&sectionType=lanes&sectionType=speedLimit")
    if heading is not None:
        url += f"&vehicleHeading={round(heading) % 360}"
    key = os.environ.get("TOMTOM_KEY", "").strip()
    url += f"&key={key}" if key else ""
    body = None
    if through:
        keep = [through[0]]
        for p in through[1:-1]:
            if metres(keep[-1], p) >= 100:
                keep.append(p)
        keep.append(through[-1])
        body = json.dumps({"supportingPoints": [{"latitude": x, "longitude": y} for x, y in keep]}).encode()
    for attempt in range(5):
        time.sleep(0.25)
        start = time.time()
        try:
            with urllib.request.urlopen(urllib.request.Request(url, body, {"Content-Type": "application/json"}), timeout=60) as r:
                j = json.load(r)
            if not through:
                waits.append(time.time() - start)
            break
        except urllib.error.HTTPError as e:
            if e.code in (401, 403):
                raise Refused(f"TomTom refused ({e.code})")
            if e.code in (400, 404, 413):
                return None
            if attempt == 4:
                return None
        except (urllib.error.URLError, TimeoutError):
            if attempt == 4:
                return None
        time.sleep(2 ** attempt)
    r = j["routes"][0]
    points = [(p["latitude"], p["longitude"]) for l in r["legs"] for p in l["points"]]
    told = [((i["point"]["latitude"], i["point"]["longitude"]), i.get("maneuver", ""), i.get("roundaboutExitNumber"))
            for i in r.get("guidance", {}).get("instructions", [])]
    return {"line": Line(points), "s": r["summary"]["noTrafficTravelTimeInSeconds"], "m": r["summary"]["lengthInMeters"], "told": told,
            "sections": r.get("sections", [])}


def pct(values, p):
    v = sorted(values)
    return v[min(len(v) - 1, int(p * len(v)))] if v else float("nan")


def share(c, a, *rest):
    n = sum(c[k] for k in (a, *rest))
    return f"{c[a]} of {n} ({100 * c[a] / n:.1f}%)" if n else "-"


def junctions(j, route, c, places):
    """The same junctions on the same road: what each says there."""
    ours, line = Line([tuple(p) for p in j["points"]]), route["line"]

    def together(m):
        """Both routes run along here, on the way in and on the way out."""
        return all(line.near(ours.place(m + d))[0] < 25 for d in (-60, -30, 30, 60))

    told = []
    for p, maneuver, exit_number in route["told"]:
        d, m = ours.near(p)
        if d < 40:
            told.append((m, theirs(maneuver), exit_number, maneuver))
    end = ours.at[-1]
    steps = [(s, OURS[s["type"]]) for s in j["steps"]]
    for s, kind in steps:
        if not 80 < s["at"] < end - 80 or not together(s["at"]):
            continue
        where = f"{j['id']} {j['points'][s['point']][0]:.5f},{j['points'][s['point']][1]:.5f} {s['text']}"
        leave = max(s["at"], s["leave"])
        if kind == ROUND:
            near = [t for t in told if t[1] == ROUND and s["at"] - 60 <= t[0] <= leave + 60]
            c["roundabouts"] += 1
            if not near:
                c["roundabout: they say nothing"] += 1
            elif s["exit"] and near[0][2]:
                same = near[0][2] == s["exit"]
                c["exit same" if same else "exit differs"] += 1
                if not same:
                    places["Roundabout exit number differs"].append(where)
        elif s["type"] in CORNERS:
            near = [t for t in told if abs(t[0] - s["at"]) < 50 and t[1]]
            c["corners"] += 1
            if not near:
                c["corner: they say nothing"] += 1
            else:
                best = min(near, key=lambda t: abs(t[0] - s["at"]))[1]
                # Two junctions close together: the one that fits is meant, if there is one.
                if any(t[1] == kind for t in near):
                    best = kind
                if best == ROUND:
                    c["they say roundabout"] += 1
                    places["TomTom has a roundabout where we have a turn"].append(where)
                    continue
                before, after = ours.place(s["at"] - 15), ours.place(leave + 15)
                course = lambda a, b: math.degrees(math.atan2((b[1] - a[1]) * math.cos(math.radians(a[0])), b[0] - a[0]))
                bend = (course(ours.place(leave + 3), after) - course(before, ours.place(s["at"] - 3)) + 180) % 360 - 180
                c["side same" if best == kind else "side differs"] += 1
                if best != kind:
                    road = "the road bears our way" if abs(bend) > 20 and (bend > 0) == (kind == RIGHT) else "the road does not settle it"
                    c[road] += 1
                    places["Side of a turn differs"].append(f"{where} ({road})")
    for m, kind, _, maneuver in told:
        if kind not in (LEFT, RIGHT) or not maneuver.startswith(("TURN", "SHARP")) or not 80 < m < end - 80 or not together(m):
            continue
        c["their corners"] += 1
        if not any(s["at"] - 60 <= m <= max(s["at"], s["leave"]) + 60 for s, _ in steps[1:-1]):
            c["corner: we say nothing"] += 1
            p = ours.place(m)
            places["They announce a turn, we do not"].append(f"{j['id']} {p[0]:.5f},{p[1]:.5f}")
    lanes(j, route, ours, together, c, places)
    limits(j, route, ours, line, c, places)


def lanes(j, route, ours, together, c, places):
    pieces = []
    for s in route["sections"]:
        if s.get("sectionType") == "LANES" and s.get("lanes"):
            use = ["follow" in l for l in s["lanes"]]
            if any(use) and not all(use):
                a, b = (ours.near(route["line"].p[s[k]]) for k in ("startPointIndex", "endPointIndex"))
                if a[0] < 40 and b[0] < 40:
                    pieces.append((min(a[1], b[1]), max(a[1], b[1]), use))
    for s in j["steps"][1:-1] + j["passes"]:
        if not together(s["at"]):
            continue
        near = [p for p in pieces if p[0] <= s["at"] + 30 and p[1] >= s["at"] - 200]
        mine = [x.endswith("*") for x in s["lanes"]]
        if any(mine) and not all(mine) and near:
            c["lanes: both"] += 1
            stages = [[x.endswith("*") for x in g[1]] for g in s["stages"]] + [mine]
            if any(p[2] in stages for p in near):
                c["lanes same"] += 1
            else:
                c["lanes differ"] += 1
                places["Lanes to use differ"].append(f"{j['id']} {ours.place(s['at'])[0]:.5f},{ours.place(s['at'])[1]:.5f} {s.get('text', 'straight on')}")
        elif any(mine) and not all(mine):
            c["lanes: only ours"] += 1
        elif near and "type" in s and OURS[s["type"]]:
            c["lanes: only theirs"] += 1


def limits(j, route, ours, line, c, places):
    got = sorted((line.at[s["startPointIndex"]], line.at[s["endPointIndex"]], round(s["maxSpeedLimitInKmh"] / 8.04672) * 5)
                 for s in route["sections"] if s.get("sectionType") == "SPEED_LIMIT" and s.get("maxSpeedLimitInKmh"))
    starts = [g[0] for g in got]
    for i, r in enumerate(j["roads"]):
        a = j["at"][r[0]]
        b = j["at"][j["roads"][i + 1][0]] if i + 1 < len(j["roads"]) else j["at"][-1]
        if b - a < 100 or not r[4]:
            continue
        d, m = line.near(ours.place((a + b) / 2))
        k = bisect.bisect_right(starts, m) - 1
        if d > 20 or k < 0 or not got[k][0] + 40 <= m <= got[k][1] - 40:
            continue
        miles = (b - a) / 1609.344
        which = "limit same" if got[k][2] == r[4] else "limit ours higher" if r[4] > got[k][2] else "limit ours lower"
        c[which] += miles
        if which == "limit ours higher" and b - a > 300:
            p = ours.place((a + b) / 2)
            places["Our speed limit is higher"].append(f"{j['id']} {p[0]:.5f},{p[1]:.5f} {r[3] or r[2]} we show {r[4]}")


def apart(j, route):
    """Metres of our route that TomTom, asked to follow it, did not drive; and the longest such place."""
    ours, line = Line([tuple(p) for p in j["points"]]), route["line"]
    m, gone, run, worst = 60.0, 0, 0, (0, None)
    while m < ours.at[-1] - 60:
        if line.near(ours.place(m))[0] > 30:
            gone, run = gone + 20, run + 20
            if run > worst[0]:
                worst = (run, m - run)
        else:
            run = 0
        m += 20
    return gone, worst, ours


def quicker(kind, ratios):
    r = sorted(ratios)
    return (f"| {kind} | {len(r)} | {100 * statistics.median(r) - 100:+.1f}% | {100 * pct(r, .95) - 100:+.0f}% | "
            f"{100 * sum(x < 1.03 for x in r) / len(r):.0f}% |") if r else f"| {kind} | 0 | - | - | - |"


def dump(core, tools, journeys, out):
    r = subprocess.run([str(tools / "dm_guidance_dump"), str(core / "uk.dmcore"), str(core / "uk.dmcore.ways"), str(journeys), SIDE, str(out)],
                       capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stderr[-1000:])
    return [json.loads(l) for l in open(out)]


def wrong_turns(js):
    """One a journey: 40 m down another road at a junction about halfway, pointing away."""
    rng, out = random.Random(20261225), []
    for j in js:
        some = []
        for i, x in j["junctions"].items():
            at = j["at"][int(i)]
            if not 0.2 * j["at"][-1] < at < 0.8 * j["at"][-1]:
                continue
            p, q, n = j["points"][int(i)], j["points"][int(i) - 1], j["points"][int(i) + 1]
            course = lambda a, b: math.degrees(math.atan2((b[1] - a[1]) * math.cos(math.radians(a[0])), b[0] - a[0])) % 360
            for bearing, highway, name, ref in x[1:]:
                far = lambda b: abs((bearing - b + 180) % 360 - 180)
                if highway in ("primary", "secondary", "tertiary", "unclassified", "residential", "trunk") and far(course(p, n)) > 40 and far(course(p, q)) > 40:
                    some.append((p, bearing))
        if some:
            p, b = rng.choice(some)
            q = (p[0] + 40 * math.cos(math.radians(b)) / 111195, p[1] + 40 * math.sin(math.radians(b)) / 111195 / math.cos(math.radians(p[0])))
            out.append(("w-" + j["id"], "x", *q, *j["points"][-1], b))
    return out


def chosen_journeys(each):
    """The last ones of each length: the first have been looked at more."""
    rows = [l.split("\t") for l in open(ROOT / "tools/routing/reference/journeys.tsv") if l[0] != "#"]
    return [r for b, n in (("short", each * 2), ("medium", each), ("long", each // 2)) for r in [r for r in rows if r[1] == b][-n:]]


def main():
    core, tools, work = map(Path, sys.argv[1:4])
    each = int(sys.argv[sys.argv.index("--each") + 1]) if "--each" in sys.argv else 25
    work.mkdir(parents=True, exist_ok=True)
    chosen = chosen_journeys(each)
    others = collections.defaultdict(dict)
    if (kept := ROOT / "tools/guidance/reference/other-routes.jsonl.gz").exists():
        for l in gzip.open(kept, "rt"):
            r = json.loads(l)
            others[r["id"]][r["engine"]] = r
    race = []
    (work / "tt.tsv").write_text("".join("\t".join(r) for r in chosen))
    js = dump(core, tools, work / "tt.tsv", work / "tt.jsonl")
    c, places = collections.Counter(), collections.defaultdict(list)
    times, again, off_road, miles = [], [], [], 0.0
    for j in js:
        P = [tuple(p) for p in j["points"]]
        best, held = ask(P[0], P[-1]), ask(P[0], P[-1], P)
        if not best or not held:
            c["no answer"] += 1
            continue
        c["journeys"] += 1
        miles += j["at"][-1] / 1609.344
        gone, worst, ours = apart(j, held)
        off_road.append(gone)
        if worst[0] >= 60:
            c["would not follow"] += 1
            p = ours.place(worst[1])
            places["TomTom would not drive our way"].append(f"{j['id']} from {p[0]:.5f},{p[1]:.5f} for {worst[0]} m")
        else:
            times.append(held["s"] / best["s"])
            if held["s"] > 1.1 * best["s"] and held["s"] > best["s"] + 60:
                places["TomTom knows a way over 10% quicker"].append(j["id"])
        junctions(j, held, c, places)
        if others.get(j["id"]):
            row = {"drivemate": held["s"] / best["s"] if worst[0] < 60 else None}
            for name, r in others[j["id"]].items():
                q = [tuple(p) for p in r["points"]]
                h = ask(q[0], q[-1], q)
                row[name] = h["s"] / best["s"] if h and abs(h["m"] - r["m"]) < 0.02 * r["m"] + 150 else None
            race.append(row)
    wrong = wrong_turns(js)
    (work / "tw.tsv").write_text("".join("\t".join(map(str, w)) + "\n" for w in wrong))
    ends = {w[0]: w for w in wrong}
    for j in dump(core, tools, work / "tw.tsv", work / "tw.jsonl"):
        w, P = ends[j["id"]], [tuple(p) for p in j["points"]]
        best, held = ask(w[2:4], w[4:6], heading=w[6]), ask(P[0], P[-1], P)
        if not best or not held or metres(P[0], w[2:4]) > 40 or metres(best["line"].p[0], w[2:4]) > 40:
            c["wrong turn left out"] += 1
            continue
        # Back through the junction just missed: the car was pointing away from it, so somebody turned round in the road.
        r = math.radians(w[6])
        missed = (w[2] - 40 * math.cos(r) / 111195, w[3] - 40 * math.sin(r) / 111195 / math.cos(math.radians(w[2])))
        back = lambda line: min((metres(line.place(m), missed) for m in range(0, 500, 5)), default=999) < 15
        if back(best["line"]) and not back(Line(P)):
            c["they turn round"] += 1
            if held["s"] > best["s"] + 120:
                c["turning round saves two minutes"] += 1
            continue
        # From where each starts; TomTom's clock for both.
        if apart(j, held)[1][0] < 60:
            again.append((held["s"] + 10) / (best["s"] + 10))
            if held["s"] > best["s"] + 60:
                places["After a wrong turn, TomTom is over a minute quicker"].append(f"{j['id']} {w[2]:.5f},{w[3]:.5f}")
    print("## TomTom on its own map, junction by junction\n")
    print(f"{c['journeys']} journeys, {miles:,.0f} miles. TomTom gave no answer on {c['no answer']}.\n")
    print("| Is our way a good one, by TomTom's own clock? | Tested | Middle | Worst 5% | Within 3% of TomTom's best |\n|---|---|---|---|---|")
    print(quicker("New journeys", times))
    print(quicker("After a wrong turn, carrying on forwards", again))
    print(f"\nAfter {c['they turn round']} other wrong turns TomTom's way needs the driver to turn round in the road at once, which we do not ask for; "
          f"at {c['turning round saves two minutes']} of them that saves over two minutes.")
    # Only journeys where TomTom's map could follow every engine's way.
    fair = [r for r in race if all(r.values())]
    if fair:
        print(f"\n| Route choice, all timed by TomTom's clock ({len(fair)} journeys) | Middle, over TomTom's best | Average | Worst 5% | Within 3% |\n|---|---|---|---|---|")
        for name in sorted(fair[0], key=lambda n: statistics.mean(r[n] for r in fair)):
            v = [r[name] for r in fair]
            print(f"| {name} | {100 * statistics.median(v) - 100:+.1f}% | {100 * statistics.mean(v) - 100:+.1f}% | {100 * pct(v, .95) - 100:+.0f}% | {100 * sum(x < 1.03 for x in v) / len(v):.0f}% |")
    print(f"\nTomTom's map drove our whole route on {c['journeys'] - c['would not follow']} of {c['journeys']} journeys; "
          f"{100 * sum(off_road) / max(1, miles * 1609.344):.2f}% of the distance was not on its roads.\n")
    lim = c["limit same"] + c["limit ours higher"] + c["limit ours lower"]
    print("| At the same junction on the same road | Result |\n|---|---|")
    print(f"| Turn the same side | {share(c, 'side same', 'side differs')} |")
    print(f"| Where the side differs, the road itself bears our way | {c['the road bears our way']} of {c['side differs']} |")
    print(f"| TomTom has a roundabout where we have a turn | {c['they say roundabout']} |")
    print(f"| Roundabout exit the same | {share(c, 'exit same', 'exit differs')} |")
    print(f"| We announce a corner, TomTom does not | {c['corner: they say nothing']} of {c['corners']} |")
    print(f"| TomTom announces a corner, we do not | {c['corner: we say nothing']} of {c['their corners']} |")
    print(f"| Lanes to use the same, where both have them | {share(c, 'lanes same', 'lanes differ')} |")
    print(f"| Lanes only from us / only from TomTom | {c['lanes: only ours']} / {c['lanes: only theirs']} |")
    print(f"| Speed limit the same | {100 * c['limit same'] / max(lim, .1):.1f}% of {lim:,.0f} miles; ours higher {100 * c['limit ours higher'] / max(lim, .1):.1f}%, lower {100 * c['limit ours lower'] / max(lim, .1):.1f}% |")
    if waits:
        print(f"| TomTom's answer over the internet | {statistics.median(waits) * 1000:.0f} ms typical, {pct(waits, .95) * 1000:.0f} ms at worst 5% |")
    print("\nPlaces to look at:")
    for k, v in places.items():
        print(f"\n{k} ({len(v)})\n")
        for x in v[:60]:
            print(f"- {x}")


if __name__ == "__main__":
    try:
        main()
    except Refused as e:
        sys.exit(str(e))
