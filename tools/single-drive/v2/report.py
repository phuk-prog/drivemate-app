"""Fresh-run only. Compare exact samples against the 122-item register.
Population percentages remain NOT MEASURABLE when the sample is insufficient.
"""
import collections,csv,json,math,pathlib,re,statistics
P=pathlib.Path;E=P("evidence");E.mkdir(exist_ok=True)
def jload(name,default):
    try:return json.loads((E/name).read_text())
    except Exception:return default
def jlines(name):
    a=[]
    try:
        for l in (E/name).read_text(errors="replace").splitlines():
            try:
                x=json.loads(l)
                if isinstance(x,dict):a.append(x)
            except Exception:pass
    except Exception:pass
    return a
M=jload("measurements.json",{});F=jload("fixture.json",{})
ev=sorted([x for x in jlines("bench-events.jsonl") if isinstance(x.get("ns"),(int,float))],key=lambda x:x["ns"])
host=jlines("events.jsonl")
rows=[line.split("\t") for line in P("tools/single-drive/targets.tsv").read_text().splitlines() if line]
assert len(rows)==122
targets={i:(name,threshold) for i,name,threshold in rows}
results={}
def record(i,value,evidence,status="NOT MEASURABLE"):
    if i in targets:results[i]=(status,str(value),evidence)
def le(i,value,units,evidence):
    if value is None or not isinstance(value,(int,float)) or not math.isfinite(value):return
    threshold=float(re.search(r"\d+(?:\.\d+)?",targets[i][1].replace(",","")).group())
    record(i,f"{value:.3f} {units}".strip(),evidence,"PASS" if value<=threshold else "FAIL")
def ge(i,value,units,evidence):
    if value is None or not isinstance(value,(int,float)) or not math.isfinite(value):return
    threshold=float(re.search(r"\d+(?:\.\d+)?",targets[i][1].replace(",","")).group())
    record(i,f"{value:.3f} {units}".strip(),evidence,"PASS" if value>=threshold else "FAIL")
def pick(event_type,**kw):return [x for x in ev if x.get("event")==event_type and all(x.get(k)==v for k,v in kw.items())]
def finite(x):return isinstance(x,(float,int)) and math.isfinite(x)
def values(es,key="ms"):return [e[key] for e in es if finite(e.get(key))]
def timed(i,es,proof,key="ms"):
    v=values(es,key)
    if v:le(i,max(v),"ms",f"{proof}; n={len(v)}, median {statistics.median(v):.3f} ms; largest observed sample, not a population percentile.")
def paired(a,b,match,max_s=20):
    out=[]
    for x in a:
        y=next((y for y in b if x["ns"]<=y["ns"]<=x["ns"]+max_s*1e9 and match(x,y)),None)
        if y:out.append((y["ns"]-x["ns"])/1e6)
    return out
def raw(name):
    try:return (E/name).read_text(errors="replace")
    except Exception:return ""
def launch(name):
    text=raw(name)
    s=re.search(r"LaunchState:\s*(\w+)",text);t=re.search(r"TotalTime:\s*(\d+)",text)
    return (s[1] if s else "",int(t[1]) if t else None)
cold=M.get("cold_launch_total_ms")
if cold is not None:le("1.01",cold,"ms","cold-launch.txt: Android am start -W TotalTime, initial activity display measured on the instrumented debug build.")
# Lifecycle samples are reported against Android's actual launch category.
for file in ("hot-launch.txt","warm-launch.txt"):
    kind,ms=launch(file)
    if kind=="WARM":le("1.03",ms,"ms",file+": Android WARM startup initial display.")
    elif kind=="HOT":
        le("1.04",ms,"ms",file+": Android HOT startup initial display.")
        le("1.05",ms,"ms",file+": return from background, Android activity display time.")
    elif ms is not None:record("1.03",f"{kind} {ms} ms",file+" did not establish a warm-start sample.")
for i,name in [("1.07","Search"),("1.08","Settings")]:
    a=paired(pick("ui_action",target=name),pick("screen_committed",screen=name),lambda x,y:True)
    if a:le(i,max(a),"ms",f"DM_BENCH ui_action → matching Compose screen commit (not physical display); n={len(a)}.")
button=paired(pick("ui_action"),pick("screen_committed"),lambda a,b:a.get("target")==b.get("screen"))
if button:le("1.06",max(button),"ms",f"Observed button callback to resulting screen composition commit; n={len(button)}, visual presentation not directly timed.")
for i,k in [("1.09","overview"),("1.10","style_request"),("2.10","route_redraw"),("7.05","map_initial"),("7.09","pan"),("7.10","zoom"),("7.12","route_redraw"),("7.13","marker")]:
    timed(i,pick("map_response",kind=k),f"DM_BENCH map request '{k}' → first completed GL rendering callback, coalesced changes")
cam=values(pick("map_response",kind="camera"))
if cam:record("7.11",f"first frame {max(cam):.3f} ms","First frame following camera recenter, not independent confirmation of completed camera animation.")
# On-device JNI probes, rather than host fixture planning timings.
allroute=[]
for i in ["2.01","2.02","2.03","2.04","2.06","2.07","2.08","2.11","9.08","11.03","8.06","8.07"]:
    a=pick("probe_sample",id=i)
    if not a:continue
    if i.startswith("2."):allroute+=a
    if i=="2.11" and not M.get("probe_offline_verified"):
        record(i,", ".join(str(round(x.get("ms",0),3))+" ms" for x in a),"Pinned local engine calculation observed, but no verified network-off condition.");continue
    bad=[x for x in a if x.get("ok") is not True]
    proof=" | ".join(str(x.get("detail","")) for x in a)
    if bad:record(i,f"{len(bad)}/{len(a)} probe operations unsuccessful; observed {values(a)} ms","On-device controlled input: "+proof,"FAIL")
    else:timed(i,a,"On-device debug APK direct software-operation probe (not UI end-to-end): "+proof)
alts=[x for x in pick("probe_options") if x.get("count",0)>=2]
if alts:timed("2.05",alts,"Direct on-device planner returned multiple route options")
elif pick("probe_options"):record("2.05","No alternative option returned","Local fixture did not yield a second route; no valid alternative latency.")
timed("2.09",pick("route_decode"),"On-device Planner native-route options decoding, includes option metadata and rule decoding")
if allroute:
    ok=sum(x.get("ok") is True for x in allroute)
    record("2.12",f"{ok}/{len(allroute)} routes returned valid basic geometry","Small set of fresh local/regional/national/long/waypoint probes; no statistical reliability or independent road legality inference.")
    record("2.13",f"{ok}/{len(allroute)} route probes returned geometry","No independent restriction/one-way validation across the returned road sequences.")
# Single active journey only; filter spans by the confirmed activation marker.
active=M.get("drive_active_ns",math.inf)
drive=[x for x in ev if x["ns"]>=active]
def dp(k):return [x for x in drive if x.get("event")==k]
nav=dp("nav_state");success=dp("reroute_success");due=dp("reroute_due")
if nav:
    state_count=len(nav);nrer=sum(x.get("rerouted") is True for x in nav)
    record("3.08",f"{len(success)} native successes / {len(due)} requests; {nrer} navigation-state reroutes","One fresh journey; insufficient for 99.99% population reliability.")
    record("3.09",f"{nrer} state reroutes","No independent false-reroute classification or 1,000-mile exposure.")
    record("3.10",f"{nrer} state reroutes, {len(dp('route_snapshot'))} snapshots","No independent adjudication of necessity; identical or repeated events do not alone prove an unnecessary reroute.")
    record("3.11",f"{len(dp('voice_fate'))} voice events, {nrer} reroutes","No validated spoken-instruction oracle for outdated lines.")
    record("3.12",f"{state_count} navigation states, {len(dp('voice_asked'))} voice requests","No independently labelled route-dependent speech and direction oracle.")
if due:
    native=dp("native_reroute_plan")
    paired_native=[x for x in native if any(d["ns"]<=x.get("start_ns",x["ns"])<=d["ns"]+10e9 for d in due)]
    timed("3.03",paired_native,"Native Navigator::plan called after reroute_due; inclusive calculation span")
    pairs=paired(dp("off_detected"),due,lambda a,b:True,10)
    if pairs:le("3.02",max(pairs),"ms","Native off-route flag to reroute-due decision, confirmed internal timing; repeated flags may share a subsequent decision.")
    reroute_redraw=[x for x in dp("map_response") if x.get("kind")=="route_redraw" and any(0<=x["ns"]-y["ns"]<5e9 for y in success)]
    timed("3.04",reroute_redraw,"Reroute map-route request to completed GL render callback")
    v=paired(success,[x for x in dp("guidance_committed") if x.get("rerouted")],lambda a,b:True,8)
    if v:le("3.05",max(v),"ms","Native reroute-success marker to updated guidance state committed.")
# Injection distance and controlled 40m route departure lower bounds.
try:inject=list(csv.DictReader((E/"injection.csv").open()))
except Exception:inject=[]
def dist(a,b):return math.hypot((float(a[0])-float(b[0]))*111195,(float(a[1])-float(b[1]))*68400)
trajectory=[(float(x["lat"]),float(x["lon"])) for x in inject]
distance=sum(dist(a,b) for a,b in zip(trajectory,trajectory[1:]))
def gap(pt,poly):
    x,y=pt[0]*111195,pt[1]*68400;v=math.inf
    for a,b in zip(poly,poly[1:]):
        ax,ay=a[0]*111195,a[1]*68400;bx,by=b[0]*111195,b[1]*68400
        dx,dy=bx-ax,by-ay;den=dx*dx+dy*dy
        f=0 if not den else max(0,min(1,((x-ax)*dx+(y-ay)*dy)/den))
        v=min(v,math.hypot(x-ax-f*dx,y-ay-f*dy))
    return v
snap=[]
for p in E.glob("route-*.json"):
    try:
        j=json.loads(p.read_text());pts=j["points"];snap.append((j["ns"],list(zip(pts[::2],pts[1::2])),j))
    except Exception:pass
snap.sort()
if snap and inject and M.get("injection_start_uptime_s") is not None:
    ref=M["injection_start_uptime_s"]*1e9;idx=0;was_near=False;departures=[]
    for r,pt in zip(inject,trajectory):
        ns=ref+float(r["host_elapsed_s"])*1e9
        while idx+1<len(snap) and snap[idx+1][0]<=ns:idx+=1;was_near=False
        delta=gap(pt,snap[idx][1])
        if delta<=25:was_near=True
        if was_near and delta>40 and r["gps_sent"]=="1":
            departures.append((ns,idx,delta));was_near=False
    observations=[]
    for ns,idx,delta in departures:
        off=next((x for x in dp("off_detected") if ns-1e9<=x["ns"]<=ns+20e9),None)
        new=next((x for x in success if ns-1e9<=x["ns"]<=ns+20e9),None)
        render=next((x for x in dp("map_response") if new and x.get("kind")=="route_redraw" and new["ns"]<=x["ns"]<=new["ns"]+5e9),None)
        observations.append({"route":idx+1,"distance_from_route_m":round(delta,1),"threshold_crossing_ns":round(ns),"off_after_ms":round((off["ns"]-ns)/1e6,1) if off else None,"new_after_ms":round((new["ns"]-ns)/1e6,1) if new else None,"render_after_ms":round((render["ns"]-ns)/1e6,1) if render else None})
    (E/"deviation-observations.json").write_text(json.dumps(observations,indent=2))
    if observations:
        vals=[x["off_after_ms"] for x in observations if x["off_after_ms"] is not None]
        ends=[x["render_after_ms"] for x in observations if x["render_after_ms"] is not None]
        record("3.01",f"{len(observations)} crossings >40 m away; matched native event delays {vals} ms","deviation-observations.json; crossing sampled once/second, not exact junction departure time.")
        record("3.06",f"crossing-to-render samples {ends} ms","deviation-observations.json; 40 m threshold is a lower-bound trigger, not exact junction-departure-to-render/voice timing.")
        offverify=[x for x in host if x.get("event")=="network_state_verified" and x.get("verified") and not x.get("connected")]
        onverify=[x for x in host if x.get("event")=="network_state_verified" and x.get("verified") and x.get("connected")]
        for o in offverify:
            start=o["device_uptime_s"]*1e9;end=next((x["device_uptime_s"]*1e9 for x in onverify if x["device_uptime_s"]*1e9>=start),math.inf)
            v=[x["ms"] for x in dp("native_reroute_plan") if start<x["ns"]<end and finite(x.get("ms"))]
            if v:record("3.07",f"offline native calculation spans {v} ms","Verified network-off window; stage-only calculation, not offline end-to-end reroute.")
# Software GPS filter controlled samples. Timings deliberately labelled as logical stream capacity, not provider delivery or endurance.
gps=pick("gps_capacity")
for i,hz in [("4.01",1),("4.02",5),("4.03",10)]:
    a=[x for x in gps if x.get("hz")==hz]
    if a:
        x=a[0];ok=x["output_count"]==x["input_count"] and x["wall_ms"]<=x["logical_seconds"]*1000
        record(i,f"{x['output_count']}/{x['input_count']} at {hz} Hz logical timestamps; {x['wall_ms']:.3f} ms CPU/wall span","On-device synthetic reference GPS filter inputs, processing capacity only, not hardware acquisition.","PASS" if ok else "FAIL")
if gps:
    ns=[x["output_count"] for x in gps]
    record("4.04",f"{min(ns)}–{max(ns)} outputs for 60 s logical streams","Known 1/5/10 Hz input fixtures, accelerated; actual provider cadence separate.","PASS" if len(ns)==3 and min(ns)>=60 and max(ns)<=600 else "FAIL")
    le("4.11",max(values(gps,"heading_error_deg"),default=math.nan),"deg","Maximum calculated heading error vs stationary-direction northbound 12 m/s synthetic reference after ten seconds; not real GNSS accuracy.")
    le("4.12",max(values(gps,"speed_error_mph"),default=math.nan),"mph","Maximum calculated speed error vs known 12 m/s reference after ten seconds.")
hour=pick("gps_hour_capacity")
if len(hour)>=2:
    ns=[x["output_count"] for x in hour]
    record("4.05",f"{min(ns)}–{max(ns)} outputs for hour-length logical streams","Accelerated hour of timestamps, software processing capacity only, not one physical hour or battery endurance.","PASS" if min(ns)>=3600 and max(ns)<=36000 and all(x["output_count"]==x["input_count"] for x in hour) else "FAIL")
out=pick("gps_outlier");invalid=pick("invalid_gps")
for i,a in [("4.14",out),("11.01",invalid)]:
    if a:
        if any(not x.get("rejected") for x in a):record(i,f"{sum(bool(x.get('rejected')) for x in a)}/{len(a)} rejected, timing {values(a)} ms","Controlled on-device GPS filter invalid/outlier input; at least one not rejected.","FAIL")
        else:timed(i,a,"Controlled on-device GPS filter rejection confirmed by reference input and resulting position")
stale=values(pick("gps_stale_probe"),"coasting_after_s")
if stale:le("4.15",max(stale),"s","GPS filter predicted after input cessation, sampled every 0.5 s; coasting detection.")
for h in host:
    if h.get("event")=="location_enabled" and finite(h.get("device_uptime_s")):
        s=h["device_uptime_s"]*1e9
        a=next((x for x in dp("gps_filtered") if x["ns"]>=s and x.get("track")=="Tracked"),None)
        if a:le("4.13",(a["ns"]-s)/1e9,"s","Device location-enable completion to next filtered GPS fix with Tracked state.")
timed("5.01",dp("native_map_match"),"Native RouteMatcher::update processing span on confirmed journey")
if nav:
    good=sum(x.get("on") is True for x in nav)
    record("5.02",f"{good}/{len(nav)} on-route state samples (includes deliberate deviations)","App's on-route flag is not independently validated road identity; no 99.9% inference.")
    record("5.03",f"{len(success)} reroute successes; {len(nav)} navigation states","No independent wrong-road identification and correction oracle.")
    for i in ("6.01","6.02","6.03","6.04","6.05","6.06","6.07","6.10","6.11"):
        nsteps=sum(len(j.get("steps",[])) for _,_,j in snap)
        roundabouts=sum(s.get("type")=="Roundabout" for _,_,j in snap for s in j.get("steps",[]))
        wrong=sum(x.get("wrongway") is True for x in nav)
        record(i,f"{nsteps} route-snapshot steps ({roundabouts} roundabouts), {len(nav)} navigation samples, wrong-way flags={wrong}","Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability.")
    timed("6.08",dp("guidance_committed"),"New GPS navigation estimate dispatched to committed guidance state")
voice=paired(dp("voice_asked"),[x for x in dp("voice_fate") if x.get("fate")=="Started"],lambda a,b:a.get("id")==b.get("id"),30)
if voice:le("6.09",max(voice),"ms",f"Voice request to actual Android audio/TTS Started callback; n={len(voice)}.")
frames=dp("map_frame")
if len(frames)>1:
    duration=values(frames,"duration_ms");span=(frames[-1]["ns"]-frames[0]["ns"])/1e9
    fps=(len(frames)-1)/span if span>0 else 0
    windows=collections.Counter(int((x["ns"]-frames[0]["ns"])//5_000_000_000) for x in frames)
    full=[n/5 for k,n in windows.items() if k<max(windows)]
    if full:ge("7.01",min(full),"fps",f"Lowest full five-second render window; overall {fps:.2f} fps, n={len(frames)} successful GL callbacks; pacing can intentionally vary.")
    record("7.02",f"observed {fps:.2f} fps average","No independently configured and verified 120 Hz display; high-refresh target not inferable.")
    record("4.06",f"map callbacks {fps:.2f}/s; marker submissions {len([x for x in dp('map_response') if x.get('kind')=='marker'])}","Map callback frequency is not independent interpolated vehicle marker position frequency.")
    if duration:
        le("7.03",max(duration),"ms","Largest successful native GL-render callback time, CPU/submit span, not a GPU presentation fence.")
        record("7.04",f"max callback {max(duration):.3f} ms","No verified 120 Hz rendering session.")
        slow=sum(t>16.67 for t in duration)
        le("7.14",100*slow/len(duration),"%",f"{slow}/{len(duration)} render callbacks over 16.67 ms, CPU/submit timing, not frame presentation jank.")
    record("7.15",f"{len(frames)} render callback observations","No continuous independent pixel-level map flicker oracle; periodic screenshots retained.")
    record("7.16",f"{len(snap)} route snapshots","No continuous independent pixel-level route-overlay visibility oracle.")
timed("7.07",pick("local_tile_read"),"Local PMTiles retrieval/decompression; file-based cache/pack reads, not network or GPU-cache validation")
search=pick("search_results")
if search:
    # The app publishes the offline list all at once; wait-to-list includes its debounce.
    timed("8.01",search,"Search effect start to first committed offline results (same publication as complete local list; includes debounce)")
    timed("8.02",search,"Search effect to complete offline results state, includes debounce; no configured live search provider")
for i in ("8.03","8.04","8.05","8.09"):
    a=pick("search_probe",id=i)
    if not a:continue
    if i=="8.09" and not M.get("probe_offline_verified"):
        record(i,f"{values(a)} ms","Direct local search engine observed but network-off condition not verified.");continue
    if not all(x.get("ok") for x in a):record(i,f"{sum(bool(x.get('ok')) for x in a)}/{len(a)} returned results","Direct query on current pinned search file; some returned none.","FAIL")
    elif i in ("8.04","8.05") and not all(x.get("top3_match") for x in a):record(i,f"{values(a)} ms; expected reference match missing","Latency of returned results recorded, but target lookup did not resolve expected destination.","FAIL")
    else:timed(i,a,"Direct on-device local Search.query controlled queries: "+", ".join(str(x.get("query")) for x in a))
picks=paired(pick("search_pick"),[x for x in pick("preview_ready") if x.get("ok")],lambda a,b:True,180)
if picks:le("8.08",max(picks),"ms","Search result selected to route-preview result state committed; excludes final map frame.")
for i in ("8.10","8.11","8.12"):
    a=pick("search_probe",id=i)
    if a:record(i,f"{sum(x.get('top3_match') is True for x in a)}/{len(a)} labelled query matches","Small fresh query corpus; cannot establish population search correctness percentage; per-query outputs retained.")
timed("9.04",dp("eta_update"),"Native remaining-distance and remaining-ETA recomputation span")
if len(nav)>1:
    times=[(b["ns"]-a["ns"])/1e9 for a,b in zip(nav,nav[1:]) if not a.get("coasting") and not b.get("coasting")]
    if times:le("9.05",max(times),"s","Max interval between observed guidance-state ETA computations, excluding coasting boundaries; single journey.")
    eta=[x["eta_s"] for x in nav if finite(x.get("eta_s"))]
    arrivals=[x for x in nav if x.get("arrived")]
    if eta:
        record("9.01",f"initial ETA {eta[0]:.1f} s; final ETA {eta[-1]:.1f} s; injection duration {M.get('injection_duration_s','—')} s","No independent reference journey arrival durations; one deliberate-detour simulation cannot establish weighted absolute ETA error.")
        record("9.12",f"{len(eta)} ETA observations","ETA changes can be justified by missed turns, interruptions, speed and rerouting; no adjudicated unjustified-oscillation oracle.")
    if arrivals:
        x=arrivals[0]
        record("9.06",f"arrival at device uptime {x['ns']/1e9:.3f}s","App arrival event captured; exact independent arrival threshold and on-screen presentation time not established.")
    record("10.01",f"{M.get('started_journeys',0)} active journey; arrival={'yes' if arrivals else 'not observed'}","One journey demonstrates only this observation, not 99.99% crash-free rate.")
    record("10.07",f"{len(arrivals)} arrival-state samples","No statistically adequate reference set for false-arrival rate.")
    record("10.08",f"{M.get('started_journeys',0)} active journey","No statistically adequate loss-rate exposure.")
log=raw("logcat.txt")
crash=len(re.findall(r"FATAL EXCEPTION|ANR in com\.drivemate\.app",log))
record("10.03",f"{crash} matched fatal/ANR log lines","Logcat candidate lines are not adjudicated app-specific ANR events; one run cannot establish rate.")
net=[x for x in host if x.get("event")=="network_state_verified"]
if net:record("11.06",str([{k:x.get(k) for k in ("connected","verified","device_uptime_s")} for x in net]),"OS connectivity state observed; not completed app-level request/service recovery.")
memory=[]
for p in sorted(E.glob("drive-*-memory.txt")):
    text=p.read_text(errors="replace")
    v=re.search(r"TOTAL PSS:\s*([\d,]+)",text) or re.search(r"^\s*TOTAL\s+([\d,]+)\s+",text,re.M)
    if v:memory.append(int(v[1].replace(",",""))*1024/1e6)
if memory and M.get("started_journeys"):
    le("12.03",statistics.median(memory),"MB",f"Observed median active-process PSS, decimal MB, n={len(memory)}: {memory}")
    le("12.04",max(memory),"MB",f"Largest sampled active-process PSS, not true instantaneous peak; n={len(memory)}: {memory}")
# Specific reasons for targets which cannot be assessed honestly in this invocation.
why={
"1.02":"No independently synchronized touch-ready frame; Android TotalTime measures initial display only.",
"1.03":"No Android-reported WARM lifecycle launch.", "1.04":"No Android-reported HOT lifecycle launch.", "1.05":"No valid HOT/background resume timing.",
"1.06":"No paired app button callback and resulting screen commit.", "1.07":"Search button callback/screen commit missing.", "1.08":"Settings button callback/screen commit missing.",
"1.09":"No completed map overview redraw recorded.", "1.10":"No completed theme change frame recorded.", "1.11":"No verified restoration of previously persisted navigation/UI state across a lifecycle interruption.",
"3.01":"No independently timed route departure and matching off-route event.", "3.02":"No paired native off-route/due timing.", "3.03":"No isolated active-reroute native plan span.", "3.04":"No proven reroute-to-frame event pairing.", "3.05":"No paired native reroute success and guidance commit.", "3.06":"No independently timed complete departure-to-map/guidance sequence.", "3.07":"No completed reroute during a verified offline interval.",
"3.08":"No valid reroute sample; one journey cannot establish 99.99% reliability.", "3.09":"No sufficient mileage or independent false-reroute oracle.", "3.10":"No independently verified repeated unnecessary reroute.", "3.11":"No independent route/speech adjudication.", "3.12":"No independent speech-instruction consistency oracle.",
"4.05":"No complete logical hour GPS software probe returned.", "4.06":"No independent interpolated marker frame rate.", "4.13":"No paired GPS-enable and tracked-state recovery.", "4.14":"No controlled outlier rejection result.", "4.15":"No stale-state observation.",
"5.02":"No independent road-identity reference for each noisy fix.", "5.03":"No verified wrong-road match and subsequent correction.",
"6.09":"No paired voice request and Android actual playback-start event.",
"7.02":"No 120 Hz display mode independently verified.", "7.04":"No 120 Hz frame sequence.", "7.05":"No map surface-to-first-successful-render event.", "7.06":"No controlled online map request with a visible rendered tile.", "7.07":"No local tile read events.", "7.08":"No live online tile source/configured service and isolated tile latency.", "7.11":"No verified completed camera-transition timing.", "7.14":"No sufficient native render callback durations.", "7.15":"No continuous independently validated visual flicker oracle.", "7.16":"No continuous independently validated route-visibility oracle.",
"8.01":"No UI search result publication event.", "8.02":"No completed UI search result publication.", "8.08":"No matching search-result pick and routed preview commit.", "8.10":"No statistically adequate independently labelled search corpus.", "8.11":"No statistically adequate address corpus.", "8.12":"No statistically adequate typo query corpus.",
"9.01":"No reference-journey ETA corpus.", "9.02":"No 30-minute reference journeys and median.", "9.03":"No 60-minute reference journeys and median.", "9.04":"No native ETA update events.", "9.05":"No sufficient guidance state cadence.", "9.06":"No independently timestamped arrival condition.", "9.07":"No configured live traffic feed and controlled refresh observation.", "9.08":"No controlled synthetic traffic incident processing result.", "9.09":"No live incident plus independently timed visible map/UI indicator.", "9.10":"No verified closure avoidance with independent closed-road reference.", "9.11":"No controlled live traffic alternatives refresh cadence.", "9.12":"No independently labelled unjustified ETA oscillations.",
"10.01":"Insufficient journey population for crash-free reliability.", "10.03":"Insufficient ANR rate denominator.", "10.04":"Insufficient legitimate-route outcomes for 0.01% failure rate.", "10.05":"Insufficient navigation exposure for interruption rate.", "10.06":"Insufficient mileage and recoverable-error adjudication.", "10.07":"Insufficient independently adjudicated arrivals.", "10.08":"Insufficient journey-loss denominator.", "10.09":"No backend monitoring availability window or configured provider.", "10.10":"No comprehensive critical-defect adjudication; absence cannot be guaranteed.", "10.11":"No comprehensive severe-defect adjudication.", "10.12":"No non-memory resource lifecycle/leak oracle.", "10.13":"No independent safety defect validation across representative road conditions.", "10.14":"No end-to-end integrity oracle across persisted application data.",
"11.01":"No controlled invalid GPS input/rejection measurement.", "11.02":"No independently verified incorrect road match/recovery.", "11.03":"No failed-route fallback probe result.", "11.04":"No controlled unavailable voice output/fallback trigger.", "11.05":"No intentional crash-and-restore event in the single journey.", "11.06":"No confirmed application-level network request recovery; OS toggle alone insufficient."
}
defaults={"1":"Lifecycle/action timing evidence not captured.","2":"Corresponding valid direct Android route operation not captured.","3":"Navigation event missing or not independently timed.","4":"Required GPS software probe or event not captured.","5":"Road-matching reference/timing absent.","6":"No independently adjudicated manoeuvre/voice corpus or enough opportunities for the target.","7":"Matching renderer/visual stage evidence absent.","8":"Search probe/result or reference accuracy oracle absent.","9":"Reference timing/traffic data absent.","10":"No representative reliability or independent defect oracle.","11":"Controlled recovery event not captured.","12":"No active-journey process memory samples."}
counts=collections.Counter()
outrows=[]
for i,name,threshold in rows:
    s,v,p=results.get(i,("NOT MEASURABLE","—",why.get(i,defaults[i.split(".")[0]])))
    counts[s]+=1;outrows.append([i,name,threshold,s,v,p])
headers=[
"# DriveMate fresh instrumented benchmark — 122 targets",
"",
"Only this GitHub Actions run's fresh observations. One active Android navigation attempt at most. Direct on-device software probes do not launch extra active navigation sessions. Instrumented debug APK; production source not committed or changed.",
"",
f"**PASS {counts['PASS']} · FAIL {counts['FAIL']} · NOT MEASURABLE {counts['NOT MEASURABLE']}**",
f"- GO attempts: {M.get('go_attempts',0)}; confirmed navigation starts: {M.get('started_journeys',0)}.",
f"- Recorded simulated trajectory: {distance:.1f} m ({distance/1609.344:.3f} mi); {len(inject)} samples; {sum(x.get('gps_sent')=='1' for x in inject)} GPS commands.",
f"- Injection duration: {M.get('injection_duration_s','not measured')} s; completed: {M.get('completed_injections',False)}; GPS source: {M.get('gps_input_source','not recorded')}.",
f"- Actual app GPS callbacks during navigation: {len(dp('gps_received'))}; navigation-state updates: {len(nav)}; reroute requests: {len(due)}; native successes: {len(success)}; arrival-state samples: {sum(x.get('arrived') is True for x in nav)}.",
f"- Intended missed turns: {F.get('intended_deviations','not prepared')}; route snapshots: {len(snap)}; error: {M.get('runner_error','none recorded')}.",
f"- Direct probe completion: {bool(pick('probe_done'))}; verified offline during probes: {M.get('probe_offline_verified','unknown')}.",
"- Evidence: bench-events.jsonl, fixture files, route snapshots, injection.csv, events.jsonl, screenshots/XML, app logcat and per-drive memory samples. Sample-scope results do not establish fleet reliability. Any unavailable or unsupported target is explicitly NOT MEASURABLE.",
"",
"| ID | Target | Threshold | Result | Actual / observation | Evidence / reason |","|---|---|---|---|---|---|"]
for row in outrows:headers.append("| "+" | ".join(str(x).replace("|","/").replace("\n"," ") for x in row)+" |")
(E/"report.md").write_text("\n".join(headers)+"\n")
with (E/"report.tsv").open("w") as f:
    w=csv.writer(f,delimiter="\t");w.writerow(["id","target","threshold","status","observed","evidence"]);w.writerows(outrows)
print(f"Scored exactly {len(outrows)} targets: {dict(counts)}")
