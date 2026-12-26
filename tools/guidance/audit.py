#!/usr/bin/env python3
"""audit.py DUMP.jsonl REFERENCE.tsv [--examples KIND]: is every card, arrow, lane and word right?

DUMP is dm_guidance_dump's: what DriveMate shows and says on each journey, with the road's own geometry. The arrows are
measured against the road itself, the rest against another engine on the same roads (valhalla_reference.py) and against
the road details. Exits 1 below a pass mark. See docs/GUIDANCE_AUDIT.md.
"""
import bisect
import collections
import json
import math
import re
import sys

KINDS = ("depart continue slight_left slight_right left right sharp_left sharp_right uturn keep_left keep_right roundabout mini "
         "exit_left exit_right join arrive").split()
# As drawn: Navigation.arrowDeg in the app.
DRAWN = {"left": (45, 130), "right": (45, 130), "slight_left": (25, 50), "slight_right": (25, 50), "keep_left": (14, 40),
         "keep_right": (14, 40), "sharp_left": (125, 140), "sharp_right": (125, 140), "continue": (0, 0)}


def norm(x):
    return (x + 180) % 360 - 180


def metres(a, b):
    k = math.cos(math.radians(a[0]))
    return math.hypot((a[0] - b[0]) * 111195, (a[1] - b[1]) * 111195 * k)


def bearing(a, b):
    return math.degrees(math.atan2((b[1] - a[1]) * math.cos(math.radians(a[0])), b[0] - a[0]))


class Journey:
    def __init__(self, line):
        self.__dict__.update(json.loads(line))

    def place(self, m):
        m = min(max(m, 0), self.at[-1])
        i = bisect.bisect_left(self.at, m)
        if i == 0:
            return self.points[0]
        a, b, gap = self.points[i - 1], self.points[i], self.at[i] - self.at[i - 1]
        f = (m - self.at[i - 1]) / gap if gap else 1
        return [a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f]

    def bend(self, at, leave=0.0, near=5, far=40):
        """The change of direction a driver sees there."""
        end = max(at, leave)
        return norm(bearing(self.place(end + near), self.place(end + far)) - bearing(self.place(at - far), self.place(at - near)))

    def road(self, i):
        return self.roads[bisect.bisect_right([r[0] for r in self.roads], i) - 1]


def main():
    journeys = [Journey(x) for x in open(sys.argv[1])]
    show = sys.argv[sys.argv.index("--examples") + 1] if "--examples" in sys.argv else ""
    ref = collections.defaultdict(list)
    for line in open(sys.argv[2]):
        if not line.startswith("#"):
            j, kind, lat, lon, x = line.rstrip("\n").split("\t")
            ref[j, kind].append(([float(lat), float(lon)], x))
    n = collections.Counter()
    arrows, examples = [], collections.defaultdict(list)

    def near(j, kind, p, within):
        best = min(ref[j.id, kind], key=lambda r: metres(p, r[0]), default=None)
        return best[1] if best and metres(p, best[0]) <= within else None

    def note(kind, j, s, more=""):
        p = j.points[s["point"]]
        examples[kind].append(f"{j.id} {p[0]:.5f},{p[1]:.5f} {s.get('text', 'straight on')} {more}")

    def lanes(j, s, kind):
        use = "".join("1" if x.endswith("*") else "0" for x in s["lanes"])
        theirs = near(j, "L", j.points[s["point"]], 12)
        if use and theirs and len(use) == len(theirs):
            n["lanes"] += 1
            n["lanes same"] += use == theirs
            if use != theirs:
                note("lanes", j, s, f"{s['lanes']} against {theirs}")

    for j in journeys:
        n["km"] += j.at[-1] / 1000
        for s in j.steps[1:-1]:
            kind, p = KINDS[s["type"]], j.points[s["point"]]
            n["cards"] += 1
            if kind in DRAWN:
                real = j.bend(s["at"], s["leave"])
                low, high = DRAWN[kind]
                drawn = min(max(abs(s["turn"]), low), high) * (-1 if "left" in kind else 1)
                arrows.append(abs(norm(drawn - real)))
                if arrows[-1] > 30:
                    note("arrows", j, s, f"drawn {drawn:.0f}, road {real:.0f}")
            if kind == "continue":
                n["nothing to do"] += 1
                note("continue", j, s)
            if kind == "roundabout" and (theirs := near(j, "R", p, 25)):
                n["exits"] += 1
                n["exits same"] += int(theirs) == s["exit"]
                if int(theirs) != s["exit"]:
                    note("exits", j, s, f"against {theirs}")
            if kind in ("left", "right") and (theirs := near(j, "T", p, 15)):
                n["sides"] += 1
                n["sides same"] += kind in theirs
                if kind not in theirs:
                    note("sides", j, s, f"against {theirs}")
            lanes(j, s, kind)
            if near(j, "L", p, 12) and kind not in ("continue", "join"):
                n["marked"] += 1
                n["marked shown"] += bool(s["lanes"])
                if not s["lanes"]:
                    note("marked", j, s)
            # A turn into a road with a name must say it.
            if kind in ("left", "right", "slight_left", "slight_right", "sharp_left", "sharp_right"):
                n["turns"] += 1
                out = j.road(s["point"])
                if (out[2] or out[3]) and not re.search(r" (onto|stay on|towards) ", s["text"]):
                    n["nameless"] += 1
                    note("nameless", j, s, f"onto {out[2]} {out[3]}")
            n["words"] += 1
            if len(s["text"]) > 95 or re.search(r"\((?!M\))", s["text"]) or "  " in s["text"]:
                n["too much to say"] += 1
                note("words", j, s)
        for s in j.passes:
            n["straight on"] += 1
            # Staying on a roundabout past a way out is not compared: Valhalla takes "ahead" for going on, which there would be the left
            # lanes, and going round clockwise the left lanes are the ones that leave. Leaving it is compared like any other turn.
            if s.get("ring") == 1:
                n["ring stay"] += 1
                last = [x.endswith("*") for x in s["lanes"]]
                n["ring wrong"] += not last[-1] or last[0]
                continue
            lanes(j, s, "straight on")
        # Staying on a fast road while a marked lane leaves it: no card, so the lanes must be there. Not for a lane that
        # opens in the last 250 m, for the exit: nobody is in it.
        for k, e in j.junctions.items():
            i = int(k)
            a, b = j.road(i - 1), j.road(i)
            if a[1] not in ("motorway", "trunk") or b[1] not in ("motorway", "trunk") or not all(x[1].endswith("_link") for x in e[1:]):
                continue
            wide, after = int(a[8] or 0), int(b[8] or 0)
            if not 0 < after < wide or any(s["point"] == i for s in j.steps) or not near(j, "L", j.points[i], 12):
                continue
            q = i - 1
            while q > 0 and int(j.road(q)[8] or 0) >= wide:
                q -= 1
            if j.at[i] - j.at[q + 1] < 250:
                continue
            n["marked"] += 1
            shown = any(abs(p["at"] - j.at[i]) < 60 for p in j.passes)
            n["marked shown"] += shown
            if not shown:
                note("marked", j, {"point": i}, f"staying on {b[3]}, {a[6]}, {wide} lanes to {after}")
        # A real corner at a junction, and not a word about it.
        for k, e in j.junctions.items():
            i = int(k)
            at = j.at[i]
            if not 40 < at < j.at[-1] - 40 or all(x[1] in ("service", "track", "footway", "cycleway", "path") for x in e[1:]):
                continue
            if abs(j.bend(at, near=4, far=30)) < 50 or j.road(i)[7] or j.road(i - 1)[7]:
                continue
            if not any(s["at"] - 45 <= at <= max(s["at"], s["leave"]) + 45 for s in j.steps):
                n["silent corners"] += 1
                note("silent", j, {"point": i}, f"{j.road(i)[2]} {j.road(i)[3]}, bend {j.bend(at, near=4, far=30):.0f}")

    arrows.sort()
    share = lambda a, b: 100.0 * n[a] / max(1, n[b])
    miles = n["km"] / 1.609344
    failed = 0

    def mark(ok, text):
        nonlocal failed
        failed += not ok
        print(("  ok    " if ok else "  MISSED"), text)

    print(f"{len(journeys)} journeys, {miles:.0f} miles, {n['cards']} cards ({n['cards'] / miles * 10:.1f} every 10 miles), "
          f"{n['straight on']} junctions with lanes for straight on")
    good = 100.0 * sum(a <= 30 for a in arrows) / max(1, len(arrows))
    mark(good >= 95, f"arrows within 30 degrees of the road: {good:.1f}% (95), half within {arrows[len(arrows) // 2]:.0f}")
    mark(share("nothing to do", "cards") <= 1, f"cards with nothing to do: {n['nothing to do']} ({share('nothing to do', 'cards'):.1f}%, at most 1)")
    mark(n["silent corners"] <= miles / 250, f"corners at a junction not announced: {n['silent corners']} (1 in 250 miles)")
    mark(share("sides same", "sides") >= 99.5, f"left and right as the other engine: {share('sides same', 'sides'):.1f}% of {n['sides']} (99.5)")
    mark(share("exits same", "exits") >= 96, f"roundabout exit numbers the same: {share('exits same', 'exits'):.1f}% of {n['exits']} (96)")
    mark(share("lanes same", "lanes") >= 95, f"lanes the same: {share('lanes same', 'lanes'):.1f}% of {n['lanes']} (95)")
    mark(n["ring wrong"] == 0, f"staying on a roundabout, the right lanes and never the left one: {n['ring stay'] - n['ring wrong']} of {n['ring stay']}")
    mark(share("marked shown", "marked") >= 92, f"lanes shown where the road is marked and it matters: {share('marked shown', 'marked'):.1f}% of {n['marked']} (92)")
    mark(share("nameless", "turns") <= 0.5, f"turns that leave out the road's name: {n['nameless']} of {n['turns']} (0.5%)")
    mark(share("too much to say", "words") <= 0.5, f"instructions too long to take in: {n['too much to say']} of {n['words']} (0.5%)")
    for x in examples.get(show, [])[:60]:
        print("   ", x)
    print("FAIL" if failed else "PASS")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
