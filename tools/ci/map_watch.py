#!/usr/bin/env python3
"""Looks at the published maps from outside, as a phone does. Exit 1 and the reasons (in OUT.md) when phones would be let down.

map_watch.py OUT.md

Run daily by .github/workflows/map-watch.yml. It lives in this repository and not beside the map job, so it still speaks
up when that job is broken, switched off or deleted.
"""
import datetime
import json
import sys
import urllib.error
import urllib.request

URL = "https://github.com/phuk-prog/Drivemate-map/releases/download/"
LISTS = (("roads and routes", "routing-latest/routing.json"), ("map pictures", "map-packs-latest/map-packs.json"))
OLDEST = 6    # days; one is made every Monday, Wednesday and Friday


def fetch(url):
    with urllib.request.urlopen(url, timeout=60) as r:
        return r.read()


def size(url):
    # One byte, not a HEAD request: the servers behind GitHub's downloads refuse those.
    with urllib.request.urlopen(urllib.request.Request(url, headers={"Range": "bytes=0-0"}), timeout=60) as r:
        return int(r.headers["Content-Range"].rsplit("/", 1)[1]) if r.status == 206 else int(r.headers["Content-Length"])


def files(listing):
    """Every file a phone may ask for: (address, bytes)."""
    for f in listing.get("files", []):
        yield from ((listing["base"] + p["name"], p["bytes"]) for p in f["parts"])
    for p in listing.get("packs", []):
        yield p["urls"][0], p["bytes"]
    yield from ((s["url"], s["bytes"]) for s in listing.get("steps", []))


def look(today, fetch=fetch, size=size):
    why = []
    for what, path in LISTS:
        try:
            listing = json.loads(fetch(URL + path))
            day = datetime.date.fromisoformat(listing.get("date") or listing["version"])
        except (OSError, ValueError, KeyError) as e:
            why.append(f"The list of {what} cannot be read: {e}")
            continue
        if (today - day).days > OLDEST:
            why.append(f"The newest {what} are from {day}, {(today - day).days} days ago. The map job may have stopped.")
        for url, want in files(listing):
            try:
                got = size(url)
            except OSError as e:
                got = e
            if got != want:
                why.append(f"{url.removeprefix(URL)} should be {want} bytes: {got}")
    return why


def test():
    day = datetime.date(2026, 12, 23)
    good = {URL + LISTS[0][1]: {"date": "2026-12-20", "base": "b/", "files": [{"parts": [{"name": "x", "bytes": 5}]}], "steps": []},
            URL + LISTS[1][1]: {"version": "20261220", "packs": [{"urls": ["p"], "bytes": 7}]}}
    sizes = {"b/x": 5, "p": 7}
    read = lambda url: json.dumps(good[url])
    assert look(day, read, sizes.get) == []
    assert len(look(day + datetime.timedelta(days=9), read, sizes.get)) == 2
    sizes["p"] = 6
    assert "should be 7 bytes" in look(day, read, sizes.get)[0]
    def gone(url):
        raise urllib.error.URLError("not found")
    assert len(look(day, gone, sizes.get)) == 2


if __name__ == "__main__":
    test()
    reasons = look(datetime.date.today())
    text = "The published maps are in order." if not reasons else \
        "Phones keep the map they have, but:\n\n" + "\n".join(f"- {r}" for r in reasons[:30]) + \
        "\n\nLook at the [map jobs](https://github.com/phuk-prog/Drivemate-map/actions) first."
    print(text)
    open(sys.argv[1], "w").write(text + "\n")
    sys.exit(1 if reasons else 0)
