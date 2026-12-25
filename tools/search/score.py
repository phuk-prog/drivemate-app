#!/usr/bin/env python3
"""score.py SEARCH_BATCH uk.dmsearch TRUTH.json [--each N] [--seed S] [--list N] [--save QUESTIONS.json]

Marks the offline search against real places picked at random from OpenStreetMap (TRUTH.json, by truth.py): postcodes,
streets, house numbers, towns, shops and stations, each with where it really is. Asked as a driver would, from a likely
distance away. --each makes it shorter or longer.
"""
import collections
import gzip
import json
import math
import random
import re
import subprocess
import sys


def metres(a, b):
    return math.hypot((a[0] - b[0]) * 111195, (a[1] - b[1]) * 111195 * math.cos(math.radians(a[0])))


def slip(r, word):
    """One typing slip in the longest word: two letters swapped, one missing, one doubled or a neighbour's key."""
    words = word.split(" ")
    k = max(range(len(words)), key=lambda i: len(words[i]))
    w = words[k]
    if len(w) < 5 or not w.isalpha():
        return None
    i = r.randrange(1, len(w) - 1)
    near = {"a": "s", "e": "r", "i": "o", "o": "p", "n": "m", "s": "d", "t": "y", "r": "t", "l": "k", "u": "i", "h": "j", "d": "f", "c": "v", "m": "n", "g": "h"}
    w = [w[:i] + w[i + 1] + w[i] + w[i + 2:], w[:i] + w[i + 1:], w[:i] + w[i] + w[i:], w[:i] + near.get(w[i].lower(), "x") + w[i + 1:]][r.randrange(4)]
    if w == words[k]:
        return None
    words[k] = w
    return " ".join(words)


def ascii_only(s):
    return all(ord(c) < 128 or c in "’'éèêëôöáíóúŵŷâî–-" for c in s)


def questions(truth, each, seed):
    """[test, words, car, the places that are right, how near is right (m), rank allowed, a chain's name or ""]"""
    towns = [x for k in ("place:city", "place:town") for x in truth[k]]
    r = random.Random(seed)

    def car(p):
        far = r.uniform(120_000, 400_000) if r.random() < 0.15 else r.lognormvariate(math.log(9000), 1.0)
        b = r.uniform(0, 2 * math.pi)
        return (p[0] + far * math.cos(b) / 111195, p[1] + far * math.sin(b) / 111195 / math.cos(math.radians(p[0])))

    def pick(key):
        a = list(truth.get(key, []))
        r.shuffle(a)
        return a

    out = []
    for key, test in (("pc-GB", "postcode"), ("pc-NI", "postcode, Northern Ireland")):
        for pc, *p in pick(key)[:each]:
            # A postcode in the country is spread over a mile of farms: at any address that has it is right.
            out.append([test, pc if r.random() < 0.5 else pc.lower().replace(" ", ""), car(p), [p] + truth.get("same postcode", {}).get(pc, []), 500, 1])
    houses = [h for h in pick("house") if ascii_only(h[1] + h[2])]
    for hn, st, city, pc, *p in houses[:each]:
        # A town may have three Chapel Streets, and the question does not say which: any of them is right.
        out.append(["street and town", f"{st} {city}".lower(), car(p), [p] + truth.get("same street", {}).get(f"{st}|{city}".lower(), []), 1000, 3])
    for hn, st, city, pc, *p in houses[each:2 * each]:
        out.append(["house number, street and town", f"{hn} {st} {city}", car(p), [p] + truth.get("same house", {}).get(f"{hn}|{st}|{city}".lower(), []), 60, 3])
    for size, keys in (("town", ("place:city", "place:town")), ("village or suburb", ("place:village", "place:suburb"))):
        names = [x for k in keys for x in pick(k)[:each]]
        r.shuffle(names)
        for n, *p in names[:each]:
            out.append([size, n, car(p), [p], 3000 if size == "town" else 1500, 1 if size == "town" else 3])
        for n, *p in names[:each]:
            s = slip(r, n)
            if s:
                out.append([size + ", one slip", s, car(p), [p], 3000 if size == "town" else 1500, 3])
    pois = sorted(k for k in truth if k.startswith("poi:"))
    for key in pois:
        for n, city, *p in [x for x in pick(key) if ascii_only(x[0])][:max(4, each // 8)]:
            big = 700 if key[4:] in ("university", "hospital", "leisure", "visit", "college") else 300
            # With no town on the map, the nearest big one a driver might add; "St Mary's" alone could be anywhere.
            city = city or min(towns, key=lambda t: metres(t[1:], p))[0]
            # "Greggs Leeds": any Greggs there will do.
            chain = n if key[4:] in ("small shop", "big shop", "fast_food", "fuel", "supermarket", "bank", "pharmacy", "cafe", "restaurant") else ""
            words = n if city.lower() in n.lower() else f"{n} {city}"
            out.append(["named place: " + key[4:], words, car(p), [p], big, 3, chain])
    return out


def main():
    opt = {a: sys.argv[i + 1] for i, a in enumerate(sys.argv) if a.startswith("--")}
    tool, index, truth = sys.argv[1:4]
    q = questions(json.load(gzip.open(truth) if truth.endswith(".gz") else open(truth)), int(opt.get("--each", 60)), int(opt.get("--seed", 1)))
    text = "".join(f"{i}\t{x[1]}\t{x[2][0]:.6f}\t{x[2][1]:.6f}\n" for i, x in enumerate(q))
    got, ms = collections.defaultdict(list), []
    if "--answers" in opt:   # another service's, in the same form
        answers = open(opt["--answers"]).read()
    else:
        answers = subprocess.run([tool, index], input=text, capture_output=True, text=True, check=True).stdout
    for line in answers.splitlines():
        f = line.split("\t")
        if f[1] == "ms":
            ms.append(float(f[2]))
        else:
            got[int(f[0])].append((f[2], (float(f[4]), float(f[5])), f[6], f[7]))
    tally = collections.defaultdict(lambda: [0, 0, 0, 0])
    wrong = collections.defaultdict(list)
    fold = lambda v: re.sub(r"[^a-z0-9]", "", v.lower())
    for i, (test, words, car, places, near, rank, *chain) in enumerate(q):
        def right(g):
            d = min(metres(g[1], p) for p in places)
            return d <= near or bool(chain and chain[0]) and fold(g[2]) == fold(chain[0]) and d < 10000
        at = next((k + 1 for k, g in enumerate(got[i]) if right(g)), None)
        t = tally[test]
        t[0] += 1
        t[1] += at == 1
        t[2] += at is not None and at <= 3
        t[3] += at is not None
        if at is None or at > rank:
            first = got[i][0] if got[i] else None
            wrong[test].append(f"{words!r} true {places[0][0]:.4f},{places[0][1]:.4f}: " + (f"found {at}th; " if at else "") +
                               (f"first {first[2]} ({first[3]}) {metres(first[1], places[0]) / 1000:.1f} km off" if first else "nothing"))
    print(f"{'':42}{'asked':>6}{'first':>8}{'top 3':>8}{'listed':>8}")
    group = collections.defaultdict(lambda: [0, 0, 0, 0])
    for test, t in tally.items():
        g = group[test.split(":")[0]]
        for k in range(4):
            g[k] += t[k]
    for test, t in list(group.items()) + [x for x in tally.items() if ":" in x[0]]:
        print(f"{test:42}{t[0]:6}" + "".join(f"{100 * v / t[0]:7.1f}%" for v in t[1:]))
    ms = sorted(ms or [0])
    print(f"time: half {ms[len(ms) // 2]:.1f} ms, 99% {ms[int(0.99 * len(ms))]:.0f} ms, worst {ms[-1]:.0f} ms")
    for test, w in wrong.items():
        for x in w[:int(opt.get("--list", 0))]:
            print(f"  {test}: {x}")
    if "--save" in opt:
        json.dump(q, open(opt["--save"], "w"))


if __name__ == "__main__":
    main()
