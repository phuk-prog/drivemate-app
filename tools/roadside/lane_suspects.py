#!/usr/bin/env python3
"""Lane arrows on the map that look wrong or are missing, most important first, for a person to check.

lane_suspects.py ROADS.osm.pbf OUT.tsv [--seen FILE]... [--unchecked FILE] [--holdout OUT2.tsv] [--summary OUT.md]
lane_suspects.py --selftest

Nothing here reaches a driver: the list is only read by tools/roadside/lane_review.py, where a person says what is painted.
--seen: files of what a person has looked at (uk-lanes-reviewed.tsv, lanes-rejected.tsv). Those are left out while the map
says what it said then. --unchecked: lanes a computer read from photos and the app has already; a person should look at them
first. --holdout: 200 approaches picked by chance, half at roundabouts, to mark the map with.
Needs pyosmium and numpy.
"""
import argparse
import hashlib
import math
import re
import sys
from array import array
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from lanes import cars_only  # noqa: E402

COLUMNS = ["id", "score", "kinds", "way", "side", "first", "last", "lat", "lon", "road", "class", "lanes", "map_arrows",
           "detail", "guess", "guess_by", "map_date"]
KINDS = {  # and how much each adds to the score: a wrong arrow is worse than none
    "arrows no exit matches": 30,
    "count does not match arrows": 25,
    "arrows stop before the junction": 20,
    "arrows change with no junction": 15,
    "lane count changes for a few yards": 15,
    "important junction with none": 0,
}
RANK = {"motorway": 6, "trunk": 5, "primary": 4, "secondary": 3, "tertiary": 2}
MINOR = {"unclassified", "residential", "living_street", "service"}
KEEP = re.compile(r"^(highway|name|ref|oneway|junction|service|access|motor_vehicle|lanes(:.*)?|turn:lanes(:.*)?|(motorcar|motor_vehicle|vehicle|access|bus|psv|bicycle):lanes(:.*)?)$")
POINTS = {"sharp_left": (-180, -45), "left": (-165, -20), "slight_left": (-115, -4), "through": (-65, 65),
          "slight_right": (4, 115), "right": (20, 165), "sharp_right": (45, 180)}
BLIP_M = 120.0
LOOKS_BACK_M = 100.0   # the app reads arrows painted up to this far before a junction


def rank(kind):
    return RANK.get(kind.removesuffix("_link"), 1)


def turn(a, b):
    return (b - a + 180.0) % 360.0 - 180.0


class Way:
    __slots__ = ("id", "tags", "nodes", "lat", "lon")

    def __init__(self, i, tags, nodes, lat, lon):
        self.id, self.tags, self.nodes, self.lat, self.lon = i, tags, array("q", nodes), array("d", lat), array("d", lon)

    @property
    def kind(self):
        return self.tags["highway"]

    def ring(self):
        return self.tags.get("junction") in ("roundabout", "circular")

    def one_way(self):
        t = self.tags
        return t.get("oneway") in ("yes", "1", "true") or self.ring() or (self.kind in ("motorway", "motorway_link") and t.get("oneway") != "no")

    def step(self, a, b):
        ky = 111195.0
        return (self.lon[b] - self.lon[a]) * ky * math.cos(math.radians(self.lat[a])), (self.lat[b] - self.lat[a]) * ky

    def length(self):
        return sum(math.hypot(*self.step(k, k + 1)) for k in range(len(self.nodes) - 1))

    def heading(self, k, ahead, over=20.0):
        """Leaving point k along the way (ahead) or against it, over the first 20 m."""
        step, j, far = (1 if ahead else -1), k, 0.0
        while 0 <= j + step < len(self.nodes) and far < over:
            far += math.hypot(*self.step(j, j + step))
            j += step
        x, y = self.step(k, j)
        return math.degrees(math.atan2(x, y)) % 360.0


def sides(w):
    """The directions of a road that can have arrows: (side, end index)."""
    if w.one_way():
        return [("one", len(w.nodes) - 1)]
    return [("forward", len(w.nodes) - 1), ("backward", 0)]


def arrows_of(w, side):
    """(as painted on the map, as the app sees them: for a car), "" when none."""
    t = w.tags
    if side == "one":
        s = "" if t.get("turn:lanes") or not t.get("turn:lanes:forward") else ":forward"
        raw = t.get("turn:lanes" + s, "")
        cars = cars_only(t, s)
        return raw, raw if cars is None else cars
    if "turn:lanes:forward" not in t and "turn:lanes:backward" not in t:
        return "", ""
    return t.get("turn:lanes:" + side, ""), cars_only(t, ":" + side) or ""


def number(v):
    return int(v) if v and v.isdigit() else 0


def count_of(w, side):
    """How many lanes the map says there are on this side, 0 when it does not say."""
    t = w.tags
    if side == "one":
        return number(t.get("lanes"))
    n = number(t.get("lanes:" + side))
    if n:
        return n
    both, other = number(t.get("lanes")), number(t.get("lanes:" + ("backward" if side == "forward" else "forward")))
    if both and other and not t.get("lanes:both_ways"):
        return max(0, both - other)
    return 1 if both == 2 and not t.get("lanes:both_ways") else 0


def has_arrow(v):
    return any(a not in ("", "none", "bus") for lane in v.split("|") for a in lane.split(";"))


class Roads:
    def __init__(self):
        self.ways = []
        self.at = defaultdict(list)      # node -> [(way, position)] of the bigger roads
        self.stubs = defaultdict(list)   # node -> [(heading, may leave, is a street)] of small roads
        self.lights, self.minis = set(), set()

    def add(self, w):
        for k, n in enumerate(w.nodes):
            self.at[n].append((w, k))
        self.ways.append(w)

    def out(self, node, back=None):
        """The ways out of a node for a driver: (heading, way or None, position, ahead, is a street). `back`: (way, ahead) come by."""
        found = []
        for w, k in self.at.get(node, ()):
            against = w.tags.get("oneway") == "-1"
            if k + 1 < len(w.nodes) and not against and back != (w, False, k):
                found.append((w.heading(k, True), w, k, True, True))
            if k > 0 and (against or not w.one_way()) and back != (w, True, k):
                found.append((w.heading(k, False), w, k, False, True))
        found += [(h, None, 0, True, street) for h, leaves, street in self.stubs.get(node, ()) if leaves]
        return found

    def ahead(self, w, end, most=300.0):
        """From the end of a road to the first junction: (metres, node, ways out, way come by), or None if there is none near."""
        ahead, k, far = end > 0, end, 0.0
        for _ in range(60):
            out = self.out(w.nodes[k], (w, ahead, k))
            streets = [o for o in out if o[4]]
            onto_ring = not w.ring() and any(o[1] is not None and o[1].ring() for o in streets)
            if len(streets) > 1 or onto_ring or (w.nodes[k] in self.lights and streets):
                return far, w.nodes[k], out, (w, ahead, k)
            nxt = next((o for o in streets if o[1] is not None), None)
            if nxt is None:
                return None
            _, w, k, ahead, _ = nxt
            step = 1 if ahead else -1
            while True:   # to the next node where another road meets this one, or its end
                far += math.hypot(*w.step(k, k + step))
                k += step
                if not 0 < k < len(w.nodes) - 1 or w.nodes[k] in self.lights or len(self.at.get(w.nodes[k], ())) > 1 or w.nodes[k] in self.stubs:
                    break
            if far > most:
                return None
        return None

    def ways_through(self, w, end, node_far):
        """(headings, sides) of every road a driver can be on within `node_far` metres of the end of w. None when a roundabout is
        there. sides: where slip roads leave, "left" or "right": they can start in line with the road."""
        found, off, seen, todo = [], set(), set(), [(w.nodes[end], 0.0, (w, end > 0, end))]
        while todo:
            node, far, back = todo.pop()
            if node in self.minis:
                return None
            out = self.out(node, back)
            slips = [o[0] for o in out if o[1] is not None and o[1].kind.endswith("_link")]
            off |= {"left" if turn(o[0], s) < 0 else "right" for s in slips for o in out if o[0] != s and abs(turn(o[0], s)) < 90}
            for h, x, k, ahead, _ in out:
                found.append(h)
                if x is None or (x, k, ahead) in seen:
                    continue
                if x.ring():
                    return None
                seen.add((x, k, ahead))
                step, gone = (1 if ahead else -1), far
                while 0 <= k + step < len(x.nodes) and gone <= node_far:
                    gone += math.hypot(*x.step(k, k + step))
                    k += step
                    if gone <= node_far:
                        if 0 < k < len(x.nodes) - 1:
                            found.append(x.heading(k, ahead))
                        if len(self.at.get(x.nodes[k], ())) > 1 or x.nodes[k] in self.stubs:
                            todo.append((x.nodes[k], gone, (x, ahead, k)))
                            break
        return found, off


def looked_ahead(roads, w, end):
    """What a road leads to: (what kind of junction or "", metres to it)."""
    got = roads.ahead(w, end)
    if got is None:
        return "", 0.0
    far, node, out, (last, ahead, k) = got
    streets = [o for o in out if o[4]]
    if any(o[1] is not None and o[1].ring() for o in streets) and not last.ring():
        return "roundabout", far
    if node in roads.minis:
        return "roundabout", far
    if node in roads.lights:
        return "lights", far
    bigger = [o[1] for o in streets if o[1] is not None]
    if rank(w.kind) >= 5 and len(bigger) > 1 and any(b.kind.endswith("_link") for b in bigger):
        # A slip road that opens beside the lanes takes none of them. Only where the road ahead has fewer lanes is there a choice.
        on = max((number(b.tags.get("lanes")) for b in bigger if b.kind == last.kind), default=0)
        return ("divide", far) if on and number(last.tags.get("lanes")) > on else ("", far)
    if sum(rank(b.kind) >= 3 for b in bigger) > 1:
        return "junction", far
    return "", far


def find(roads):
    """{(way id, side): row}"""
    rows, total = {}, Counter()

    def report(what, w, side, detail, guess="", lead="", more=0):
        row = rows.setdefault((w.id, side), {"way": w, "side": side, "kinds": [], "detail": [], "guess": "", "extra": 0})
        row["kinds"].append(what)
        row["detail"].append(detail)
        row["guess"] = row["guess"] or guess
        row["extra"] = max(row["extra"], more + (8 if lead in ("roundabout", "lights", "divide") else 0))

    for w in roads.ways:
        if w.tags.get("oneway") == "-1":   # drawn against its traffic: lanes.py leaves these out too
            continue
        if w.ring():
            total["roundabout pieces"] += 1
            total["roundabout pieces with arrows"] += bool(w.tags.get("turn:lanes"))
            if number(w.tags.get("lanes")) > 1:
                total["roundabout pieces of two lanes or more"] += 1
                total["roundabout pieces of two lanes or more with arrows"] += bool(w.tags.get("turn:lanes"))
        for side, end in sides(w):
            raw, cars = arrows_of(w, side)
            count = count_of(w, side)
            lanes = cars.split("|") if cars else []
            painted = has_arrow(cars)
            total["sides with arrows"] += painted
            if raw and count and lanes and len(lanes) != count and len(raw.split("|")) != count:
                report("count does not match arrows", w, side, f"{count} lanes, arrows for {len(lanes)}")
            elif raw and side != "one" and not count and number(w.tags.get("lanes")) and len(lanes) >= number(w.tags.get("lanes")) and not w.tags.get("lanes:both_ways"):
                report("count does not match arrows", w, side, f"{w.tags['lanes']} lanes both ways together, arrows for {len(lanes)} on this side")
            if painted and not w.ring():
                near = roads.ahead(w, end)
                ways = roads.ways_through(w, end, near[0] + LOOKS_BACK_M) if near else None
                if ways:
                    came = (w.heading(end, end == 0) + 180.0) % 360.0
                    rel = [turn(came, h) for h in ways[0]]
                    lost = [a for a in dict.fromkeys(a for lane in lanes for a in lane.split(";")) if a in POINTS and
                            not any(side_of in a for side_of in ways[1]) and not any(POINTS[a][0] <= r <= POINTS[a][1] for r in rel)]
                    if lost:
                        report("arrows no exit matches", w, side, f"no way out for {', '.join(lost)}")
            # The next piece of the same road, where nothing else meets.
            out = roads.out(w.nodes[end], (w, end > 0, end))
            if painted and len(out) == 1 and out[0][1] is not None and not w.ring() and not out[0][1].ring():
                _, x, k, ahead, _ = out[0]
                xside = "one" if x.one_way() else "forward" if ahead else "backward"
                xraw, xcars = arrows_of(x, xside)
                xend = len(x.nodes) - 1 if ahead else 0
                if k in (0, len(x.nodes) - 1) and (x.one_way() == w.one_way()):
                    lead, far = looked_ahead(roads, x, xend)
                    if not xraw and lead and x.length() + far > LOOKS_BACK_M and count_of(x, xside) in (0, len(lanes)):
                        report("arrows stop before the junction", x, xside, f"way {w.id} before it has {cars}; none for the last {x.length() + far:.0f} m", cars, lead)
                    xl = xcars.split("|") if xcars else []
                    if len(xl) == len(lanes) and has_arrow(xcars):
                        odd = [i + 1 for i, (a, b) in enumerate(zip(lanes, xl))
                               if a not in ("", "none") and b not in ("", "none") and not set(a.split(";")) & set(b.split(";"))]
                        if odd:
                            report("arrows change with no junction", x, xside, f"way {w.id} just before says {cars}; lane {', '.join(map(str, odd))} differs", "", lead)
            # A short piece whose neighbours agree with each other and not with it.
            if count and w.length() <= BLIP_M and not w.ring():
                start = 0 if end else len(w.nodes) - 1
                def beside(k):
                    same = [x for x, p in roads.at[w.nodes[k]] if x is not w and p in (0, len(x.nodes) - 1) and x.one_way() == w.one_way()
                            and (x.tags.get("ref"), x.tags.get("name"), x.kind) == (w.tags.get("ref"), w.tags.get("name"), w.kind)]
                    return same[0] if len(same) == 1 and len(roads.at[w.nodes[k]]) == 2 and w.nodes[k] not in roads.stubs else None
                a, b = beside(start), beside(end)
                if a and b and a is not b and end:   # two-way roads once, not once a side
                    la, lb, own = (number(v.tags.get("lanes")) for v in (a, b, w))
                    if la and la == lb and own and own != la and max(la, own) > 2 and not (painted or raw):
                        report("lane count changes for a few yards", w, side, f"{own} lanes for {w.length():.0f} m between two pieces of {la}")
            # Two lanes or more up to a junction that matters, and no arrows in the last 100 m.
            if count >= 2 and not raw and not w.ring() and rank(w.kind) >= 2:
                if k_joins(roads, w, end):
                    continue
                lead, far = looked_ahead(roads, w, end)
                if lead and far <= 30.0 and (lead != "junction" or rank(w.kind) >= 3):
                    total["approaches of two lanes or more"] += 1
                    if (w.id, side) in rows and "arrows stop before the junction" in rows[(w.id, side)]["kinds"]:
                        continue
                    if w.length() < LOOKS_BACK_M and before_has(roads, w, end):
                        continue
                    report("important junction with none", w, side, f"{count} lanes to {'a road that divides' if lead == 'divide' else 'lights' if lead == 'lights' else 'a ' + lead}, no arrows on the map", "", lead, 1)
                    total["none before: " + lead] += 1
            elif count >= 2 and raw and not w.ring() and rank(w.kind) >= 2 and not k_joins(roads, w, end):
                lead, far = looked_ahead(roads, w, end)
                if lead and far <= 30.0 and (lead != "junction" or rank(w.kind) >= 3):
                    total["approaches of two lanes or more"] += 1
                    total["with arrows"] += 1
    return rows, total


def k_joins(roads, w, end):
    """The end of w is where a loop or a link comes in, not where a driver chooses."""
    return w.nodes[0] == w.nodes[-1] or not [o for o in roads.out(w.nodes[end], (w, end > 0, end)) if o[4]]


def before_has(roads, w, end):
    """Arrows on the piece before a short last piece: the app reads those."""
    start = 0 if end else len(w.nodes) - 1
    for x, k in roads.at[w.nodes[start]]:
        if x is not w and k in (0, len(x.nodes) - 1):
            xside = "one" if x.one_way() else "forward" if k else "backward"
            if (k or not x.one_way()) and has_arrow(arrows_of(x, xside)[1]):
                return True
    return False


def read(pbf):
    import numpy as np
    import osmium
    roads, minor, mine = Roads(), [], set()
    for w in osmium.FileProcessor(pbf).with_locations().with_filter(osmium.filter.KeyFilter("highway")).with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)):
        kind = w.tags["highway"]
        big = rank(kind) > 1 or any(k in w.tags for k in ("turn:lanes", "turn:lanes:forward", "turn:lanes:backward"))
        if not big and kind not in MINOR or w.tags.get("area") == "yes":
            continue
        points = [(n.ref, n.lat, n.lon) for n in w.nodes if n.location.valid()]
        if len(points) < 2:
            continue
        if big:
            roads.ways.append(Way(w.id, {t.k: t.v for t in w.tags if KEEP.match(t.k)}, *zip(*points)))
        else:
            # A private road or a car park can have an arrow of its own, but does not make a junction.
            shut = w.tags.get("access") in ("no", "private") or w.tags.get("motor_vehicle") in ("no", "private")
            minor.append(Way(w.id, {"highway": "service" if shut else kind, "oneway": w.tags.get("oneway", "")}, *zip(*points)))
    # Only the nodes where roads meet are kept in the index, and the small roads only where they meet a bigger one.
    all_nodes = np.concatenate([np.frombuffer(w.nodes, dtype=np.int64) for w in roads.ways])
    ids, times = np.unique(all_nodes, return_counts=True)
    small = np.concatenate([np.frombuffer(w.nodes, dtype=np.int64) for w in minor])
    meets = set(np.intersect1d(ids, small).tolist())
    mine = set(ids[times > 1].tolist()) | meets
    for w in roads.ways:
        for k, n in enumerate(w.nodes):
            if n in mine or k in (0, len(w.nodes) - 1):
                roads.at[n].append((w, k))
    for w in minor:
        for k, n in enumerate(w.nodes):
            if n in meets:
                street = w.kind != "service"
                one = w.one_way()
                if k + 1 < len(w.nodes):
                    roads.stubs[n].append((w.heading(k, True), w.tags["oneway"] != "-1", street))
                if k > 0:
                    roads.stubs[n].append((w.heading(k, False), not one, street))
    del minor
    for n in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(osmium.filter.TagFilter(("highway", "traffic_signals"), ("highway", "mini_roundabout"))):
        (roads.lights if n.tags["highway"] == "traffic_signals" else roads.minis).add(n.id)
    roads.at = defaultdict(list, roads.at)
    with osmium.io.Reader(pbf) as r:
        day = r.header().get("osmosis_replication_timestamp")[:10]
    return roads, day


def seen_in(paths):
    """{(way, side): what the map said} of everything a person has looked at."""
    out = {}
    for path in paths:
        for line in Path(path).read_text().splitlines():
            f = line.split("\t")
            if len(f) >= 7 and f[0] in ("A", "R") and f[4] != "count":
                out[(int(f[1]), f[4])] = f[5]
    return out


def as_row(w, side, day, score=0, kinds="", detail="", guess=""):
    end = dict(sides(w))[side]
    return {"id": f"{w.id}:{side}", "score": score, "kinds": kinds, "way": w.id, "side": side, "first": w.nodes[0], "last": w.nodes[-1],
            "lat": round(w.lat[end], 6), "lon": round(w.lon[end], 6), "road": w.tags.get("ref") or w.tags.get("name") or "", "class": w.kind,
            "lanes": count_of(w, side) or "", "map_arrows": arrows_of(w, side)[1] or "-", "detail": detail,
            "guess": guess, "guess_by": "rule: the same as the piece before" if guess else "", "map_date": day}


def ranked(found, day, seen=()):
    out = []
    for (way, side), r in found.items():
        w = r["way"]
        row = as_row(w, side, day, 0, "; ".join(r["kinds"]), "; ".join(r["detail"]), r["guess"])
        if dict(seen).get((way, side)) == row["map_arrows"]:
            continue
        row["score"] = rank(w.kind) * 10 + min(5, count_of(w, side)) * 3 + r["extra"] + max(KINDS[k] for k in r["kinds"])
        out.append(row)
    return sorted(out, key=lambda r: (-r["score"], r["way"], r["side"]))


def in_the_app(path, roads, day, seen=()):
    """The lanes in uk-lanes-checked.tsv: read from photos by a computer, never looked at by a person."""
    by_id, note, out, wanted = {}, "", [], []
    for line in Path(path).read_text().splitlines():
        f = line.split("\t")
        if line.startswith("#"):
            note = line[1:].strip()
        elif f[0] == "O":
            wanted.append((int(f[1]), "one", f[2], note))
        elif f[0] == "L":
            wanted += [(int(f[1]), side, v, note) for side, v in (("forward", f[4]), ("backward", f[5])) if v != "-"]
        elif f[0] == "N":
            wanted.append((int(f[1]), "one", "", f"{note} In the app: {f[4]} lanes, where the map says {f[3]}."))
    ids = {w[0] for w in wanted}
    by_id = {w.id: w for w in roads.ways if w.id in ids}
    for way, side, arrows, note in wanted:
        w = by_id.get(way)
        if w is None or side not in dict(sides(w)):
            continue
        row = as_row(w, side, day, 200, "in the app, read by a computer", note, arrows)
        row["guess_by"] = "a computer, from the photos named above"
        if dict(seen).get((way, side)) != row["map_arrows"]:
            out.append(row)
    return out


def holdout(roads, day, each=100):
    """Approaches of two lanes or more picked by chance (a hash, so the same ones each week), half at roundabouts."""
    pools = {"roundabout": [], "other": []}
    for w in roads.ways:
        if w.ring() or rank(w.kind) < 2 or w.nodes[0] == w.nodes[-1]:
            continue
        for side, end in sides(w):
            if count_of(w, side) >= 2 or has_arrow(arrows_of(w, side)[1]):
                pools["other"].append((hashlib.sha256(f"{w.id}:{side}".encode()).hexdigest(), w, side, end))
    out, want = [], {"roundabout": each, "other": each}
    for _, w, side, end in sorted(pools["other"], key=lambda p: p[0]):
        if not any(want.values()):
            break
        lead, far = looked_ahead(roads, w, end)
        kind = "roundabout" if lead == "roundabout" else "other" if lead else None
        if kind and far <= 30.0 and want[kind]:
            want[kind] -= 1
            out.append(as_row(w, side, day, 0, "hold-out: " + lead, "picked by chance, to mark the map with"))
    return out


def write(path, rows):
    with open(path, "w") as f:
        f.write("# NOT CHECKED. Lane arrows for a person to look at (tools/roadside/lane_review.py). (c) OpenStreetMap contributors, ODbL 1.0.\n")
        f.write("\t".join(COLUMNS) + "\n")
        for r in rows:
            f.write("\t".join(re.sub(r"\s", " ", str(r[c])) for c in COLUMNS) + "\n")


def summary(rows, total):
    kinds = Counter(k for r in rows for k in r["kinds"].split("; "))
    say = ["\n## Lane arrows to check\n", "Found by rules. **Nothing here is used until a person has looked at it.** Open `lane-review.html` in the newest `routing-` release.\n",
           "| Kind | How many |", "|---|---|"]
    say += [f"| {k} | {kinds[k]} |" for k in KINDS]
    rings, two = total["roundabout pieces"], total["roundabout pieces of two lanes or more"]
    say += ["", f"{len(rows)} roads in all. Roundabout pieces with arrows: {total['roundabout pieces with arrows']} of {rings} ({100 * total['roundabout pieces with arrows'] / max(1, rings):.1f}%); "
            f"of those with two lanes or more, {total['roundabout pieces of two lanes or more with arrows']} of {two}. "
            f"Junction approaches of two lanes or more with arrows: {total['with arrows']} of {total['approaches of two lanes or more']}."]
    if kinds["in the app, read by a computer"]:
        say.append(f"\n**{kinds['in the app, read by a computer']} are in the app already**, read from photos by a computer and never looked at by a person. They come first.")
    return "\n".join(say) + "\n"


def selftest():
    def road(i, tags, *points):
        """Points as (node, metres east, metres north)."""
        return Way(i, tags, *zip(*((n, 52.0 + y / 111195.0, -1.0 + x / (111195.0 * math.cos(math.radians(52.0)))) for n, x, y in points)))

    def kinds(*ways, lights=()):
        r = Roads()
        for w in ways:
            r.add(w)
        r.lights.update(lights)
        found, _ = find(r)
        return {k: v["kinds"] for k, v in found.items()}
    one = {"highway": "primary", "ref": "A1", "oneway": "yes"}
    two = {"highway": "primary", "ref": "A2"}
    cross = [road(8, two, (3, 0, 0), (30, 200, 0)), road(9, one, (3, 0, 0), (31, 0, 200))]   # right, and ahead
    up = lambda **t: road(1, {**one, **{k.replace("_", ":"): v for k, v in t.items()}}, (1, 0, -200), (3, 0, 0))
    assert kinds(up(lanes="2", turn_lanes="through|through;right"), *cross) == {}
    assert kinds(up(lanes="3", turn_lanes="through|right"), *cross) == {(1, "one"): ["count does not match arrows"]}
    assert kinds(up(lanes="2", turn_lanes="left|through;right"), *cross) == {(1, "one"): ["arrows no exit matches"]}
    assert kinds(up(lanes="2"), *cross) == {(1, "one"): ["important junction with none"]}
    # A cycle lane is painted but is no lane of the road's count.
    assert kinds(road(1, {**one, "lanes": "2", "turn:lanes": "through|through|right", "bicycle:lanes": "designated||", "vehicle:lanes": "no||"}, (1, 0, -200), (3, 0, 0)), *cross) == {}
    a = road(1, {**one, "lanes": "2", "turn:lanes": "through|right"}, (1, 0, -400), (2, 0, -150))
    b = lambda **t: road(2, {**one, "lanes": "2", **{k.replace("_", ":"): v for k, v in t.items()}}, (2, 0, -150), (3, 0, 0))
    assert kinds(a, b(), *cross) == {(2, "one"): ["arrows stop before the junction"]}
    assert kinds(a, b(turn_lanes="right|through"), *cross) == {(2, "one"): ["arrows change with no junction"]}
    assert kinds(a, b(turn_lanes="through|through;right"), *cross) == {}
    # A slip road that starts in line with the road is still the way out on its side; a roundabout is a junction.
    fast = {"highway": "motorway", "ref": "M1"}
    assert kinds(road(1, {**fast, "lanes": "4", "turn:lanes": "slight_left|through|through|through"}, (1, 0, -500), (3, 0, 0)),
                 road(2, {**fast, "lanes": "3"}, (3, 0, 0), (4, 0, 500)), road(3, {"highway": "motorway_link"}, (3, 0, 0), (5, -1, 100))) == {}
    ring = road(5, {"highway": "primary", "junction": "roundabout"}, (3, 0, 0), (6, 20, 20), (7, 0, 40), (8, -20, 20), (3, 0, 0))
    assert kinds(up(lanes="2"), ring) == {(1, "one"): ["important junction with none"]}
    assert kinds(up(lanes="2", turn_lanes="left|right"), ring) == {}
    blip = [road(1, {**one, "lanes": "3"}, (1, 0, 0), (2, 0, 300)), road(2, {**one, "lanes": "2"}, (2, 0, 300), (3, 0, 340)), road(3, {**one, "lanes": "3"}, (3, 0, 340), (4, 0, 900))]
    assert kinds(*blip) == {(2, "one"): ["lane count changes for a few yards"]}
    # Two-way: more arrows on one side than leaves a lane for the other.
    assert kinds(road(1, {**two, "lanes": "2", "turn:lanes:forward": "through|right"}, (1, 0, -200), (3, 0, 0)), *cross) == {(1, "forward"): ["count does not match arrows"]}
    r = Roads()
    for w in (up(lanes="2"), *cross):
        r.add(w)
    found, _ = find(r)
    assert len(ranked(found, "2026-12-24")) == 1
    assert not ranked(found, "2026-12-24", {(1, "one"): "-"}), "already looked at"
    assert ranked(found, "2026-12-24", {(1, "one"): "through|right"}), "the map has changed since"
    print("lane_suspects: rules hold")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("pbf", nargs="?")
    p.add_argument("out", nargs="?")
    p.add_argument("--seen", action="append", default=[])
    p.add_argument("--unchecked")
    p.add_argument("--holdout")
    p.add_argument("--summary")
    p.add_argument("--selftest", action="store_true")
    a = p.parse_args()
    if a.selftest:
        return selftest()
    roads, day = read(a.pbf)
    found, total = find(roads)
    seen = seen_in(a.seen)
    rows = ranked(found, day, seen)
    if a.unchecked:
        first = in_the_app(a.unchecked, roads, day, seen)
        rows = first + [r for r in rows if r["id"] not in {f["id"] for f in first}]
    write(a.out, rows)
    if a.holdout:
        write(a.holdout, holdout(roads, day))
    say = summary(rows, total)
    if a.summary:
        with open(a.summary, "a") as f:
            f.write(say)
    print(say)
    print(dict(total))


if __name__ == "__main__":
    main()
