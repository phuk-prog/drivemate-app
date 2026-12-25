#!/usr/bin/env python3
"""fetch_core.py OUT_DIR: downloads the published UK routing core (release 5, the one phones use today),
checking the manifest against its pinned SHA-256, and each part and whole file against the manifest."""
import gzip
import hashlib
import json
import os
import sys
import urllib.request

VERSIONS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data-versions.json")
with open(VERSIONS) as _f:
    _core = json.load(_f)["routing_core"]
RELEASE = _core["release"]
MANIFEST_SHA256 = _core["manifest_sha256"]
BASE = f"https://github.com/{_core['repo']}/releases/download/{RELEASE}/"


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
