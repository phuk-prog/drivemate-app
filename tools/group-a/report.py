"""Aggregate fresh parallel job evidence, never substitute historical samples."""
import pathlib,collections,json,csv,statistics
P=pathlib.Path;out=P("group-a-report");out.mkdir(exist_ok=True)
group_ids={"lifecycle":["1.01","1.02","1.03","1.04","1.05","1.11"],"ui":["1.06","1.07","1.08","1.09","1.10"],"search":["8.01","8.02","8.08"]}
allids=set(sum(group_ids.values(),[]));reg=[l.split("\t") for l in P("tools/single-drive/targets.tsv").read_text().splitlines()]
assert len(allids)==14 and len(reg)==122
def readlines(p):
 if not p.exists():return []
 a=[]
 for l in p.read_text(errors="replace").splitlines():
  try:a.append(json.loads(l))
  except Exception:pass
 return a
samples=collections.defaultdict(list);decisions=[];metadata=[]
for name,ids in group_ids.items():
 folder=P("group-a-input")/("group-a-"+name)
 for f in folder.rglob("samples.jsonl"):
  for x in readlines(f):
   if x.get("id") in ids:samples[x["id"]].append(x)
 for f in folder.rglob("learning.jsonl"):
  decisions.extend({"group":name,**x} for x in readlines(f))
 for f in folder.rglob("manifest.json"):
  try:metadata.append(json.loads(f.read_text()))
  except Exception:pass
rows=[];counts=collections.Counter()
for i,label,limit in reg:
 if i not in allids:continue
 a=samples[i];v=[x["ms"] for x in a if isinstance(x.get("ms"),(int,float)) and x.get("status")!="NOT MEASURABLE"];fails=[x for x in a if x.get("status")=="FAIL"];passed=[x for x in a if x.get("status")=="PASS"]
 status="FAIL" if fails else "PASS" if len(passed)>=2 else "NOT MEASURABLE"
 counts[status]+=1
 observed=("; ".join(f"{x['attempt']}: {x['ms']:.3f} ms" if isinstance(x.get("ms"),(float,int)) else f"{x['attempt']}: {x['status']}" for x in a) or "No fresh sample")
 proof=(" | ".join(f"{x['attempt']}: {x['evidence']}" for x in a) or "Worker produced no accepted fresh observation.")
 rows.append([i,label,limit,status,len(a),len(v),f"{max(v):.3f}" if v else "—",f"{statistics.median(v):.3f}" if v else "—",observed,proof])
assert len(rows)==14
heads=["id","target","threshold","result","attempts","numeric_samples","worst_ms","median_ms","observations","evidence"]
with (out/"results.tsv").open("w") as f:
 w=csv.writer(f,delimiter="\t");w.writerow(heads);w.writerows(rows)
(out/"samples.json").write_text(json.dumps(samples,indent=2))
(out/"learning.json").write_text(json.dumps(decisions,indent=2))
md=["# DriveMate Group A — adaptive parallel Android benchmark","","**PASS %d · FAIL %d · NOT MEASURABLE %d**"%(counts['PASS'],counts['FAIL'],counts['NOT MEASURABLE']),"",f"14 Group A targets; 122-item master unchanged. {len(metadata)}/3 worker manifests received; zero navigation starts intended. No prior results used. The instrumented debug APK is measured only in the specified emulator configuration.",f"Fresh adaptive decisions: {len(decisions)}. All initial, extra, failure and missing observations are retained. Any observed target miss fails the target; otherwise at least two valid passing observations are required for PASS. No statistical population inference. Missing evidence is never treated as a pass.","","| ID | Target | Threshold | Result | Attempts | Worst observed ms | Median ms | Observations |","|---|---|---|---|---:|---:|---:|---|"]
for r in rows:md.append("| "+" | ".join(str(x).replace("|","/").replace("\n"," ") for x in [*r[:5],r[6],r[7],r[8]])+" |")
md+=["","## Evidence and adaptive decisions",""]
for r in rows:md.append(f"- **{r[0]}:** {r[9]}")
md.extend(["","## Learning for the next run",""])
for d in decisions:md.append(f"- {d.get('group')}/{d.get('case')}: {d.get('decision')}; {d.get('reason','bounded stop rule')}.")
if not decisions:md.append("- No adaptive decision evidence received.")
md+=["","Benchmark-only observation semantics: initial draw from Android launch reporting, UI Window frame completion rather than physical display, map renderer callback rather than GPU presentation fence, stationarity, local search list publication (including real typing debounce), route-ready plus draw when available. Hot task return via window-focus proxy when Android does not report a HOT TotalTime. State restoration verifies Search screen and query through Activity recreation. Failed scenario remains a failure even if a later repeat succeeds."]
(out/"report.md").write_text("\n".join(md)+"\n")
print(f"Scored all {len(rows)} Group A targets: {dict(counts)}")
