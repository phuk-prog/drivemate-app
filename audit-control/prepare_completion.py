"""Prepare (do not commit) an atomic stage transition once the canonical scorecard passes."""
import argparse, copy, hashlib, json
from pathlib import Path
from authorize_stage import authorize
from validate_targets import STAGES, load_registry, validate_predecessors, validate_card, need
from validate_improvements import validate_completed_reviews, validate_stage_review

def prepare(root,state,stage,completion_record):
    authorize(state,stage,[stage])
    contract=load_registry(root);validate_predecessors(state,root,contract)
    card_path=root/'scorecards'/f'{stage}.json'
    need(card_path.is_file(),'required canonical scorecard missing')
    raw=card_path.read_bytes();validate_card(contract,stage,json.loads(raw))
    register=validate_completed_reviews(state,root)
    validate_stage_review(register,stage)
    need(isinstance(completion_record,str) and completion_record.strip(),'completion record required')
    new=copy.deepcopy(state);ix=STAGES.index(stage);row=new['stages'][ix]
    row.update(status='COMPLETE',scorecard=f'scorecards/{stage}.json',scorecard_sha256=hashlib.sha256(raw).hexdigest(),completion_evidence=[completion_record, f'audit-control/scorecards/{stage}.json'],blockers=[])
    if ix+1<len(STAGES):
        next_stage=STAGES[ix+1];new['active_stage']=next_stage
        new['stages'][ix+1].update(status='ACTIVE',execution='ELIGIBLE_NOT_STARTED — explicit matching run request required')
    else:new['active_stage']=None
    new['status_summary']=f'{stage} complete with mandatory target scorecard. '+(f'{new["active_stage"]} eligible, not started.' if new['active_stage'] else 'All stages complete; no automatic release.')
    return new
def main():
    p=argparse.ArgumentParser();p.add_argument('--state',type=Path,required=True);p.add_argument('--stage',required=True);p.add_argument('--completion-record',required=True);p.add_argument('--candidate',type=Path,required=True);a=p.parse_args()
    need(a.state.resolve()!=a.candidate.resolve(),'write a candidate not live state')
    new=prepare(a.state.parent,json.loads(a.state.read_text()),a.stage,a.completion_record)
    a.candidate.write_text(json.dumps(new,indent=2)+'\n')
if __name__=='__main__':main()
