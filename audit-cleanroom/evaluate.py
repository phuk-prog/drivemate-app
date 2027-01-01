"""CLI for the independent audit data contract. No DriveMate adapter yet."""
import argparse
import json
from pathlib import Path
from oracle import parse, solve, judge

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixtures", type=Path, help="JSON list of independently labelled cases")
    parser.add_argument("--candidates",type=Path,help="JSON object keyed by case ID; absent means oracle-only")
    args=parser.parse_args()
    raw=json.loads(args.fixtures.read_text(encoding="utf-8"))
    if not isinstance(raw,list) or not raw:
        parser.error("fixture file must contain a nonempty list")
    cases=[parse(x) for x in raw]
    ids=[c.id for c in cases]
    if len(set(ids))!=len(ids):
        parser.error("fixture IDs must be unique")
    candidates=json.loads(args.candidates.read_text(encoding="utf-8")) if args.candidates else None
    if args.candidates and (not isinstance(candidates,dict) or set(candidates)-set(ids)):
        parser.error("candidate mapping has unexpected case IDs or malformed shape")
    results=[]
    for c in cases:
        ref=solve(c)
        row={"id":c.id,"reference_status":ref.status,"reference_cost":ref.cost,"reference_edges":list(ref.edges),"reference_reason":ref.reason}
        if candidates is not None:
            row["evaluation"]=judge(c,candidates[c.id]) if c.id in candidates else {"status":"UNKNOWN","reason":"candidate not provided"}
        results.append(row)
    print(json.dumps({"scope":"synthetic frozen graph only","mode":"candidate" if candidates is not None else "oracle_only","results":results},indent=2))
    return 1 if candidates is not None and any(r["evaluation"]["status"]!="PASS" for r in results) else 0

if __name__=="__main__":
    raise SystemExit(main())
