"""Fail closed unless only the requested sequential stage is active."""
import argparse
import json
from pathlib import Path

STAGES = [f"S{i:02}" for i in range(1,10)]

def authorize(state, requested, allowed):
    if state.get("schema") != "drivemate-sequential-stage-state-v3":
        raise ValueError("wrong state schema")
    rows=state.get("stages",[])
    if [r.get("id") for r in rows] != STAGES:
        raise ValueError("stage list must be exact and ordered")
    active=state.get("active_stage")
    if active not in STAGES or requested!=active or requested not in allowed:
        raise ValueError(f"requested {requested!r} not authorized; active={active!r}; supported={allowed}")
    index=STAGES.index(active)
    for i,r in enumerate(rows):
        expected="COMPLETE" if i<index else "ACTIVE" if i==index else "LOCKED"
        if r.get("status")!=expected:
            raise ValueError(f"{r['id']}: need {expected}, got {r.get('status')}")
        evidence=r.get("completion_evidence",[])
        if expected=="COMPLETE" and (not isinstance(evidence,list) or not evidence or not all(isinstance(x,str) and x.strip() for x in evidence)):
            raise ValueError(f"{r['id']}: completion evidence required")
    return active

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--state",type=Path,required=True)
    p.add_argument("--request",type=Path)
    p.add_argument("--stage")
    p.add_argument("--allowed",required=True,help="comma-separated stages supported by this workflow")
    a=p.parse_args()
    if bool(a.request)==bool(a.stage): p.error("specify exactly one request file or stage input")
    requested=a.stage
    if a.request:
        req=json.loads(a.request.read_text())
        if not isinstance(req.get("request_id"),str) or not req["request_id"].strip():
            raise ValueError("request_id required")
        requested=req.get("stage")
    state=json.loads(a.state.read_text())
    stage=authorize(state,requested,a.allowed.split(","))
    # Mandatory scorecards are independent of the human-readable completion claim.
    # The map workflow sparse-checks out this same audit-control directory.
    from validate_targets import load_registry, validate_predecessors
    contract=load_registry(a.state.parent)
    validate_predecessors(state,a.state.parent,contract)
    from validate_improvements import validate_completed_reviews
    validate_completed_reviews(state,a.state.parent)
    print(stage)
if __name__=="__main__":main()
