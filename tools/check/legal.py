#!/usr/bin/env python3
"""legal.py ROADS.osm.pbf DUMP.jsonl NODES.tsv [--list N] [--plant]: may a car lawfully do everything DriveMate says?

Goes along each route against the rules in OpenStreetMap itself, not in DriveMate's own files or engine:
one-way roads, roads closed to cars, barriers, banned and compulsory turns, turning round, bus lanes and lanes that do
not go the way we say, and speed limits shown too high. It can only be as right as the map: a sign nobody has mapped is
not seen here. Rules with hours ("no left turn 7-10am") are counted apart, since we plan for no special time.

  osmium tags-filter UK.osm.pbf w/highway w/route=ferry r/type=restriction n/barrier -o ROADS.osm.pbf
  dm_guidance_dump CORE WAYS JOURNEYS ROADSIDE DUMP.jsonl;  dm_route_eval CORE route JOURNEYS NODES.tsv
Use the map the routing data was built from, or changes since then look like mistakes. What is found is counted for check_metrics.py.
--plant drives every road the other way, and shows every limit 10 mph too high, and proves that this is noticed.
"""
import collections
import json
import re
import sys

import osmium

CAR = ("access", "vehicle", "motor_vehicle", "motorcar")  # the last one given decides
SHUT = {"no", "agricultural", "forestry", "delivery", "emergency", "psv", "bus", "military", "bicycle", "foot"}
ENDS_ONLY = {"private", "customers", "permit", "destination", "residents"}
NOT_ROADS = {"footway", "cycleway", "path", "bridleway", "steps", "pedestrian", "busway", "bus_guideway", "construction", "proposed", "corridor", "platform", "track"}
SOLID = {"bollard", "block", "cycle_barrier", "jersey_barrier", "bus_trap", "sump_buster", "log", "debris", "chain", "wall", "fence", "planter", "motorcycle_barrier", "turnstile", "kissing_gate", "stile"}
# Looked at by hand: a slip in the map, not in the route.
KNOWN = {3603654156: "the wooden gate of a footpath, put on the edge of the A414 at Danbury (31 December 2026)"}
LEFT, RIGHT = {"left", "slight_left", "sharp_left"}, {"right", "slight_right", "sharp_right"}
#  depart continue slight_left slight_right left right sharp_left sharp_right uturn keep_left keep_right roundabout mini exit_left exit_right join arrive
STEP_LEFT, STEP_RIGHT = {4, 6}, {5, 7}


def access(tags, way=""):
    value = None
    for k in CAR:
        value = tags.get(k + way, tags.get(k, value) if way else value)
    return value


def one_way(tags):
    for k in ("oneway:motorcar", "oneway:motor_vehicle", "oneway:vehicle", "oneway"):
        v = tags.get(k)
        if v in ("yes", "true", "1"):
            return 1
        if v in ("-1", "reverse"):
            return -1
        if v in ("no", "false", "0", "alternating", "reversible"):
            return 0
    return 1 if tags.get("junction") in ("roundabout", "circular") or tags.get("highway") == "motorway" else 0


def mph(value):
    m = re.fullmatch(r"(\d+) mph", value or "")
    return int(m[1]) if m else None


def judge(journeys, nodes, ways, barriers, node_vias, way_vias):
    found, checked = collections.defaultdict(list), collections.Counter()

    def note(kind, jid, p, what):
        found[kind].append(f"{jid} {p[0]:.5f},{p[1]:.5f} {what}")

    for jid, P, at, W, roads, steps, passes in journeys:
        N = nodes[jid]
        if len(N) != len(P):
            note("not the same route in both files", jid, P[0], "")
            continue
        last = len(W) - 1
        way_dir = []
        kinds = []
        for i, w in enumerate(W):
            tags, refs = ways.get(w, ({}, []))
            checked["pieces of road"] += 1
            if not refs:
                note("road not in the map", jid, P[i], w)
                way_dir.append(0); kinds.append("open")
                continue
            a = [k for k, x in enumerate(refs) if x == N[i]]
            b = [k for k, x in enumerate(refs) if x == N[i + 1]]
            ring = refs[0] == refs[-1]
            step = next((y - x for x in a for y in b if abs(y - x) == 1), None)
            if step is None and ring and a and b:
                step = next((1 if (y - x) % (len(refs) - 1) == 1 else -1 for x in a for y in b if (y - x) % (len(refs) - 1) in (1, len(refs) - 2)), None)
            # (0: a place between two points of the map, where the car turned round.)
            if step is None and i not in (0, last) and N[i] and N[i + 1]:
                note("jumps between points that do not join", jid, P[i], w)
            d = step or 0
            way_dir.append(d)
            if d and one_way(tags) == -d:
                note("wrong way along a one-way road", jid, P[i], f"way {w} {tags.get('name', tags.get('ref', ''))}")
            ac = access(tags, {1: ":forward", -1: ":backward", 0: ""}[d])
            values = set((ac or "yes").split(";"))
            if tags.get("route") == "ferry":
                kinds.append("open")
            elif values <= SHUT:
                kinds.append("shut")
                note("road closed to cars", jid, P[i], f"way {w} {tags.get('highway')} {ac} {tags.get('name', '')}")
            elif tags.get("highway") in NOT_ROADS and not (ac in ("yes", "designated", "permissive", "destination")):
                kinds.append("shut")
                note("not a road for cars", jid, P[i], f"way {w} {tags.get('highway')} {tags.get('tracktype', '')} {tags.get('name', '')}")
            else:
                kinds.append("ends" if values <= ENDS_ONLY else "open")
        # Private and access-only roads: to leave from or to reach a place, never to pass through.
        opens = [i for i, k in enumerate(kinds) if k == "open"]
        if opens:
            for i in range(opens[0], opens[-1]):
                if kinds[i] == "ends" and (i == 0 or kinds[i - 1] != "ends"):
                    note("passes through a private or access-only road", jid, P[i], f"way {W[i]} {access(ways[W[i]][0])} {ways[W[i]][0].get('name', '')}")
        runs = [(w, i) for i, w in enumerate(W) if i == 0 or W[i - 1] != w]
        order = [w for w, _ in runs]
        for i in range(1, last + 1):
            n = N[i]
            checked["junction points"] += 1
            if n in barriers and n not in KNOWN:
                t = barriers[n]
                ac = access(t)
                if (t["barrier"] in SOLID and ac not in ("yes", "designated", "permissive", "destination")) or ac in SHUT:
                    note("through a barrier", jid, P[i], f"node {n} {t['barrier']} {ac}")
                elif ac in ENDS_ONLY and opens and opens[0] < i <= opens[-1] and min(at[i], at[-1] - at[i]) > 300:
                    note("through a private gate", jid, P[i], f"node {n} {t['barrier']} {ac}")
            back = bool(N[i - 1]) and N[i - 1] == N[i + 1] and W[i - 1] == W[i]
            if back:
                note("turns round in the road", jid, P[i], f"way {W[i]}")
            for rule, to, timed, rid in node_vias.get((n, W[i - 1]), ()):
                checked["turn rules met"] += 1
                if rule.startswith("no_"):
                    wrong = W[i] == to and (back if to == W[i - 1] else True)
                else:
                    # A road drawn on past the junction: the rule is for whoever comes to its end or turns here.
                    wrong = W[i] != to
                if wrong:
                    note("turn banned at some hours" if timed else "banned turn", jid, P[i], f"relation {rid} {rule}, ways {W[i - 1]} to {W[i]}")
        for k, (w, i) in enumerate(runs):
            for rule, vias, to, timed, rid in way_vias.get(w, ()):
                if order[k + 1:k + 1 + len(vias)] != vias or len(order) <= k + 1 + len(vias):
                    continue
                checked["turn rules met"] += 1
                if (order[k + 1 + len(vias)] == to) == rule.startswith("no_"):
                    note("turn banned at some hours" if timed else "banned turn", jid, P[runs[k + 1][1]], f"relation {rid} {rule} by way of {vias}")
        # Lanes to use: open to cars, and going our way.
        for s in steps + passes:
            use = [k for k, x in enumerate(s["lanes"]) if x.endswith("**")]
            i = s["point"] - 1
            if not use or i < 0:
                continue
            checked["lane pictures"] += 1
            tags, d = ways.get(W[i], ({}, []))[0], way_dir[i]
            side = "" if one_way(tags) else {1: ":forward", -1: ":backward", 0: ""}[d]
            lane = lambda key: (tags.get(key + side) or "").split("|")
            for k in use:
                value = None
                for key in CAR:
                    v = lane(key + ":lanes")
                    if len(v) == len(s["lanes"]) and v[k]:
                        value = v[k]
                if value in SHUT:
                    note("points to a lane closed to cars", jid, P[s["point"]], f"way {W[i]} lane {k + 1} {value}")
                    break
            arrows = set(";".join(s["lanes"][k].rstrip("*") for k in use).split(";"))
            if "type" in s and ((s["type"] in STEP_LEFT and arrows <= RIGHT | {"through"}) or (s["type"] in STEP_RIGHT and arrows <= LEFT | {"through"})):
                note("lane arrow does not allow the turn", jid, P[s["point"]], f"{s['text']} {s['lanes']}")
        for i, r in enumerate(roads):
            k = r[0]
            tags = ways.get(W[k], ({}, []))[0]
            real = mph(tags.get({1: "maxspeed:forward", -1: "maxspeed:backward"}.get(way_dir[k], "")) or tags.get("maxspeed"))
            if real and r[4]:
                checked["speed limits"] += 1
                end = roads[i + 1][0] if i + 1 < len(roads) else len(W)
                if r[4] > real and at[end] - at[k] > 27:  # nearer than 30 yards to the sign is at the sign
                    note("speed limit shown too high", jid, P[k], f"way {W[k]} shows {r[4]}, map {real}, for {at[end] - at[k]:.0f} m")
    return found, checked


def main():
    pbf, dump, nodes_file = sys.argv[1:4]
    most = int(sys.argv[sys.argv.index("--list") + 1]) if "--list" in sys.argv else 5
    nodes = {}
    for line in open(nodes_file):
        f = line.rstrip("\n").split("\t")
        if f[1] == "1":
            nodes[f[0]] = list(map(int, f[6].split(",")))
    used, points = set(), set()
    for n in nodes.values():
        points.update(n)
    journeys = []
    for line in open(dump):
        j = json.loads(line)
        used.update(j["ways"])
        journeys.append((j["id"], j["points"], j["at"], j["ways"], j["roads"], j["steps"], j["passes"]))

    node_vias, way_vias = collections.defaultdict(list), collections.defaultdict(list)
    for r in osmium.FileProcessor(pbf, osmium.osm.RELATION):
        t = dict(r.tags)
        if t.get("type") != "restriction":
            continue
        rule = t.get("restriction:motorcar") or t.get("restriction:motor_vehicle") or t.get("restriction")
        if rule and not rule.startswith(("no_", "only_")):
            rule = None  # "give_way" bans nothing
        timed = next((t[k] for k in ("restriction:motorcar:conditional", "restriction:motor_vehicle:conditional", "restriction:conditional") if k in t), None)
        if not rule and timed:
            rule = timed.split("@")[0].strip()
        elif t.get("day_on") or t.get("hour_on"):
            timed = "hours"
        else:
            timed = None
        if not rule or {"motorcar", "motor_vehicle", "vehicle"} & set(re.split(r"[;, ]+", t.get("except", ""))):
            continue
        by = collections.defaultdict(list)
        for m in r.members:
            by[m.role].append((m.type, m.ref))
        for _, a in by["from"]:
            if a not in used:
                continue
            for _, b in by["to"]:
                if len(by["via"]) == 1 and by["via"][0][0] == "n":
                    node_vias[by["via"][0][1], a].append((rule, b, bool(timed), r.id))
                elif by["via"] and all(k == "w" for k, _ in by["via"]):
                    way_vias[a].append((rule, [v for _, v in by["via"]], b, bool(timed), r.id))
    ways, barriers = {}, {}
    for o in osmium.FileProcessor(pbf, osmium.osm.NODE).with_filter(osmium.filter.KeyFilter("barrier")):
        if o.id in points:
            barriers[o.id] = dict(o.tags)
    for o in osmium.FileProcessor(pbf, osmium.osm.WAY).with_filter(osmium.filter.IdFilter(used)):
        ways[o.id] = (dict(o.tags), [n.ref for n in o.nodes])

    found, checked = judge(journeys, nodes, ways, barriers, node_vias, way_vias)
    print(f"{len(journeys)} journeys, {sum(j[2][-1] for j in journeys) / 1609.344:,.0f} miles")
    print("Checked: " + ", ".join(f"{v:,} {k}" for k, v in checked.items()))
    for kind, x in sorted(found.items(), key=lambda y: -len(y[1])):
        places = len({e.split(" ", 2)[1] for e in x})
        print(f"\n{kind}: {len(x)} at {places} places on {len({e.split(' ', 1)[0] for e in x})} journeys")
        seen = set()
        for e in x:
            place = e.split(" ", 2)[1]
            if place not in seen and len(seen) < most:
                seen.add(place)
                print("  " + e)
    if "--plant" in sys.argv:
        back = [(j, P[::-1], [at[-1] - a for a in at[::-1]], W[::-1], [], [], []) for j, P, at, W, _, _, _ in journeys]
        fast = [(j, P, at, W, [[*r[:4], r[4] and r[4] + 10, *r[5:]] for r in roads], [], []) for j, P, at, W, roads, _, _ in journeys]
        turned = judge(back, {k: v[::-1] for k, v in nodes.items()}, ways, barriers, node_vias, way_vias)[0]
        shown = judge(fast, nodes, ways, barriers, node_vias, way_vias)[0]
        print("\nMistakes put in on purpose:")
        for what, kind, got in (("every road the other way", "wrong way along a one-way road", turned), ("every road the other way", "banned turn", turned), ("every limit 10 mph up", "speed limit shown too high", shown)):
            more = len(got[kind]) - len(found[kind])
            print(f"  {what:26} {more:5} more found by '{kind}'" + ("" if more > 0 else "   BLIND"))
            if more <= 0:
                sys.exit("FAIL")
    print(f"METRIC legal.found {sum(map(len, found.values()))}\nMETRIC legal.turn_rules_met {checked['turn rules met']}")


if __name__ == "__main__":
    main()
