"""Validate the durable stage-one catalogue without consuming historic suites."""
import argparse
import collections
import csv
import json
import re
from pathlib import Path
from catalog_scope import PINS, classify

def verify(rows,summary,initial):
    if not rows or len(rows)!=summary["total_catalogued"]:raise ValueError("catalogue row count mismatch")
    seen=set();repo_counts=collections.Counter();class_counts=collections.Counter()
    for r in rows:
        repo,p=r["repo"],r["path"]
        if repo not in PINS or (repo,p) in seen:raise ValueError("unknown repo or duplicate path")
        seen.add((repo,p));repo_counts[repo]+=1;class_counts[r["class"]]+=1
        kind,stage,cross=classify(repo,p)
        if kind.startswith("EXCLUDED") or (kind,stage,",".join(cross))!=(r["class"],r["primary_stage"],r["secondary_stages"]):
            raise ValueError("inconsistent or excluded row")
        if not re.fullmatch(r"[a-f0-9]{40}",r["blob_sha"]) or not re.fullmatch(r"[0-9]+",r["bytes"]):
            raise ValueError("malformed blob identity/size")
        if r["scope_state"]!="IDENTIFIED_ONLY":raise ValueError("file inventory cannot imply tested product")
    sums=summary["repositories"]
    if len(sums)!=len(PINS) or {s["repo"] for s in sums}!=set(PINS):raise ValueError("repository coverage mismatch")
    for sr in sums:
        repo=sr["repo"];sha,tree,n=PINS[repo]
        if (sr["commit"],sr["tree"],sr["tracked_blobs"])!=(sha,tree,n):
            raise ValueError("pin mismatch")
        scoped=sr["catalogued"]
        if scoped!=repo_counts[repo] or scoped+sr["excluded_count"]!=n or sum(sr["classified_counts"].values())!=n or sr["unclassified"]!=0:
            raise ValueError("unreconciled source accounting")
        actual=collections.Counter(r["class"] for r in rows if r["repo"]==repo)
        if actual!=collections.Counter({k:v for k,v in sr["classified_counts"].items() if not k.startswith("EXCLUDED")}):
            raise ValueError("class totals differ from ledger")
    if summary["total_tracked_blobs"]!=sum(s["tracked_blobs"] for s in sums) or summary["total_excluded"]!=sum(s["excluded_count"] for s in sums) or summary["unclassified"]!=0:
        raise ValueError("global totals mismatch")
    previous={(r["repo"],f["path"],f["sha"]) for r in initial["repositories"] for g in r["groups"] for f in g["candidate_paths"]}
    cur={(r["repo"],r["path"],r["blob_sha"]) for r in rows}
    if previous-cur:raise ValueError("initial source candidate omitted or changed")
    return {"status":"PASS","tracked":summary["total_tracked_blobs"],"catalogued":len(rows),
            "excluded":summary["total_excluded"],"initial_candidate_retained":len(previous),"unclassified":0,
            "limit":"path/blob and stage accounting only"}
def load(ledger,summary,initial):
    with open(ledger,newline="") as f:rows=list(csv.DictReader(f,delimiter="\t"))
    return rows,json.loads(Path(summary).read_text()),json.loads(Path(initial).read_text())
def main():
    p=argparse.ArgumentParser()
    p.add_argument("ledger");p.add_argument("summary");p.add_argument("initial")
    a=p.parse_args();print(json.dumps(verify(*load(a.ledger,a.summary,a.initial)),indent=2))
if __name__=="__main__":main()
