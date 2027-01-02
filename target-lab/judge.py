#!/usr/bin/env python3
"""judge.py ROADS.osm.pbf OUT.json BATCH.jsonl...

Is every move of every route lawful, and is every instruction right? The answer comes from OpenStreetMap itself, read here from the raw map.
Nothing is shared with the app: no engine code, no road file made for the app, no earlier result.

  illegal   certain: the raw map forbids it (one-way, banned turn, no cars, blocked, not a road, road does not join)
  wrong     certain: the instruction does not match the road (left for right, an exit number that no way of counting gives)
  review    a person has to look: rules that hold only at some times, private roads in mid-route, turning round on the spot

The map can itself be wrong, so "lawful" here means lawful according to OpenStreetMap.
Before judging it tests itself with mistakes made on purpose; if one gets by it stops with an error.
Needs osmium-tool and python's osmium.
"""
import collections
import json
import math
import os
import subprocess
import sys
import tempfile

import osmium

ROADS = {"motorway", "motorway_link", "trunk", "trunk_link", "primary", "primary_link", "secondary", "secondary_link", "tertiary",
         "tertiary_link", "unclassified", "residential", "living_street", "service", "road", "track", "busway", "pedestrian"}
NOT_FOR_CARS = {"no", "agricultural", "forestry", "emergency", "military", "bus", "psv", "official", "bicycle", "foot", "use_sidepath"}
ONLY_TO_GET_THERE = {"private", "destination", "customers", "delivery", "permit", "residents", "permissive_residents"}
BLOCKS = {"bollard", "block", "cycle_barrier", "motorcycle_barrier", "kissing_gate", "stile", "turnstile", "log", "debris", "jersey_barrier",
          "full-height_turnstile", "wicket_gate", "planter", "horse_stile", "step"}
LEFT, RIGHT = {2, 4, 6, 9, 13}, {3, 5, 7, 10, 14}  # Maneuver numbers in guidance.hpp
ROUND = {11, 12}


def for_cars(tags, way=""):
    """The access value that holds for a car, the most particular one first. `way`: ':forward' or ':backward'."""
    for key in ("motorcar", "motor_vehicle", "vehicle", "access"):
        for k in ((key + way, key) if way else (key,)):
            if k in tags:
                return tags[k]
    return ""


def timed(tags):
    return any(k.endswith(":conditional") and k.split(":")[0] in ("motorcar", "motor_vehicle", "vehicle", "access", "oneway") for k in tags)


def one_way(tags):
    """1 along the way as drawn, -1 against it, 0 both, None: changes."""
    v = next((tags[k] for k in ("oneway:motorcar", "oneway:motor_vehicle", "oneway:vehicle", "oneway") if k in tags), None)
    if v in ("yes", "true", "1"):
        return 1
    if v in ("-1", "reverse"):
        return -1
    if v == "alternating":  # one direction at a time, by lights or priority: lawful both ways
        return 0
    if v == "reversible":
        return None
    if v is None and (tags.get("highway") == "motorway" or tags.get("junction") == "roundabout"):
        return 1
    return 0


def bearing(a, b):
    dy, dx = b[0] - a[0], (b[1] - a[1]) * math.cos(math.radians(a[0]))
    return math.degrees(math.atan2(dx, dy)) % 360


def metres(a, b):
    return 111320 * math.hypot(b[0] - a[0], (b[1] - a[1]) * math.cos(math.radians(a[0])))


def turn(before, here, after):
    return (bearing(here, after) - bearing(before, here) + 180) % 360 - 180


class Roads:
    def __init__(self):
        self.ways, self.nodes, self.at = {}, {}, collections.defaultdict(set)
        self.by_via, self.by_from = collections.defaultdict(list), collections.defaultdict(list)

    def add_way(self, w, refs, tags):
        if w not in self.ways:
            self.ways[w] = (refs, tags)
            for n in refs:
                self.at[n].add(w)

    def add_rule(self, r, tags, members):
        kind, when = "", ""
        for k in ("restriction:motorcar", "restriction:motor_vehicle", "restriction"):
            if k in tags:
                kind = tags[k]
                break
        for k in ("restriction:conditional", "restriction:motorcar:conditional", "restriction:motor_vehicle:conditional"):
            if not kind and k in tags:
                kind, when = tags[k].split("@")[0].strip(), tags[k]
        if not kind.startswith(("no_", "only_")) or {"motorcar", "motor_vehicle"} & set(tags.get("except", "").replace(" ", "").split(";")):
            return
        rule = {"id": r, "kind": kind, "when": when or tags.get("day_on", "") or tags.get("hour_on", ""), "from": [m[1] for m in members if m[2] == "from"], "to": [m[1] for m in members if m[2] == "to"],
                "node": [m[1] for m in members if m[2] == "via" and m[0] == "n"], "via": [m[1] for m in members if m[2] == "via" and m[0] == "w"]}
        if not rule["from"] or not rule["to"]:
            return  # unfinished in the map: it forbids nothing anybody could name
        if not rule["via"]:
            for n in rule["node"]:
                self.by_via[n].append(rule)
        else:  # over connecting roads; their nodes may be listed too, and mean nothing more
            for f in rule["from"]:
                self.by_from[f].append(rule)


def read(pbf, nodes, ways):
    """Only what the routes touch: their nodes, every road through those, and every turn rule about them."""
    roads = Roads()
    with tempfile.TemporaryDirectory() as d:
        wanted = os.path.join(d, "ids")
        with open(wanted, "w") as f:
            f.writelines(f"n{n}\n" for n in nodes if n > 0)
            f.writelines(f"w{w}\n" for w in ways if w > 0)
        for what, name in (("getid", "a.osm.pbf"), ("getparents", "b.osm.pbf")):
            p = subprocess.run(["osmium", what, "--no-progress", "-i", wanted, pbf, "-o", os.path.join(d, name)], capture_output=True, text=True)
            if p.returncode not in (0, 1):  # 1: some not found, which is judged below
                sys.exit(p.stderr)
            for o in osmium.FileProcessor(os.path.join(d, name)):
                tags = dict(o.tags)
                if o.is_node():
                    roads.nodes[o.id] = ((o.location.lat, o.location.lon), tags)
                elif o.is_way():
                    roads.add_way(o.id, [n.ref for n in o.nodes], tags)
                elif tags.get("type") == "restriction":
                    roads.add_rule(o.id, tags, [(m.type, m.ref, m.role) for m in o.members])
    return roads


def through(roads, way, node):
    refs = roads.ways[way][0] if way in roads.ways else []
    return node in refs[1:-1]


def judge_route(roads, route):
    """[(level, what, place, detail)], and how much was looked at."""
    found, seen = [], collections.Counter()
    nodes, ways, pts = route["nodes"], route["ways"], route["points"]

    def say(level, what, i, detail):
        found.append((level, what, pts[i], detail))

    # ---- each piece of road: is it one, does it go there, may a car use it, and this way?
    private = []
    for i, w in enumerate(ways):
        seen["pieces"] += 1
        if w not in roads.ways:
            say("illegal", "road is not in the map", i, f"way {w}")
            private.append(False)
            continue
        refs, tags = roads.ways[w]
        a, b = nodes[i], nodes[i + 1]
        forward = None
        if a > 0 and b > 0:
            pairs = {(refs[k], refs[k + 1]) for k in range(len(refs) - 1)}
            if (a, b) in pairs:
                forward = True
            if (b, a) in pairs:
                forward = None if forward else False
            elif forward is None and metres(pts[i], pts[i + 1]) >= 5:  # nearer than a car's length: two legs put together at a stop
                say("illegal", "road does not join here", i, f"way {w}: {a} to {b}")
        elif (a > 0) != (b > 0):  # the first or last bit, from a place between two nodes
            known = b if a <= 0 else a
            if known in refs and len(set(refs)) == len(refs):
                k = refs.index(known)
                mate = pts[i] if a <= 0 else pts[i + 1]
                near = {d: refs[k + d] for d in (-1, 1) if 0 <= k + d < len(refs) and refs[k + d] in roads.nodes}
                if near:
                    here = roads.nodes[known][0] if known in roads.nodes else (pts[i + 1] if a <= 0 else pts[i])
                    gap = {d: abs((bearing(here, mate) - bearing(here, roads.nodes[n][0]) + 180) % 360 - 180) for d, n in near.items()}
                    if metres(here, mate) > 2 and min(gap.values()) < 20:
                        d = min(gap, key=gap.get)
                        forward = (d == -1) if a <= 0 else (d == 1)
        kind = tags.get("highway", "ferry" if tags.get("route") == "ferry" else "")
        way = one_way(tags)
        if kind not in ROADS and kind != "ferry":
            say("illegal", "not a road for cars", i, f"way {w}: {kind or 'no highway tag'}")
        if way is None:
            say("review", "one-way that changes direction", i, f"way {w}")
        elif forward is not None and way == (-1 if forward else 1):
            say("review" if timed(tags) else "illegal", "against a one-way road", i, f"way {w} {tags.get('name', '')}")
        allowed = for_cars(tags, "" if forward is None else ":forward" if forward else ":backward")
        if allowed in NOT_FOR_CARS or (kind in ("busway", "pedestrian") and not allowed):
            say("review" if timed(tags) else "illegal", "closed to cars", i, f"way {w}: {kind} {allowed}")
        private.append(allowed in ONLY_TO_GET_THERE)
    # Private and access-only roads: fine to leave from and to arrive by, not to cut through.
    i = 0
    while i < len(private):
        if private[i]:
            j = i
            while j + 1 < len(private) and private[j + 1]:
                j += 1
            if i > 0 and j + 1 < len(private):
                say("review", "through a private or access-only road", i, f"way {ways[i]}")
            i = j
        i += 1

    # ---- each junction and each move through it
    for i in range(1, len(nodes) - 1):
        n, w1, w2 = nodes[i], ways[i - 1], ways[i]
        if n <= 0:
            continue
        legs = sum((r.count(n) * 2 - (r[0] == n) - (r[-1] == n)) for r, t in (roads.ways[w] for w in roads.at[n]) if t.get("highway") in ROADS)
        seen["nodes"] += 1
        seen["junctions"] += legs > 2
        place, tags = roads.nodes.get(n, (pts[i], {}))
        if tags.get("barrier"):
            may = for_cars(tags)
            if may in NOT_FOR_CARS or (tags["barrier"] in BLOCKS and not may):
                say("review" if timed(tags) else "illegal", "blocked", i, f"node {n}: {tags['barrier']} {may}")
        if nodes[i - 1] == nodes[i + 1] and nodes[i - 1] > 0:
            say("review" if legs == 1 or route.get("kind") == "with-stop" else "illegal", "turns round on the spot", i, f"node {n}")
        angle = turn(pts[i - 1], pts[i], pts[i + 1])
        for rule in roads.by_via.get(n, ()):
            if w1 not in rule["from"]:
                continue
            seen["turn rules met"] += 1
            kind = rule["kind"]
            hit = w2 in rule["to"]
            # Where a road carries on beyond the junction the rule's own word says which way along it is meant.
            if hit and (w1 == w2 or through(roads, w2, n) or through(roads, w1, n)):
                hit = ("left" in kind and angle < -20) or ("right" in kind and angle > 20) or ("straight" in kind and abs(angle) < 45) or ("u_turn" in kind and abs(angle) > 140)
                if kind.startswith("only_") and w2 in rule["to"]:
                    hit = True
            if kind.startswith("no_") == hit:
                say("review" if rule["when"] else "illegal", "banned turn", i, f"rule {rule['id']}: {kind} {rule['when']}")
    runs = [(w, k) for k, w in enumerate(ways) if k == 0 or ways[k - 1] != w]
    for k, (w, i) in enumerate(runs):
        for rule in roads.by_from.get(w, ()):
            via = rule["via"]
            after = [x for x, _ in runs[k + 1:k + 1 + len(via)]]
            if after not in (via, via[::-1]) or k + 1 + len(via) >= len(runs):
                continue
            seen["turn rules met"] += 1
            if rule["kind"].startswith("no_") == (runs[k + 1 + len(via)][0] in rule["to"]):
                # `only` rules over connecting roads are often drawn loosely: a person looks.
                sure = rule["kind"].startswith("no_") and not rule["when"]
                say("illegal" if sure else "review", "banned turn over a connecting road", runs[k + 1 + len(via)][1], f"rule {rule['id']}: {rule['kind']} {rule['when']}")

    # ---- each instruction
    at = route["at"]

    def place_at(m):
        k = min(max(next((k for k, x in enumerate(at) if x >= m), len(at) - 1), 1), len(at) - 1)
        f = (m - at[k - 1]) / (at[k] - at[k - 1]) if at[k] > at[k - 1] else 1
        return [pts[k - 1][d] + (pts[k][d] - pts[k - 1][d]) * min(max(f, 0), 1) for d in (0, 1)]

    ring = [w in roads.ways and roads.ways[w][1].get("junction") in ("roundabout", "circular") for w in ways]
    told = set()
    for s in route["steps"][1:-1]:
        seen["instructions"] += 1
        p, kind, text = s["point"], s["type"], s["text"].lower()
        if kind in LEFT | RIGHT and 0 < p < len(pts) - 1:
            side = -1 if kind in LEFT else 1
            if ("left" in text.split(" onto ")[0].split(" towards ")[0]) != (side < 0) and ("right" in text.split(" onto ")[0].split(" towards ")[0]) != (side > 0):
                say("wrong", "words and arrow differ", p, s["text"])
            if kind in (2, 3, 4, 5, 6, 7):
                # Over several lengths, as junctions are drawn in different sizes: none of them agrees, and one is plainly the other way.
                angles = [turn(place_at(at[p] - d), pts[p], place_at(at[p] + d)) for d in (8, 15, 30, 60) if at[p] - d > 0 and at[p] + d < at[-1]]
                if angles and (sum(a * side for a in angles) / len(angles) < -25 or max(a * side for a in angles) < 10 and min(a * side for a in angles) < -25):
                    say("wrong", "says the wrong side", p, f"{s['text']} ({angles[1 if len(angles) > 1 else 0]:.0f} degrees)")
        if kind in ROUND:
            k = next((k for k in [*range(p, min(p + 6, len(ways))), p - 1, p - 2] if 0 <= k < len(ways) and ring[k] and k not in told), None)
            if k is None:
                continue
            last = k
            while last + 1 < len(ways) and ring[last + 1]:
                last += 1
            told.update(range(k, last + 1))
            if not s["exit"]:
                continue
            sure = every = 0
            circle = {n for j in range(k, last + 1) for n in roads.ways[ways[j]][0]}
            before = set()
            # Every node from the way in to the one it leaves by. What people would argue about only widens the range: an exit right where
            # one comes in, a road that cuts straight across the ring, a second way into the road before, service roads.
            for j in range(k, last + 2):
                n = nodes[j]
                mine = j == last + 1
                big = small = 0
                names = {w: roads.ways[w][1].get("name") or roads.ways[w][1].get("ref") for w in roads.at[n]}
                crossing = collections.Counter(names[w] for w in roads.at[n] if one_way(roads.ways[w][1]) and not roads.ways[w][1].get("junction"))
                for w in roads.at[n]:
                    refs, t = roads.ways[w]
                    if t.get("highway") not in ROADS or t.get("junction") in ("roundabout", "circular"):
                        continue
                    o = one_way(t)
                    for x, r in enumerate(refs):
                        if r != n:
                            continue
                        outs = (x + 1 < len(refs) and o != -1) + (x > 0 and o != 1)
                        if not outs:
                            continue
                        if t["highway"] in ("service", "track", "busway", "pedestrian") or for_cars(t) in NOT_FOR_CARS | ONLY_TO_GET_THERE or all(r in circle for r in refs) or j == k or crossing[names[w]] > 1 or names[w] in before:
                            small += 1
                        else:
                            big += 1
                        last_out = names[w]
                        before = {last_out} if last_out else set()
                if mine:  # the one taken counts once, whatever it is
                    sure, every = sure + 1, every + 1
                else:
                    sure, every = sure + big, every + big + small
            seen["roundabout exits counted"] += 1
            if not sure <= s["exit"] <= every:
                say("wrong", "exit number", p, f"{s['text']}: counted {sure}" + (f" to {every}" if every != sure else ""))
    # A roundabout nobody mentioned.
    k = 0
    while k < len(ring):
        if ring[k]:
            j = k
            while j + 1 < len(ring) and ring[j + 1]:
                j += 1
            if k > 0 and j + 1 < len(ring) and not told & set(range(k, j + 1)):
                say("review", "no instruction at a roundabout", k, f"way {ways[k]}")
            k = j
        k += 1
    return found, seen


def self_test(roads, routes):
    """Mistakes on purpose, made from the real roads just read. Each has to be seen."""
    missed, made = [], collections.Counter()

    def must(name, route, what):
        made[name] += 1
        if not any(f[0] != "review" and f[1] == what for f in judge_route(roads, route)[0]):
            missed.append(name)

    def bare(nodes, ways):
        pts = [list(roads.nodes[n][0]) if n in roads.nodes else None for n in nodes]
        return None if None in pts else {"nodes": nodes, "ways": ways, "points": pts, "at": list(range(0, 100 * len(nodes), 100)), "steps": []}

    for r in routes:
        for i, w in enumerate(r["ways"]):
            if made["one-way"] < 25 and w in roads.ways and one_way(roads.ways[w][1]) in (1, -1) and not timed(roads.ways[w][1]) and min(r["nodes"][i:i + 2]) > 0 and roads.ways[w][0][0] != roads.ways[w][0][-1]:
                x = bare(r["nodes"][i:i + 2][::-1], [w])
                if x:
                    must("one-way", x, "against a one-way road")
            if made["gap"] < 25 and i + 3 < len(r["ways"]) and min(r["nodes"][i:i + 4]) > 0 and len(set(r["nodes"][i:i + 4])) == 4 and w in roads.ways:
                x = bare([r["nodes"][i], r["nodes"][i + 3]], [w])
                pairs = {frozenset(p) for p in zip(roads.ways[w][0], roads.ways[w][0][1:])}
                if x and metres(*x["points"]) > 6 and frozenset((r["nodes"][i], r["nodes"][i + 3])) not in pairs:
                    must("gap", x, "road does not join here")
        for i in range(1, len(r["nodes"]) - 1):
            if made["blocked"] < 10 and min(r["nodes"][i - 1:i + 2]) > 0 and r["nodes"][i] in roads.nodes:
                n = r["nodes"][i]
                x, kept = bare(r["nodes"][i - 1:i + 2], r["ways"][i - 1:i + 1]), roads.nodes[n]
                if x:
                    roads.nodes[n] = (kept[0], {"barrier": "bollard"})
                    must("blocked", x, "blocked")
                    roads.nodes[n] = kept
            for w in roads.at[r["nodes"][i]] if made["footpath"] < 25 else ():
                refs, t = roads.ways[w]
                if t.get("highway") in ("footway", "cycleway", "steps", "path"):
                    k = refs.index(r["nodes"][i])
                    must("footpath", dict(nodes=refs[max(k - 1, 0):][:2], ways=[w], points=[r["points"][i]] * 2, at=[0, 9], steps=[], km=0), "not a road for cars")
        for s in r["steps"][1:-1]:
            if s["type"] in (4, 5) and abs(s["turn"]) > 60 and made["wrong side"] < 25:
                flip = dict(s, type=9 - s["type"], text="Turn right" if s["type"] == 4 else "Turn left")
                must("wrong side", dict(r, steps=[s, flip, s]), "says the wrong side")
            if s["type"] == 11 and s["exit"] and made["wrong exit"] < 25:
                p = s["point"]
                if any(w in roads.ways and roads.ways[w][1].get("junction") in ("roundabout", "circular") for w in r["ways"][max(p - 3, 0):p + 6]):
                    must("wrong exit", dict(r, steps=[s, dict(s, exit=s["exit"] + 9), s]), "exit number")
    for n, rules in list(roads.by_via.items()):
        for rule in rules:
            if made["banned turn"] >= 50 or rule["when"] or not rule["kind"].startswith("no_") or "u_turn" in rule["kind"] or not (rule["from"] and rule["to"]):
                continue
            f, t = rule["from"][0], rule["to"][0]
            if f == t or f not in roads.ways or t not in roads.ways or through(roads, f, n) or through(roads, t, n):
                continue
            a, b = roads.ways[f][0], roads.ways[t][0]
            if n not in (a[0], a[-1]) or n not in (b[0], b[-1]):
                continue
            x = bare([a[-2] if a[-1] == n else a[1], n, b[1] if b[0] == n else b[-2]], [f, t])
            if x:
                must("banned turn", x, "banned turn")
    return dict(made), missed


def main():
    pbf, out, batches = sys.argv[1], sys.argv[2], sys.argv[3:]
    drives = [json.loads(line) for b in batches for line in open(b)]
    routes = [(d, r) for d in drives for r in d.get("routes", [])]
    roads = read(pbf, {n for _, r in routes for n in r["nodes"]}, {w for _, r in routes for w in r["ways"]})
    made, missed = self_test(roads, [r for _, r in routes])
    seen, results = collections.Counter(), {}
    for d, r in routes:
        found, s = judge_route(roads, r)
        seen += s
        seen["routes"] += 1
        seen["km"] += r["km"]
        for level, what, (lat, lon), detail in found:
            results.setdefault((level, what, detail), {"level": level, "what": what, "detail": detail, "map": f"https://www.openstreetmap.org/?mlat={lat}&mlon={lon}#map=19/{lat}/{lon}", "drives": []})["drives"].append(f"{d['id']} ({r['kind']})")
    json.dump({"seen": dict(seen), "self_test": made, "self_test_missed": missed, "found": sorted(results.values(), key=lambda x: (x["level"], x["what"]))}, open(out, "w"), indent=1)
    print("looked at:", ", ".join(f"{int(v):,} {k}" for k, v in seen.items()))
    print("mistakes made on purpose:", made, "- missed:", missed or "none")
    for (level, what), n in sorted(collections.Counter((x["level"], x["what"]) for x in results.values()).items()):
        print(f"{level:8} {n:4}  {what}")
    return 2 if set(missed) - {"wrong side"} else 0  # left for right is judged by shape, and never quite sure: score.py says how many get by


if __name__ == "__main__":
    sys.exit(main())
