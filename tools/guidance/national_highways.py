#!/usr/bin/env python3
"""Our lane counts against National Highways' own (Network Model, updated daily, Open Government Licence v3.0).

England's motorways and main A roads only. It counts the lanes that go on: a lane that opens for an exit is mostly left
out, so near exits photos back our map more often. Between exits it is a list of places to look at, not one to copy.

  python3 tools/guidance/national_highways.py GUIDANCE.jsonl [FOLDER for the download, about 100 MB]

Contains public sector information licensed under the Open Government Licence v3.0.
"""
import json,math,collections,bisect,concurrent.futures as cf,os,sys,time,urllib.parse,urllib.request

DIR = sys.argv[2] if len(sys.argv) > 2 else '/tmp/nh'
B = 'https://services-eu1.arcgis.com/mZXeBXkkZpekxjXT/arcgis/rest/services/Network_Model_Public_view2/FeatureServer'

def query(layer, **k):
    k['f'] = 'json'
    for t in range(5):
        try:
            j = json.loads(urllib.request.urlopen(f'{B}/{layer}/query?' + urllib.parse.urlencode(k), timeout=90).read())
            if 'error' in j: raise OSError(j['error'])
            return j
        except OSError as e: err = e; time.sleep(2*(t+1))
    raise err

def layer(n, step, **k):
    f = f'{DIR}/l{n}.json'
    if not os.path.exists(f):
        os.makedirs(DIR, exist_ok=True)
        ids = sorted(query(n, where='1=1', returnIdsOnly='true')['objectIds'])
        parts = [(ids[i], ids[min(i+step, len(ids))-1]) for i in range(0, len(ids), step)]
        with cf.ThreadPoolExecutor(6) as ex:
            got = [x for r in ex.map(lambda c: query(n, where=f'objectid>={c[0]} AND objectid<={c[1]}', outFields='*', **k)['features'], parts) for x in r]
        assert len(got) == len(ids), (len(got), len(ids))
        json.dump(got, open(f, 'w'))
    return json.load(open(f))

C=math.cos(math.radians(53))
L=layer(1, 500, outSR=4326, returnGeometry='true', geometryPrecision=6); A=collections.defaultdict(list)
for a in layer(9, 2000):
    a=a['attributes']; A[a['linkid']].append((a['start'],a['end_'],a['lanenumber'],a['directionality']))
G=collections.defaultdict(list); links=[]
def m(p): return (p[0]*111195*math.cos(math.radians(p[1])) if 0 else p[0]*111195*C, p[1]*111195)
for f in L:
    t=f['attributes']
    if t['enddate'] or t['operationalstate']!='O' or not f.get('geometry'): continue
    for path in f['geometry']['paths']:
        ln=[0]
        for p,q in zip(path,path[1:]): ln.append(ln[-1]+math.hypot(*(a-b for a,b in zip(m(p),m(q)))))
        i=len(links); links.append((t,ln[-1]))
        for k,(p,q) in enumerate(zip(path,path[1:])):
            a,b=m(p),m(q); n=max(1,int(math.hypot(a[0]-b[0],a[1]-b[1])/50)+1)
            for s in {(int((a[0]+(b[0]-a[0])*u/n)//100),int((a[1]+(b[1]-a[1])*u/n)//100)) for u in range(n+1)}: G[s].append((i,a,b,ln[k]))
def at(lat,lon,brg,road=None,maxd=18):
    """lanes National Highways says are there, for traffic heading brg: (count, extra, link attributes, metres into link, dist)"""
    x,y=m((lon,lat)); best=None
    for dx in(-1,0,1):
        for dy in(-1,0,1):
            for i,a,b,s in G.get((int(x//100)+dx,int(y//100)+dy),()):
                t,tot=links[i]
                if road and t['roadname']!=road.replace(' ',''): continue
                vx,vy=b[0]-a[0],b[1]-a[1]; l2=vx*vx+vy*vy
                if l2==0: continue
                u=max(0,min(1,((x-a[0])*vx+(y-a[1])*vy)/l2)); d=math.hypot(x-a[0]-u*vx,y-a[1]-u*vy)
                h=math.degrees(math.atan2(vx,vy))
                if t['directionality']=='2': h+=180
                if abs((h-brg+180)%360-180)>30 or d>maxd: continue
                if best is None or d<best[0]: best=(d,i,s+u*math.sqrt(l2))
    if not best: return None
    d,i,s=best; t,tot=links[i]; f=s/max(tot,.1); v=A.get(t['linkid'],[]); end=max([e for _,e,_,_ in v] or [1])
    on=[n for a,b,n,dr in v if a<=f*end+.01 and b>=f*end-.01 and n not in('LH','RH')]
    left=[n for n in on if n.startswith(('CL','-L'))]; right=[n for n in on if n.startswith(('CR','-R'))]
    if t['directionality']=='0' : on=left
    return len(set(on)),sorted(set(on)),t,s,d

seen={}; km=collections.Counter(); diff=collections.defaultdict(float); info={}; tot=0;nom=0
for l in open(sys.argv[1]):
    j=json.loads(l); P=j['points'];at_=j['at'];W=j['ways'];R=j['roads'];idx=[r[0] for r in R]
    for k in range(len(W)):
        r=R[bisect.bisect_right(idx,k)-1]
        if r[1]not in('motorway','trunk') or r[5]!=1 or not r[8].isdigit(): continue
        key=(P[k][0],P[k][1],P[k+1][0],P[k+1][1])
        if key in seen: continue
        seen[key]=1; a,b=P[k],P[k+1]; ln=at_[k+1]-at_[k]
        if ln<5: continue
        la,lo=(a[0]+b[0])/2,(a[1]+b[1])/2
        n=at(la,lo,math.degrees(math.atan2((b[1]-a[1])*math.cos(math.radians(a[0])),b[0]-a[0])),r[3])
        if not n or n[0]==0: nom+=ln; continue
        o=int(r[8]); g=r[1]; km[g,'all']+=ln; km[g,'same' if o==n[0] else 'osm fewer' if o<n[0] else 'osm more']+=ln
        if o!=n[0]: diff[r[3],W[k],o,n[0],g]+=ln; info.setdefault(W[k],(la,lo,n[2]['linkref'],r[6]))
print({k:round(v/1609) for k,v in km.items()},'no match',round(nom/1609))
for (rd,w,o,n,g),v in sorted(diff.items(),key=lambda x:-x[1])[:45]: print(rd,g,w,'ours',o,'NH',n,round(v),'m',info[w])
