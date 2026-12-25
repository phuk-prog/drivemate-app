#!/usr/bin/env python3
"""TomTom's lanes marked against the road key, beside DriveMate's marks (app/src/main/assets/roadside/lane-compare.tsv).

Needs TomTom's approval to compare, and a key that gives lanes. The key is never in this file or its output: in a cloud
session it is a network secret for api.tomtom.com (header TomTom-Api-Key), elsewhere the TOMTOM_KEY variable.
Only marks are printed; TomTom's lanes are not kept and must not go into our map. Same rules as online/LaneCompare.kt.

  python3 tools/guidance/tomtom_lanes.py [--first N]
"""
import collections, json, math, os, sys, time, urllib.error, urllib.request

BASE = os.environ.get('TOMTOM_BASE', 'https://api.tomtom.com')

def metres(a, b): return math.hypot((a[0]-b[0])*111195, (a[1]-b[1])*111195*math.cos(math.radians(a[0])))

def ask(path):
    """TomTom's route through our points: its own points, and its lane pieces as (from, to, [lane is one to follow])."""
    keep = [path[0]]
    for p in path[1:-1]:
        if metres(keep[-1], p) >= 150: keep.append(p)
    keep.append(path[-1])
    head = {'Content-Type': 'application/json'}
    url = f'{BASE}/routing/1/calculateRoute/{path[0][0]},{path[0][1]}:{path[-1][0]},{path[-1][1]}/json?traffic=false&sectionType=lanes&instructionsType=text&language=en-GB&routeRepresentation=polyline&travelMode=car'
    key = os.environ.get('TOMTOM_KEY', '').strip()  # in the address, as the app sends it; so never print the address
    if key: url += f'&key={key}'
    body = json.dumps({'supportingPoints': [{'latitude': a, 'longitude': b} for a, b in keep]}).encode()
    for t in range(4):
        try:
            r = json.loads(urllib.request.urlopen(urllib.request.Request(url, body, head), timeout=30).read())['routes'][0]; break
        except urllib.error.HTTPError as e:
            if e.code in (400, 404): return None
            if e.code in (401, 403): sys.exit(f'TomTom refused ({e.code}): the key is not reaching it, or does not allow this')
            if t == 3: raise
            time.sleep(2 ** t)
    pts = [(p['latitude'], p['longitude']) for l in r['legs'] for p in l['points']]
    return pts, [(s['startPointIndex'], s['endPointIndex'], ['follow' in l for l in s['lanes']]) for s in r.get('sections', []) if s['sectionType'] == 'LANES' and s.get('lanes')]

def fits(on, total, use):
    m, n = int(use.lstrip('NLR')), len(on)
    want = [i < m if use[0] == 'L' else i >= m if use[0] == 'N' else i >= n-m for i in range(n)]
    return on == want and m < n and total in ('?', str(n))

def mark(row, pts, lanes):
    _, _, kind, total, use, need, _, la, lo, _ = row
    at = [0.0]
    for a, b in zip(pts, pts[1:]): at.append(at[-1] + metres(a, b))
    here = at[min(range(len(pts)), key=lambda i: metres(pts[i], (float(la), float(lo))))]
    gap = lambda s: max(at[s[0]]-here, here-at[s[1]], 0)
    # Lanes with nothing to choose, or none to follow, are not shown to a driver.
    shown = [s for s in lanes if any(s[2]) and not all(s[2])]
    near = sorted((s for s in shown if gap(s) < (250 if kind == 'stay' else 40)), key=gap)
    if not near: return 'missing' if need == 'yes' else 'right'
    if need == 'no': return 'shown, not needed'
    if use == '?': return 'right'
    before = [s for s in shown if at[s[0]] < here and at[s[1]] >= here-120]
    return 'right' if any(fits(s[2], total, use) for s in near+before) else 'wrong lanes'

def main():
    rows = [l.rstrip('\n').split('\t') for l in open('app/src/main/assets/roadside/lane-compare.tsv') if l[0] != '#']
    if '--first' in sys.argv: rows = rows[:int(sys.argv[sys.argv.index('--first')+1])]
    got, seen, failed = [], 0, 0
    for r in rows:
        a = ask([tuple(map(float, p.split(','))) for p in r[9].split(';')]); time.sleep(.25)
        if a is None: failed += 1; continue
        seen += bool(a[1]); got.append((r, mark(r, *a)))
    print(f'{len(got)} junctions, {failed} with no answer, lanes of some kind near {seen}')
    if not seen: sys.exit('This key gives no lanes')
    for name, m in (('DriveMate', [r[6] for r, _ in got]), ('TomTom', [m for _, m in got])):
        c = collections.Counter(m); print(f'{name:10}', ', '.join(f'{c[k]} {k}' for k in ('right', 'wrong lanes', 'missing', 'shown, not needed')))
    for r, m in got:
        if m != r[6]: print(f'  {r[0]:>4} {r[1]:8} {r[2]:5} DriveMate {r[6]:18} TomTom {m}')

if __name__ == '__main__': main()
