#!/usr/bin/env python3
"""compare_old.py NEW_STEPS.tsv [--show N]

Compares DriveMate's new guidance with the previous app's on the same routes (the routes are identical, see
docs/ROUTING.md). Steps are matched by position along the route (within 40 m). Reports:
  - roundabout exit numbers: where both give one, do they agree?
  - turn direction: where both give a step, do they say the same side?
  - steps only the previous app gave (by type), and steps only the new one gives.
Old types: TURN_*, BEAR_*, SHARP_*, KEEP_*, MOTORWAY_EXIT_*, MERGE_*, ROUNDABOUT*, CONTINUE, STRAIGHT, DESTINATION.
The previous app's steps are in reference/previous-app-steps.tsv. Exits non-zero if roundabout exit numbers agree on
fewer than 99% or turn sides on fewer than 98% of the junctions both give."""
import collections
import os
import sys


def side_old(t):
    if t.endswith("_LEFT") or t == "ROUNDABOUT_LEFT":
        return "left"
    if t.endswith("_RIGHT") or t == "ROUNDABOUT_RIGHT":
        return "right"
    return "none"


def side_new(t):
    return "left" if "left" in t else "right" if "right" in t else "none"


def main():
    new = collections.defaultdict(list)
    for line in open(sys.argv[1]):
        f = line.rstrip("\n").split("\t")
        new[f[0]].append({"at": int(f[1]), "type": f[2], "exit": int(f[3]), "text": f[8],
                          "pos": (float(f[9]), float(f[10]))})
    # The previous app left out the ways into retail parks and services. Where the two differ, a third engine decides
    # (reference/valhalla.tsv): a changed number only passes if that engine gives it too.
    third = collections.defaultdict(list)
    here = os.path.dirname(os.path.abspath(__file__))
    for line in open(os.path.join(here, "reference", "valhalla.tsv")):
        f = line.rstrip("\n").split("\t")
        if len(f) == 5 and f[1] == "R":
            third[f[0]].append((float(f[2]), float(f[3]), int(f[4])))

    def confirmed(rid, t):
        la, lo = t["pos"]
        return any(abs(a - la) < 0.0003 and abs(b - lo) < 0.0004 and e == t["exit"] for a, b, e in third[rid])

    old = collections.defaultdict(lambda: {"ok": True, "steps": []})
    for line in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "reference", "previous-app-steps.tsv")):
        if line.startswith("#"):
            continue
        f = line.rstrip("\n").split("\t")
        old[f[0]]["steps"].append({"at_m": int(f[1]), "type": f[2], "exit": int(f[3]), "text": f[4]})
    show = int(sys.argv[sys.argv.index("--show") + 1]) if "--show" in sys.argv else 0

    rb_both = rb_same = 0
    side_both = side_same = 0
    only_old = collections.Counter()
    only_new = collections.Counter()
    examples = collections.defaultdict(list)
    total_old = total_new = 0
    for rid, row in old.items():
        if not row.get("ok") or rid not in new:
            continue
        o = [s for s in row["steps"] if s["type"] not in ("ROUNDABOUT_EXIT", "DESTINATION")]
        n = [s for s in new[rid] if s["type"] not in ("depart", "arrive")]
        total_old += len(o)
        total_new += len(n)
        used = set()
        for s in o:
            match = None
            for k, t in enumerate(n):
                if k not in used and abs(t["at"] - s["at_m"]) <= 40:
                    match = k
                    break
            if match is None:
                only_old[s["type"]] += 1
                examples[s["type"]].append(f"{rid} @{s['at_m']}: {s['text']}")
                continue
            used.add(match)
            t = n[match]
            if s["type"] == "ROUNDABOUT" and s.get("exit") and t["type"] == "roundabout" and t["exit"]:
                rb_both += 1
                same = s["exit"] == t["exit"] or confirmed(rid, t)
                rb_same += same
                if not same:
                    examples["EXIT MISMATCH"].append(f"{rid} @{s['at_m']}: old {s['exit']}, new {t['exit']}: {t['text']}")
            elif side_old(s["type"]) != "none" and side_new(t["type"]) != "none":
                side_both += 1
                side_same += side_old(s["type"]) == side_new(t["type"])
                if side_old(s["type"]) != side_new(t["type"]):
                    examples["SIDE MISMATCH"].append(f"{rid} @{s['at_m']}: old '{s['text']}', new '{t['text']}'")
        for k, t in enumerate(n):
            if k not in used:
                only_new[t["type"]] += 1
                examples["new " + t["type"]].append(f"{rid} @{t['at']}: {t['text']}")

    print(f"Steps (not counting start, arrival, 'exit the roundabout'): previous app {total_old}, new {total_new}")
    print(f"Roundabout exit numbers, both given: {rb_both}, the same or confirmed by a third engine: {rb_same} ({100 * rb_same / max(1, rb_both):.1f}%)")
    print(f"Turn side, both given: {side_both}, agree: {side_same} ({100 * side_same / max(1, side_both):.1f}%)")
    print("Only the previous app:", dict(only_old.most_common()))
    print("Only the new guidance:", dict(only_new.most_common()))
    failed = []
    if rb_same < 0.99 * rb_both:
        failed.append("roundabout exit numbers agree on at least 99%")
    if side_same < 0.98 * side_both:
        failed.append("turn sides agree on at least 98%")
    if show:
        for k, v in examples.items():
            print(f"\n== {k} ({len(v)})")
            for e in v[:show]:
                print("  " + e)
    if failed:
        print("TARGET MISSED: " + "; ".join(failed))
        sys.exit(1)
    print("PASS")


if __name__ == "__main__":
    main()
