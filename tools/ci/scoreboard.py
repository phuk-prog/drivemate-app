#!/usr/bin/env python3
"""The 28 targets of the master plan in one table, from what this run measured. By hand are only rows 20 and 27 and the reason why a target cannot be
measured here: battery, heat, real GPS and real cars need a real phone, and those rows say so. A target is never waved through.

  scoreboard.py FOLDER [CATALOGUE.json] > scoreboard.md

FOLDER holds the logs of the routing job: roadkey.log beside.log gpscheck.log reroute.log journeys.out section.log search.log
"""
import json
import pathlib
import re
import subprocess
import sys

here = pathlib.Path(sys.argv[1])
root = pathlib.Path(__file__).resolve().parents[2]


def find(name, pattern, group=1):
    f = here / name
    m = re.search(pattern, f.read_text(errors="replace"), re.M | re.S) if f.exists() else None
    return float(m.group(group)) if m else None


MET, STRETCH, MISSED, PHONE, NONE = "Met", "Met, and the best mark", "**Missed**", "Not tested: needs a real phone", "Not measured in this run"
rows = []


def row(n, what, least, best, value, low_is_good, show, note, how=""):
    """`value` held against the two marks; None: this run did not measure it, which is never a pass."""
    if value is None:
        return rows.append((n, what, NONE, "", note))
    ok = (lambda mark: value <= mark) if low_is_good else (lambda mark: value >= mark)
    rows.append((n, what, (STRETCH if best is not None and ok(best) else MET if ok(least) else MISSED) + how, show.format(value), note))


def untested(n, what, note="", why=PHONE):
    rows.append((n, what, why, "", note))


untested(1, "Cold start under 1.5 s")
untested(2, "100-mile route under 1.5 s", "On a computer planning takes a few thousandths of a second")
plan = find("reroute.log", r"planning took: .*?99% within (\d+) ms")
untested(3, "New route within 2 s of leaving", "" if plan is None else f"On a computer planning one takes {plan:.0f} ms at most (99%)")
key = find("journeys.out", r"METRIC journey\.search_ms_p99 ([\d.]+)")
untested(4, "Postcode search under 250 ms", "" if key is None else f"On a computer a key press takes {key:.0f} ms at most (99%)")
row(5, "Lanes right on 92%", 92, 97, find("roadkey.log", r"^right\s+\d+\s+([\d.]+)%"), False, "{:.1f}%", "117 junctions read from photos; the target asks for 200, with roundabouts", ", on a smaller test")
untested(6, "Live arrival time within 8%", "The app now keeps its own record of real drives", "Not tested: needs 30 days of real drives")
half = find("gpscheck.log", r"tunnels, steady speed:.*?at the exit off by ([\d.]+) m \(half\)")
share = find("gpscheck.log", r"tunnels, steady speed:.*?([\d.]+)% of the tunnel \(95%\)")
row(7, "Tunnel drift under 40 m a km", 40, 15, None if share is None else share * 10, True, "{:.0f} m a km (95%)",
    "Simulated, without the motion sensors" + ("" if half is None else f"; half of them are within {half:.0f} m at the exit"), ", simulated")
for n, what in ((8, "45 pictures a second in bends"), (9, "Battery 12% an hour at most"), (10, "Phone at 41 degrees at most")):
    untested(n, what)
size = None
if len(sys.argv) > 2 and pathlib.Path(sys.argv[2]).exists():
    pins = json.loads((root / "data-versions.json").read_text())
    packs = json.loads(pathlib.Path(sys.argv[2]).read_text()).get("packs", [])
    core = sum(f.stat().st_size for f in here.glob("core/uk.dmcore*"))
    if packs and core:
        size = (core + pins["search"]["raw_bytes"] + sum(p["bytes"] for p in packs)) / 1e9
row(11, "All of the UK in 1.8 GB", 1.8, 1.3, size, True, "{:.1f} GB", "Every region with routes and search; most people need one or two regions")
untested(12, "2 MB an hour online at most")
untested(13, "95% of rat-runs refused", "", "Not measured: the 50 trap routes are not made yet")
row(14, "Average speed within 0.5 mph", 0.5, 0.2, find("section.log", r"^plain\s.*?95% ([\d.]+)"), True, "{:.2f} mph (95%)", "The UK's mapped sections", ", simulated")
untested(15, "A correction works within 60 s", "A test puts one in place at once; not timed on a phone")
untested(16, "Under 2% of Bluetooth prompts cut", "", "Not tested: needs 10 real cars")
untested(17, "Music back within 1 s")
deps = (root / "gradle/libs.versions.toml").read_text() + (root / "app/build.gradle.kts").read_text()
bad = re.findall(r"(?i)firebase|crashlytics|admob|play-services-ads|facebook|appsflyer|adjust\.sdk|amplitude|mixpanel|segment\.analytics|sentry|bugsnag", deps)
row(18, "No adverts or trackers", 0, 0, float(len(bad)), True, "{:.0f} found", "By the libraries the app asks for")
untested(19, "99.8% of drives without a crash", "", "Not tested: needs many real drives")
rows.append((20, "Online cost a user near nothing", MET, "$0", "No service of ours is asked; keys are the driver's own"))
untested(21, "New map format in 70% of the time", "", "Not built: it must first show a gain")
untested(22, "Under 2 pauses a minute from tidying memory", "The app counts it itself: in Settings, and in the drive log")
untested(23, "City GPS within 3.5 m")
row(24, "On the wrong road under 1% of the time", 1.0, 0.1, find("gpscheck.log", r"usual phone.*?on the wrong road, % of the time\s+([\d.]+)"), True, "{:.2f}%",
    "Simulated whole drives" + (lambda x: "" if x is None else f"; {x:.1f}% in the half mile round a slip road, half of those drives taking it by mistake")(find("beside.log", r"on the wrong road ([\d.]+)% of the time")), ", simulated")
untested(25, "Trip back within 2.5 s of a crash", "Recovery is tested; the time on a phone is not")
untested(26, "No heat warning in an hour at 32 degrees")
rows.append((27, "Map updates never leave a broken map", "Tested in the app's own tests", "", "Cut-off, damaged, half and faulty maps all go back to the one before"))
untested(28, "90% of spoken commands understood", "The words are tested, not the listening")

sha = subprocess.run(["git", "-C", str(root), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
data = json.loads((root / "data-versions.json").read_text())["routing_core"]["release"]
count = lambda s: sum(r[2].startswith(s) for r in rows)
print(f"# DriveMate scoreboard\n\nApp {sha}, roads {data}.\n")
met = count("Met") + count("Tested")
print(f"Met: {met} of 28, most of them in simulation. Missed: {count(MISSED)}. Not tested, not built or not measured: {28 - met - count(MISSED)}.\n")
print("| | Target | Result | Measured | About it |\n|---|---|---|---|---|")
for r in rows:
    print("| " + " | ".join(str(x) for x in r) + " |")
assert [r[0] for r in rows] == list(range(1, 29))
