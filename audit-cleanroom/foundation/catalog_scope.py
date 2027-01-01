"""Stage S01 path-only scope accounting from pinned recursive Git tree inventories.

No legacy test contents, fixture values, expectations or helper execution. Only
production/source/support paths are emitted; excluded paths are counted, not
copied into the fresh catalogue. Assignment is a first ownership lead, not
proof of runtime reachability or product test coverage.
"""
import argparse
import collections
import csv
import json
from pathlib import Path

PINS = {
    "phuk-prog/drivemate-app": ("454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6","c088dde432075df6c9ffdc0dc717e0a7b11549fe",550),
    "phuk-prog/Drivemate-map": ("b13eb6fbf4336503dd440e24a9579d07f8f4f2e5","c8b6ce983db4baed86fee2532bf582b1ab88d143",44),
    "phuk-prog/drivemate-improvements": ("67cb0cb99fb453e365d17e4a9c4df714158e17c4","c3b4821db826f17c2a19c82ac72a0fa501dd3c51",316),
}
APP_PIPELINE = {
    "engine/tools/data_delta.cpp", "engine/tools/roadside_build.cpp",
    "engine/tools/search_build.cpp", "engine/tools/search_query.cpp",
    "tools/routing/fetch_core.py", "tools/search/extract.py","tools/update_data.py",
}
ALT_PIPELINE = {
    "tools/routing_core/build_core.cpp","tools/routing_core/convert_format.py",
    "tools/routing_core/export.py","tools/routing_core/publish.py",
}
BUILD_NAMES={"build.gradle","build.gradle.kts","settings.gradle","settings.gradle.kts",
             "CMakeLists.txt","gradle.properties","gradle.lockfile","gradlew","gradlew.bat",
             "proguard-rules.pro","debug.keystore","baseline-prof.txt"}
def classify(repo,p):
    parts=p.split("/")
    name=parts[-1]
    if p.startswith(".github/"):
        return "EXCLUDED_EXISTING_WORKFLOW","",()
    if p.startswith(("app/src/test/","app/src/androidTest/","engine/tests/","tools/check/")) or p=="tools/search/checks.tsv" or name.startswith(("rehearse", "test_")):
        return "EXCLUDED_HISTORICAL_TEST_PATH","",()
    if repo.endswith("Drivemate-map"):
        if p.startswith("tiles/") and not p.endswith(".md") or p.startswith("osm/") or p in {"MANIFEST.json","release-pins.txt"}:
            return "MAP_DATA_OR_PIN","S02",("S03","S06","S08")
        if p.startswith("tools/") and not p.endswith(".md"):
            return "MAP_PIPELINE_CANDIDATE","S02",("S03","S08")
        if name in {"README.md","LICENSE.md","CONTRIBUTING.md"}:
            return "PROVENANCE_DOC","S02",("S08",)
        return "EXCLUDED_NONRUNTIME_METADATA","",()
    alt=repo.endswith("drivemate-improvements")
    if p.startswith("app/src/main/assets/"):
        return ("ALTERNATE_RUNTIME_ASSET" if alt else "PACKAGED_RUNTIME_DATA"),"S02",("S03","S06","S07")
    if name in BUILD_NAMES or p.startswith("gradle/"):
        return ("ALTERNATE_BUILD_CONFIG" if alt else "BUILD_CONFIG"),"S01",("S08","S09")
    if p=="data-versions.json":
        return "DATA_PIN","S02",("S01","S08")
    if p in (ALT_PIPELINE if alt else APP_PIPELINE):
        return ("ALTERNATE_PIPELINE_CANDIDATE" if alt else "PRODUCTION_PIPELINE_CANDIDATE"),"S02",("S03","S08")
    if p.startswith(("engine/tools/","tools/")):
        return "EXCLUDED_HISTORICAL_OR_DEV_TOOL","",()
    if p.startswith(("app/src/main/","app/src/release/","app/src/debug/","engine/include/","engine/src/")):
        stage,cross=assign_runtime(p)
        return ("ALTERNATE_RUNTIME_CANDIDATE" if alt else "RUNTIME_CANDIDATE"),stage,cross
    if name=="README.md" or p.startswith("docs/"):
        return "PROVENANCE_DOC","S01",("S02","S03")
    return "EXCLUDED_NONRUNTIME_METADATA","",()

def assign_runtime(path):
    p=path.lower()
    name=p.rsplit("/",1)[-1].split(".")[0]
    if name=="androidmanifest": return "S08",("S01","S07")
    if any(x in name for x in ("coreloader","coredownloader","mappacks","mapupdates","listtrust","data_delta","gzip_same","pmtiles","mvt","search_index","slim","way_tags","roadside","regions","houses")): return "S02",("S03","S06","S07")
    if any(x in name for x in ("routing_core","routingcore","router","road_rules","roadrules","timed_roads","timedroads","routegoal","route_summary","trip_time","planner","routeoptions","tripoptions","drivingchoices","energy")): return "S03",("S02","S05")
    if any(x in name for x in ("gps","gnss","motion","blind_tracker","route_matcher","road_tracker","wrong_way","geolocation","location","trace_recorder","tracerecorder","geo")): return "S04",("S05","S08")
    if "/car/" in p or "/map/" in p or "/ui/" in p or "/voice/" in p:
        # Distinguish visual implementation from separate products with screens.
        if any(x in name for x in ("backup","dashcam","nearby","searchscreen","trips","walkscreen","settings","privacy","fuel","charging","places","music","listener","commands","roadreview","mapmistakes","mapscreen")):
            return "S07",("S06","S08")
        return "S06",("S05","S07","S08")
    if any(x in name for x in ("navigator","navigation","guidance","roundabout","lane","turn_count","drivecontroller","maindrive","freetracker","free_drive","freedrive","roadblocks","corridor","drivecare","drivenotice","routetracker","reroute","call_timing","tripkeeper","triptexts")):
        return "S05",("S03","S04","S06")
    if any(x in name for x in ("mapengine","mapfeed","mapsurface","mapview","render","route_markers","route_rail","maneuver","sunlight","sun_glare","sun","brand","theme")): return "S06",("S05","S07")
    if any(x in name for x in ("privacy","crashlog","secretbox","keyuse","http","permission","backup","protection")): return "S08",("S07",)
    if any(x in name for x in ("routingcontroller","routing","routeplan","routesearch")): return "S03",("S04","S05")
    if name in ("engine","enginejni","jni","mainactivity","mainstate","mainscreens","drivemateapp") or "/cpp/" in p:
        return "S07",("S01","S03","S04","S05","S06","S08")
    return "S07",("S08","S09")

def build_catalog(trees,initial):
    count=collections.Counter(); rows=[]; summaries=[]
    for t in trees:
        repo=t["repo"]
        if repo not in PINS or t["truncated"]: raise ValueError("unrecognized or truncated pinned tree")
        sha,tree,n=PINS[repo]
        if (t["sha"],t["tree"],len(t["blobs"]))!=(sha,tree,n): raise ValueError("pinned tree identity/count mismatch")
        seen=set(); counts=collections.Counter()
        for f in sorted(t["blobs"],key=lambda x:x["path"]):
            path=f["path"]
            if path in seen: raise ValueError("duplicate tree blob path")
            seen.add(path)
            kind,stage,cross=classify(repo,path);counts[kind]+=1
            if not kind.startswith("EXCLUDED"):
                rows.append({"repo":repo,"class":kind,"primary_stage":stage,"secondary_stages":",".join(cross),
                             "path":path,"blob_sha":f["sha"],"bytes":f.get("size",0),
                             "scope_state":"IDENTIFIED_ONLY"})
        first=initial[repo]
        catalogued={r["path"] for r in rows if r["repo"]==repo}
        omissions=first-catalogued
        if omissions: raise ValueError(f"previous source candidates missing: {repo} {sorted(omissions)}")
        summaries.append({"repo":repo,"commit":sha,"tree":tree,"tracked_blobs":n,
          "classified_counts":dict(sorted(counts.items())),"catalogued":len(catalogued),
          "excluded_count":n-len(catalogued),"initial_candidates":len(first),
          "added_catalogued_paths":len(catalogued-first),"unclassified":0})
        count.update(counts)
    if {x["repo"] for x in summaries}!=set(PINS):raise ValueError("all three source baselines required")
    if len(rows)!=len(set((r["repo"],r["path"]) for r in rows)):raise ValueError("duplicate catalogue row")
    return rows,{"stage":"S01.01","scope":"pinned tree path/blob accounting; production reachability and product tests pending; excluded historical test paths counted only",
      "repositories":summaries,"total_tracked_blobs":sum(x["tracked_blobs"] for x in summaries),
      "total_catalogued":len(rows),"total_excluded":sum(x["excluded_count"] for x in summaries),
      "unclassified":0,"class_counts":dict(sorted(count.items())),
      "candidate_primary_stages":dict(sorted(collections.Counter(r["primary_stage"] for r in rows).items()))}
def main():
    p=argparse.ArgumentParser()
    p.add_argument("--trees",nargs="+",type=Path,required=True)
    p.add_argument("--initial",type=Path,required=True)
    p.add_argument("--folder",type=Path,required=True)
    a=p.parse_args()
    initial=json.loads(a.initial.read_text())
    first={r["repo"]:{f["path"] for g in r["groups"] for f in g["candidate_paths"]} for r in initial["repositories"]}
    rows,summary=build_catalog([json.loads(x.read_text()) for x in a.trees],first)
    a.folder.mkdir(parents=True,exist_ok=True)
    with (a.folder/"scope-ledger.tsv").open("w",newline="") as f:
        w=csv.DictWriter(f,fieldnames=list(rows[0]),delimiter="\t",lineterminator="\n")
        w.writeheader();w.writerows(rows)
    (a.folder/"scope-summary.json").write_text(json.dumps(summary,indent=2)+"\n")
    print(json.dumps(summary,indent=2))
if __name__=="__main__":main()
