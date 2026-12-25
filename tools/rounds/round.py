#!/usr/bin/env python3
"""round.py N [--seed S] [--data FOLDER] [--work FOLDER] [--only STAGE,STAGE]: every stage of the test plan on a few journeys.

  round 1    5 short journeys (always the same: tools/rounds/round-1.tsv)      about a minute
  round 2   15 new ones, up to 15 miles
  round 3   50 new ones, up to 40 miles
  round 4  150 new ones, any length
  round 5  500 new ones: the final exam, passed twice in a row with different --seed

A round is done when every line passes; then the next, bigger one. Small rounds count mistakes (a rate means nothing on
five journeys): each is looked at, and is either fixed or shown to be the test's fault. The raw OpenStreetMap decides what is right.

FOLDER (default /tmp/dm-round) holds: uk.dmcore, uk.dmcore.ways, uk-cameras.tsv, uk-lanes.tsv, uk.dmsearch, roads.osm.pbf,
raw-facts.pkl and camera-roads.tsv (tools/warnings/raw_facts.py and dm_roads_near), and engines/valhalla.json if Valhalla is
to be compared. The programs are taken from build/. Screens and buttons (stages 10, 12, 13) are the Android tests in CI.
"""
import json
import math
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SIZES = {1: (5, 10), 2: (15, 15), 3: (50, 40), 4: (150, 1000), 5: (500, 1000)}  # journeys, longest in miles


def opt(name, default):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


ROUND = int(sys.argv[1])
SEED = int(opt("--seed", 1000 + ROUND))
DATA, WORK = Path(opt("--data", "/tmp/dm-round")), Path(opt("--work", f"/tmp/dm-round/{ROUND}"))
ONLY = {int(x) for x in opt("--only", "1,2,3,4,5,6,7,8,9,14").split(",")}
CORE, WAYS, SIDE = DATA / "uk.dmcore", DATA / "uk.dmcore.ways", f"{DATA}/uk-cameras.tsv,{DATA}/uk-lanes.tsv"
J = WORK / "journeys.tsv"
rows = []


def run(name, *command):
    r = subprocess.run([str(x) for x in command], cwd=WORK, capture_output=True, text=True)
    (WORK / f"{name}.txt").write_text(r.stdout + r.stderr)
    if r.returncode > 1 or r.returncode < 0:
        rows.append((0, f"{name} did not run", f"see {WORK}/{name}.txt", "", False))
    return r.stdout


def tool(name, *a):
    return run(name, ROOT / "build" / f"dm_{name}", *a)


def line(stage, what, found, target, ok):
    # Nothing of the kind on these journeys: not tested, which is not a pass.
    rows.append((stage, what, found, target, None if re.search(r"(^|of )0$", found) and " of 0" in f" {found}" else ok))


def number(text, pattern, default=None):
    m = re.search(pattern, text)
    return float(m[1].replace(",", "")) if m else default


def pick():
    if ROUND == 1:
        return (HERE / "round-1.tsv").read_text()
    size, longest = SIZES[ROUND]
    tool("make_journeys", CORE, SEED, "all.tsv")
    kinds = {}
    for l in open(WORK / "all.tsv"):
        f = l.split("\t")
        a, b, c, d = map(float, f[2:6])
        miles = math.hypot(a - c, (b - d) * math.cos(math.radians(a))) * 69.1
        if miles <= longest:
            kinds.setdefault(f[1], []).append(l)
    out = []
    while len(out) < size and any(kinds.values()):
        for k in sorted(kinds):
            if kinds[k] and len(out) < size:
                out.append(kinds[k].pop(len(kinds[k]) // 2))
    return "".join(out)


def main():
    shutil.rmtree(WORK, ignore_errors=True)  # nothing left over from other journeys
    WORK.mkdir(parents=True)
    began = time.time()
    J.write_text(pick())
    count = len(J.read_text().splitlines())
    guide, warnings, routing = ROOT / "tools/guidance", ROOT / "tools/warnings", ROOT / "tools/routing"

    # The routes, and the piece of raw map under them.
    tool("route_eval", CORE, "route", J, "routes.tsv")
    tool("guidance_dump", CORE, WAYS, J, SIDE, "cards.jsonl")
    again = tool("reroute_eval", CORE, WAYS, J, SIDE, "--turns", 4, "--routes", "again.jsonl")
    run("cut_map", "bash", HERE / "cut_map.sh", DATA / "roads.osm.pbf", "map.osm.pbf", "routes.tsv", "again.jsonl.nodes")
    tool("warn_eval", CORE, WAYS, J, SIDE, "drives.jsonl")
    seen = run("warnings", sys.executable, warnings / "score.py", "map.osm.pbf", DATA / "raw-facts.pkl", DATA / "camera-roads.tsv", "drives.jsonl", "--list", 20)
    n = lambda key: int(number(seen, rf"(?m)^  {re.escape(key)} (\d+)$", 0))

    if 1 in ONLY:
        right, high, low, none = (n(f"seconds, {k}") for k in ("right", "high", "low", "none"))
        line(1, "Speed limit shown is the road's", f"{100 * right / max(1, right + high + low):.1f}%", "98%", right >= 0.98 * (right + high + low))
    if 2 in ONLY:
        gps = tool("gps_check", CORE, WAYS, J, SIDE)
        for what, short in (("on the wrong road, % of the time", "GPS: on the wrong road, % of the time"), ("speed off by, mph (95%)", "GPS: speed out by, mph"), ("new routes for nothing", "GPS: new routes for nothing")):
            got = [(float(a), float(b)) for a, b in re.findall(re.escape(what) + r"\s+([\d.]+)\s+\(at most ([\d.]+)\)", gps)]
            line(2, short, f"{max((a for a, _ in got), default=99)}", f"{got[0][1] if got else '?'}", bool(got) and all(a <= b for a, b in got))
    if 3 in ONLY:
        each = {1: 5, 2: 15, 3: 60, 4: 200, 5: 400}[ROUND]
        s = run("search", sys.executable, ROOT / "tools/search/score.py", ROOT / "build/dm_search_batch", DATA / "uk.dmsearch", ROOT / "tools/search/reference/truth.json.gz", "--each", each, "--seed", SEED, "--list", 200)
        for kind, target in (("postcode", 99.5), ("postcode, Northern Ireland", 99.5), ("street and town", 98), ("house number, street and town", 95), ("town", 99), ("town, one slip", 90), ("village or suburb", 95), ("village or suburb, one slip", 90), ("named place", 95)):
            m = re.search(rf"(?m)^{re.escape(kind)}\s+(\d+)\s+[\d.]+%\s+([\d.]+)%", s)
            line(3, f"Search: {kind}", f"{m[2]}% of {m[1]}" if m else "?", f"{target}%", bool(m) and float(m[2]) >= target)
        line(3, "Search: slowest 1 in 100", f"{number(s, r'99% (\d+) ms', 9999):.0f} ms", "400 ms", number(s, r"99% (\d+) ms", 9999) <= 400)
    if 4 in ONLY:
        legal = run("legal", sys.executable, guide / "legal.py", "map.osm.pbf", "cards.jsonl", "routes.tsv", "--list", 20)
        faults = re.findall(r"(?m)^  (?!Checked)(\S.*?)\s{2,}(\d+)", legal)
        bad = sum(int(b) for _, b in faults)
        line(4, "Routes: illegal moves", str(bad), "0", bad == 0 and "Checked:" in legal)
        found = sum(l.split("\t")[1] == "1" for l in open(WORK / "routes.tsv"))
        line(4, "Routes: found", f"{found} of {count}", "all", found == count)
        if (DATA / "engines/valhalla.json").exists():
            (WORK / "asks.tsv").write_text(J.read_text())
            tool("plan_dump", CORE, WAYS, "plan", "asks.tsv", "asks.plans.jsonl")
            ask = routing / "route_ask.py"
            run("valhalla", sys.executable, ask, "valhalla", DATA / "engines", WORK, "asks.tsv")
            run("lines", sys.executable, ask, "lines", WORK, "asks")
            for who in ("dm", "valhalla"):
                tool("plan_dump", CORE, WAYS, "hold", f"{who}.lines.tsv", f"{who}.by-dm.jsonl")
            run("clock", sys.executable, ask, "clock", "valhalla", DATA / "engines", WORK, "dm", "valhalla")
            t = {(w, c): {r["id"]: r.get("day", r.get("s", 0)) for r in map(json.loads, open(WORK / f"{w}.by-{c}.jsonl"))} for w in ("dm", "valhalla") for c in ("dm", "valhalla")}
            both = [(i, t["dm", c][i] / t["valhalla", c][i]) for c in ("dm", "valhalla") for i in t["dm", c] if t["dm", c][i] and t["valhalla", c].get(i)]
            if both:
                mean = 100 * (sum(x for _, x in both) / len(both) - 1)
                worst = max(both, key=lambda x: x[1])
                line(4, "Routes: time against Valhalla, on average", f"{mean:+.1f}%", "+2%", mean <= 2)
                line(4, "Routes: the worst one against Valhalla", f"{100 * worst[1] - 100:+.0f}% ({worst[0]})", "+10%", worst[1] <= 1.10)
    if 5 in ONLY:
        turns = run("turns", sys.executable, guide / "turns_check.py", "map.osm.pbf", "cards.jsonl", "routes.tsv")
        for what, bad, of in re.findall(r"(?m)^  (\S.*?)\s+(\d+) at\s+\d+ places, of\s+([\d,]+)", turns):
            line(5, f"Turns: {what}", f"{bad} of {of}", "0", bad == "0")
    if 6 in ONLY:
        tool("voice_dump", CORE, WAYS, J, SIDE, "voice.jsonl")
        voice = run("voice", sys.executable, guide / "voice_check.py", "voice.jsonl")
        for what, bad, of in re.findall(r"(?m)^  (\S.*?)\s+(\d+) of\s+([\d,]+) \(", voice):
            line(6, f"Voice: {what}", f"{bad} of {of}", "0", bad == "0")
        screen = tool("screen_eval", CORE, WAYS, J, SIDE)
        line(6, "Voice and screen together", f"{len(re.findall(r'(?m)^  (?!ok)(MISS|BAD|no)', screen))} missed", "0", "PASS" in screen)
    if 7 in ONLY:
        # Timed from when the car is 25 m away from the route: before that nobody can know, nor in a queue.
        far = number(again, r"25 m off the route: median \d+ s, 95% within (\d+) s", 99)
        line(7, "Wrong turns: seconds to a new route once 25 m away (95%)", f"{far:.0f}", "8", far <= 8)
        for what, pattern in (("never noticed", r"not at all: (\d+)"), ("new route sets off against the car", r"against the car: (\d+)"), ("three or more new routes", r"three or more new routes: (\d+)")):
            line(7, f"Wrong turns: {what}", f"{number(again, pattern, 99):.0f}", "0", number(again, pattern, 99) == 0)
        few = max(1, 0.05 * number(again, r"(\d+) wrong turns", 0))
        soon = number(again, r"too soon to take: (\d+)", 99) + number(again, r"too soon to take: \d+; not said: (\d+)", 99)
        line(7, "Wrong turns: first new turn too soon, or not said", f"{soon:.0f} of {number(again, r'(\d+) wrong turns', 0):.0f}", f"{few:.0f}", soon <= few)
        cost = number(again, r"best there was: median \d+ s, 95% within (\d+) s", 999)
        line(7, "Wrong turns: seconds lost over the best possible (95%)", f"{cost:.0f}", "120", cost <= 120)
        legal = run("legal_again", sys.executable, guide / "legal.py", "map.osm.pbf", "again.jsonl", "again.jsonl.nodes", "--list", 20)
        bad = sum(int(b) for _, b in re.findall(r"(?m)^  (?!Checked)(\S.*?)\s{2,}(\d+)", legal))
        line(7, "Wrong turns: illegal moves on the new route", str(bad), "0", bad == 0 and "Checked:" in legal)
    if 8 in ONLY:
        must = n("camera, must, on")
        line(8, "Warnings: cameras on our road, told", f"{n('warning, right')} of {must}", "all", n("warning, right") >= must)
        line(8, "Warnings: cameras not on our road, told", str(n("warning, wrong")), "0", n("warning, wrong") == 0)
        a, b = n("lights, on"), n("lights drawn, right")
        line(8, "Warnings: traffic lights shown", f"{b} of {a}", "95%", b >= 0.95 * a)
        a, b = n("limit change, ok"), sum(int(x) for x in re.findall(r"(?m)^  limit change, (?!ok).*? (\d+)$", seen))
        line(8, "Warnings: limit changes at the sign", f"{a} of {a + b}", "95%", a >= 0.95 * (a + b))
        late = len(re.findall(r"needs \d+ m, said", seen))
        line(8, "Warnings: a lower limit said late", str(late), "0", late == 0)
    if 9 in ONLY:
        view = tool("view_eval", CORE, WAYS, J, SIDE)
        sight, car = number(view, r"last 300 yards: ([\d.]+)%", 0), number(view, r"car clear of the cards: ([\d.]+)%", 0)
        line(9, "Map: next turn in sight, last 300 yards", f"{sight}%", "99%", sight >= 99)
        line(9, "Map: car clear of the cards", f"{car}%", "100%", car >= 100)
        line(9, "Map: sudden zooms", f"{number(view, r'jumps (\d+)', 99):.0f}", "0", number(view, r"jumps (\d+)", 99) == 0)
        line(9, "Map: spins", f"{number(view, r'spins (\d+)', 99):.0f}", "0", number(view, r"spins (\d+)", 99) == 0)
    if 14 in ONLY:
        whole = tool("journey_eval", CORE, WAYS, DATA / "uk.dmsearch", J, "--roadside", SIDE, "--log", "journeys.log")
        metric = lambda k: number(whole, rf"METRIC journey\.{k} ([\d.]+)", -1)
        line(14, "Whole journeys: arrived", f"{metric('arrived_pct'):.1f}% of {metric('drives'):.0f}", "99.9%", metric("arrived_pct") >= 99.9)
        line(14, "Whole journeys: new routes for nothing", f"{metric('needless_new_routes'):.0f}", f"{max(1, count * 36 // 200)} (1 faulty drive in 200)", metric("needless_new_routes") <= max(1, metric("drives") // 200))
        # Each journey is driven some 35 times, each time with something else going wrong. Where the GPS itself is taken
        # away, or lies, the app can only guess for a while: those are counted apart.
        lost, sums = re.compile(r"outage|car-park|long-tunnel|chaos|everything|patchy|jumps|asleep"), {True: [0, 0, 0, 0], False: [0, 0, 0, 0]}
        for f in re.findall(r"(?m)^(\S+)\s+(\d+)\s+\d+\s+(\d+)\s+\d+\s+\d+/\d+\s+\d+s\s+([\d.]+)%\s+\d+s\s+[\d.]+%\s+(\d+)", whole):
            for k, x in enumerate((float(f[1]), float(f[2]), float(f[1]) * (100 - float(f[3])), float(f[4]))):
                sums[bool(lost.search(f[0]))][k] += x
        for gone, name in ((False, "GPS working"), (True, "GPS taken away")):
            drives, early, silent, wrong = sums[gone]
            silent /= max(1, drives)
            most = 1.5 if gone else 0.05
            line(14, f"Whole journeys, {name}: turns not said", f"{silent:.2f}% ({drives:.0f} drives)", f"{most}%", silent <= most)
            few = drives // 50 if gone else 0
            line(14, f"Whole journeys, {name}: 'arrived' too early, or wrong words", f"{early + wrong:.0f}", f"{few:.0f}", early + wrong <= few)

    missed, unmet = sum(r[4] is not None and not r[4] for r in rows), sum(r[4] is None for r in rows)
    text = "| Stage | Check | Found | Target | |\n|---|---|---|---|---|\n" + "".join(f"| {s} | {w} | {f} | {t} | {'not met' if ok is None else 'ok' if ok else '**look**'} |\n" for s, w, f, t, ok in rows)
    text += f"\nRound {ROUND}: {count} journeys, {len(rows)} checks, {missed} to look at, {unmet} not met on these journeys, {time.time() - began:.0f} s\n"
    (WORK / "table.md").write_text(text)
    print(text)
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
