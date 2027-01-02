"""shrink.py OUT_DIR BATCH.jsonl...: keeps what score.py needs of a judged batch, a fiftieth of its size. The seed in the name makes it again in full."""
import json
import os
import sys

for path in sys.argv[2:]:
    with open(os.path.join(sys.argv[1], os.path.basename(path)), "w") as f:
        for line in open(path):
            d = json.loads(line)
            for k in ("updateMs", "filterMs", "headingErr", "speedErr"):
                v = sorted(d.get(k, []))
                d[k] = [v[int(i / 20 * (len(v) - 1))] for i in range(21)] if v else []
            d.pop("placeErr", None)
            keep = []
            for r in d.get("routes", [])[:1]:
                steps = r["steps"]
                pts = [r["points"][s["point"]] for s in steps]
                keep.append({"kind": r["kind"], "km": r["km"], "seconds": r["seconds"], "points": pts, "steps": [dict(s, point=i) for i, s in enumerate(steps)]})
            d["routes"] = keep
            f.write(json.dumps(d, separators=(",", ":")) + "\n")
