"""Fail closed on missing continuous-review evidence or unresolved owned gate blockers."""
import json,re
from pathlib import Path

STAGES=[f'S{i:02}' for i in range(1,10)]
KINDS={'CONFIRMED_FAULT','HARNESS_BLOCK','OBSERVED_OPPORTUNITY','PROPOSED_INVESTIGATION'}
STATUSES={'OPEN','DEFERRED','RESOLVED','ACCEPTED_NO_CHANGE','AWAITING_OWNER_DESIGN'}
def require(condition,message):
    if not condition: raise ValueError(message)
def nonempty(value):return isinstance(value,str) and bool(value.strip())
def strings(value):return isinstance(value,list) and bool(value) and all(nonempty(x) for x in value)
def load_register(root):
    r=json.loads((root/'improvement-register.json').read_text())
    require(r.get('schema')=='drivemate-continuous-review-v1','wrong improvement register schema')
    require(list(r.get('stage_reviews',{}))==STAGES,'missing or unordered stage reviews')
    entries=r.get('entries');require(isinstance(entries,list),'missing entries')
    seen=set()
    for e in entries:
        i=e.get('id','')
        require(re.fullmatch(r'I-S0[1-9]-[0-9]{3,}',i) and i not in seen,'duplicate or invalid improvement ID')
        seen.add(i)
        require(e.get('discovered_stage') in STAGES and e.get('assigned_stage') in STAGES and i.startswith('I-'+e['discovered_stage']+'-'),i+': invalid stage')
        require(e.get('kind') in KINDS and e.get('status') in STATUSES,i+': invalid kind or status')
        require(e.get('priority') in ('CRITICAL','HIGH','MEDIUM','LOW'),i+': priority required')
        require(e.get('gate_impact') in ('BLOCKING','NONBLOCKING'),i+': impact required')
        for k in ('surface','observation','recommendation','target_or_case','disposition'):require(nonempty(e.get(k)),i+': missing '+k)
        require(strings(e.get('evidence')),i+': evidence or explicit proposed-check origin required')
        if e['status']=='RESOLVED':require(strings(e.get('verification')),i+': resolved finding needs verification evidence')
        if e['status']=='AWAITING_OWNER_DESIGN':
            require(e['gate_impact']=='NONBLOCKING' and strings(e.get('owner_review_material')),i+': optional redesign must have review material')
        if e['gate_impact']=='BLOCKING':
            require(e['status'] in ('OPEN','RESOLVED'),i+': blocking finding cannot be waived or deferred')
        # A confirmed critical fault cannot be hidden as nonblocking.
        if e['kind']=='CONFIRMED_FAULT' and e['priority']=='CRITICAL':
            require(e['gate_impact']=='BLOCKING',i+': critical confirmed fault must block applicable closure')
    return r
def validate_stage_review(r,stage):
    review=r['stage_reviews'][stage]
    require(review.get('status')=='COMPLETE',stage+': continuous review incomplete')
    for k in ('reviewed_surfaces','evidence'):require(strings(review.get(k)),stage+': missing '+k)
    for k in ('reviewer','limitations'):require(nonempty(review.get(k)),stage+': missing '+k)
    related=[e for e in r['entries'] if stage in (e['discovered_stage'],e['assigned_stage'])]
    ids=review.get('finding_ids')
    require(isinstance(ids,list) and len(ids)==len(set(ids)) and set(ids)=={e['id'] for e in related},stage+': review does not reconcile all related findings')
    if not ids:require(nonempty(review.get('zero_findings_reason')),stage+': document genuine zero-finding review')
    for e in related:
        if e['assigned_stage']==stage:
            require(e['status'] in ('RESOLVED','ACCEPTED_NO_CHANGE','AWAITING_OWNER_DESIGN'),e['id']+': owned finding unresolved')
            if e['gate_impact']=='BLOCKING':require(e['status']=='RESOLVED',e['id']+': unresolved stage blocker')
        elif STAGES.index(e['assigned_stage'])>STAGES.index(stage):
            require(e['status'] in ('DEFERRED','RESOLVED','ACCEPTED_NO_CHANGE','AWAITING_OWNER_DESIGN') or e['gate_impact']=='BLOCKING',e['id']+': future opportunity lacks disposition')
    if stage=='S09':
        require(all(e['status'] in ('RESOLVED','ACCEPTED_NO_CHANGE','AWAITING_OWNER_DESIGN') and (e['gate_impact']!='BLOCKING' or e['status']=='RESOLVED') for e in r['entries']),'S09: unresolved findings')
    return len(related)
def validate_completed_reviews(state, root):
    r=load_register(root)
    for row in state['stages']:
        if row['status']=='COMPLETE':validate_stage_review(r,row['id'])
    return r
