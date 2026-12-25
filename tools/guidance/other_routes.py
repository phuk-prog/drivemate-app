#!/usr/bin/env python3
"""other_routes.py WORK_FOLDER ENGINE...: the ways other engines choose, thinned to a point every 150 m or so, for
tomtom_route.py to time them by the same clock as ours. Writes tools/guidance/reference/other-routes.jsonl.gz.

From engine_race.py's files. Roads (c) OpenStreetMap contributors, ODbL 1.0."""
import gzip
import json
import sys
from pathlib import Path

from tomtom_route import chosen_journeys, metres

work = Path(sys.argv[1])
want = {r[0] for r in chosen_journeys(40)}
with gzip.GzipFile(Path(__file__).with_name("reference") / "other-routes.jsonl.gz", "wb", mtime=0) as out:
    for engine in sys.argv[2:]:
        for line in open(work / f"{engine}.routes.jsonl"):
            r = json.loads(line)
            if r["id"] not in want:
                continue
            keep, p = [r["points"][0]], r["points"]
            for q in p[1:-1]:
                if metres(keep[-1], q) >= 150:
                    keep.append(q)
            keep.append(p[-1])
            out.write((json.dumps({"engine": engine, "id": r["id"], "m": round(r["m"]), "points": [[round(a, 5), round(b, 5)] for a, b in keep]}, separators=(",", ":")) + "\n").encode())
