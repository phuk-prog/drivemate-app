"""Validate identical native probe assertions and produce before/after evidence."""
import argparse
import json
import math
from pathlib import Path

def read_probe(path):
    data = {}
    total = None
    for line in Path(path).read_text().splitlines():
        fields = line.split("\t")
        if fields[0] == "TOTAL":
            if total is not None or len(fields) != 4 or fields[2] != "FAIL":
                raise ValueError(f"malformed total: {path}")
            total = (int(fields[1]), int(fields[3]))
            continue
        if len(fields) != 3 or fields[1] not in ("PASS", "FAIL") or fields[0] in data:
            raise ValueError(f"malformed or duplicate result: {line}")
        try:
            value = float(fields[2])
        except ValueError as e:
            raise ValueError(f"non-numeric observation: {line}") from e
        if not math.isfinite(value):
            if fields[1] == "PASS":
                raise ValueError(f"nonfinite passing evidence: {line}")
            value = fields[2]  # retain failing evidence safely in JSON
        data[fields[0]] = {"status": fields[1], "observation": value}
    if not data or total != (len(data), sum(x["status"] == "FAIL" for x in data.values())):
        raise ValueError(f"missing or inconsistent totals: {path}")
    return data

def compare(before_paths, after_paths):
    def collect(paths):
        output = {}
        for p in paths:
            rows = read_probe(p)
            if output.keys() & rows.keys():
                raise ValueError("duplicate case ID across probes")
            output.update(rows)
        return output
    before, after = collect(before_paths), collect(after_paths)
    if before.keys() != after.keys():
        raise ValueError("before and after did not run the identical case set")
    results = []
    for case, b in before.items():
        a = after[case]
        change = ("IMPROVED" if b["status"] == "FAIL" and a["status"] == "PASS" else
                  "REGRESSED" if b["status"] == "PASS" and a["status"] == "FAIL" else
                  "UNCHANGED_PASS" if a["status"] == "PASS" else "REMAINING_FAILURE")
        results.append({"case_id": case, "before": b, "after": a, "change": change})
    return results

def main():
    p = argparse.ArgumentParser()
    p.add_argument("--before", nargs="+", required=True)
    p.add_argument("--after", nargs="+", required=True)
    p.add_argument("--before-sha", required=True)
    p.add_argument("--after-sha", required=True)
    p.add_argument("--output", required=True, type=Path)
    a = p.parse_args()
    rows = compare(a.before, a.after)
    counts = {k: sum(r["change"] == k for r in rows) for k in
              ("IMPROVED", "REGRESSED", "UNCHANGED_PASS", "REMAINING_FAILURE")}
    evidence = {"stage": "05.01", "finding": "F-05.01-0001", "alias": "DM-GPS-001",
                "scope": "native synthetic assertions; not real driver, Android integration or hardware",
                "before_sha": a.before_sha, "after_sha": a.after_sha, "counts": counts,
                "results": rows}
    a.output.write_text(json.dumps(evidence, indent=2, allow_nan=False) + "\n")
    print(json.dumps(counts))
    return 1 if counts["REGRESSED"] or counts["REMAINING_FAILURE"] or not counts["IMPROVED"] else 0
if __name__ == "__main__":
    raise SystemExit(main())
