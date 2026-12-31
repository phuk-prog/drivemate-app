#!/usr/bin/env python3
"""turns_check.py ROADS.osm.pbf DUMP.jsonl NODES.tsv [--ref VALHALLA.tsv] [--size N] [--list CHECK] [--plant]

Every card held against the road as OpenStreetMap has it (not DriveMate's files, and not another engine): left and right,
turns with no word, cards with nothing to do, two cards for one junction, roundabout exits counted again, mini-roundabouts,
road names, slip roads and their junction numbers, lanes against the paint. DUMP is dm_guidance_dump's, NODES
dm_route_eval's. --plant puts one kind of mistake in at a time and proves that the check for it notices.
What it needs of the map is kept beside the dump (DUMP.map.pickle).
"""
import bisect
import collections
import copy
import os
import pickle
import re
import sys

import osmium

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import audit
from audit import bearing, metres, norm
from legal import ENDS_ONLY, NOT_ROADS, SHUT, access, one_way

FAST = ("motorway", "trunk")
RANK = {"service": 0, "residential": 1, "unclassified": 1, "living_street": 1, "tertiary": 2, "secondary": 3, "primary": 4, "trunk": 5, "motorway": 6}
rank = lambda t: RANK.get(t.get("highway", "").replace("_link", ""), 1)
link = lambda t: t.get("highway", "").endswith("_link")
ring = lambda t: t.get("junction") in ("roundabout", "circular")
KINDS = audit.KINDS


class Map:
    """The ways that touch the routes, their points, and what stands on the points."""

    def __init__(self, pbf, nodes, cache):
        if os.path.exists(cache):
            self.ways, self.at, self.place, self.node = pickle.load(open(cache, "rb"))
            return
        points = set().union(*map(set, nodes.values()))
        self.ways, self.at = {}, collections.defaultdict(list)
        for o in osmium.FileProcessor(pbf, osmium.osm.WAY):
            refs = [n.ref for n in o.nodes]
            if points.isdisjoint(refs) or "highway" not in o.tags:
                continue
            self.ways[o.id] = (dict(o.tags), refs)
            for k, n in enumerate(refs):
                if n in points:
                    self.at[n].append((o.id, k))
        need = {n for _, refs in self.ways.values() for n in refs}
        self.place, self.node = {}, {}
        for o in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(osmium.filter.IdFilter(need)):
            self.place[o.id] = (o.location.lat, o.location.lon)
            if o.id in points and len(o.tags):
                self.node[o.id] = dict(o.tags)
        self.at = dict(self.at)
        pickle.dump((self.ways, self.at, self.place, self.node), open(cache, "wb"))

    def arms(self, n, came, went):
        """Ways a car may take out of n, but for the one it came by and the one it goes by: (way, tags, bearing 20 m out, next point)."""
        out = []
        for w, k in self.at.get(n, ()):
            tags, refs = self.ways[w]
            for step in (1, -1):
                q = k + step
                if not 0 <= q < len(refs) or refs[q] in (came, went):
                    continue
                if one_way(tags) == -step:
                    continue
                given = access(tags, ":forward" if step > 0 else ":backward")
                ac = given or "yes"
                if set(ac.split(";")) <= SHUT or (tags["highway"] in NOT_ROADS and given not in ("yes", "designated", "permissive", "destination")):
                    continue
                here = self.place[n]
                while 0 <= q + step < len(refs) and metres(here, self.place[refs[q]]) < 20:
                    q += step
                out.append((w, tags, bearing(here, self.place[refs[q]]), set(ac.split(";")) <= ENDS_ONLY))
        return out


def side_of(text):
    """The way the words send the driver: -1 left, 1 right, 0 neither. Lane words do not count."""
    t = re.sub(r"[Uu]se the (left|right|middle)[a-z ]*lanes?( to|\. ?)?", "", text)
    m = re.search(r"\b(left|right)\b", t.split(" onto ")[0].split(" towards ")[0].split(" to stay on ")[0])
    return 0 if not m else -1 if m[1] == "left" else 1


def names(tags):
    return [x.strip() for k in ("name", "ref") for x in tags.get(k, "").split(";") if x.strip()]


POINTS = {"sharp_left": -135, "left": -90, "slight_left": -35, "through": 0, "none": 0, "": 0, "slight_right": 35, "right": 90, "sharp_right": 135, "reverse": 178}


class Check:
    def __init__(self, m, ref=None):
        self.m, self.ref = m, ref
        self.n, self.bad = collections.Counter(), collections.defaultdict(list)

    def note(self, kind, j, i, what):
        p = j.points[i]
        self.bad[kind].append(f"{j.id} {p[0]:.5f},{p[1]:.5f} {what}")

    def paint(self, j, N, i):
        """The arrows painted on the way up to point i, as they face the car, and the way they are on."""
        for q in range(i - 1, -1, -1):
            if j.at[i] - j.at[q + 1] > 60:
                return None
            tags, refs = self.m.ways.get(j.ways[q], ({}, []))
            if q + 1 < i and any(rank(a[1]) >= 1 for a in self.m.arms(N[q + 1], N[q], N[q + 2])):
                return None
            d = next((1 if refs[k + 1:k + 2] == [N[q + 1]] else -1 for k, x in enumerate(refs) if x == N[q] and (refs[k + 1:k + 2] == [N[q + 1]] or (k and refs[k - 1] == N[q + 1]))), 0)
            v = tags.get("turn:lanes") if one_way(tags) else tags.get({1: "turn:lanes:forward", -1: "turn:lanes:backward"}.get(d, ""))
            if v and v.replace("|", "").replace("none", ""):
                return v.split("|"), j.ways[q]
        return None

    def journey(self, j, N):
        m, n = self.m, self.n
        n["miles"] += j.at[-1] / 1609.344
        steps = j.steps[1:-1]
        spans = sorted((s["at"], max(s["at"], s["leave"])) for s in steps)
        covered = lambda x, by=25: any(a - by <= x <= b + by for a, b in spans)
        exits = {}
        for s in steps:
            i, kind, text = s["point"], KINDS[s["type"]], s["text"]
            n["cards"] += 1
            end = max(range(i, min(len(j.at), i + 400)), key=lambda q: (j.at[q] <= max(s["leave"], s["at"]) + 0.5, q if j.at[q] <= max(s["leave"], s["at"]) + 0.5 else 0))
            arms = m.arms(N[i], N[i - 1], N[i + 1])
            real = j.bend(s["at"], s["leave"])
            come = bearing(j.place(s["at"] - 30), j.place(s["at"] - 1))
            near = norm(bearing(j.points[i], j.place(s["at"] + 20)) - come)
            out = m.ways.get(j.ways[min(end, len(j.ways) - 1)], ({}, []))[0]
            # Left and right.
            said = side_of(text)
            if said and kind in ("left", "right", "slight_left", "slight_right", "sharp_left", "sharp_right", "mini"):
                n["sides"] += 1
                far = norm(bearing(j.place(max(s["at"], s["leave"])), j.place(max(s["at"], s["leave"]) + 25)) - come)
                if said * real < 8 and said * far < 8:
                    self.note("left and right", j, i, f"{text}: the road goes {real:.0f}")
            elif said and kind in ("keep_left", "keep_right", "exit_left", "exit_right"):
                # On which side of the road not taken: 25 to 60 m on.
                rivals = [a for a in arms if abs(norm(a[2] - come)) < 75 and rank(a[1]) >= 1]
                if rivals:
                    n["sides"] += 1
                    o = min(rivals, key=lambda a: abs(norm(a[2] - come) - near))
                    if norm(near + come - o[2]) * said < 0:
                        self.note("left and right", j, i, f"{text}: ours {near:.0f}, the other {norm(o[2] - come):.0f}")
            # Something to do? A card where no other road leaves, or straight on.
            # (Over a crossroads there is: one gives way.)
            if (kind == "continue" and not ("crossroads" in text and arms) and "middle" not in text) or (kind not in ("roundabout", "join") and not [a for a in arms if not a[3]] and abs(real) < 45):
                self.note("nothing to do", j, i, f"{text}: bend {real:.0f}, {len(arms)} other ways")
            # Roundabouts, counted again.
            if kind == "roundabout" and s["leave"] > s["at"]:
                count, busy, arms_seen = 0, 0, []  # arms: a road that leaves by two slips side by side is one exit
                for q in range(i + 1, end + 1):
                    came, went = N[q - 1], N[q + 1] if q + 1 < len(N) else None
                    mine = norm(bearing(j.points[q], j.place(j.at[q] + 20)) - bearing(j.points[q - 1], j.points[q]))
                    for w, t, b, private in m.arms(N[q], came, went):
                        if ring(t) or private or (t["highway"] == "service" and t.get("service") in ("driveway", "parking_aisle", "emergency_access")):
                            continue
                        if q == end and norm(b - bearing(j.points[q - 1], j.points[q])) > mine:
                            continue
                        count += 1
                        busy += t["highway"] != "service"
                        here = {t.get("ref"), t.get("name"), t.get("destination")} - {None, ""}
                        last = arms_seen[-1] if arms_seen else None
                        if last and j.at[q] - last[0] < 60 and here & last[1]:
                            arms_seen[-1] = (j.at[q], here | last[1])
                        else:
                            arms_seen.append((j.at[q], here))
                exits[i] = (count + 1, busy + 1)
                n["roundabouts"] += 1
                if s["exit"] == 0:
                    self.note("no exit number", j, i, f"{text}: the map has {count + 1}")
                elif s["exit"] not in (count + 1, busy + 1, len(arms_seen) + 1):
                    self.note("exit number", j, i, f"{text}: the map has {count + 1} ({busy + 1} without service roads)" + (f", Valhalla {self.theirs(j, 'R', i, 30)}" if self.ref else ""))
                if self.ref and (v := self.theirs(j, "R", i, 30)):
                    n["Valhalla exits"] += 1
                    n["Valhalla exits right"] += int(v) in (count + 1, busy + 1)
            # The road's name or number: any the map gives it in the first 60 m, or its sign.
            if kind not in ("continue", "join", "arrive"):
                known, signs, q = [], [], end
                while q < len(j.ways) and (q == end or j.at[q] < j.at[end] + (500 if s["type"] in (9, 10) else 60)):
                    t = m.ways.get(j.ways[q], ({}, []))[0]
                    if not known and not ring(t):
                        known = names(t)
                    elif known and s["type"] in (9, 10) and j.at[q] < j.at[end] + 400:  # a slip road: the road it comes out on is as good
                        signs += names(t)
                    signs += [x.strip() for k in ("destination", "destination:ref", "destination:ref:to", "destination:street") for x in re.split("[;,]", t.get(k, "")) if x.strip()]
                    q += 1
                # A slip road carries the number of the road it leaves: that says nothing.
                if kind in ("exit_left", "exit_right"):
                    leaving = names(m.ways.get(j.ways[i - 1], ({}, []))[0])
                    known = [x for x in known if x not in leaving]
                    n["exits"] += 1
                    if not re.search("onto|towards", text):
                        self.note("exit to nowhere", j, i, f"{text}: off {leaving[:2]}; the map has {known[:2]} {signs[:2]}")
                if known or signs:
                    n["named"] += 1
                    low = text.lower()
                    # A few yards of the road that the very next card names ("Turn right, then turn left onto Raynesway").
                    after = steps[steps.index(s) + 1] if steps.index(s) + 1 < len(steps) else None
                    if not s["road"] and after and after["at"] - s["at"] < 40:
                        low += " " + after["text"].lower()
                    if not any(re.search(r"(?<![a-z0-9])" + re.escape(re.sub(r" *\((?!m\)).*?\)", "", x.lower())) + r"(?![0-9])", low) for x in known + signs if x):
                        self.note("road name", j, i, f"{text}: the map has {known[:2]} {signs[:2]}")
            # Lanes: those lit must be painted for the way taken; nothing shown that is not on the road.
            self.lanes(j, N, s, kind, real, arms, come, near)
        # One junction, one instruction.
        for a, b in zip(steps, steps[1:]):
            n["pairs"] += 1
            gap = b["at"] - max(a["at"], a["leave"])
            # Two sharp turns some way apart are two turns: right and then left, or into two streets, one after the other.
            sharp = min(abs(a["turn"]), abs(b["turn"])) >= 45 and gap >= 15
            if gap < 30 and not (sharp and (a["turn"] * b["turn"] < 0 or a["road"] and b["road"] and a["road"] != b["road"])):
                self.note("one junction twice", j, b["point"], f"{a['text']} / {b['text']} ({gap:.0f} m)")
        for i in range(1, len(N) - 1):
            at = j.at[i]
            tags = m.node.get(N[i], {})
            a, b = m.ways.get(j.ways[i - 1], ({}, []))[0], m.ways.get(j.ways[i], ({}, []))[0]
            if not a or not b:
                continue
            if tags.get("highway") == "mini_roundabout" and 20 < at < j.at[-1] - 20:
                if m.arms(N[i], N[i - 1], N[i + 1]):
                    n["minis"] += 1
                    if not any(s["type"] == 12 and abs(s["at"] - at) < 15 for s in steps):
                        self.note("mini-roundabout", j, i, "passed without its name; nearest card: " + min(steps, key=lambda s: abs(s["at"] - at), default={"text": "none"})["text"])
            # Off a fast road by a slip road, or two fast roads that part.
            if a["highway"] in FAST and not ring(a) and not ring(b) and at > 40:
                arms = m.arms(N[i], N[i - 1], N[i + 1])
                on = [x for x in arms if x[1]["highway"] in FAST and not ring(x[1])]
                if b["highway"] in ("motorway_link", "trunk_link") and on:
                    n["slips"] += 1
                    s = min(steps, key=lambda s: abs(s["at"] - at), default=None)
                    if not s or abs(s["at"] - at) > 60:
                        self.note("slip road", j, i, f"left the {a.get('ref')} by a slip road, no card")
                    else:
                        come = bearing(j.place(at - 40), j.points[i])
                        left = norm(bearing(j.points[i], j.place(at + 40)) - on[0][2]) < 0
                        side = side_of(s["text"]) or (-1 if KINDS[s["type"]] == "exit_left" else 0)
                        # Where every way on goes to the same hand, "bear right" for the lesser turn is what a driver sees.
                        turn = norm(bearing(j.points[i], j.place(at + 40)) - come)
                        if side and (side < 0) != left and not (abs(turn) > 30 and (turn < 0) == (side < 0)):
                            self.note("slip road", j, i, f"{s['text']}: it is on the {'left' if left else 'right'}")
                    if a["highway"] == "motorway" or tags.get("ref"):
                        n["numbered"] += bool(tags.get("ref"))
            if not covered(at) and 40 < at < j.at[-1] - 40 and not ring(a) and not ring(b):
                self.silent(j, N, i, a, b)

    def theirs(self, j, kind, i, within):
        best = min(self.ref[j.id, kind], key=lambda r: metres(j.points[i], r[0]), default=None)
        return best[1] if best and metres(j.points[i], best[0]) <= within else None

    def silent(self, j, N, i, a, b):
        """No card here. Is there a turn all the same?"""
        arms = [x for x in self.m.arms(N[i], N[i - 1], N[i + 1]) if x[1]["highway"] != "service" and not x[3]]
        if not arms:
            return
        self.n["passed junctions"] += 1
        come = bearing(j.place(j.at[i] - 30), j.place(j.at[i] - 2))
        ours = norm(bearing(j.place(j.at[i] + 5), j.place(j.at[i] + 35)) - come)
        same = set(names(a)) & set(names(b))
        painted = self.paint(j, N, i)
        if painted and abs(ours) >= 35 and all(x and all(POINTS.get(q, 0) * ours > 0 for q in x.split(";")) for x in painted[0]):
            return  # every lane is painted for the way the route goes: there is no other
        for w, t, br, _ in arms:
            other = norm(br - come)
            if abs(other) > 130:  # nearly the way we came: another carriageway joining, not a choice
                continue
            if abs(ours) >= 50 and (rank(t) >= min(2, rank(b)) or not same or abs(other) < 30 or set(names(a)) & set(names(t))):
                return self.note("missed turn", j, i, f"the route bends {ours:.0f} from {names(a)[:2]} to {names(b)[:2]}; also {names(t)[:2]} {t['highway']} at {other:.0f}")
            if set(names(a)) & set(names(t)) and not same and abs(other) < abs(ours) - 5 and not link(t):
                return self.note("missed turn", j, i, f"{names(t)[:2]} goes on at {other:.0f}, the route leaves it at {ours:.0f} for {names(b)[:2]} {b['highway']}")
            if not same and abs(other) < 25 and abs(ours) >= 25 and rank(t) >= rank(b):
                return self.note("missed turn", j, i, f"{names(t)[:2]} straight on at {other:.0f}, the route goes {ours:.0f} into {names(b)[:2]} {b['highway']}")

    def lanes(self, j, N, s, kind, real, arms, come, near):
        i = s["point"]
        painted = self.paint(j, N, i)
        shown = [x.rstrip("*") for x in s["lanes"]]
        lit = [x.endswith("*") for x in s["lanes"]]
        if shown:
            self.n["lane pictures"] += 1
        row = painted[0] if painted else shown
        if kind == "roundabout" and s["turn"] <= 110 and not any("right" in x for x in row):
            kind, s = "ring ahead", s  # "ahead" serves every exit past the left lane's
        fits = lambda arrow: self.leads(arrow, real if kind != "roundabout" else s["turn"], kind, s)
        if painted and kind not in ("continue", "join"):
            lanes, way = painted
            good = [any(fits(a) for a in x.split(";")) for x in lanes]
            tags = self.m.ways[way][0]
            bus = "bus" in str(tags.get("bus:lanes", "")) + str(tags.get("psv:lanes", "")) or any("designated" in tags.get(k, "") for k in ("bus:lanes", "psv:lanes", "bus:lanes:forward", "bus:lanes:backward"))
            if any(good) and not all(good) and len(lanes) > 1:
                self.n["lanes that matter"] += 1
                if not shown:
                    self.note("lanes not shown", j, i, f"{s['text']}: {'|'.join(lanes)} way {way}" + (" (bus lane)" if bus else ""))
        if shown:
            arrows = [a for x, on in zip(shown, lit) if on for a in x.split(";")]
            strict = [x for x, on in zip(shown, lit) if on and not any(fits(a) for a in x.split(";"))]
            # (No arrow for it in any lane of the paint: the lanes that go on lead there.)
            if strict and any(fits(a) for x in row for a in x.split(";")):
                self.note("lit lane", j, i, f"{s['text']} (road {real:.0f}): {s['lanes']}, lit without an arrow for it: {strict}")
            raw = painted and [x or "none" for x in painted[0]]
            if s.get("usual"):
                pass  # by the rule of the road, and says so
            elif raw is None:
                self.note("lanes not from paint near", j, i, f"{s['text']}: {shown}")
            elif raw != shown and len(raw) != len(shown):
                self.note("lanes not from paint near", j, i, f"{s['text']}: shows {shown}, map {raw}")

    @staticmethod
    def leads(arrow, turn, kind, s):
        p = POINTS.get(arrow)
        if p is None:
            return False
        if kind == "ring ahead":
            return p < 0 if s["turn"] < -45 or (s["exit"] == 1 and s["turn"] < 45) else p == 0
        if kind == "roundabout":
            return (p < 0) == (turn < -45 or (s["exit"] == 1 and turn < 45)) and (p > 0) == (turn > 45) if arrow else abs(turn) <= 110
        if kind in ("keep_left", "exit_left"):
            return p <= 0
        if kind in ("keep_right", "exit_right"):
            return p >= 0
        if abs(p - turn) <= 60:
            return True
        return p * turn > 0 and abs(p) >= 35


def report(c, show=None, most=60):
    n, bad = c.n, c.bad
    print(f"{n['journeys']} journeys, {n['miles']:.0f} miles, {n['cards']} cards")
    for kind, of in (("left and right", "sides"), ("missed turn", "cards"), ("nothing to do", "cards"), ("one junction twice", "pairs"), ("exit number", "roundabouts"), ("no exit number", "roundabouts"),
                     ("mini-roundabout", "minis"), ("road name", "named"), ("exit to nowhere", "exits"), ("slip road", "slips"), ("lit lane", "lane pictures"), ("lanes not shown", "lanes that matter"), ("lanes not from paint near", "lane pictures")):
        k = len({x.split(" ", 2)[1] for x in bad[kind]})
        print(f"  {kind:26} {len(bad[kind]):4} at {k:4} places, of {n[of]:5} {of} ({100 * len(bad[kind]) / max(1, n[of]):.2f}%)")
    if n["Valhalla exits"]:
        print(f"  Valhalla's exit numbers as counted on the map: {n['Valhalla exits right']} of {n['Valhalla exits']} ({100 * n['Valhalla exits right'] / n['Valhalla exits']:.1f}%)")
    seen = set()
    for x in bad[show] if show else ():
        if (at := x.split(" ", 2)[1]) not in seen and len(seen) < most:
            seen.add(at)
            print("   ", x)


nodes_of, map_of = {}, []


def plants():
    """One kind of mistake each: what it is called, which check must notice, and how to make it (False: not possible on this card)."""
    def swap(s, j):
        if KINDS[s["type"]] not in ("left", "right"):
            return False
        s["text"] = re.sub(r"\b(left|right)\b", lambda m: "right" if m[1] == "left" else "left", s["text"], count=1)

    def drop(s, j):
        if KINDS[s["type"]] not in ("left", "right") or not 60 < abs(j.bend(s["at"], s["leave"])) < 120:
            return False
        N = nodes_of[j.id]
        i = s["point"]
        if not [a for a in map_of[0].arms(N[i], N[i - 1], N[i + 1]) if a[1]["highway"] != "service" and not a[3]]:
            return False  # no choice there
        j.steps.remove(s)

    def extra(s, j):
        t = copy.deepcopy(s)
        t.update(type=1, text="Continue")
        j.steps.insert(j.steps.index(s), t)

    def twice(s, j):
        j.steps.insert(j.steps.index(s), copy.deepcopy(s))

    def exit_(s, j):
        if KINDS[s["type"]] != "roundabout" or not s["exit"]:
            return False
        s["exit"] += 2

    def mini(s, j):
        if KINDS[s["type"]] != "mini":
            return False
        s["type"] = 4

    def name(s, j):
        if " onto " not in s["text"]:
            return False
        s["text"] = s["text"].split(" onto ")[0] + " onto Nowhere Street"

    def slip(s, j):
        if KINDS[s["type"]] != "exit_left":
            return False
        s["text"] = s["text"].replace("Take the exit", "Take the exit on the right")

    def lit(s, j):
        if KINDS[s["type"]] not in ("left", "right") or not s["lanes"]:
            return False
        s["lanes"] = [x.rstrip("*") if x.endswith("*") else x + "**" for x in s["lanes"]]

    def dark(s, j):
        if KINDS[s["type"]] not in ("left", "right") or not s["lanes"]:
            return False
        c = Check(map_of[0], None)
        painted = c.paint(j, nodes_of[j.id], s["point"])
        if not painted or len({c.leads(x, s["turn"], KINDS[s["type"]], s) for x in painted[0]}) < 2:
            return False  # no paint near it, or every lane leads there
        s["lanes"] = []

    def made(s, j):
        paint = Check(map_of[0], None).paint(j, nodes_of[j.id], s["point"]) if s["lanes"] else None
        if not paint or len(paint[0]) != len(s["lanes"]):
            return False  # with no paint near it is on the list already
        s["lanes"] = s["lanes"] + ["through"]

    return [("left for right", "left and right", swap), ("a turn left out", "missed turn", drop), ("a needless Continue", "nothing to do", extra), ("a card twice", "one junction twice", twice),
            ("exit two too many", "exit number", exit_), ("mini-roundabout not named", "mini-roundabout", mini), ("a wrong road name", "road name", name), ("exit on the wrong side", "slip road", slip),
            ("the wrong lanes lit", "lit lane", lit), ("lanes left out", "lanes not shown", dark), ("a lane made up", "lanes not from paint near", made)]


def main():
    pbf, dump, nodes_file = sys.argv[1:4]
    opt = lambda k, d=None: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
    nodes = {}
    for line in open(nodes_file):
        f = line.rstrip("\n").split("\t")
        if f[1] == "1":
            nodes[f[0]] = list(map(int, f[6].split(",")))
    m = Map(pbf, nodes, dump + ".map.pickle")
    nodes_of.update(nodes)
    map_of.append(m)
    journeys = [audit.Journey(x) for x in open(dump)]
    size = int(opt("--size", len(journeys)))
    if size < len(journeys):
        journeys = [journeys[k * len(journeys) // size] for k in range(size)]
    ref = None
    if opt("--ref"):
        ref = collections.defaultdict(list)
        for line in open(opt("--ref")):
            if not line.startswith("#"):
                j, kind, lat, lon, x = line.rstrip("\n").split("\t")
                ref[j, kind].append(((float(lat), float(lon)), x))

    def run(js):
        c = Check(m, ref)
        for j in js:
            if len(nodes.get(j.id, ())) == len(j.points):
                c.n["journeys"] += 1
                c.journey(j, nodes[j.id])
        return c

    good = run(journeys)
    report(good, opt("--list"))
    for kind in sorted(good.bad):
        print(f"METRIC cards.{re.sub('[^a-z]+', '_', kind.lower()).strip('_')} {len(good.bad[kind])}")
    if "--plant" in sys.argv:
        print("\nMistakes put in on purpose:")
        blind = 0
        for what, check, make in plants():
            some = journeys[:40]
            js, put = copy.deepcopy(some), 0
            for j in js:
                for s in list(j.steps[1:-1]):
                    if put < 40 and make(s, j) is not False:
                        put += 1
                        break
            more = len(run(js).bad[check]) - len(run(some).bad[check])
            blind += put == 0 or more < 0.7 * put
            print(f"  {what:28} {put:3} put in, {more:3} more found by '{check}'" + ("" if put and more >= 0.7 * put else "   BLIND"))
        print("FAIL" if blind else "PASS")
        return bool(blind)


if __name__ == "__main__":
    sys.exit(main())
