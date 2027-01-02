#!/usr/bin/env python3
"""check.py ROADS.osm.pbf DRIVE.json REPORT.md

One small drive against the law and the targets. Each rule in laws.tsv is checked on every road, junction and turn of every route of the
drive (the plan, the one with a stop, the new one after the missed turn), by raw OpenStreetMap. Then each target the drive can show gets
PASS, FAIL or "no fault seen"; the others say NOT TESTED. One drive can show that something is wrong, not that it is right 99.99 times in a hundred.
"""
import collections
import json
import os
import sys

import judge

pbf, drive, out = sys.argv[1:4]
here = os.path.dirname(os.path.abspath(__file__))
rows = lambda name: [x.rstrip("\n").split("\t") for x in open(os.path.join(here, name)) if x.strip() and x[0] != "#"]
d = json.load(open(drive))
if "error" in d:
    sys.exit("No drive: " + d["error"])
RULE = {"against a one-way road": "oneway", "one-way that changes direction": "oneway", "banned turn": "turns", "banned turn over a connecting road": "turns", "closed to cars": "closed",
        "not a road for cars": "paths", "blocked": "paths", "road is not in the map": "paths", "road does not join here": "paths",
        "through a private or access-only road": "access", "turns round on the spot": "turnround"}
routes = d["routes"]
roads = judge.read(pbf, {n for r in routes for n in r["nodes"]}, {w for r in routes for w in r["ways"]})
made, missed = judge.self_test(roads, routes)
if set(missed) - {"wrong side"} or not {"one-way", "blocked"} <= set(made):
    sys.exit(f"The check itself does not work: it missed {missed}")
seen, broken, look, wrong = collections.Counter(), collections.defaultdict(list), collections.defaultdict(list), []
for r in routes:
    found, s = judge.judge_route(roads, r)
    seen += s
    for level, what, (lat, lon), detail in found:
        line = f"{what}: {detail} ([map](https://www.openstreetmap.org/?mlat={lat}&mlon={lon}#map=19/{lat}/{lon}))"
        if what in RULE:
            (look if level == "review" else broken)[RULE[what]].append(line)
        else:
            wrong.append((what, line))
    for w, mph, p in zip(r["ways"], r["mph"], r["points"]):
        t = roads.ways[w][1] if w in roads.ways else {}
        said = t.get("maxspeed", "")
        seen["oneway"] += judge.one_way(t) in (1, -1)
        if mph and said.endswith(" mph"):
            seen["limits"] += 1
            most = 70 if judge.one_way(t) else 60
            if mph > most or mph != int(said[:-4]):
                broken["limit"].append(f"shows {mph}, the sign on the map is {said} ([map](https://www.openstreetmap.org/way/{w}))")
looked = {"oneway": f"{seen['oneway']} pieces of one-way road", "turns": f"{seen['junctions']} junctions, {seen['turn rules met']} with a turn rule on our road", "limit": f"{seen['limits']} pieces of road",
          "turnround": f"{seen['junctions']} junctions"}
law = []
for key, rule, source, targets in rows("laws.tsv"):
    law.append(f"| {rule} | {source} | {targets} | {looked.get(key, str(seen['pieces']) + ' pieces of road')} | {'**BROKEN**' if broken[key] else 'LOOK' if look[key] else 'none met on this route' if key == 'turns' and not seen['turn rules met'] else 'OK'} |")
illegal = sum(len(v) for k, v in broken.items() if k != "limit")

slower = float(os.environ.get("SLOWER", 6))  # a guess at how much slower a phone is than this computer
top = lambda v: sorted(v)[int(.95 * (len(v) - 1) + .5)] if v else None  # 95 in a hundred are no slower; the worst is shown beside it
fresh, left = d["newRouteAt"], d["leftAt"]
steps = routes[0]["steps"]
kinds = collections.Counter(w for w, _ in wrong)
said = [x for x in d["said"]]
twice = sum(a[4] == b[4] and a[2] == b[2] >= 0 and b[0] - a[0] < 15 and not b[3] <= 40 < a[3] for a, b in zip(said, said[1:]))
ms = lambda x: None if x is None else x * slower
value = {"plan_local": ms(d["planMs"]), "alternatives": ms(d["altMs"]), "add_stop": ms(d["addStopMs"]), "remove_stop": ms(d["removeStopMs"]), "update": ms(top(d["updateMs"])), "filter": ms(top(d["filterMs"])),
         "reroute_calc": ms(top(d["rerouteMs"])), "detect": None if d["noticedAt"] < 0 else 1000 * max(0, d["noticedAt"] - (d["apartAt"] if d["apartAt"] >= 0 else left)),
         "confirm": None if d["noticedAt"] < 0 else 1000 * (d["noticedAt"] - left), "complete": None if fresh < 0 else 1000 * (fresh - left) + ms(top(d["rerouteMs"]) or 0),
         "hz": 1000 / max(1e-6, ms(top(d["updateMs"])) + ms(top(d["filterMs"])))}
value["reroute_all"] = value["complete"]
bad = {"illegal": illegal, "valid_routes": illegal, "wrong_way": len(broken["oneway"]), "instructions": len(wrong) - kinds["no instruction at a roundabout"], "direction": kinds["says the wrong side"], "exits": kinds["exit number"],
       "contradict": kinds["words and arrow differ"], "duplicate": twice, "outdated": d["lateLines"], "outdated_rate": d["lateLines"], "false_reroutes": d["falseReroutes"], "repeated": sum(b - a <= 10 for a, b in zip(d["rerouteAt"], d["rerouteAt"][1:])),
       "eta_swings": d["etaSwings"], "on_road": d["wrongTicks"], "false_arrivals": int(d["arrivedOffM"] > 130), "lost": int(d["arrivedAt"] < 0), "interrupted": int(d["arrivedAt"] < 0), "reroute_success": int(fresh < 0)}
tested, tally = [], collections.Counter()
for i, name, limit, lane, m, *_ in (x + [""] * 3 for x in rows("targets.tsv")):
    if lane == "D":
        continue
    want = float(limit.lstrip("<>=").split()[0]) if limit[:1] in "<>=" else None
    if m in value and value[m] is not None and want is not None and ("ms" in limit or m == "hz"):
        v, good = value[m], value[m] >= want if limit[0] == ">" else value[m] <= want
        text = f"{v:,.0f} {'a second' if m == 'hz' else 'ms'}" + (f", worst {max(d['updateMs']) * slower:,.0f} ms" if m == "update" else "")
    elif m in bad:
        v, good, text = bad[m], not bad[m], f"{bad[m]} wrong on this drive"
    else:
        tally["NOT TESTED"] += 1
        continue
    # A share or a rate takes thousands of drives to prove: one without a fault is only that.
    result = "FAIL" if not good else "no fault seen" if "%" in limit or " per " in limit else "PASS"
    tally[result] += 1
    tested.append(f"| {i} | {name} | {limit} | {'**FAIL**' if result == 'FAIL' else result} | {text} |")
with open(out, "w") as f:
    f.write(f"# One small drive: {routes[0]['km'] / 1.609344:.1f} miles, one missed turn\n\n**{'LAWFUL' if not illegal else 'NOT LAWFUL'}** by every rule checked. Targets: {tally['PASS']} pass, {tally['FAIL']} fail, {tally['no fault seen']} no fault seen (one drive cannot prove a percentage), {tally['NOT TESTED']} not tested by one drive.\n\n")
    f.write("## The law\n\n| Rule | Where it is written | Targets | Looked at | Result |\n|---|---|---|---|---|\n" + "\n".join(law) + "\n\n")
    f.writelines(f"- **Broken** {x}\n" for v in broken.values() for x in dict.fromkeys(v))
    f.writelines(f"- To look at: {x}\n" for v in look.values() for x in dict.fromkeys(v))
    f.writelines(f"- Instruction: {x}\n" for x in dict.fromkeys(x for _, x in wrong))
    f.write("\n## The turns\n\n" + "\n".join(f"{k}. {s['text']}" for k, s in enumerate(steps, 1)) + "\n\n")
    f.write("## The targets this drive shows\n\nTimes are the slowest but for 5 in a hundred, on this computer, six times over as a guess at a phone.\n\n| Id | Target | Limit | Result | Measured |\n|---|---|---|---|---|\n" + "\n".join(tested) + "\n")
print(open(out).read())
sys.exit(1 if illegal or broken["limit"] or tally["FAIL"] else 0)
