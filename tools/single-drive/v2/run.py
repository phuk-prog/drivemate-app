"""Single Android UI/real-GPS-provider session. No retries of the journey."""
import csv, json, math, os, pathlib, re, subprocess, time, traceback, xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
P=pathlib.Path; E=P("evidence"); PKG="com.drivemate.app"; ACT=PKG+"/.MainActivity"
F=json.loads((E/"fixture.json").read_text())
APK=next(P("app/build/outputs/apk/debug").glob("*x86_64*debug.apk"))
m={"started_journeys":0,"completed_injections":False}
def save(): (E/"measurements.json").write_text(json.dumps(m,indent=2))
def cmd(*args,timeout=60,check=True,data=None):
    r=subprocess.run(args,input=data,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
    if check and r.returncode: raise RuntimeError(f"{args}: {r.stdout[-800:]!r}")
    return r.stdout
def adb(*a,**k): return cmd("adb",*a,**k)
def shell(*a,**k): return adb("shell",*a,**k)
def rawfile(name,*args,**kw):
    p=E/name
    try: p.write_bytes(adb(*args,**kw))
    except Exception as ex: p.write_text(repr(ex))
def timestamp():
    return {"host_epoch_ms":round(time.time()*1000),"host_monotonic":time.monotonic()}
def event(kind,**kwargs):
    with (E/"events.jsonl").open("a") as f: f.write(json.dumps({"event":kind,**timestamp(),**kwargs})+"\n")
def uptime(): return float(shell("cat","/proc/uptime").split()[0])
source="emulator"
def geo(p,speed=0):
    if source=="mock_gps":
        out=shell("cmd","location","providers","set-test-provider-location","gps","--location",f"{p[0]:.7f},{p[1]:.7f}","--accuracy","3")
    else:
        out=adb("emu","geo","fix",f"{p[1]:.7f}",f"{p[0]:.7f}","0","10",f"{speed*1.943844:.2f}")
    if b"KO" in out or b"Exception" in out or b"Unknown command" in out: raise RuntimeError(out)
def bench_events():
    path=E/"bench-events.jsonl"
    if not path.exists(): return []
    result=[]
    for line in path.read_text(errors="replace").splitlines():
        try: result.append(json.loads(line))
        except Exception: pass
    return result
def wait_event(predicate,seconds,stationary=None):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        found=next((x for x in reversed(bench_events()) if predicate(x)),None)
        if found:return found
        if stationary is not None:geo(stationary)
        time.sleep(.8)
    return None
def test_provider():
    global source
    shell("appops","set","com.android.shell","android:mock_location","allow")
    rawfile("location-help.txt","shell","cmd","location","help",check=False)
    # Use LocationManager test GPS provider only if emulator hardware GPS never reaches the app.
    shell("cmd","location","providers","add-test-provider","gps","--requiresSatellite","--supportsAltitude","--supportsSpeed","--supportsBearing")
    shell("cmd","location","providers","set-test-provider-enabled","gps","true")
    source="mock_gps";m["gps_input_source"]=source;event("mock_gps_fallback")
def broadcast(mode):
    return shell("am","broadcast","-n",PKG+"/.benchmark.ProbeReceiver","--es","mode",mode,timeout=30)
def network_off():
    shell("svc","wifi","disable");shell("svc","data","disable")
def network_on():
    shell("svc","wifi","enable");shell("svc","data","enable")
def wait_network(wanted,seconds=15):
    until=time.monotonic()+seconds
    while time.monotonic()<until:
        d=shell("dumpsys","connectivity",timeout=15,check=False).decode(errors="replace")
        match=re.search(r"Active default network:\s*(\S+)",d)
        if match and (match[1]!="none")==wanted:return True
        time.sleep(.5)
    return False

def screen(name):
    rawfile(name+".png","exec-out","screencap","-p",timeout=12,check=False)
def ui(name):
    try:
        out=shell("uiautomator","dump","/sdcard/benchmark.xml",timeout=15,check=False)
        if b"ERROR" in out: return None
        data=adb("exec-out","cat","/sdcard/benchmark.xml",timeout=6)
        (E/(name+".xml")).write_bytes(data)
        return (ET.fromstring(data),time.monotonic())
    except Exception as e:
        event("ui_observation_error",tag=name,error=str(e)); return None
def node(tree,words,enabled=True):
    if tree is None:return None
    root,_=tree
    parents={c:p for p in root.iter("node") for c in p}
    for n in root.iter("node"):
        if not any(w.casefold() in (n.get("text","").casefold(),n.get("content-desc","").casefold()) for w in words):continue
        if n.get("class")=="android.widget.EditText":continue
        # Text children can be enabled although the actual button is disabled.
        target=n
        while target is not None and target.get("clickable")!="true":target=parents.get(target)
        if target is None:continue
        if target.get("enabled")=="true":return target
    return None
def tap(n):
    a,b,c,d=map(int,re.findall(r"\d+",n.get("bounds")))
    shell("input","tap",str((a+c)//2),str((b+d)//2))
def find(words,tag,seconds=60):
    until=time.monotonic()+seconds
    attempts=0
    while time.monotonic()<until:
        attempts+=1
        tree=ui(f"{tag}-{attempts:02d}")
        n=node(tree,words)
        if n is not None:return n,tree[1]
        time.sleep(.25)
    raise RuntimeError("UI did not show enabled "+str(words))
def try_ui_probe(words,tag):
    try:
        n,_=find(words,tag,10)
        t=time.monotonic()
        tap(n)
        v=ui(tag+"-opened")
        if v: m[tag+"_observation_ms"]=round((v[1]-t)*1000)
        screen(tag)
        shell("input","keyevent","4")
    except Exception as ex:event("probe_unavailable",probe=tag,error=str(ex))
def ps(tag):
    for name,args in [
        ("memory",("shell","dumpsys","meminfo",PKG)),
        ("gfx",("shell","dumpsys","gfxinfo",PKG,"framestats")),
        ("net",("shell","dumpsys","connectivity")),
        ("proc",("shell","cat","/proc/uptime"))]:
        rawfile(f"{tag}-{name}.txt",*args,timeout=25,check=False)
def dist(a,b):return math.hypot((a[0]-b[0])*111195,(a[1]-b[1])*68400)
def sampled(points,step):
    result=[points[0]]; total=0.; nxt=step
    for a,b in zip(points,points[1:]):
        d=dist(a,b)
        if d<=0: continue
        while nxt<=total+d:
            t=(nxt-total)/d;result.append([a[0]+(b[0]-a[0])*t,a[1]+(b[1]-a[1])*t]);nxt+=step
        total+=d
    if dist(result[-1],points[-1])>.2:result.append(points[-1])
    return result
def pull_traces():
    shell("am","force-stop",PKG,check=False)
    listing=shell("run-as",PKG,"ls","files/traces",check=False).decode(errors="replace")
    (E/"trace-list.txt").write_text(listing)
    for n in listing.splitlines():
        if re.fullmatch(r"(?:drive-\d+\.csv|log-\d+\.jsonl)",n.strip()):
            rawfile(n.strip(),"exec-out","run-as",PKG,"cat","files/traces/"+n.strip(),timeout=60)
stream=None
stream_file=None
try:
    save()
    rawfile("device.txt","shell","getprop")
    rawfile("display.txt","shell","dumpsys","display")
    adb("install",str(APK),timeout=180)
    shell("run-as",PKG,"mkdir","-p","files","shared_prefs")
    tar=subprocess.Popen(["tar","-C","build/single-seed","-cf","-","routing","search","maps"],stdout=subprocess.PIPE)
    unpack=subprocess.run(["adb","shell","-T","run-as",PKG,"tar","-xf","-","-C","files"],stdin=tar.stdout,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=600)
    tar.stdout.close()
    assert tar.wait()==0 and unpack.returncode==0,unpack.stdout
    settings='<?xml version="1.0" encoding="utf-8" standalone="yes"?><map><boolean name="setupDone" value="true"/><boolean name="recordDrives" value="true"/></map>'
    adb("shell","-T",f"run-as {PKG} sh -c 'cat > shared_prefs/settings.xml'",data=settings.encode())
    for p in ["ACCESS_FINE_LOCATION","ACCESS_COARSE_LOCATION","POST_NOTIFICATIONS"]:
        shell("pm","grant",PKG,"android.permission."+p,check=False)
    shell("cmd","location","set-location-enabled","true")
    shell("input","keyevent","82",check=False)
    adb("logcat","-c")
    stream_file=(E/"bench-events.jsonl").open("wb",buffering=0)
    stream=subprocess.Popen(["adb","logcat","-v","raw","-s","DM_BENCH:I","*:S"],stdout=stream_file,stderr=subprocess.STDOUT)
    # GPS provider primed at the actual planned start. No movement before navigation.
    geo(F["start"])
    m["launch_pre_uptime_s"]=uptime();event("cold_launch")
    startout=shell("am","start","-W","-n",ACT).decode()
    (E/"cold-launch.txt").write_text(startout)
    t=re.search(r"TotalTime:\s*(\d+)",startout)
    if t:m["cold_launch_total_ms"]=int(t.group(1))
    m["gps_input_source"]=source
    def fix_at_start(x): return x.get("event")=="gps_received" and dist((x.get("lat",0),x.get("lon",0)),F["start"])<55
    if not wait_event(fix_at_start,25,F["start"]):
        test_provider()
        if not wait_event(fix_at_start,30,F["start"]):
            raise RuntimeError("No verified GPS callback at fixture start; no drive attempted")
    find(["Search for a place","Where to?"],"home",120)
    screen("home")
    event("gps_preflight_verified")
    # Lifecycle checks without starting another navigation journey.
    shell("input","keyevent","3");time.sleep(1)
    rawfile("hot-launch.txt","shell","am","start","-W","-n",ACT)
    if wait_event(lambda x:x.get("event")=="window_focus",5) is None:time.sleep(1)
    broadcast("finish");time.sleep(1)
    rawfile("warm-launch.txt","shell","am","start","-W","-n",ACT)
    if not wait_event(fix_at_start,12,F["start"]):event("warm_fix_not_verified")
    find(["Search for a place","Where to?"],"home-after-warm",90)
    # Use real map gesture methods through the debug-only receiver.
    for mode in ["pan","zoom","style","recenter"]:
        broadcast(mode);time.sleep(1.2)
    screen("map-probes")
    # Fresh offline direct JNI probes; this is not a second active navigation journey.
    network_off()
    m["probe_offline_verified"]=wait_network(False,20);save()
    event("probe_requested",offline=m["probe_offline_verified"])
    rawfile("probe-start.txt","shell","am","broadcast","-n",PKG+"/.benchmark.ProbeReceiver","--es","mode","probe",timeout=30)
    if not wait_event(lambda x:x.get("event")=="probe_done",540,F["start"]):
        raise RuntimeError("Direct probes did not finish; do not contaminate the journey with competing workloads")
    network_on();m["network_restored_before_drive"]=wait_network(True,25);save()

    # UI observations provide coarse bounds, not sub-100 ms measurements.
    try_ui_probe(["Settings"],"settings")
    try:
        n,_=find(["Search for a place","Where to?"],"search-entry",15)
        t0=time.monotonic();tap(n)
        tree=ui("search-open")
        if tree:
            m["search_open_observation_ms"]=round((tree[1]-t0)*1000)
            field=next((x for x in tree[0].iter("node") if x.get("class")=="android.widget.EditText"),None)
            if field is not None:
                tap(field); t0=time.monotonic()
                shell("input","text","Milton%sKeynes")
                out=ui("search-results")
                if out:m["search_results_observation_ms"]=round((out[1]-t0)*1000)
                screen("search-results")
        try:
            # Pick a search result and wait for preview only; do not start navigation.
            shell("input","keyevent","4");time.sleep(.4)
            result, _=find(["Milton Keynes"],"search-result-pick",15)
            tap(result)
            find(["GO"],"search-to-route",180)
            screen("search-to-route")
            shell("input","keyevent","4");time.sleep(.5)
        except Exception as ex:
            event("search_to_route_unavailable",error=str(ex))
            shell("input","keyevent","4");time.sleep(.5)
    
    except Exception as ex:event("search_probe_unavailable",error=str(ex))
    # This is the one journey's destination, not a second drive.
    dst=F["destination"]
    geo(F["start"])
    t0=time.monotonic();event("preview_requested",destination=dst)
    out=shell("am","start","-W","-a","android.intent.action.VIEW","-d",f"geo:{dst[0]},{dst[1]}","-n",ACT)
    (E/"preview-intent.txt").write_bytes(out)
    go,t1=find(["GO"],"preview",210)
    m["preview_go_observation_ms"]=round((t1-t0)*1000)
    screen("preview");rawfile("gfx-before.txt","shell","dumpsys","gfxinfo",PKG,"reset",check=False)
    # Exactly one GO attempt. Guard by clickable parent enabled AND app-emitted active state.
    m["go_attempts"]=1;m["go_host_epoch_ms"]=round(time.time()*1000);m["go_device_uptime_s"]=uptime();save()
    tap(go);event("go_tapped")
    active=wait_event(lambda x:x.get("event")=="drive_state" and x.get("active") is True,60,F["start"])
    if not active: raise RuntimeError("GO did not establish active navigation; do not inject a trajectory")
    m["started_journeys"]=1;m["drive_active_ns"]=active["ns"];save()
    state=wait_event(lambda x:x.get("event")=="nav_state" and x.get("ns",0)>=active["ns"],35,F["start"])
    if not state:raise RuntimeError("Drive active but no verified navigation update; do not move")
    screen("drive-start");ui("drive-start");event("navigation_verified",state=state)

    points=sampled(F["coordinates"],12)
    # Outages are intentional. Keep first planned deviation offline; GPS outage
    # later along the same continuous trajectory; no new route launch.
    net_off=max(8,int(len(points)*.14));net_on=min(len(points)-20,net_off+22)
    gps_off=max(net_on+5,int(len(points)*.60));gps_on=min(len(points)-5,gps_off+10)
    if not net_off<net_on<gps_off<gps_on:raise RuntimeError("fixture too short for disturbances")
    m["planned_samples"]=len(points);m["planned_distance_m"]=F["distance_m"];m["injection_start_uptime_s"]=uptime();m["injection_start_epoch_ms"]=round(time.time()*1000);save()
    event("injection_start",device_uptime_s=m["injection_start_uptime_s"])
    logging=ThreadPoolExecutor(max_workers=2)
    pending=[]
    def verify_net(wanted,index):
        ok=wait_network(wanted,15)
        event("network_state_verified",connected=wanted,verified=ok,index=index,device_uptime_s=uptime())
    clock=time.monotonic(); active_loc=True
    with (E/"injection.csv").open("w",newline="") as f:
        w=csv.writer(f);w.writerow(["index","host_epoch_ms","host_elapsed_s","lat","lon","gps_sent","command_ms"])
        for i,p in enumerate(points):
            if i==net_off:
                network_off();event("network_disabled",index=i,device_uptime_s=uptime())
                pending.append(logging.submit(rawfile,"network-disabled.txt","shell","dumpsys","connectivity",timeout=15,check=False))
                pending.append(logging.submit(verify_net,False,i))
            if i==net_on:
                network_on();event("network_enabled",index=i,device_uptime_s=uptime())
                pending.append(logging.submit(rawfile,"network-restored.txt","shell","dumpsys","connectivity",timeout=15,check=False))
                pending.append(logging.submit(verify_net,True,i))
            if i==gps_off:
                shell("cmd","location","set-location-enabled","false");active_loc=False;event("location_disabled",index=i,device_uptime_s=uptime())
            if i==gps_on:
                shell("cmd","location","set-location-enabled","true");active_loc=True;event("location_enabled",index=i,device_uptime_s=uptime())
            before=time.monotonic();epoch=round(time.time()*1000)
            if active_loc: geo(p,0 if i==len(points)-1 else 12)
            w.writerow([i,epoch,round(before-clock,3),*p,int(active_loc),round((time.monotonic()-before)*1000,1)]);f.flush()
            if i in {0,len(points)//4,len(points)//2,3*len(points)//4,len(points)-1}:
                pending.append(logging.submit(ps,f"drive-{i:04d}"))
                pending.append(logging.submit(screen,f"drive-{i:04d}"))
            # Real time, not a fast replay. Never compensate for slow commands by emitting a burst.
            time.sleep(max(0,1.0-(time.monotonic()-before)))
    m["injection_duration_s"]=round(time.monotonic()-clock,3)
    m["injection_end_uptime_s"]=uptime();m["completed_injections"]=True;save()
    logging.shutdown(wait=True)
    for _ in range(8):geo(points[-1]);time.sleep(1)
    screen("arrival");ui("arrival")
    ps("after-drive")
    # Pull debug-only route snapshots before stopping app.
    listing=shell("run-as",PKG,"ls","files/benchmark",check=False).decode(errors="replace")
    (E/"benchmark-file-list.txt").write_text(listing)
    for n in listing.splitlines():
        if re.fullmatch(r"route-\d+\.json",n.strip()):
            rawfile(n.strip(),"exec-out","run-as",PKG,"cat","files/benchmark/"+n.strip())

except BaseException as e:
    m["runner_error"]=repr(e);(E/"runner-error.txt").write_text(traceback.format_exc());raise
finally:
    save()
    if stream is not None:
        stream.terminate()
        try:stream.wait(timeout=10)
        except subprocess.TimeoutExpired:stream.kill()
    if stream_file is not None:stream_file.close()
    rawfile("logcat.txt","logcat","-d","-v","epoch",timeout=45,check=False)
    try:
        ls=shell("run-as",PKG,"ls","files/benchmark",check=False).decode(errors="replace")
        for n in ls.splitlines():
            if re.fullmatch(r"route-\d+\.json",n.strip()):
                rawfile(n.strip(),"exec-out","run-as",PKG,"cat","files/benchmark/"+n.strip())
    except Exception as ex:event("route_snapshot_extract_error",error=str(ex))
    try:pull_traces()
    except Exception as ex:event("trace_extract_error",error=str(ex))
    if source=="mock_gps":
        shell("cmd","location","providers","remove-test-provider","gps",check=False)
    shell("cmd","location","set-location-enabled","true",check=False)
    shell("svc","wifi","enable",check=False);shell("svc","data","enable",check=False)
