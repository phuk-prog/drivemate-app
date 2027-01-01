"""Numeric, per-target and per-stratum completion qualification. No product tests."""
import argparse
import hashlib
import json
import math
import re
from pathlib import Path

STAGES=[f'S{i:02}' for i in range(1,10)]
SCHEMA='drivemate-target-scorecard-v2'
SHA=re.compile(r'^[0-9a-f]{64}$')
GIT=re.compile(r'^[0-9a-f]{40}$')
URL=re.compile(r'^https://github\.com/phuk-prog/(?:drivemate-app|Drivemate-map|drivemate-improvements)/(?:actions/runs/[1-9][0-9]*|blob/[0-9a-f]{40}/[^\s]+|commit/[0-9a-f]{40})$',re.I)

def need(condition, message):
    if not condition: raise ValueError(message)

def require_text(x, label):
    need(isinstance(x,str) and bool(x.strip()), f'{label}: required')

def number(x):
    return not isinstance(x,bool) and isinstance(x,(int,float)) and math.isfinite(x)

def sha(x):
    return isinstance(x,str) and bool(SHA.fullmatch(x))

def stage_digest(contract, stage):
    return hashlib.sha256(json.dumps(contract['stages'][stage],sort_keys=True,separators=(',',':'),ensure_ascii=False).encode()).hexdigest()

def validate_registry(c):
    need(c.get('schema')=='drivemate-target-contract-v2','wrong contract schema')
    need(list(c.get('stages',{}))==STAGES,'contract stages must be exact and ordered')
    ids=set()
    for stage, targets in c['stages'].items():
        need(isinstance(targets,list) and bool(targets),f'{stage}: empty targets')
        for t in targets:
            i=t['id']
            need(i not in ids and i.startswith('T-'+stage+'.'),f'invalid/duplicate target: {i}')
            ids.add(i)
            need(t['stage']==stage and number(t['required']) and t['operator'] in ('gte','lte','eq'),f'{i}: invalid threshold')
            need(isinstance(t['minimum_samples_per_stratum'],int) and not isinstance(t['minimum_samples_per_stratum'],bool) and t['minimum_samples_per_stratum']>=1,f'{i}: invalid sample count')
            need(isinstance(t['strata'],list) and all(isinstance(v,str) and v for v in t['strata']) and len(set(t['strata']))==len(t['strata']) and bool(t['strata']),f'{i}: invalid strata')
            need(t['aggregation'] in ('p95_nearest_rank','ratio_percent','rate_per_100km','observed_count','minimum','maximum'),f'{i}: invalid aggregation')
            need(t['grade'] in ('G','E','H'),f'{i}: invalid grade')
            if t.get('stretch') is not None:
                need(number(t['stretch']) and meets(t,t['stretch']),f'{i}: stretch weaker than required')
            require_text(t.get('method'),i+' method')
            need(set(t.get('optional_strata',[]))<=set(t['strata']),f'{i}: invalid optional strata')
    return c

def meets(t, value):
    op=t['operator']; limit=t['required']
    return value>=limit if op=='gte' else value<=limit if op=='lte' else value==limit

def aggregate(t, a):
    n=a['sample_count']; method=t['aggregation']
    need(isinstance(n,int) and not isinstance(n,bool) and n>=1,'invalid sample count')
    if method=='ratio_percent':
        s=a.get('success_count')
        need(isinstance(s,int) and not isinstance(s,bool) and 0<=s<=n,'invalid success count')
        return 100*s/n
    if method=='rate_per_100km':
        failures=a.get('event_count'); km=a.get('exposure_km')
        need(isinstance(failures,int) and not isinstance(failures,bool) and failures>=0 and number(km) and km>0,'invalid event/exposure')
        return 100*failures/km
    if method=='observed_count':
        count=a.get('event_count')
        need(isinstance(count,int) and not isinstance(count,bool) and count>=0,'invalid event count')
        return count
    xs=a.get('raw_measurements')
    need(isinstance(xs,list) and len(xs)==n and all(number(x) and x>=0 for x in xs),'missing/invalid raw measurements')
    if method=='minimum':return min(xs)
    if method=='maximum':return max(xs)
    return sorted(xs)[math.ceil(.95*n)-1]

def proof(a, label):
    need(isinstance(a.get('run_url'),str) and URL.fullmatch(a['run_url']),label+': immutable GitHub run or pinned source link required')
    need(sha(a.get('evidence_sha256')),label+': evidence SHA256 required')
    require_text(a.get('evidence_path'),label+': evidence path or artifact ID')
    need(isinstance(a.get('product_sha'),str) and GIT.fullmatch(a['product_sha']),label+': product commit required')
    need(isinstance(a.get('harness_sha'),str) and GIT.fullmatch(a['harness_sha']),label+': harness commit required')
    need(sha(a.get('cohort_sha256')) and sha(a.get('profile_sha256')),label+': frozen cohort/profile digests required')
    require_text(a.get('observation'),label+': observation')

def adjudicate(t, row):
    label=t['id']+'/'+row['stratum']
    attempts=row.get('attempts')
    need(isinstance(attempts,list) and bool(attempts),label+': missing attempt history')
    if row.get('status')=='NOT_APPLICABLE':
        need(t.get('allow_not_applicable') or row['stratum'] in t.get('optional_strata',[]),label+': N/A prohibited')
        need(len(attempts)==1 and attempts[0].get('status')=='NOT_APPLICABLE',label+': invalid N/A history')
        a=attempts[0];proof(a,label)
        require_text(a.get('owner_approval_ref'),label+': explicit owner approval evidence')
        require_text(a.get('verified_absence'),label+': independent verified unshipped feature evidence')
        return 'NOT_APPLICABLE'
    first=attempts[0]
    prev=None
    values=[]
    for idx,a in enumerate(attempts,1):
        prefix=label+f' attempt {idx}'
        need(a.get('attempt')==idx,prefix+': chronological contiguous attempt IDs')
        proof(a,prefix)
        need(a['cohort_sha256']==first['cohort_sha256'] and a['profile_sha256']==first['profile_sha256'],prefix+': cohort/profile changed (register new comparison history; no incomparable retry)')
        require_text(a.get('change_summary'),prefix+': baseline or correction description')
        if a.get('status')=='BLOCKED':
            require_text(a.get('root_cause'),prefix+': blocker cause')
            values.append(('BLOCKED',None)); prev=a; continue
        need(a.get('status')=='MEASURED',prefix+': invalid attempt status')
        value=aggregate(t,a)
        need(number(a.get('value')) and math.isclose(value,a['value'],rel_tol=1e-10,abs_tol=1e-9),prefix+': declared value differs from arithmetic')
        enough=a['sample_count']>=t['minimum_samples_per_stratum'] and a.get('exposure_km',0)>=t.get('minimum_exposure_km',0)
        verdict='PASS' if enough and meets(t,value) else 'FAIL'
        if idx>1 and values[-1][0]!='PASS':
            require_text(a.get('root_cause'),prefix+': prior failure diagnosis')
            need(a.get('change_kind') in ('product_fix','harness_fix','environment_fix','independent_confirmation'),prefix+': no blind retry')
            if a.get('change_kind')=='product_fix':need(a['product_sha']!=prev['product_sha'],prefix+': product fix unchanged product sha')
            if a.get('change_kind')=='harness_fix':need(a['harness_sha']!=prev['harness_sha'],prefix+': harness fix unchanged harness sha')
            if a.get('change_kind')=='independent_confirmation':
                require_text(a.get('confirmation_reason'),prefix+': why independent confirmation is justified')
                need(a['sample_count']>prev.get('sample_count',0),prefix+': confirmation must expand sample, not retry until green')
        values.append((verdict,value));prev=a
    need(row.get('status')==values[-1][0],label+': stated result disagrees with evidence')
    need(values[-1][0]=='PASS',label+': mandatory threshold not met or sample insufficient')
    return 'PASS'

def validate_card(contract, stage, card):
    need(card.get('schema')==SCHEMA and card.get('stage')==stage,'scorecard stage/schema mismatch')
    need(card.get('target_digest')==stage_digest(contract,stage),'wrong target digest; thresholds changed')
    require_text(card.get('reviewer'),'independent evidence reviewer')
    require_text(card.get('limitations'),'explicit environment/human/physical limitations')
    require_text(card.get('findings_index'),'complete retained attempt/failure index')
    need(card.get('open_blockers')==[],'open or undispositioned blockers')
    targets={t['id']:t for t in contract['stages'][stage]}
    got=card.get('targets')
    need(isinstance(got,list) and len(got)==len(targets),'missing/extra target results')
    ids=[r.get('id') for r in got]
    need(len(set(ids))==len(ids) and set(ids)==set(targets),'missing/duplicate/unknown target results')
    count=0
    for result in got:
        t=targets[result['id']]
        rows=result.get('strata')
        need(isinstance(rows,list) and len(rows)==len(t['strata']),t['id']+': missing strata')
        actual=[r.get('stratum') for r in rows]
        need(len(set(actual))==len(actual) and set(actual)==set(t['strata']),t['id']+': duplicate/unexpected strata')
        for row in rows: adjudicate(t,row);count+=1
    return count

def load_registry(root):
    return validate_registry(json.loads((root/'targets-v2.json').read_text()))

def validate_predecessors(state, root, contract):
    need(state.get('target_contract')=='targets-v2.json','canonical target contract missing/wrong')
    raw=(root/'targets-v2.json').read_bytes()
    need(sha(state.get('target_contract_sha256')) and hashlib.sha256(raw).hexdigest()==state['target_contract_sha256'],'canonical target register digest mismatch; review revisions first')
    active=len(STAGES) if state.get('active_stage') is None else STAGES.index(state['active_stage'])
    if active==len(STAGES): need(all(r.get('status')=='COMPLETE' for r in state['stages']),'invalid terminal state')
    for row in state['stages'][:active]:
        stage=row['id']
        need(row.get('scorecard')==f'scorecards/{stage}.json',stage+': target scorecard missing')
        p=root/row['scorecard']
        need(p.is_file(),stage+': scorecard file missing')
        raw=p.read_bytes()
        need(sha(row.get('scorecard_sha256')) and hashlib.sha256(raw).hexdigest()==row['scorecard_sha256'],stage+': scorecard digest mismatch')
        validate_card(contract,stage,json.loads(raw))

def main():
    p=argparse.ArgumentParser()
    p.add_argument('--state',type=Path,required=True)
    p.add_argument('--card',type=Path)
    p.add_argument('--stage')
    p.add_argument('--registry-only',action='store_true')
    args=p.parse_args()
    contract=load_registry(args.state.parent)
    if args.registry_only:
        print('Target registry valid:',sum(map(len,contract['stages'].values())),'targets')
        return
    state=json.loads(args.state.read_text())
    validate_predecessors(state,args.state.parent,contract)
    if args.card:
        need(args.stage==state['active_stage'],'only current stage may be evaluated for closure')
        print('PASS:',args.stage,validate_card(contract,args.stage,json.loads(args.card.read_text())),'required strata')
    else: print('Prior stage targets validated.')
if __name__=='__main__':main()
