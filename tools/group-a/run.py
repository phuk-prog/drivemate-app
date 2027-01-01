"""Adaptive stationary Android responsiveness benchmark. No GO tap, no journey, no old results."""
import argparse, collections, json, pathlib, re, subprocess, time, traceback, xml.etree.ElementTree as ET
P=pathlib.Path;E=P("evidence");E.mkdir(exist_ok=True)
ap=argparse.ArgumentParser();ap.add_argument("group",choices=["lifecycle","ui","search"]);a=ap.parse_args()
PKG="com.drivemate.app";ACT=PKG+"/.MainActivity";RECV=PKG+"/.benchmark.GroupAReceiver"
ids={"lifecycle":["1.01","1.02","1.03","1.04","1.05","1.11"],"ui":["1.06","1.07","1.08","1.09","1.10"],"search":["8.01","8.02","8.08"]}[a.group]
targets={i:(n,v,float(re.search(r"\d+(?:\.\d+)?",v).group())) for i,n,v in (l.split("\t") for l in P("tools/single-drive/targets.tsv").read_text().splitlines()) if i in ids}
samples=collections.defaultdict(list);serial=0
def line(file,x):
 with (E/file).open("a") as f:f.write(json.dumps(x,ensure_ascii=False)+"\n")
def host(kind,**kw):line("host-events.jsonl",{"event":kind,"clock":time.monotonic(),**kw})
def cmd(*args,timeout=35,check=True,data=None):
 p=subprocess.run(args,input=data,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
 if check and p.returncode:raise RuntimeError(f"{args}: {p.stdout[-500:]!r}")
 return p.stdout
def adb(*a,**kw):return cmd("adb",*a,**kw)
def sh(*a,**kw):return adb("shell",*a,**kw)
def uptime():return float(sh("cat","/proc/uptime").split()[0])*1e9
def save(name,*args,**kw):
 try:(E/name).write_bytes(adb(*args,**kw))
 except Exception as ex:(E/name).write_text(repr(ex))
def events():
 try:
  out=[]
  for l in (E/"events.jsonl").read_text(errors="replace").splitlines():
   try:
    x=json.loads(l)
    if isinstance(x,dict) and isinstance(x.get("ns"),(int,float)):out.append(x)
   except Exception:pass
  return out
 except OSError:return []
def latest(kind):
 return next((x for x in reversed(events()) if x.get("event")==kind),None)
def wait(pred,seconds=30):
 end=time.monotonic()+seconds
 while time.monotonic()<end:
  v=next((x for x in reversed(events()) if pred(x)),None)
  if v:return v
  time.sleep(.18)
 return None
def ev(kind,after=0,seconds=20,**kw):return wait(lambda x:x["ns"]>=after and x.get("event")==kind and all(x.get(k)==v for k,v in kw.items()),seconds)
def shot(tag):
 save(tag+".png","exec-out","screencap","-p",timeout=12,check=False)
def ui(tag):
 global serial
 serial+=1
 o=sh("uiautomator","dump","/sdcard/dm-a.xml",timeout=18,check=False)
 if b"ERROR" in o:return None
 b=adb("exec-out","cat","/sdcard/dm-a.xml",timeout=8)
 (E/f"{serial:03d}-{tag}.xml").write_bytes(b)
 try:return ET.fromstring(b)
 except ET.ParseError:return None
def node(tree,words):
 if tree is None:return None
 parents={c:p for p in tree.iter("node") for c in p}
 for n in tree.iter("node"):
  if n.get("class")=="android.widget.EditText":continue
  if not any(w.casefold() in (n.get("text","").casefold(),n.get("content-desc","").casefold()) for w in words):continue
  target=n
  while target is not None and target.get("clickable")!="true":target=parents.get(target)
  if target is not None and target.get("enabled")=="true":return target
 return None
def find(words,tag,seconds=30):
 until=time.monotonic()+seconds
 while time.monotonic()<until:
  n=node(ui(tag),words)
  if n is not None:return n
  time.sleep(.3)
 raise RuntimeError("No enabled clickable node "+str(words))
def tap(n):
 x1,y1,x2,y2=map(int,re.findall(r"\d+",n.get("bounds")));sh("input","tap",str((x1+x2)//2),str((y1+y2)//2))
def broadcast(mode):return sh("am","broadcast","-n",RECV,"--es","mode",mode,timeout=25)
def geo():
 # Only a stationary location. No movement or GO interaction.
 o=adb("emu","geo","fix","-0.772026","52.047024","0","10","0",timeout=8,check=False)
 if b"KO" in o or b"refused" in o:host("stationary_fix_issue",output=o.decode(errors="replace"))
def latest_screen():
 x=latest("screen_state");return x.get("screen") if x else None
def home():
 for _ in range(4):
  t=ui("home-check")
  n=node(t,["Search for a place","Where to?"])
  if n is not None and latest_screen()=="Home":return n
  if latest_screen()!="Home":
   sh("input","keyevent","4");time.sleep(.3)
  else:
   # The task may be backgrounded, bring it to front without new navigation.
   sh("am","start","-W","-n",ACT);time.sleep(.3)
 return find(["Search for a place","Where to?"],"home",30)
def frame(kind,value,after,seconds=15):
 return wait(lambda x:x.get("event")=="window_frame" and x.get("kind")==kind and (value is None or x.get("value")==value) and x.get("frame_ns",0)>=after,seconds)
def mapframe(kind,after,seconds=20):
 return wait(lambda x:x.get("event")=="map_frame" and x.get("kind")==kind and x.get("request_ns",0)>=after,seconds)
def diff(x,y,key="ns"):
 return (y[key]-x["ns"])/1e6
def rec(i,attempt,value,proof,valid=True,failure=False):
 assert i in ids
 if value is not None and (value<0 or value>300000):valid=False
 status="FAIL" if failure else ("NOT MEASURABLE" if not valid or value is None else "PASS" if value<=targets[i][2] else "FAIL")
 row={"id":i,"attempt":attempt,"ms":value,"status":status,"evidence":proof}
 samples[i].append(row);line("samples.jsonl",row);print("MEASUREMENT",json.dumps(row),flush=True)
def missing(i,attempt,reason):rec(i,attempt,None,reason,False)
def launch(tag):
 # The timestamp and Android activity invocation are issued in a single device shell.
 name=f"{tag}-launch.txt";raw=sh(f"cat /proc/uptime; am start -W -n {ACT}",timeout=75).decode(errors="replace")
 (E/name).write_text(raw)
 m=re.search(r"^([\d.]+)\s+[\d.]+",raw);t=float(m[1])*1e9 if m else uptime()
 p=re.search(r"LaunchState:\s*(\w+)",raw);v=re.search(r"TotalTime:\s*(\d+)",raw)
 return t,p.group(1) if p else "UNKNOWN",float(v[1]) if v else None,name
def cold(attempt):
 sh("am","force-stop",PKG);time.sleep(.4);geo()
 t,state,ms,name=launch(f"cold-{attempt}")
 if state=="COLD" and ms is not None:rec("1.01",attempt,ms,name+": Android COLD TotalTime (initial display)")
 else:missing("1.01",attempt,f"{name}: launch classified {state}, no validated cold TotalTime")
 geo()
 draw=frame("home_ready","Home",t,35)
 focus=ev("window_focus",t,seconds=12)
 if draw and focus:
  endpoint=max(draw["frame_ns"],focus["ns"])
  rec("1.02",attempt,(endpoint-t)/1e6,f"{name}; ready Home Window frame at {draw['frame_ns']}; focus at {focus['ns']}; launch shell clock has ~10 ms resolution; interactive readiness requires routing data and location permission")
 else:missing("1.02",attempt,"No matched data-ready Home Window frame and focus after cold launch; raw DM_A events retained")
 home()
def warm(attempt):
 home();old=latest("activity_create")
 pid0=sh("pidof",PKG,check=False).strip()
 broadcast("finish");time.sleep(.7)
 t,state,ms,name=launch(f"warm-{attempt}")
 pid1=sh("pidof",PKG,check=False).strip()
 new=ev("activity_create",t,seconds=20)
 if state=="WARM" and ms is not None and new and old and pid0==pid1 and pid0:
  rec("1.03",attempt,ms,f"{name}: Android WARM TotalTime, retained PID and new Activity")
 else:missing("1.03",attempt,f"{name}: state={state}, retained PID={bool(pid0 and pid0==pid1)}, new Activity={bool(new)}")
 geo();home()
def hot(attempt):
 home();old=latest("activity_create");pid0=sh("pidof",PKG,check=False).strip()
 sh("input","keyevent","3");time.sleep(.6)
 t,state,ms,name=launch(f"hot-{attempt}")
 resume=ev("activity_resume",t,seconds=15);focus=ev("window_focus",t,seconds=15);pid1=sh("pidof",PKG,check=False).strip()
 same=bool(old and resume and focus and old["activity"]==resume["activity"]==focus["activity"] and pid0 and pid0==pid1)
 if not same:
  missing("1.04",attempt,f"{name}: no established same-Activity foreground return")
  missing("1.05",attempt,"No independently confirmed same-Activity resume");home();return
 f=frame("resume",None,t,seconds=3)
 # Existing task may regain a previously presented surface without producing a fresh frame.
 hot_ms=ms if state=="HOT" and ms is not None else (focus["ns"]-t)/1e6
 rec("1.04",attempt,hot_ms,f"{name}: same live Activity and PID; "+("Android HOT TotalTime" if state=="HOT" and ms is not None else "device launch request to existing task window focus (foreground-return proxy)"))
 end=max(focus["ns"],f["frame_ns"] if f else focus["ns"])
 rec("1.05",attempt,(end-t)/1e6,f"{name}: background-to-interactive same task, window focus"+(" and completed Window frame" if f else "; existing previously drawn surface, no fresh frame observed"))
 home()
def open_search(tag):
 n=home();t=uptime();tap(n);act=ev("ui_action",t,seconds=15,target="Search")
 field=None
 for _ in range(6):
  tree=ui(tag+"-search")
  if tree is not None:field=next((x for x in tree.iter("node") if x.get("class")=="android.widget.EditText" and x.get("enabled")=="true"),None)
  if field is not None:break
 if field is None:raise RuntimeError("No enabled search input")
 return act,field
def type_query(q,field,tag):
 tap(field);t=uptime();sh("input","text",q.replace(" ","%s"))
 e=ev("query_input",t,seconds=15,query=q)
 if not e:raise RuntimeError("Exact final query not observed: "+q)
 result=wait(lambda x:x["ns"]>=e["ns"] and x.get("event")=="result_publish" and x.get("query")==q and x.get("count",0)>0,30)
 if not result:raise RuntimeError("No matching nonempty result publication: "+q)
 return e,result
def restore(attempt):
 act,field=open_search(f"restore-{attempt}");q="Milton Keynes";inp,res=type_query(q,field,"restore")
 # Close keyboard, but retain Search screen and exact query.
 sh("input","keyevent","4");time.sleep(.3)
 before=latest("activity_create");shot(f"restore-{attempt}-before")
 t=uptime();broadcast("recreate")
 marker=ev("recreate_requested",t,seconds=10);new=ev("activity_create",t,seconds=20)
 if not marker or not new or not before or before["activity"]==new["activity"]:
  missing("1.11",attempt,"Activity recreation was not independently verified");home();return
 s=ev("screen_state",new["ns"],seconds=20)
 st=ev("search_state",new["ns"],seconds=3,query=q) if s and s.get("screen")=="Search" else None
 f=frame("screen",s.get("screen") if s else None,new["ns"],seconds=8)
 shot(f"restore-{attempt}-after")
 if s and s.get("screen")!="Search":
  rec("1.11",attempt,(s["ns"]-marker["ns"])/1e6,"Activity recreation produced "+s.get("screen","unknown")+" instead of prior Search screen; query not retained",failure=True)
 elif s and not st:
  rec("1.11",attempt,None,"Search screen restored but exact previous query was not observed",failure=True)
 elif st and f:
  rec("1.11",attempt,(max(st["ns"],f["frame_ns"])-marker["ns"])/1e6,"Activity recreate → prior Search screen, query restored and Window frame completed")
 else:missing("1.11",attempt,"Restoration state or frame evidence unavailable")
 home()
def screen_action(target,attempt):
 home();words=["Search for a place","Where to?"] if target=="Search" else ["Settings"]
 n=find(words,f"{target.lower()}-{attempt}",15)
 t=uptime();tap(n);act=ev("ui_action",t,seconds=12,target=target)
 f=frame("screen",target,act["ns"],seconds=12) if act else None
 action_id="1.07" if target=="Search" else "1.08"
 if act and f:
  v=diff(act,f,"frame_ns");proof=f"ui_action {target} at {act['ns']} → matching completed Window frame {f['frame_ns']}; clickable enabled actual UI control"
  rec(action_id,attempt,v,proof);rec("1.06",attempt,v,proof)
 else:
  s=ev("screen_state",act["ns"],seconds=2,screen=target) if act else None
  # A measured lower bound exceeding the target is conclusive even if Window frame absent.
  if act and s:
   bound=diff(act,s);proof="Action callback → Compose screen-state lower bound; completed Window frame missing"
   for i in (action_id,"1.06"):
    if bound>targets[i][2]:rec(i,attempt,bound,proof,failure=True)
    else:missing(i,attempt,proof+f" ({bound:.3f} ms)")
  else:
   missing(action_id,attempt,"No matching app action and screen-state/Window frame")
   missing("1.06",attempt,"No matching app action and screen-state/Window frame")
 shot(f"{target.lower()}-{attempt}");home()
def overview(attempt):
 home();geo();t=uptime()
 sh("am","start","-W","-a","android.intent.action.VIEW","-d","geo:52.051805,-0.753755","-n",ACT,timeout=45)
 ready=ev("preview_ready",t,seconds=75,ok=True)
 if not ready:missing("1.09",attempt,"No successful stationary route preview");home();return
 mf=mapframe("overview",ready["ns"],25)
 if mf:rec("1.09",attempt,mf["ms"],f"Native map overview request at {mf['request_ns']} → completed GL draw/overlay callback at {mf['frame_ns']}; not physical display fence")
 else:missing("1.09",attempt,"No matching overview-map draw after successful preview")
 # Validate the actual enabled preview button, but do not tap it.
 try:find(["GO"],f"overview-{attempt}",20)
 except Exception as ex:host("preview_control_unavailable",error=str(ex))
 shot(f"overview-{attempt}");home()
def style(attempt):
 home();previous=next((x.get("value") for x in reversed(events()) if x.get("event")=="map_frame" and x.get("kind")=="style"),None)
 t=uptime();broadcast("style");act=ev("style_action",t,seconds=10)
 mf=wait(lambda x:x.get("event")=="map_frame" and x.get("kind")=="style" and act and x.get("request_ns",0)>=act["ns"] and x.get("value")!=previous,20) if act else None
 if act and mf:rec("1.10",attempt,diff(act,mf,"frame_ns"),f"Benchmark receiver requests actual setting change {previous} → {mf.get('value')}; application settings and renderer path to GL draw completion")
 else:missing("1.10",attempt,"No confirmed changed renderer style frame after actual theme setting action")
 shot(f"style-{attempt}")
def search(attempt,q):
 act,field=open_search(f"search-{attempt}");inp,result=type_query(q,field,"query")
 full=diff(inp,result)
 rec("8.02",attempt,full,f"Final query {q!r} → publication of entire offline result list, count {result['count']}; includes actual debounce; no online provider configured")
 f=frame("results",q,result["ns"],seconds=12)
 if f:rec("8.01",attempt,diff(inp,f,"frame_ns"),f"Final query {q!r} → matching result list Window frame; app publishes all local results together")
 elif full>targets["8.01"][2]:rec("8.01",attempt,full,"First visible result cannot precede matching offline list publication; lower bound already exceeds threshold",failure=True)
 else:missing("8.01",attempt,f"Matching result list published at {full:.3f} ms, but no completed Window frame")
 sh("input","keyevent","4");time.sleep(.2)
 n=find([q],f"result-pick-{attempt}",25);t=uptime();tap(n)
 pick=ev("search_pick",t,seconds=15,name=q)
 if not pick:missing("8.08",attempt,"Exact selected result callback missing");home();return
 ready=ev("preview_ready",pick["ns"],seconds=120,ok=True)
 if not ready:missing("8.08",attempt,"No valid route calculated for selected query");home();return
 route=mapframe("route_redraw",ready["ns"],seconds=20)
 try:find(["GO"],f"search-route-{attempt}",25);enabled=True
 except Exception:enabled=False
 if route and enabled:rec("8.08",attempt,diff(pick,route,"frame_ns"),f"Selected {q} at {pick['ns']} → successful preview state {ready['ns']} → rendered route callback {route['frame_ns']}; enabled GO validated (never tapped)")
 elif diff(pick,ready)>targets["8.08"][2]:rec("8.08",attempt,diff(pick,ready),"Route-ready state calculation alone exceeded target; actual map display not confirmed",failure=True)
 else:missing("8.08",attempt,"Route state ready but no verified redraw/GO state")
 shot(f"search-route-{attempt}");home()
def run_case(name,fn,case_ids,initial=2):
 # Adaptive bounded repetitions. Always retain every observation including failures.
 for k in range(1,5):
  if k>initial:
   relevant=[r for i in case_ids for r in samples[i] if r["attempt"].startswith(name+"-")]
   hard=any(r["status"] in ("FAIL","NOT MEASURABLE") or (r["ms"] is not None and r["ms"]>=.8*targets[r["id"]][2]) for r in relevant)
   if not hard:break
   line("learning.jsonl",{"case":name,"decision":"targeted additional sample","reason":"failure, missing proof, or within 20% of target","attempt":k,"evidence_before":relevant,"no_result_discarded":True})
  attempt=f"{name}-{k}";host("case_start",name=name,attempt=attempt)
  before={i:len(samples[i]) for i in case_ids}
  try:fn(attempt,k)
  except Exception as ex:
   host("case_error",case=name,attempt=attempt,error=repr(ex));(E/f"{attempt}-error.txt").write_text(traceback.format_exc())
   for i in case_ids:
    if len(samples[i])==before[i]:missing(i,attempt,str(ex))
   # Additional diagnostics only after the observation, not during timings.
   save(f"{attempt}-activity.txt","shell","dumpsys","activity","activities",timeout=12,check=False)
   shot(attempt+"-error")
   if sh("getprop","sys.boot_completed",timeout=8,check=False).strip()!=b"1":raise RuntimeError("Emulator health check failed")
  finally:host("case_end",name=name,attempt=attempt)
  if k>=initial and all(any(r["status"]=="FAIL" for r in samples[i] if r["attempt"].startswith(name+"-")) for i in case_ids) and k==3:
   # At least one additional failure sample, avoid endless identical failing repetitions.
   line("learning.jsonl",{"case":name,"decision":"stop after confirmed failure evidence","attempt":k});break
stream=None;out=None
try:
 host("config",group=a.group,targets=ids,journeys=0)
 save("device-properties.txt","shell","getprop");save("display.txt","shell","dumpsys","display")
 apk=P("benchmark.apk");assert apk.exists()
 adb("install",str(apk),timeout=180)
 sh("run-as",PKG,"mkdir","-p","files","shared_prefs")
 tar=subprocess.Popen(["tar","-C","build/single-seed","-cf","-","routing","search","maps"],stdout=subprocess.PIPE)
 unpack=subprocess.run(["adb","shell","-T","run-as",PKG,"tar","-xf","-","-C","files"],stdin=tar.stdout,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=600)
 tar.stdout.close();assert tar.wait()==0 and unpack.returncode==0,unpack.stdout
 xml='<?xml version="1.0" encoding="utf-8" standalone="yes"?><map><boolean name="setupDone" value="true"/></map>'
 adb("shell","-T",f"run-as {PKG} sh -c 'cat > shared_prefs/settings.xml'",data=xml.encode())
 for p in ["ACCESS_FINE_LOCATION","ACCESS_COARSE_LOCATION","POST_NOTIFICATIONS"]:sh("pm","grant",PKG,"android.permission."+p,check=False)
 sh("cmd","location","set-location-enabled","true");sh("input","keyevent","82",check=False)
 adb("logcat","-c");out=(E/"events.jsonl").open("wb",buffering=0);stream=subprocess.Popen(["adb","logcat","-v","raw","-s","DM_A:I","*:S"],stdout=out,stderr=subprocess.STDOUT)
 geo()
 if a.group=="lifecycle":
  run_case("cold",lambda n,k:cold(n),["1.01","1.02"])
  run_case("warm",lambda n,k:warm(n),["1.03"])
  run_case("hot",lambda n,k:hot(n),["1.04","1.05"])
  run_case("restore",lambda n,k:restore(n),["1.11"])
 else:
  launch("initial");geo();home()
  if a.group=="ui":
   run_case("search-open",lambda n,k:screen_action("Search",n),["1.06","1.07"])
   run_case("settings-open",lambda n,k:screen_action("Settings",n),["1.06","1.08"])
   run_case("overview",lambda n,k:overview(n),["1.09"])
   run_case("style",lambda n,k:style(n),["1.10"])
  else:
   run_case("search",lambda n,k:search(n,["Milton Keynes","Bletchley","Milton Keynes","Bletchley"][k-1]),["8.01","8.02","8.08"])
except BaseException as ex:
 (E/"runner-error.txt").write_text(traceback.format_exc());host("runner_error",error=repr(ex));raise
finally:
 # All raw samples (including missing/failures), no old evidence and no extra journey.
 if stream:
  stream.terminate()
  try:stream.wait(timeout=8)
  except subprocess.TimeoutExpired:stream.kill()
 if out:out.close()
 if (E/"events.jsonl").exists():
  save("logcat.txt","logcat","-d","-v","epoch",timeout=30,check=False)
 (E/"manifest.json").write_text(json.dumps({"group":a.group,"ids":ids,"journeys":0,"sample_counts":{i:len(samples[i]) for i in ids}},indent=2))
