"""ask_engines.py DUMP.jsonl ENGINE OUT.tsv: another engine's directions on the very roads DriveMate chose.

ENGINE: V Valhalla, O OSRM, G GraphHopper. For ENGINES (default ~/engines) to hold: valhalla.json (its config), uk.osrm
(osrm-extract/partition/customize on a UK road extract), and for G a GraphHopper server on port 8989 with a "car"
profile. Then vote.py counts them. Lines out: journey, engine, kind (R roundabout exit, T turn, L lanes, OK), lat, lon, value.
"""
import json,os,sys,math,urllib.request
from multiprocessing import Pool
A=None
HOME=os.environ.get('ENGINES',os.path.expanduser('~/engines'))
def dist(a,b):
    k=math.cos(math.radians(a[0])); return math.hypot((a[0]-b[0])*111195,(a[1]-b[1])*111195*k)
OD={'left':'left','sharp left':'left','slight left':'slight_left','right':'right','sharp right':'right','slight right':'slight_right','straight':'straight','uturn':'uturn'}
def osrm_(j):
    global A
    import osrm
    if A is None: A=osrm.OSRM(storage_config=HOME+'/uk.osrm',algorithm='MLD',use_shared_memory=False,use_mmap=True,max_locations_viaroute=-1,max_locations_map_matching=-1)
    P=j['points'];D=j['at']
    # through the middle of road pieces, about every 250 m, so that it can only be our road
    pts=[P[0]];last=0
    for i in range(1,len(P)):
        if D[i]-last>=250 and D[i]-D[i-1]>8:
            m=(D[i]+D[i-1])/2; pts.append([(P[i][0]+P[i-1][0])/2,(P[i][1]+P[i-1][1])/2]); last=m
    if D[-1]-last<40 and len(pts)>1: pts.pop()
    pts.append(P[-1])
    out=[]
    q=osrm.RouteParameters(coordinates=[(b,a) for a,b in pts],steps=True,geometries='geojson',overview='false',waypoints=[0,len(pts)-1],continue_straight=True,generate_hints=False)
    r=A.Route(q); r=r['routes'][0]
    total=r['distance']
    for leg in r['legs']:
        for s in leg['steps']:
            m=s['maneuver']; lon,lat=m['location']; t=m['type']; d=OD.get(m['modifier'] if 'modifier' in m else 'straight','straight')
            if t in('depart','arrive','exit roundabout','exit rotary'): continue
            if t in('roundabout','rotary','roundabout turn'):
                if 'exit' in m: out.append(('R',lat,lon,m['exit']))
            else: out.append(('T',lat,lon,(t+':' if t in('fork','off ramp','on ramp','merge','new name','continue','notification','use lane') else '')+d))
            for i in s['intersections']:
                if 'lanes' in i:
                    u=''.join('1' if x['valid'] else '0' for x in i['lanes'])
                    if '0' in u and '1' in u: out.append(('L',i['location'][1],i['location'][0],u))
    return out if abs(total-D[-1])<0.01*D[-1]+60 else None
def gh(j):
    P=j['points'];D=j['at']; pts=[P[0]];last=0
    for i in range(1,len(P)):
        while D[i]-last>=40:
            last+=40; f=(last-D[i-1])/(D[i]-D[i-1]); pts.append([P[i-1][k]+(P[i][k]-P[i-1][k])*f for k in(0,1)])
    pts.append(P[-1])
    g='<gpx version="1.1" xmlns="http://www.topografix.com/GPX/1/1"><trk><trkseg>'+''.join(f'<trkpt lat="{a:.6f}" lon="{b:.6f}"></trkpt>' for a,b in pts)+'</trkseg></trk></gpx>'
    r=urllib.request.Request('http://127.0.0.1:8989/match?profile=car&type=json&instructions=true&points_encoded=false&gps_accuracy=8&locale=en_GB',g.encode(),{'Content-Type':'application/xml'})
    p=json.load(urllib.request.build_opener(urllib.request.ProxyHandler({})).open(r,timeout=300))['paths'][0]
    c=p['points']['coordinates']; out=[]
    S={-3:'left',-2:'left',-1:'slight_left',0:'straight',1:'slight_right',2:'right',3:'right',-7:'keep:slight_left',7:'keep:slight_right',-8:'uturn',8:'uturn',-98:'uturn'}
    for i in p['instructions']:
        lon,lat=c[i['interval'][0]][:2]; s=i['sign']
        if s==6: 
            # the point is where the ring is left on some versions: its first point is the way in
            out.append(('R',lat,lon,i.get('exit_number',0)))
        elif s in S: out.append(('T',lat,lon,S[s]))
    return out if abs(p['distance']-D[-1])<0.01*D[-1]+60 else None
def val(j):
    global A
    import valhalla,importlib.util
    sp=importlib.util.spec_from_file_location('vr',os.path.join(os.path.dirname(os.path.abspath(__file__)),'valhalla_reference.py')); m=importlib.util.module_from_spec(sp); sp.loader.exec_module(m)
    m.actor=A; r=m.ask((json.dumps(j),HOME+'/valhalla.json')); A=m.actor
    return [x[1:] for x in r]
F={'V':val,'O':osrm_,'G':gh}
def run(a):
    j=json.loads(a[0])
    try: r=F[a[1]](j)
    except Exception as e: return j['id'],None,repr(e)[:160]
    return j['id'],r,None if r is not None else 'other road'
if __name__=='__main__':
    L=[(l,sys.argv[2]) for l in open(sys.argv[1])]; n=2 if sys.argv[2]!='O' else 1
    with Pool(n) as p: R=p.map(run,L,chunksize=2)
    bad=[(a,e) for a,b,e in R if b is None]; print(sys.argv[2],len(R),'journeys, left out',len(bad),bad[:3])
    with open(sys.argv[3],'w') as f:
        for a,b,e in R:
            for x in b or []: f.write('\t'.join(map(str,(a,sys.argv[2])+tuple(x)))+'\n')
            if b is not None: f.write(f'{a}\t{sys.argv[2]}\tOK\t0\t0\t1\n')
