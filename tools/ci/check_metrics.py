#!/usr/bin/env python3
"""Compare the METRIC lines a test tool prints with a baseline, and say what got better or worse.

Usage:
  check_metrics.py RUN_OUTPUT BASELINE.json            compare; exit 1 if any metric got worse beyond its tolerance
  check_metrics.py RUN_OUTPUT BASELINE.json --update   write the run's values into the baseline (after a reviewed change)

Each baseline entry: {"value": x, "better": "higher" | "lower" | "exact", "tolerance": t}.
A metric in the run but not in the baseline is reported as NEW; one in the baseline but not in the run is MISSING
(MISSING fails the check, so a metric cannot quietly disappear).
"""
import json
import re
import sys

METRIC = re.compile(r"^METRIC\s+(\S+)\s+(-?[0-9.]+)\s*$")


def read_run(path):
    values = {}
    with open(path) as f:
        for line in f:
            m = METRIC.match(line.strip())
            if m:
                values[m.group(1)] = float(m.group(2))
    return values


def judge(entry, now):
    base, better, tol = entry["value"], entry["better"], entry.get("tolerance", 0.0)
    if better == "exact":
        return "SAME" if now == base else "WORSE"
    delta = now - base if better == "higher" else base - now  # positive = better
    if delta > tol + 1e-9:
        return "BETTER"
    if delta < -tol - 1e-9:
        return "WORSE"
    return "SAME"


def main(argv):
    if len(argv) < 3:
        print(__doc__)
        return 2
    run_path, base_path = argv[1], argv[2]
    update = "--update" in argv
    run = read_run(run_path)
    if not run:
        print(f"no METRIC lines in {run_path}: the test tool did not finish")
        return 1
    with open(base_path) as f:
        base = json.load(f)

    if update:
        for name, value in run.items():
            entry = base.get(name, {"better": "exact", "tolerance": 0.0})
            entry["value"] = value
            base[name] = entry
        with open(base_path, "w") as f:
            json.dump(base, f, indent=2, sort_keys=True)
            f.write("\n")
        print(f"baseline updated: {len(run)} metrics in {base_path}")
        return 0

    worse, better, same = [], [], []
    print(f"{'metric':40s} {'baseline':>10s} {'now':>10s}  result")
    for name in sorted(set(base) | set(run)):
        if name not in run:
            print(f"{name:40s} {base[name]['value']:10.2f} {'-':>10s}  MISSING")
            worse.append(f"{name}: missing from this run")
            continue
        if name not in base:
            print(f"{name:40s} {'-':>10s} {run[name]:10.2f}  NEW (add it with --update)")
            continue
        verdict = judge(base[name], run[name])
        print(f"{name:40s} {base[name]['value']:10.2f} {run[name]:10.2f}  {verdict}")
        if verdict == "WORSE":
            worse.append(f"{name}: {base[name]['value']:g} -> {run[name]:g} (better is {base[name]['better']})")
        elif verdict == "BETTER":
            better.append(f"{name}: {base[name]['value']:g} -> {run[name]:g}")

    if better:
        print("\nBetter than the baseline (run with --update once reviewed):")
        for line in better:
            print("  " + line)
    if worse:
        print("\nWorse than the baseline:")
        for line in worse:
            print("  " + line)
        return 1
    print("\nNo metric got worse.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
