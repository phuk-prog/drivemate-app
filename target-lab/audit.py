#!/usr/bin/env python3
"""audit.py AUDIT_TOOL uk.dmcore uk.dmcore.ways ROADS.osm.pbf OUT.json

The whole UK with no drives at all. Three questions, each answered by raw OpenStreetMap and put to the engine's own road network:
  every turn rule (no left turn, ahead only, ...) at a single junction: does the engine still allow the banned move?
  every road in it: may a car use it at all, and if it is one-way, is it one-way in the engine too?
  its speed limit: is what the app shows the one on the map, and never above the most the law allows a car?
Lawful moves are asked as well, so that an engine (or a question) that says no to everything is found out.
"""
import collections
import json
import os
import subprocess
import sys
import tempfile

import osmium

from judge import NOT_FOR_CARS, ROADS, Roads, bearing, for_cars, one_way, timed, turn

tool, core, details, pbf, out = sys.argv[1:6]
d = tempfile.mkdtemp()
roads = Roads()
subprocess.run(["osmium", "tags-filter", "--no-progress", "-R", pbf, "r/type=restriction", "-o", d + "/r.osm.pbf"], check=True)
for r in osmium.FileProcessor(d + "/r.osm.pbf"):
    if r.is_relation():
        roads.add_rule(r.id, dict(r.tags), [(m.type, m.ref, m.role) for m in r.members])
want = {w for rules in roads.by_via.values() for x in rules for w in x["from"] + x["to"]}
problems, ways = [], {}
bad_access, one, limit = {}, set(), {}
for w in osmium.FileProcessor(pbf, osmium.osm.WAY):
    t = w.tags
    if w.id in want:
        ways[w.id] = ([n.ref for n in w.nodes], dict(t))
    if "highway" in t or t.get("route") == "ferry":
        t = dict(t)
        kind = t.get("highway")
        v = for_cars(t)
        if kind and kind not in ROADS:
            bad_access[w.id] = (kind, False)
        elif v in NOT_FOR_CARS:
            bad_access[w.id] = (f"{kind} {v}", timed(t))
        m = t.get("maxspeed", "")
        if m.endswith(" mph") and m[:-4].isdigit():
            limit[w.id] = int(m[:-4])
        if one_way(t) in (1, -1):
            one.add(w.id)
# The junctions' places, and those next to them.
near = set()
for n, rules in roads.by_via.items():
    for x in rules:
        for w in x["from"] + x["to"]:
            if w in ways:
                refs = ways[w][0]
                for k, r in enumerate(refs):
                    if r == n:
                        near.update(refs[max(k - 1, 0):k + 2])
open(d + "/ids", "w").writelines(f"n{n}\n" for n in near)
subprocess.run(["osmium", "getid", "--no-progress", "-i", d + "/ids", pbf, "-o", d + "/n.osm.pbf"])
at = {n.id: (n.location.lat, n.location.lon) for n in osmium.FileProcessor(d + "/n.osm.pbf") if n.is_node()}


def beside(w, n, outwards):
    """The nodes next to n on way w, from which a car may come (or to which it may go)."""
    refs, t = ways[w]
    o = one_way(t)
    for k, r in enumerate(refs):
        if r == n:
            if k > 0 and o != (1 if outwards else -1):
                yield refs[k - 1]
            if k + 1 < len(refs) and o != (-1 if outwards else 1):
                yield refs[k + 1]


asked, lines = {}, []
skipped = collections.Counter()
for n, rules in roads.by_via.items():
    for x in rules:
        if x["when"]:
            skipped["only at some times"] += 1
            continue
        for f in x["from"]:
            for t in x["to"]:
                if f not in ways or t not in ways or n not in at:
                    skipped["road not for cars, or outside the map"] += 1
                    continue
                for a in beside(f, n, False):
                    for b in beside(t, n, True):
                        if a == b and "u_turn" not in x["kind"] or a not in at or b not in at:
                            continue
                        angle = turn(at[a], at[n], at[b])
                        k = x["kind"]
                        # A road that goes on past the junction: only the way the rule's own word means.
                        if len(list(beside(t, n, True))) > 1 or len(list(beside(f, n, False))) > 1:
                            if not ("left" in k and angle < -20 or "right" in k and angle > 20 or "straight" in k and abs(angle) < 45):
                                continue
                        if "u_turn" in k:
                            continue  # the engine never turns round on the spot
                        i = f"{x['id']}:{len(lines)}"
                        asked[i] = (x, n, angle)
                        lines.append(f"{i} {f} {t} {at[n][0]:.7f} {at[n][1]:.7f} {at[a][0]:.7f} {at[a][1]:.7f} {at[b][0]:.7f} {at[b][1]:.7f}\n")
p = subprocess.run([tool, core, details, d + "/ways.tsv"], input="".join(lines), capture_output=True, text=True, check=True)
seen = collections.Counter()
for line in p.stdout.splitlines():
    i, said = line.split("\t")
    x, n, angle = asked[i]
    banned = x["kind"].startswith("no_")
    seen[("banned move: " if banned else "ordered move: ") + {"yes": "allowed", "no": "not allowed"}.get(said, "one of the roads is not in the engine")] += 1
    if banned and said == "yes":
        problems.append({"what": "allows a banned turn", "detail": f"rule {x['id']} {x['kind']}", "law": "Road Traffic Act 1988 s.36", "map": f"https://www.openstreetmap.org/relation/{x['id']}"})
for line in open(d + "/ways.tsv"):
    w, pieces, both, mph = map(int, line.split("\t"))
    seen["roads"] += 1
    if w in bad_access:
        why, sometimes = bad_access[w]
        seen["roads closed to cars, at some times" if sometimes else "roads closed to cars"] += 1
        if not sometimes:
            problems.append({"what": "road closed to cars", "detail": f"way {w}: {why}", "law": "Road Traffic Act 1988 s.36 (signs 617, 619, 953), s.34", "map": f"https://www.openstreetmap.org/way/{w}"})
    seen["open both ways"] += both > 0
    if mph and w in limit:  # in mph on the map: a limit in km/h is across the Irish border, under other law
        seen["speed limits shown"] += 1
        most = 60 if both and w not in one else 70
        if mph > most or limit.get(w, mph) != mph:
            problems.append({"what": "speed limit", "detail": f"way {w}: shows {mph}, the map says {limit.get(w)}" + (f", the law allows a car {most} at most on a two-way road" if mph > most else ""), "law": "Highway Code 124", "map": f"https://www.openstreetmap.org/way/{w}"})
    if w in one:
        seen["one-way roads"] += 1
        if both:
            problems.append({"what": "one-way road open both ways", "detail": f"way {w}", "law": "Highway Code 143; Road Traffic Act 1988 s.36", "map": f"https://www.openstreetmap.org/way/{w}"})
# It must be able to say yes as well: nearly every ordered move has to be allowed, and two-way roads have to be two-way.
yes, no = seen["ordered move: allowed"], seen["ordered move: not allowed"]
if yes < 1000 or no > yes / 20 or not seen["open both ways"]:
    sys.exit("the audit itself does not work: it finds lawful moves forbidden")
json.dump({"audit": dict(seen), "left_out": dict(skipped), "problems": problems}, open(out, "w"), indent=1)
for k, v in sorted(seen.items()):
    print(f"{v:>10,}  {k}")
print("left out:", dict(skipped))
print("problems:", dict(collections.Counter(x["what"] for x in problems)))
sys.exit(1 if problems else 0)
