#!/usr/bin/env python3
"""fetch_core.py OUT_DIR: downloads the published UK routing core (release 5, the one phones use today),
checking the manifest against its pinned SHA-256, and each part and whole file against the manifest."""
import gzip
import hashlib
import json
import os
import sys
import urllib.request

RELEASE = "routing-core-5-20261202T105716Z-7d3fb1d7c0d7"
MANIFEST_SHA256 = "6ef47a7f273ebd48084c4b84d1efd41b4729451410e2c3091939f76b236a139d"
BASE = f"https://github.com/phuk-prog/Drivemate-map/releases/download/{RELEASE}/"


def get(url):
    return urllib.request.urlopen(url, timeout=300).read()


def main():
    out_dir = sys.argv[1]
    os.makedirs(out_dir, exist_ok=True)
    manifest = get(BASE + "routing-core.json")
    if hashlib.sha256(manifest).hexdigest() != MANIFEST_SHA256:
        raise SystemExit("routing-core.json does not match the pinned hash")
    for f in json.loads(manifest)["files"]:
        target = os.path.join(out_dir, f["name"])
        if os.path.exists(target) and os.path.getsize(target) == f["bytes"]:
            print("already have", f["name"])
            continue
        h = hashlib.sha256()
        with open(target + ".part", "wb") as out:
            for part in f["parts"]:
                raw = get(BASE + part["name"])
                if hashlib.sha256(raw).hexdigest() != part["sha256"]:
                    raise SystemExit(part["name"] + " damaged")
                data = gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw
                h.update(data)
                out.write(data)
        if h.hexdigest() != f["sha256"]:
            raise SystemExit(f["name"] + " damaged")
        os.replace(target + ".part", target)
        print("verified", f["name"], f["bytes"], "bytes")


if __name__ == "__main__":
    main()
