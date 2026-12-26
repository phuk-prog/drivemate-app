#!/usr/bin/env python3
"""Mark DriveMate's lanes against the road itself.

  dm_guidance_dump CORE WAYS JOURNEYS ROADSIDE OUT.jsonl
  python3 tools/guidance/road_key.py OUT.jsonl [tools/guidance/reference/road-key.tsv] [--list] [--check]

The key was read by eye from street photos before looking at what the app says.
Each line: n, kind, road, lat, lon, journey, total lanes, our lanes, need, photo
day, KartaView photo ids. Our lanes: L2 = the left two, R3 = the right three,
NL2 = all but the left two; ? = could not be seen. Need: yes = the app should
show lanes, no = it should not, either = a short exit lane, where good apps
differ: right lanes or none are both fine.
"""
import json, math, sys, collections

def metres(a, b):
    return math.hypot((a[0]-b[0])*111195, (a[1]-b[1])*111195*math.cos(math.radians(a[0])))

def matches(lanes, total, use):
    """True, False, or None when the photo cannot settle it."""
    n = len(lanes); on = [l.endswith('*') for l in lanes]
    if use == '?': return None
    m = int(use.lstrip('NLR'))
    if use[0] == 'L': want = [i < m for i in range(n)]
    elif use[0] == 'N': want = [i >= m for i in range(n)]
    else: want = [i >= n-m for i in range(n)]
    return on == want and (total == '?' or n == int(total)) and m < n

def x_at(j, point): return j['at'][min(point, len(j['at'])-1)]

def rows_of(key): return [l.rstrip('\n').split('\t') for l in open(key) if l.strip() and l[0] != '#']

def nearest(j, here): return min(range(len(j['points'])), key=lambda k: metres(j['points'][k], here))

def marks_of(j, r):
    """The mark for one junction, and the lanes the app shows there."""
    here = (float(r[3]), float(r[4])); stay = r[1].startswith('stay')
    near = []
    for x in (j['passes'] if stay else j['steps']):
        d = metres(j['points'][x['point']], here)
        if d < (250 if stay else 40): near.append((d, x['point'], x['lanes'], x.get('stages', [])))
    lanes = min(near)[2] if near else []
    # The photos are 25 to 120 m before the junction. A lane that opens there may be in the photo or not yet.
    shown = [lanes]
    if near:
        at = x_at(j, min(near)[1])
        for photo in (120, 60, 25):
            up = [s[1] for s in min(near)[3] if s[0] <= at - photo]
            if up and up[-1] not in shown: shown.append(up[-1])
    oks = [matches(s, r[6], r[7]) for s in shown] if lanes else [None]
    ok = True if True in oks else oks[0]
    if lanes and ok is False: m = 'wrong lanes'
    elif lanes and r[8] == 'no': m = 'shown, not needed'
    elif not lanes and r[8] == 'yes': m = 'missing'
    else: m = 'right'
    return m, lanes

def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    key = args[1] if len(args) > 1 else 'tools/guidance/reference/road-key.tsv'
    rows = rows_of(key)
    want = collections.defaultdict(list)
    for r in rows: want[r[5]].append(r)
    marks = collections.Counter(); bad = []; seen = 0
    for l in open(args[0]):
        jid = l[7:l.index('"', 7)]
        if jid not in want: continue
        j = json.loads(l)
        for r in want.pop(jid):
            here = (float(r[3]), float(r[4]))
            if metres(j['points'][nearest(j, here)], here) > 60:  # the route goes another way: no mark either way
                want['gone'].append(r); print(f'  {r[0]:>4} not marked: the route of {jid} no longer passes it'); continue
            m, lanes = marks_of(j, r)
            marks[m] += 1; seen += 1
            if m != 'right' or '--list' in sys.argv:
                bad.append(f"  {r[0]:>4} {m:18} {r[2]:8} {r[1]:28} road {r[6]} {r[7]} ({r[8]}, {r[9]})  app {' '.join(lanes) or '-'}  {r[3]},{r[4]}")
    print('\n'.join(bad))
    for m in ('right', 'wrong lanes', 'missing', 'shown, not needed'):
        print(f'{m:20} {marks[m]:4} {100*marks[m]/max(seen,1):5.1f}%')
    print(f'{seen} junctions marked, {sum(map(len, want.values()))} not on these journeys')
    if '--check' in sys.argv:
        # Wrong lanes are worse than none.
        ok = seen >= 100 and marks['right'] >= 0.9*seen and marks['wrong lanes'] <= 0.08*seen and marks['shown, not needed'] <= 0.02*seen
        print('PASS' if ok else 'FAIL', '(right 90% or more, wrong lanes 8% or fewer, shown when not needed 2% or fewer)')
        return 0 if ok else 1
    return 0

if __name__ == '__main__': sys.exit(main())
