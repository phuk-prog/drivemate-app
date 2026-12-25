#!/usr/bin/env python3
"""tomtom_short.py DUMP.jsonl: everything TomTom says and shows on one short drive, as JSON, on its own best way and on ours.

For reading beside DriveMate's, instruction by instruction. The answer goes in the private draft report and nowhere else."""
import json
import os
import sys
import urllib.error
import urllib.request

from tomtom_route import BASE, metres


def ask(a, b, through=None):
    url = (f"{BASE}/routing/1/calculateRoute/{a[0]:.6f},{a[1]:.6f}:{b[0]:.6f},{b[1]:.6f}/json?travelMode=car&routeType=fastest&traffic=false&computeTravelTimeFor=all"
           "&instructionsType=text&language=en-GB&instructionAnnouncementPoints=all&routeRepresentation=polyline&sectionType=lanes&sectionType=speedLimit"
           f"&key={os.environ.get('TOMTOM_KEY', '').strip()}")
    body = None
    if through:
        keep = [through[0]]
        for p in through[1:-1]:
            if metres(keep[-1], p) >= 40:
                keep.append(p)
        body = json.dumps({"supportingPoints": [{"latitude": x, "longitude": y} for x, y in keep + [through[-1]]]}).encode()
    try:
        r = json.load(urllib.request.urlopen(urllib.request.Request(url, body, {"Content-Type": "application/json"}), timeout=60))["routes"][0]
    except urllib.error.HTTPError as e:
        return {"error": e.code, "why": e.read().decode(errors="replace")[:300]}
    P = [[p["latitude"], p["longitude"]] for l in r["legs"] for p in l["points"]]
    return {"summary": r["summary"], "points": P, "instructions": r.get("guidance", {}).get("instructions"), "sections": r.get("sections")}


for line in open(sys.argv[1]):
    j = json.loads(line)
    q = [tuple(p) for p in j["points"]]
    print(json.dumps({"id": j["id"], "own": ask(q[0], q[-1]), "ours": ask(q[0], q[-1], q)}, separators=(",", ":")))
