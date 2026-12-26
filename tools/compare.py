#!/usr/bin/env python3
"""compare.py CORE_FOLDER [times] [junctions] [lanes] [roads] [--each N]: DriveMate against other services, in one report.

  times  journey times and distances, against OSRM, GraphHopper and Valhalla (stored answers, no key) and TomTom
  junctions  TomTom on its own map: every turn, exit, lane and limit on the same road, and new routes after a wrong turn
  lanes  lanes at real junctions read from street photos: DriveMate, and TomTom beside it
  search  TomTom's search and ours on the same real places (only when named; about 220 requests)
  short  TomTom's every instruction on one short drive (only when named)
  roads  lane counts on motorways and main A roads, against National Highways' open data (England)

All unless named. --each N: journeys of each length to ask an online service about (25; one request each).
CORE_FOLDER comes from tools/routing/fetch_core.py. Reads the whole UK, so allow about 5 GB of disk.

A key is never in this repo or in the report. TomTom's is a network secret for api.tomtom.com (header TomTom-Api-Key) in a
cloud session, or the TOMTOM_KEY variable. Without one its part is skipped and says so.

To add a service: read its terms first and put the answer in SERVICES. If it may be used, write a function like tomtom()
below that gives (metres, clear-road seconds, Tuesday 11:00 seconds). Its answers are used for the sums here and not kept.
"""
import datetime
import gzip
import json
import os
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD, OUT = ROOT / "build/engine", ROOT / "build/compare"
JOURNEYS = ROOT / "tools/routing/reference/journeys.tsv"
SIDE = ",".join(str(ROOT / "app/src/main/assets/roadside" / f) for f in ("uk-cameras.tsv", "uk-lanes.tsv", "uk-lanes-checked.tsv", "uk-lanes-reviewed.tsv"))
BANDS = {"short": "Short", "medium": "Medium", "long": "Long", "vlong": "Very long"}

# May it be used to compare? Checked 25 Dec 2026; terms change, so look again before relying on one.
SERVICES = [
    ("OSRM, GraphHopper, Valhalla", "yes", "open source, but the same map as ours: they test our routing, not the map"),
    ("National Highways", "yes", "Open Government Licence"),
    ("TomTom", "yes", "its terms need written approval, which Peter says they have given. Figures not kept, never put in our map"),
    ("HERE", "no", "its terms bar using it to improve a competing product"),
    ("Google", "ask first", "its terms bar building a substitute for Google Maps with it, and keeping its answers"),
    ("Mapbox", "ask first", "main terms do not mention it; product terms not read yet"),
]


class Skip(Exception):
    pass


def run(*command):
    r = subprocess.run([str(c) for c in command], cwd=ROOT, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def must(*command):
    code, text = run(*command)
    if code:
        raise SystemExit(f"{command[0]} failed:\n{text[-2000:]}")
    return text


def rows(path):
    return [l.rstrip("\n").split("\t") for l in open(path) if l.strip() and l[0] != "#"]


def tuesday():
    """11:00 on a Tuesday two to three weeks off: an ordinary time that is always in the future."""
    day = datetime.date.today() + datetime.timedelta(days=14)
    return (day + datetime.timedelta(days=(1 - day.weekday()) % 7)).isoformat() + "T11:00:00"


def tomtom(a, b):
    base = os.environ.get("TOMTOM_BASE", "https://api.tomtom.com")
    url = (f"{base}/routing/1/calculateRoute/{a[0]},{a[1]}:{b[0]},{b[1]}/json?travelMode=car&routeType=fastest"
           f"&computeTravelTimeFor=all&routeRepresentation=summaryOnly&departAt={tuesday()}")
    key = os.environ.get("TOMTOM_KEY", "").strip()  # in the address, as the app sends it; so never print the address
    url += f"&key={key}" if key else ""
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=30) as r:
                s = json.load(r)["routes"][0]["summary"]
            return s["lengthInMeters"], s["noTrafficTravelTimeInSeconds"], s["historicTrafficTravelTimeInSeconds"]
        except urllib.error.HTTPError as e:
            if e.code in (401, 403):
                raise Skip(f"no key reaching it, or the key may not do this ({e.code})")
            if e.code in (400, 404):
                return None
            if attempt == 3:
                raise Skip(f"it kept answering {e.code}")
        except urllib.error.URLError as e:
            if attempt == 3:
                raise Skip(f"could not be reached ({e.reason})")
        time.sleep(2 ** attempt)


ONLINE = {"TomTom": tomtom}


def table(name, theirs, ours, band):
    """theirs: {journey: (metres, clear, tuesday or None)}. More than 100% means ours is longer."""
    out = [f"\n**{name}**\n", "| Journeys | Number | Our distance | Our time, clear roads | Our time, Tuesday 11:00 |", "|---|---|---|---|---|"]
    for b, title in BANDS.items():
        ids = [i for i in theirs if band[i] == b and i in ours]
        if ids:
            cell = lambda k: f"{100 * statistics.median(ours[i][k] / theirs[i][k] for i in ids):.0f}%" if theirs[ids[0]][k] else "-"
            out.append(f"| {title} | {len(ids)} | {cell(0)} | {cell(1)} | {cell(2)} |")
    return out


def times(core, each):
    mine = OUT / "times.tsv"
    run(BUILD / "dm_eta_eval", core / "uk.dmcore", core / "uk.dmcore.ways", JOURNEYS, mine)  # its own pass mark is CI's business
    ours = {f[0]: tuple(map(float, f[1:4])) for f in rows(mine)}
    if not ours:
        raise SystemExit("DriveMate planned no journeys")
    journeys = rows(JOURNEYS)
    band = {f[0]: f[1] for f in journeys}
    out = ["## Journey times", "", "Half the journeys are above each figure and half below. 100% = the same, 105% = ours is 5% longer."]
    stored = {}
    for i, engine, ok, metres, seconds in rows(ROOT / "tools/routing/reference/open-source-routers.tsv"):
        if ok == "1" and float(seconds) > 0 and float(metres) > 0:
            stored.setdefault(engine, {})[i] = (float(metres), float(seconds), None)
    names = {"osrm": "OSRM", "graphhopper": "GraphHopper", "valhalla": "Valhalla"}
    for engine, theirs in stored.items():
        out += table(names.get(engine, engine), theirs, ours, band)
    for name, ask in ONLINE.items():
        theirs = {}
        try:
            for b in BANDS:
                for f in [f for f in journeys if f[1] == b and f[0] in ours][:each]:
                    a = ask(f[2:4], f[4:6])
                    if a and all(a):
                        theirs[f[0]] = a
                    time.sleep(0.25)
        except Skip as e:
            out += [f"\n**{name}**: skipped, {e}"]
            continue
        out += table(name, theirs, ours, band)
        far = sorted((i for i in theirs if ours[i][0] > 1.1 * theirs[i][0] or ours[i][0] < theirs[i][0] / 1.1), key=lambda i: list(BANDS).index(band[i]))
        out += [f"\nJourneys more than 10% different in length, worth a look: {', '.join(far) or 'none'}"]
    return out


def junctions(core, each):
    code, text = run(sys.executable, "tools/guidance/tomtom_route.py", core, BUILD, OUT, "--each", each)
    return [text.strip()] if not code else ["## TomTom on its own map", "", "Skipped: " + text.strip().splitlines()[-1]]


def search(core, dump):
    truth, asked, answers = "tools/search/reference/truth.json.gz", OUT / "asked.json", OUT / "answers.tsv"
    pins = json.load(open(ROOT / "data-versions.json"))["search"]
    file = OUT / "uk.dmsearch"
    if not file.exists():
        with urllib.request.urlopen(f"https://github.com/{pins['repo']}/releases/download/{pins['release']}/uk.dmsearch.gz") as r:
            file.write_bytes(gzip.decompress(r.read()))
    score = [sys.executable, "tools/search/score.py", BUILD / "dm_search_batch", file, truth, "--each", 16, "--seed", 7]
    ours = must(*score, "--save", asked)
    code, text = run(sys.executable, "tools/search/tomtom_search.py", asked, answers)
    theirs = must(*score, "--answers", answers, "--list", 4) if not code else "Failed: " + text.strip().splitlines()[-1]
    return ["## Search", "", "DriveMate, offline:", "", "```", ours, "```", "", "TomTom, online:", "", "```", theirs, "```"]


def short(core, dump):
    must(BUILD / "dm_guidance_dump", core / "uk.dmcore", core / "uk.dmcore.ways", ROOT / "tools/guidance/reference/short-drive.tsv", SIDE, dump)
    code, text = run(sys.executable, "tools/guidance/tomtom_short.py", dump)
    return ["## TomTom on one short drive", "", "```json", text.strip()[-110000:] if not code else "Failed: " + text.strip().splitlines()[-1], "```"]


def lanes(core, dump):
    out = ["## Lanes at real junctions", "", "Marked against street photos, not against each other.", "", "```"]
    must(BUILD / "dm_guidance_dump", core / "uk.dmcore", core / "uk.dmcore.ways", ROOT / "tools/guidance/reference/road-key-journeys.tsv", SIDE, dump)
    out += [must(sys.executable, "tools/guidance/road_key.py", dump).strip(), "```", "", "**TomTom**", "", "```"]
    code, text = run(sys.executable, "tools/guidance/tomtom_lanes.py")
    return out + [(text if not code else "Skipped: " + text.strip().splitlines()[-1]).strip(), "```"]


def roads(core, dump):
    must(BUILD / "dm_guidance_dump", core / "uk.dmcore", core / "uk.dmcore.ways", ROOT / "tools/guidance/reference/big-journeys.tsv", SIDE, dump)
    code, text = run(sys.executable, "tools/guidance/national_highways.py", dump, OUT / "national-highways")
    if code:
        return ["## Lane counts against National Highways", "", "Skipped: " + text.strip().splitlines()[-1]]
    lines = text.strip().splitlines()
    return ["## Lane counts against National Highways", "", "Miles, then the longest stretches that differ. Places to check, not to copy.", "", "```", *lines[:16], "```"]


def main(args):
    each = 25
    if "--each" in args:
        at = args.index("--each")
        each = int(args[at + 1])
        del args[at:at + 2]
    parts = args[1:] or ["times", "junctions", "lanes", "roads"]
    if not args or not set(parts) <= {"times", "junctions", "lanes", "roads", "short", "search"}:
        raise SystemExit(__doc__)
    core = Path(args[0]).resolve()
    OUT.mkdir(parents=True, exist_ok=True)
    must("cmake", "-S", "engine", "-B", BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DDM_BUILD_MAP_GL=OFF")
    must("cmake", "--build", BUILD, "--target", "dm_eta_eval", "dm_guidance_dump", "dm_search_batch")
    report = [f"# DriveMate compared, {datetime.date.today():%d %b %Y}", ""]
    for part in parts:
        print(f"{part}...", file=sys.stderr)
        report += ({"times": times, "junctions": junctions}[part](core, each) if part in ("times", "junctions") else {"lanes": lanes, "roads": roads, "short": short, "search": search}[part](core, OUT / f"{part}.jsonl")) + [""]
    report += ["## Which services may be used", "", "| Service | Use it? | Why |", "|---|---|---|", *(f"| {a} | {b} | {c} |" for a, b, c in SERVICES)]
    text = "\n".join(report) + "\n"
    (OUT / "report.md").write_text(text)
    print(text)


if __name__ == "__main__":
    main(sys.argv[1:])
