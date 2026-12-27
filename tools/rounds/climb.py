#!/usr/bin/env python3
"""climb.py --data FOLDER --build FOLDER [--from LEVEL] [--to LEVEL] [--only LEVEL] [--seed S] [--work FOLDER]: one test from start to end.

Every level drives journeys the ones below have not, longer and with more going wrong, and every check looks at all of them:
  1   60 hard places (tools/rounds/hard.tsv): roundabouts in a row, splits, tunnels, roads side by side, one-ways
  2  200 new ones, up to 15 miles      3  500, up to 40 miles      4  1,000, any length
Each is driven with 16 kinds of GPS and, up to 60 km, 36 kinds of trouble. It stops at the first level with a fault, says which,
and keeps the journeys that show it (WORK/faults.tsv), so that a fix can be tried on those alone (--journeys FILE) before the
level is driven again. What a level found is judged against the marks below; one of the "never" kind is a fault by itself.
FOLDER holds what tools/rounds/round.py asks for.
"""
import re
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent
LEVELS = {1: (60, 0), 2: (200, 15), 3: (500, 40), 4: (1000, 1000)}


def opt(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


DATA, BUILD = Path(opt("--data", "/tmp/dm-round")).resolve(), Path(opt("--build", "build")).resolve()
WORK = Path(opt("--work", "/tmp/dm-climb")).resolve()
SEED = int(opt("--seed", 100))
CORE, WAYS = DATA / "uk.dmcore", DATA / "uk.dmcore.ways"
SIDE = f"{opt(chr(45)*2+'cameras', DATA / 'uk-cameras.tsv')},{DATA}/uk-lanes.tsv"
# Checks of single things: at most this many in a hundred. 0: never.
MOST = {"left and right": 0, "missed turn": 0.5, "nothing to do": 1, "one junction twice": 2, "exit number": 1, "no exit number": 0, "mini-roundabout": 5, "road name": 1, "slip road": 0, "lit lane": 2,
        "lanes not shown": 5, "said before the junction": 0, "time to act, town": 2, "time to act, fast road": 2, "last word in time": 1, "early call": 1, "reminder missing": 5, "reminder muddled": 0,
        "reminder place": 1, "under 1.5 s apart": 0, "starts before the last is done": 0.5, "said twice": 0.2, "units and UK English": 0, "names said properly": 0.1, "distance": 0.5}


def main():
    levels = [int(opt("--only"))] if opt("--only") else range(int(opt("--from", 1)), int(opt("--to", 4)) + 1)
    for level in levels:
        if climb(level):
            return 1
    print("\nTop of the climb: no faults.")
    return 0


def climb(level):
    work = WORK / str(level)
    work.mkdir(parents=True, exist_ok=True)
    journeys, began, rows, shown = work / "journeys.tsv", time.time(), [], {}
    given = opt("--journeys")

    def run(name, *command):
        r = subprocess.run([str(x) for x in command], cwd=work, capture_output=True, text=True)
        (work / f"{name}.txt").write_text(r.stdout + r.stderr)
        if r.returncode < 0 or r.returncode > 1:
            rows.append((f"{name} did not run", "", "", False))
        return r.stdout

    tool = lambda name, *a: run(name, BUILD / f"dm_{name}", *a)
    if given:
        journeys.write_text(Path(given).read_text())
    elif level == 1:
        journeys.write_text((HERE / "hard.tsv").read_text())
    else:
        pick(level, work, journeys)
    count = len(journeys.read_text().splitlines())
    guide = TOOLS / "guidance"
    tool("route_eval", CORE, "route", journeys, "routes.tsv")
    found = sum(l.split("\t")[1] == "1" for l in open(work / "routes.tsv"))
    rows.append(("a route is found", f"{found} of {count}", "all", found == count))
    tool("guidance_dump", CORE, WAYS, journeys, SIDE, "cards.jsonl")
    again = tool("reroute_eval", CORE, WAYS, journeys, SIDE, "--turns", 4, "--routes", "again.jsonl", *(["--max-km", 60] if level > 2 else []))
    run("cut_map", "bash", HERE / "cut_map.sh", DATA / "roads.osm.pbf", "map.osm.pbf", "routes.tsv", "again.jsonl.nodes")

    for name, dump, nodes in (("legal", "cards.jsonl", "routes.tsv"), ("legal_again", "again.jsonl", "again.jsonl.nodes")):
        said = run(name, sys.executable, guide / "legal.py", "map.osm.pbf", dump, nodes, "--list", 50)
        for what, bad in re.findall(r"(?m)^(?!Checked)(\S.*?): (\d+) at \d+ places", said):
            rows.append((("" if name == "legal" else "after a wrong turn: ") + what, bad, "0", bad == "0"))
        if "Checked:" not in said:
            rows.append((f"{name} checked nothing", "", "", False))
    for name, command in (("turns", ("turns_check.py", "map.osm.pbf", "cards.jsonl", "routes.tsv")), ("voice", ("voice_check.py", "voice.jsonl"))):
        if name == "voice":
            tool("voice_dump", CORE, WAYS, journeys, SIDE, "voice.jsonl")
        said = run(name, sys.executable, guide / command[0], *command[1:])
        for what, bad, of in re.findall(r"(?m)^  (\S.*?)\s+(\d+) (?:at\s+\d+ places, )?of\s+([\d,]+)", said):
            if what not in MOST:
                continue
            of = int(of.replace(",", ""))
            ok = int(bad) <= MOST[what] * of / 100 if of >= 100 else int(bad) <= (1 if MOST[what] else 0)
            rows.append((what, f"{bad} of {of}", f"{MOST[what]}%", ok if of else None))
            if int(bad):
                shown[what] = run(f"list-{what}", sys.executable, guide / command[0], *command[1:], "--list", what)
    for name, a in (("gps_check", ()), ("track_eval", ("--max-km", 40)), ("beside_eval", ()), ("screen_eval", ()), ("steady_eval", ())):
        side = () if name == "steady_eval" else (DATA / "uk-cameras.tsv" if name == "beside_eval" else SIDE,)
        said = tool(name, CORE, *(() if name == "steady_eval_" else (WAYS,)), journeys, *side, *a)
        missed = re.findall(r"(?m)^\s*(?:TARGET MISSED:?|MISSED)\s+(.*)$", said)
        rows.append((name.replace("_eval", "").replace("_check", ""), "; ".join(missed) or "all marks met", "", not missed and bool(said)))
    rows.append(("wrong turns", "; ".join(re.findall(r"TARGET MISSED:? (.*)", again)) or "all marks met", "", "TARGET MISSED" not in again and bool(again)))
    whole = tool("journey_eval", CORE, WAYS, DATA / "uk.dmsearch", journeys, "--max-km", 60, "--roadside", SIDE, "--log", "journeys.log")
    # Where the GPS itself is taken away, or lies, the app can only guess for a while: those are counted apart, as in round.py.
    lost, sums = re.compile(r"outage|car-park|long-tunnel|chaos|everything|patchy|jumps|asleep"), {True: [0, 0, 0, 0], False: [0, 0, 0, 0]}
    for f in re.findall(r"(?m)^(\S+)\s+(\d+)\s+\d+\s+(\d+)\s+(\d+)\s+\d+/\d+\s+\d+s\s+([\d.]+)%", whole):
        t = sums[bool(lost.search(f[0]))]
        for k, x in enumerate((int(f[1]), int(f[2]), int(f[3]), int(f[1]) * (100 - float(f[4])))):
            t[k] += x
    for gone, name, silent, early, most in ((False, "GPS working", 0.3, 0, 0.5), (True, "GPS taken away", 1.5, 1, 1)):
        d, e, false, dumb = sums[gone]
        rows.append((f"drives, {name}: turns not said", f"{dumb / max(1, d):.2f}% of {d} drives", f"{silent}%", dumb <= silent * d and d > 0))
        rows.append((f"drives, {name}: arrived too early", str(e), f"{early * d // 200}", e <= early * d // 200 and d > 0))
        rows.append((f"drives, {name}: new routes for nothing", f"{false} of {d}", f"{most}%", false <= most * d / 100 and d > 0))
    for m in re.findall(r"TARGET MISSED: (.*)", whole):
        if not re.search("turns spoken|for nothing", m):
            rows.append(("whole journeys", m, "", False))
    summary = re.search(r"(?m)^all: .*$", whole)
    rows.append(("whole journeys, drives", re.sub(r"^all: ", "", summary[0])[:230] if summary else "none", "", bool(summary) and not summary[0].startswith("all: 0 drives")))

    faults = [r for r in rows if r[3] is False]
    # The journeys that show a fault of the counted kind.
    ids = set()
    for what, text in shown.items():
        if any(r[0] == what and r[3] is False for r in rows):
            ids |= {l.split()[0] for l in text.splitlines() if l.startswith("    ") and len(l.split()) > 1}
    (work / "faults.tsv").write_text("".join(l for l in open(journeys) if l.split("\t")[0] in ids))
    table = "".join(f"| {a} | {b} | {c} | {'not met' if ok is None else 'ok' if ok else '**FAULT**'} |\n" for a, b, c, ok in rows)
    (work / "table.md").write_text(f"| Check | Found | Most | |\n|---|---|---|---|\n{table}")
    print(f"\nLEVEL {level}: {count} journeys, {time.time() - began:.0f} s, {len(faults)} faults")
    for a, b, c, ok in rows:
        if ok is False or "--all" in sys.argv:
            print(f"  {'ok   ' if ok else 'FAULT' if ok is False else 'none '} {a}: {b}" + (f" (at most {c})" if c else ""))
    return len(faults)


def pick(level, work, journeys):
    """New journeys of every kind in equal shares, none from a level below."""
    size, longest = LEVELS[level]
    rows, seed = {}, SEED + 1000 * level
    for k in range(6):
        subprocess.run([str(BUILD / "dm_make_journeys"), str(CORE), str(seed + k), "all.tsv"], cwd=work, check=True, capture_output=True)
        for l in open(work / "all.tsv"):
            f = l.split("\t")
            miles = ((float(f[2]) - float(f[4])) ** 2 + ((float(f[3]) - float(f[5])) * 0.6) ** 2) ** 0.5 * 69.1
            if 0.5 < miles <= longest:
                rows.setdefault(f[1], []).append("\t".join([f"{f[0]}-{seed + k}"] + f[1:]))
    out = []
    while len(out) < size and any(rows.values()):
        for kind in sorted(rows):
            if rows[kind] and len(out) < size:
                out.append(rows[kind].pop(0))
    journeys.write_text("".join(out))


if __name__ == "__main__":
    sys.exit(main())
