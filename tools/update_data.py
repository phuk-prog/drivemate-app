#!/usr/bin/env python3
"""update_data.py routing_core|overview_map|search RELEASE: point the app at another published data release.

Reads the sizes and SHA-256 values from the release's own list and writes them to data-versions.json, the only file
to change. Nothing is typed by hand. Open a pull request with the result: CI runs every check on the new data.

update_data.py check: every entry still matches what its release publishes."""
import hashlib
import json
import sys
import urllib.request
from pathlib import Path

FILE = Path(__file__).resolve().parent.parent / "data-versions.json"
LIST = {"routing_core": "routing-core.json", "overview_map": "map-packs.json", "search": "search.json"}


def entry(section, old, release):
    url = f"https://github.com/{old['repo']}/releases/download/{release}/{LIST[section]}"
    raw = urllib.request.urlopen(url, timeout=60).read()
    m = json.loads(raw)
    new = dict(old, release=release)
    if section == "routing_core":
        new["manifest_sha256"] = hashlib.sha256(raw).hexdigest()
        new["download_bytes"] = sum(p["bytes"] for f in m["files"] for p in f["parts"])
    elif section == "overview_map":
        pack = next(p for p in m["packs"] if p.get("bundled"))
        if pack["urls"][0].split("/")[-2:] != [release, old["file"]]:
            raise SystemExit(f"{release} does not hold its own {old['file']}: it points to {pack['urls'][0]}")
        new["sha256"] = pack["sha256"]
    else:
        new.update(gz_sha256=m["sha256"], gz_bytes=m["bytes"], raw_sha256=m["raw_sha256"], raw_bytes=m["raw_bytes"])
    return new


def main(args):
    pins = json.loads(FILE.read_text())
    if args == ["check"]:
        wrong = [s for s in LIST if entry(s, pins[s], pins[s]["release"]) != pins[s]]
        raise SystemExit(f"Does not match its release: {', '.join(wrong)}" if wrong else print("All entries match."))
    if len(args) != 2 or args[0] not in LIST:
        raise SystemExit(__doc__)
    pins[args[0]] = entry(args[0], pins[args[0]], args[1])
    FILE.write_text(json.dumps(pins, indent=2) + "\n")
    print(json.dumps(pins[args[0]], indent=2))


if __name__ == "__main__":
    main(sys.argv[1:])
