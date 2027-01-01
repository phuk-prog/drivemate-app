"""Conservative one-journey scoring; never imports historic runs or extrapolates reliability."""
import csv,glob,json,math,pathlib,re,statistics
P=pathlib.Path;E=P("evidence");E.mkdir(exist_ok=True)
def load(name,default):
    try:return json.loads((E/name).read_text())
    except Exception:return default
def lines(p):
    try:return [json.loads(l) for l in p.read_text().splitlines() if l.startswith("{") and l.endswith("}")]
    except Exception:return []
m=load("measurements.json",{});fixture=load("fixture.json",{})
events=lines(E/"events.jsonl")
logs=[p for p in E.glob("log-*.jsonl")]
motion=lines(logs[0]) if len(logs)==1 else []
traces=list(E.glob("drive-*.csv"))
fixes=[]
for f in traces:
    try: fixes += [dict((k,float(v)) for k,v in row.items()) for row in csv.DictReader(f.open())]
    except Exception: pass
start=m.get("injection_start_uptime_s",math.inf);end=m.get("injection_end_uptime_s",-math.inf)
fixes=sorted([x for x in fixes if start<=x.get("t",-1)<=end],key=lambda x:x["t"])
named=[(r.get("t"),e) for r in motion for e in r.get("ev",[]) if isinstance(r.get("t"),(float,int))]
inject=[]
try: inject=list(csv.DictReader((E/"injection.csv").open()))
except Exception:pass
dist=lambda a,b:math.hypot((float(a["lat"])-float(b["lat"]))*111195,(float(a["lon"])-float(b["lon"]))*68400)
distance=sum(dist(a,b) for a,b in zip(inject,inject[1:]))
result={}
def set_(i,value,proof,status="NOT MEASURABLE"):result[i]=(status,str(value),proof)
def le(i,value,target,proof,units=""):
    set_(i,f"{value:.3g} {units}".strip(),proof,"PASS" if value<=target else "FAIL")
def ge(i,value,target,proof,units=""):
    set_(i,f"{value:.3g} {units}".strip(),proof,"PASS" if value>=target else "FAIL")
pr="One debug-build Android emulator observation; no percentile or production-device claim."
if "cold_launch_total_ms" in m:
    le("1.01",m["cold_launch_total_ms"],800,"cold-launch.txt, Android am start -W TotalTime (activity initial display, single launch); "+pr,"ms")
for i,key in [("1.07","search_open_observation_ms"),("1.08","settings_observation_ms"),("1.09","preview_go_observation_ms"),("2.01","preview_go_observation_ms"),("2.05","preview_go_observation_ms"),("8.02","search_results_observation_ms")]:
    if key in m:set_(i,f"{m[key]} ms UI observation","UIAutomator poll includes command and observation overhead; cannot isolate target start/finish. See measurements.json and captured XML.")
if fixes and len(fixes)>1:
    intervals=[b["t"]-a["t"] for a,b in zip(fixes,fixes[1:]) if 0<b["t"]-a["t"]<4]
    if intervals:
        # Median rate of received fixes while enabled. Do not count the intentionally disabled period as a device defect.
        rate=1/statistics.median(intervals)
        for i,threshold in [("4.01",1),("4.02",5),("4.03",10)]:
            ge(i,rate,threshold,"Raw GPS CSV within injection window, median non-outage inter-fix rate (gaps >=4s excluded); one session only.","Hz")
        windows=[sum(a["t"]<=x["t"]<a["t"]+60 for x in fixes) for a in fixes if a["t"]+60<=end and not any(a["t"]<=e.get("device_uptime_s",-1)<a["t"]+60 for e in events if e["event"].startswith("location_"))]
        if windows:
            set_("4.04",f"{min(windows)}–{max(windows)} received fixes / 60s","Raw GPS CSV, complete 60 s windows excluding location toggle boundaries.", "PASS" if min(windows)>=60 and max(windows)<=600 else "FAIL")
    a=[x.get("acc") for x in fixes if math.isfinite(x.get("acc",math.nan))]
    if a:
        v=sorted(a)[max(0,math.ceil(.95*len(a))-1)]
        for i in ("4.09","4.10"):set_(i,f"reported accuracy P95 {v:.2f} m","Synthetic emulator accuracy field is not true open-sky/urban physical positioning error.")
    restorations=[x for x in events if x.get("event")=="location_enabled" and "device_uptime_s" in x]
    if restorations:
        st=restorations[0]["device_uptime_s"]; nextfix=next((x["t"] for x in fixes if x["t"]>=st),None)
        if nextfix is not None: le("4.13",nextfix-st,1,"events.jsonl provider-enable completion and first raw GPS fix timestamp, device uptime; synthetic provider recovery only.","s")
    # App launch with simulator already primed is not a hardware cold acquisition.
    if len(fixes):set_("4.07",f"{len(fixes)} raw fixes during motion","Provider already primed; no warm-acquisition request timestamp.")
off=[t for t,e in named if e=="Off the route"]
new=[t for t,e in named if e.startswith("New route")]
lost=[t for t,e in named if e=="GPS lost"];back=[t for t,e in named if e=="GPS back"]
arrived=[t for t,e in named if e=="Arrived"]
if off:
    pairs=[(x,next((y for y in new if y>=x),None)) for x in off];done=[(a,b) for a,b in pairs if b is not None]
    delta=[round((b-a)*1000) for a,b in done]
    set_("3.06",f"{len(done)}/{len(off)} observed off-route events followed by new route; logged event gaps {delta} ms","DriveLog JSONL at ~1 s cadence. This omits missed-turn-to-detection and final render/guidance, so not an end-to-end latency test.")
    set_("3.08",f"{len(done)}/{len(off)} observed events followed by a route","DriveLog JSONL, one journey, insufficient for 99.99% reliability.")
    for i in ("3.01","3.02","3.03","3.04","3.05","3.07"):set_(i,f"{len(off)} off-route / {len(new)} new-route events","DriveLog JSONL has coarse events, not independent junction-crossing or internal calculation/render timestamps.")
if lost:
    set_("4.15",f"GPS lost logged at {lost}s; restored at {back}s","DriveLog JSONL; 1 s logging cadence and provider toggle are not a controlled stale-fix timestamp.")
if motion:
    fps=[float(x["fps"]) for x in motion if isinstance(x.get("fps"),(int,float)) and x["fps"]>0]
    slow=[float(x["slow"]) for x in motion if isinstance(x.get("slow"),(int,float)) and x["slow"]>0]
    if fps:
        ge("7.01",min(fps),60,f"DriveLog sampled native frame rates, n={len(fps)}, median {statistics.median(fps):.1f}; sustained criterion scored on observed samples only.","fps")
        set_("7.02",f"max observed {max(fps):.1f} fps","API 34 emulator, no verified 120 Hz display configuration.")
        set_("4.06",f"native render samples {min(fps):.1f}–{max(fps):.1f} fps","Map frame rate is not the independent animation/marker update frequency.")
    if slow:
        le("7.03",max(slow),16.67,f"DriveLog reported slowest frame per sampled interval; {len(slow)} nonzero observations.","ms")
        set_("7.04",f"observed maximum {max(slow):.1f} ms","No verified 120 Hz display or complete per-frame native trace.")
        set_("7.14",f"{len(slow)} sampled worst-frame values","Cannot calculate percentage of individual slow frames from per-interval worst values.")
    eta=[(r["t"],r["rs"]) for r in motion if isinstance(r.get("rs"),(int,float))]
    if len(eta)>1:
        updates=[b[0]-a[0] for a,b in zip(eta,eta[1:]) if a[1]!=b[1]]
        if updates:set_("9.05",f"{len(updates)} observed changes, sampled interval median {statistics.median(updates):.2f}s","DriveLog remaining ETA samples; elapsed cadence of recalculation not directly observed.")
    if arrived:set_("9.06",f"arrival event(s) at {arrived}s","No precise independent arrival crossing or render timestamp.")
    set_("10.01",f"{len(logs)} drive log; {len(arrived)} arrival event(s)","Single journey cannot establish 99.99% crash-free rate.")
    set_("10.07",f"{len(arrived)} arrival events","One drive and no independent arrival adjudication; cannot establish <=0.01%.")
memory=[];cpu=[]
for p in sorted(E.glob("drive-*-memory.txt")):
    text=p.read_text(errors="replace")
    v=re.search(r"TOTAL PSS:\s*([\d,]+)",text)
    if not v:v=re.search(r"^\s*TOTAL\s+([\d,]+)\s+",text,re.M)
    if v:memory.append((p.name,int(v[1].replace(",",""))*1024/1e6))
for p in sorted(E.glob("drive-*-cpu.txt")):
    z=re.search(r"^\s*(\d+(?:\.\d+)?)%\s+\d+/com\.drivemate\.app:",p.read_text(errors="replace"),re.M)
    if z:cpu.append((p.name,float(z[1])))
if memory:
    le("12.03",statistics.median([x[1] for x in memory]),200,f"Observed median PSS, decimal MB, {len(memory)} dumpsys meminfo samples: {memory}. Not a fleet median.","MB")
    le("12.04",max(x[1] for x in memory),400,f"Largest observed sampled PSS, not guaranteed true instantaneous peak: {memory}.","MB")
if cpu:set_("12.05",f"sampled CPU {cpu} %","dumpsys cpuinfo per-process sample percentages, not full-drive normalized CPU utilisation.")
if m.get("apk_bytes_phone"):le("12.07",m["apk_bytes_phone"]/1e6,60,"Fresh, shrunk arm64-v8a phone APK (not the debug emulator APK), decimal MB.","MB")
elif m.get("apk_bytes_debug"):set_("12.07",f"{m['apk_bytes_debug']/1e6:.3f} MB debug APK","Release-equivalent phone APK unavailable; debug size not comparable.")
# Every remaining metric is explicit about scope, evidence and limitations.
defaults={
"1":"No precise frame/UI/action timing instrumentation or applicable lifecycle event in this single journey.",
"2":"No isolated on-device route-stage timer or this route class/waypoint scenario; host fixture planning is not Android performance evidence.",
"3":"No independently timed missed-turn/reroute-stage or instruction oracle, or insufficient distance/opportunities for the target.",
"4":"Physical GNSS, precise processing or sensor acquisition not observable from a primed emulator; no hourly extrapolation.",
"5":"No independently labelled road-match truth or internal per-fix timing in the current app telemetry.",
"6":"No independent ground-truth maneuver/lane/voice adjudication with synchronized precise playback timestamps; one journey cannot establish this population rate.",
"7":"No synchronized native rendering/tile/gesture instrumentation or continuous frame-resolved flicker oracle for the target.",
"8":"UI XML/screenshots are coarse and no ground-truth query corpus or internal search-stage instrument exists for this target.",
"9":"No independent actual ETA/traffic incident truth or precise event timestamps; one short synthetic journey cannot establish traffic reliability.",
"10":"One simulated journey cannot establish population reliability, comprehensive defect absence, mileage rate, or long-term integrity.",
"11":"No precisely timed recovery event for this target; deliberate GPS/network toggles are not crash/voice/route fault injection.",
"12":"No representative physical-device battery, full-drive normalized data/CPU, long-duration endurance or leak measurement."}
register=P("tools/single-drive/targets.tsv").read_text().splitlines()
if not m.get("started_journeys"):
    # Preflight failure is not a navigation test failure. Preserve APK size if available.
    result={k:v for k,v in result.items() if k=="12.07"}
report=["# Fresh single Android emulator benchmark","","No historical measurements used. No application functionality changes. No second drive or retry.","",
        f"- Journey attempts marked: {m.get('started_journeys',0)}",
        f"- Route fixture distance: {fixture.get('distance_m',0):.1f} m (planned; not actual)",
        f"- Actual simulated trajectory recorded: {distance:.1f} m ({distance/1609.344:.3f} mi); {len(inject)} samples",
        f"- Injection duration: {m.get('injection_duration_s','not measured')} s; completion: {m.get('completed_injections',False)}",
        f"- Intended deviations: {fixture.get('intended_deviations','not planned')}; app's events: {len(off)} off-route, {len(new)} new routes",
        f"- GPS event records: lost {lost}, restored {back}; raw fixes within motion interval: {len(fixes)}",
        f"- Arrival events: {arrived}; runner error: {m.get('runner_error','none recorded')}",
        "- Evidence files: fixture.json, injection.csv, events.jsonl, collected XML/screenshots, logcat.txt, DriveLog/raw GPS logs, dumpsys samples (where available).","",
        "| ID | Target | Threshold | Result | Actual / scope | Evidence or reason |","|---|---|---|---|---|---|"]
rows=[]
for line in register:
    i,name,target=line.split("\t")
    st,val,proof=result.get(i,("NOT MEASURABLE","—",defaults[i.split(".")[0]]))
    if not m.get("started_journeys") and i!="12.07":proof="No journey started; setup/run unavailable. "+proof
    row=[i,name,target,st,val,proof];rows.append(row);report.append("| "+" | ".join(str(x).replace("|","/").replace("\n"," ") for x in row)+" |")
counts={s:sum(r[3]==s for r in rows) for s in ("PASS","FAIL","NOT MEASURABLE")}
report.insert(4,"**"+", ".join(f"{s}: {n}" for s,n in counts.items())+"**")
(E/"report.md").write_text("\n".join(report)+"\n")
with (E/"report.tsv").open("w") as f:
    w=csv.writer(f,delimiter="\t");w.writerow(["id","target","threshold","status","observed","evidence"]);w.writerows(rows)
