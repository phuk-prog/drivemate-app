#!/usr/bin/env python3
"""official.py CHECK_TOOL uk.dmcore OUT.json [CACHE_DIR]

Official road data against the engine's own network, with no drives. Where the two differ one of them is wrong: a person looks (the map
link is given), because official lines are drawn by hand too and roads change.

  National Highways, Network Model (Public): every one-way link and every banned turn of England's motorways and trunk roads
  North Ayrshire Council, traffic regulation orders: one-way streets
  Transport for London: roads closed now (counted; that the app goes round them is tested in its own lane)
"""
import collections
import json
import math
import os
import sys
import subprocess
import time
import urllib.parse
import urllib.request

tool, core, out = sys.argv[1:4]
cache = sys.argv[4] if len(sys.argv) > 4 else "official-data"
os.makedirs(cache, exist_ok=True)
NH = "https://services-eu1.arcgis.com/mZXeBXkkZpekxjXT/arcgis/rest/services/Network_Model_Public_view2/FeatureServer"
AYR = "https://www.maps.north-ayrshire.gov.uk/arcgis/rest/services/AGOL/Open_Data_Portal4/FeatureServer/11"


def get(url, **p):
    for wait in (2, 10, 30, 0):
        try:
            with urllib.request.urlopen(urllib.request.Request(url + ("?" + urllib.parse.urlencode(dict(p, f="json")) if p else ""), headers={"User-Agent": "DriveMate-target-lab/1.0"}), timeout=90) as r:
                j = json.load(r)
            if isinstance(j, dict) and "error" in j:
                raise OSError(j["error"])
            return j
        except (OSError, ValueError) as e:
            if not wait:
                raise SystemExit(f"{url}: {e}")
            time.sleep(wait)


def layer(name, url, where, fields, oid, page):
    path = os.path.join(cache, name + ".json")
    if not os.path.exists(path):
        rows, last = [], -1
        while True:
            got = get(url + "/query", where=f"({where}) AND {oid}>{last}", outFields=",".join([oid, *fields]), outSR=4326, orderByFields=oid, resultRecordCount=page)["features"]
            rows += got
            if len(got) == 0:
                break
            last = got[-1]["attributes"][oid]
        json.dump(rows, open(path, "w"))
    return json.load(open(path))


def bearing(a, b):
    return math.degrees(math.atan2((b[0] - a[0]) * math.cos(math.radians(a[1])), b[1] - a[1])) % 360


def metres(a, b):
    return 111320 * math.hypot(b[1] - a[1], (b[0] - a[0]) * math.cos(math.radians(a[1])))


def places(path, shares):
    """Places along a line, each with the way it goes there."""
    at = [0]
    for a, b in zip(path, path[1:]):
        at.append(at[-1] + metres(a, b))
    for s in shares:
        m = s * at[-1]
        k = next(k for k in range(1, len(at)) if at[k] >= m or k == len(at) - 1)
        if at[k] == at[k - 1]:
            continue
        f = (m - at[k - 1]) / (at[k] - at[k - 1])
        yield [path[k - 1][d] + (path[k][d] - path[k - 1][d]) * f for d in (0, 1)], bearing(path[k - 1], path[k])


def link(lon, lat):
    return f"https://www.openstreetmap.org/?mlat={lat:.6f}&mlon={lon:.6f}#map=19/{lat:.6f}/{lon:.6f}"


ask, about = [], {}
links = layer("nh-links", NH + "/1", "directionality in ('1','2') and operationalstate='O'", ["linkref", "linkdesc", "linkform", "directionality"], "objectid", 2000)
turns = layer("nh-turns", NH + "/4", "restriction='NT'", ["turnid"], "objectid", 2000)
ayr = layer("ayrshire", AYR, "TRO_TYPE='One-way'", ["ROAD_NAME", "TRO_NUMBER"], "OBJECTID", 1000)
for source, rows in (("nh", links), ("ayr", ayr)):
    for n, x in enumerate(rows):
        for k, path in enumerate((x.get("geometry") or {}).get("paths", [])):
            a = x["attributes"]
            if a.get("directionality") == "2":
                path = path[::-1]
            for j, (p, b) in enumerate(places(path, (.2, .5, .8))):
                i = f"{source}-{n}-{k}-{j}"
                about[i] = (source, n, p, a.get("linkdesc") or a.get("ROAD_NAME") or "", a.get("linkform", ""))
                ask.append(f"way {i} {p[1]:.7f} {p[0]:.7f} {b:.1f}\n")
for n, x in enumerate(turns):
    path = (x.get("geometry") or {}).get("paths", [[]])[0]
    if len(path) < 3:
        continue
    i = f"turn-{n}"
    about[i] = ("turn", n, path[1], "", "")
    ask.append(f"turn {i} {path[0][1]:.7f} {path[0][0]:.7f} {bearing(path[0], path[1]):.1f} {path[-1][1]:.7f} {path[-1][0]:.7f} {bearing(path[-2], path[-1]):.1f}\n")
p = subprocess.run([tool, core], input="".join(ask), capture_output=True, text=True, check=True)
seen, votes, differ = collections.Counter(), collections.defaultdict(list), []
for row in p.stdout.splitlines():
    f = row.split("\t")
    source, n, at, name, form = about[f[0]]
    if source == "turn":
        if f[1] + f[2] != "11":
            seen["National Highways banned turns: road not matched"] += 1
        else:
            seen["National Highways banned turns compared"] += 1
            if f[3] == "1":
                differ.append({"source": "National Highways", "what": "official no-turn, allowed by the engine", "name": "", "way": f[4], "map": link(*at)})
    else:
        votes[(source, n)].append((f, at, name, form))
for (source, n), v in votes.items():
    who = {"nh": "National Highways", "ayr": "North Ayrshire Council"}[source]
    hit = [x for x in v if x[0][1] == "road" and float(x[0][2]) <= 8]
    if len(hit) < 2:
        seen[f"{who} one-way roads: not matched"] += 1
        continue
    seen[f"{who} one-way roads compared"] += 1
    # Council lines are not drawn the way the traffic goes: there only "open both ways" counts.
    # Where another road beside it goes the official way, the lines were only laid over each other.
    seen[f"{who} one-way roads the engine has that way"] += sum(x[0][3] == "1" for x in hit) * 2 > len(hit)
    bad = [x for x in hit if x[0][4] == "1" and float(x[0][2]) <= 5 and x[0][5] == "0" and (source == "nh" or x[0][3] == "1")]
    if len(bad) == 3:
        f, at, name, form = bad[len(bad) // 2]
        differ.append({"source": who, "what": "official one-way, " + ("open both ways" if f[3] == "1" else "the other way round") + " in the engine", "name": name, "form": form, "way": f[6], "map": link(*at)})
try:
    tfl = [s for o in get("https://api.tfl.gov.uk/Road/all/Disruption") if str(o.get("status", "")).startswith("Active") for s in o.get("streets", []) if s.get("closure") == "Closed"]
    seen["Transport for London: streets closed now"] = len(tfl)
except SystemExit as e:
    seen["Transport for London: no answer"] = 1
# Each road once, however many official lines lie on it.
differ = list({(x["what"], x["way"]): x for x in differ}.values())
json.dump({"official": dict(seen), "differ": differ, "read": time.strftime("%Y-%m-%d")}, open(out, "w"), indent=1)
for k, v in sorted(seen.items()):
    print(f"{v:>8,}  {k}")
print("differences:", dict(collections.Counter((x["source"], x["what"]) for x in differ)))
