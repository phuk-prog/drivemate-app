"""Fresh pinned datasets and a route fixture, not a second simulated drive."""
import gzip, hashlib, itertools, json, math, pathlib, shutil, subprocess, urllib.request
P = pathlib.Path
E = P("evidence")
pins = json.loads(P("data-versions.json").read_text())
seed = P("build/single-seed")
corepin = pins["routing_core"]
core = seed / "routing" / corepin["release"]
subprocess.run(["python3","tools/routing/fetch_core.py",str(core)],check=True)
(core/"installed.txt").write_text(corepin["manifest_sha256"])
searchpin = pins["search"]
search = seed/"search"/searchpin["release"]
search.mkdir(parents=True,exist_ok=True)
gz = search/"uk.dmsearch.gz"
url = f"https://github.com/{searchpin['repo']}/releases/download/{searchpin['release']}/uk.dmsearch.gz"
with urllib.request.urlopen(url,timeout=300) as src, gz.open("wb") as out: shutil.copyfileobj(src,out)
def sha(p):
    with p.open("rb") as f: return hashlib.file_digest(f,"sha256").hexdigest()
assert sha(gz)==searchpin["gz_sha256"]
raw=search/"uk.dmsearch"
with gzip.open(gz,"rb") as src,raw.open("wb") as out: shutil.copyfileobj(src,out)
assert sha(raw)==searchpin["raw_sha256"]
(search/"installed.txt").write_text(searchpin["raw_sha256"])
gz.unlink()
# Milton Keynes is in South East England. The detail pack is from the same pinned
# release as the built-in overview; its GitHub release asset SHA was verified.
maps=seed/"maps"
maps.mkdir(exist_ok=True)
detail=maps/"south-east-england.pmtiles"
with urllib.request.urlopen(f"https://github.com/{pins['overview_map']['repo']}/releases/download/{pins['overview_map']['release']}/{detail.name}",timeout=300) as src, detail.open("wb") as out:
    shutil.copyfileobj(src,out)
assert sha(detail)=="2e143f68ae6441004e7ce91877ddade73373ea080ade9a88fdddd5bae6cc296e"

# Route fixture for an ordinary street-grid journey in Milton Keynes, UK.
# No prior traces, tests, or performance results; all geometry comes from the pinned graph.
xy=[(lat,lon) for lat in (52.042,52.047,52.052) for lon in (-0.772,-0.766,-0.760,-0.754)]
pairs=list(itertools.permutations(range(len(xy)),2))
asks=E/"fixture-requests.tsv"
asks.write_text("".join(f"{i}-{j}\tfixture\t{xy[i][0]}\t{xy[i][1]}\t{xy[j][0]}\t{xy[j][1]}\n" for i,j in pairs))
routefile=E/"fixture-plans.jsonl"
subprocess.run(["build/single-host/dm_plan_dump",str(core/"uk.dmcore"),str(core/"uk.dmcore.ways"),"plan",str(asks),str(routefile)],check=True)
routes={}
for line in routefile.read_text().splitlines():
    d=json.loads(line)
    if d.get("routes"):
        r=d["routes"][0]
        if r.get("points") and r["m"]>=160:
            routes[tuple(map(int,d["id"].split("-")))]=r
def dist(a,b): return math.hypot((a[0]-b[0])*111195,(a[1]-b[1])*68400)
def lerp(a,b,t): return [a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t]
def sample(points,step=20):
    out=[points[0]]; at=step; total=0
    for a,b in zip(points,points[1:]):
        length=dist(a,b)
        if length<=0: continue
        while at<=total+length:
            out.append(lerp(a,b,(at-total)/length)); at+=step
        total+=length
    if dist(out[-1],points[-1])>0.2: out.append(points[-1])
    return out
def gap(p,points):
    # Nearest distance to the selected reference road geometry, not GPS quality.
    return min(dist(p,q) for q in points)
def angle(a,b,c):
    u=((b[0]-a[0])*111195,(b[1]-a[1])*68400); v=((c[0]-b[0])*111195,(c[1]-b[1])*68400)
    prod=math.hypot(*u)*math.hypot(*v)
    return math.degrees(math.acos(max(-1,min(1,(u[0]*v[0]+u[1]*v[1])/prod)))) if prod else 0
samples={k:sample(r["points"]) for k,r in routes.items()}
def divergence(a,b):
    a,b=samples[a],samples[b]
    g=[gap(p,b) for p in a]
    idx=next((i for i,d in enumerate(g) if d>45),None)
    return idx is not None and 2<=idx<=len(a)-2 and max(g)>70 and g[0]<30
div={}
for i,j in routes:
    for k in range(len(xy)):
        if k!=j and (i,k) in routes: div[i,j,k]=divergence((i,j),(i,k))
candidates=[]
for i,a,b,j in itertools.permutations(range(len(xy)),4):
    ks=[(i,a),(a,b),(b,j),(i,j),(a,j)]
    if any(k not in routes for k in ks): continue
    legs=[routes[k] for k in ks[:3]]; ss=[samples[k] for k in ks[:3]]
    length=sum(r["m"] for r in legs)
    if not 1200<=length<=4500: continue
    if any(dist(u[-1],v[0])>35 or angle(u[-2],u[-1],v[1])>=135 for u,v in zip(ss,ss[1:])): continue
    # Two deviations compared with the initial route and the direct onward route from the first waypoint.
    misses=int(div.get((i,a,j),False))+int(div.get((a,b,j),False))
    joined=ss[0]+ss[1][1:]+ss[2][1:]
    bends=sum(angle(x,y,z)>35 for x,y,z in zip(joined,joined[1:],joined[2:]))
    if misses==0 or bends<3: continue
    overlap=sum(gap(p,ss[0])<15 for p in ss[2][2:-2])
    if overlap>len(ss[2])*.3: continue
    candidates.append((-misses, -min(bends,7), round(length),i,a,b,j))
if not candidates: raise RuntimeError("No viable short road-graph fixture; do not run a drive on arbitrary straight lines")
best=min(candidates)
_,_,_,i,a,b,j=best
legs=[routes[k] for k in [(i,a),(a,b),(b,j)]]
points=[]
for leg in legs:
    if points and dist(points[-1],leg["points"][0])<1: points+=leg["points"][1:]
    else: points+=leg["points"]
fixture={"region":"Milton Keynes, UK","start":points[0],"destination":points[-1],
         "coordinates":points,"reference_direct":routes[i,j]["points"],"reference_after_first":routes[a,j]["points"],
         "waypoint_indices":[len(legs[0]["points"])-1,len(legs[0]["points"])+len(legs[1]["points"])-2],
         "intended_deviations":-best[0],"distance_m":sum(dist(x,y) for x,y in zip(points,points[1:])),
         "planned_legs":[[i,a],[a,b],[b,j]],"fixture_selection":"shortest among candidates with maximum targeted deviations and up to seven geometric bends; deviations must be confirmed by the actual app log"}
(E/"fixture.json").write_text(json.dumps(fixture,indent=2))
# Describe planned junctions using the current engine. This is fixture metadata, not an independent oracle or a benchmark result.
chosen=E/"fixture-selected-legs.tsv"
chosen.write_text("".join(f"{u}-{v}\tfixture\t{xy[u][0]}\t{xy[u][1]}\t{xy[v][0]}\t{xy[v][1]}\n" for u,v in [(i,a),(a,b),(b,j),(i,j)]))
empty=E/"empty-roadside.tsv"; empty.touch()
subprocess.run(["build/single-host/dm_guidance_dump",str(core/"uk.dmcore"),str(core/"uk.dmcore.ways"),str(chosen),str(empty),str(E/"fixture-junctions.jsonl")],check=False)
print(f"Selected fixture: {fixture['distance_m']:.0f} m, {fixture['intended_deviations']} intended deviations; one journey only.")
