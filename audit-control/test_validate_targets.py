import copy, hashlib, json, tempfile, unittest
from pathlib import Path
from validate_targets import validate_card, validate_registry, validate_predecessors, stage_digest, SCHEMA, STAGES
from authorize_stage import authorize
from prepare_completion import prepare
H='a'*64;G='b'*40;J='c'*40
T={'id':'T-S01.01-001','stage':'S01','substep':'S01.01','name':'startup p95','unit':'ms','operator':'lte','required':100,'stretch':80,'minimum_samples_per_stratum':3,'strata':['api34','api36'],'aggregation':'p95_nearest_rank','grade':'H','method':'fixed synthetic checker case','allow_not_applicable':False}
C={'schema':'drivemate-target-contract-v2','stages':{s:[dict(T,id='T-'+s+'.01-001',stage=s)] for s in STAGES}}
def row(s):
    return {'stratum':s,'status':'PASS','attempts':[{'attempt':1,'status':'MEASURED','sample_count':3,'raw_measurements':[40,50,90],'value':90,'run_url':'https://github.com/phuk-prog/drivemate-app/actions/runs/123','evidence_sha256':H,'evidence_path':'synthetic gate test only','product_sha':G,'harness_sha':J,'cohort_sha256':H,'profile_sha256':H,'observation':'Synthetic validator test. Not product evidence.','change_summary':'baseline'}]}
def card():
    return {'schema':SCHEMA,'stage':'S01','target_digest':stage_digest(C,'S01'),'reviewer':'synthetic test','limitations':'synthetic only','findings_index':'synthetic only','open_blockers':[],'targets':[{'id':T['id'],'strata':[row('api34'),row('api36')]}]}
def a(c):return c['targets'][0]['strata'][0]['attempts'][0]
def mutate(c,key,value): a(c)[key]=value;return c
class TargetTests(unittest.TestCase):
    def assert_bad(self,c):
        with self.assertRaises(ValueError):validate_card(C,'S01',c)
    def test_valid(self):self.assertEqual(validate_card(C,'S01',card()),2)
    def test_target_missing(self):c=card();c['targets']=[];self.assert_bad(c)
    def test_duplicate(self):c=card();c['targets'].append(copy.deepcopy(c['targets'][0]));self.assert_bad(c)
    def test_wrong_digest(self):c=card();c['target_digest']='b'*64;self.assert_bad(c)
    def test_stratum_missing(self):c=card();c['targets'][0]['strata'].pop();self.assert_bad(c)
    def test_lying_pass(self):c=card();a(c).update(raw_measurements=[40,50,110],value=110);self.assert_bad(c)
    def test_forged_arithmetic(self):c=card();a(c).update(raw_measurements=[40,50,110],value=50);self.assert_bad(c)
    def test_insufficient_samples(self):c=card();a(c).update(sample_count=2,raw_measurements=[40,50],value=50);self.assert_bad(c)
    def test_blocked(self):c=card();a(c).update(status='BLOCKED',root_cause='blocked');self.assert_bad(c)
    def test_open_blocker(self):c=card();c['open_blockers']=['issue'];self.assert_bad(c)
    def test_bad_evidence(self):self.assert_bad(mutate(card(),'evidence_sha256','abc'))
    def test_bad_url(self):self.assert_bad(mutate(card(),'run_url','https://example.com/not-run'))
    def test_mandatory_na_denied(self):c=card();r=c['targets'][0]['strata'][0];r['status']='NOT_APPLICABLE';a(c)['status']='NOT_APPLICABLE';self.assert_bad(c)
    def test_blind_retry_denied(self):
        c=card();r=c['targets'][0]['strata'][0];r['attempts'].append(dict(a(c),attempt=2));a(c).update(value=110,raw_measurements=[40,50,110])
        self.assert_bad(c)
    def test_changed_cohort_denied(self):
        c=card();r=c['targets'][0]['strata'][0];r['attempts'].append(dict(a(c),attempt=2,cohort_sha256='c'*64));self.assert_bad(c)
    def test_fix_retry_passes(self):
        c=card();r=c['targets'][0]['strata'][0];r['attempts'].append(dict(a(c),attempt=2,change_kind='product_fix',root_cause='synthetic issue',product_sha='d'*40,change_summary='synthetic fix'));a(c).update(value=110,raw_measurements=[40,50,110])
        self.assertEqual(validate_card(C,'S01',c),2)
    def test_state_claim_without_card_denied(self):
        s={'target_contract':'targets-v2.json','active_stage':'S02','stages':[{'id':x,'status':'COMPLETE' if x=='S01' else 'ACTIVE' if x=='S02' else 'LOCKED','completion_evidence':['synthetic'] if x=='S01' else []} for x in STAGES]}
        with tempfile.TemporaryDirectory() as p:
            root=Path(p); raw=json.dumps(C).encode();(root/'targets-v2.json').write_bytes(raw)
            s['target_contract_sha256']=hashlib.sha256(raw).hexdigest()
            with self.assertRaises(ValueError):validate_predecessors(s,root,C)
            s['stages'][0]['scorecard']='scorecards/S01.json';s['stages'][0]['scorecard_sha256']=H
            with self.assertRaises(ValueError):validate_predecessors(s,Path(p),C)
            p=Path(p);(p/'scorecards').mkdir();b=json.dumps(card()).encode();(p/'scorecards/S01.json').write_bytes(b)
            with self.assertRaises(ValueError):validate_predecessors(s,p,C)
            s['stages'][0]['scorecard_sha256']=hashlib.sha256(b).hexdigest()
            validate_predecessors(s,p,C)
    def test_contract_hash_change_denied(self):
        s={'target_contract':'targets-v2.json','target_contract_sha256':H,'active_stage':'S01','stages':[]}
        with tempfile.TemporaryDirectory() as p:
            root=Path(p); (root/'targets-v2.json').write_text(json.dumps(C))
            with self.assertRaises(ValueError):validate_predecessors(s,root,C)
    def test_prepare_transition_requires_card_and_unlocks_only_next(self):
        state={'schema':'drivemate-sequential-stage-state-v3','target_contract':'targets-v2.json','active_stage':'S01','stages':[{'id':x,'status':'ACTIVE' if x=='S01' else 'LOCKED','completion_evidence':[]} for x in STAGES]}
        with tempfile.TemporaryDirectory() as p:
            root=Path(p);raw=json.dumps(C).encode();(root/'targets-v2.json').write_bytes(raw);state['target_contract_sha256']=hashlib.sha256(raw).hexdigest()
            with self.assertRaises(ValueError):prepare(root,state,'S01','synthetic')
            (root/'scorecards').mkdir();(root/'scorecards/S01.json').write_text(json.dumps(card()))
            review={'status':'COMPLETE','reviewed_surfaces':['synthetic'], 'evidence':['synthetic unit test only'], 'reviewer':'synthetic test', 'limitations':'test fixture only', 'finding_ids':[], 'zero_findings_reason':'synthetic case'}
            (root/'improvement-register.json').write_text(json.dumps({'schema':'drivemate-continuous-review-v1','stage_reviews':{x:dict(review) for x in STAGES},'entries':[]}))
            new=prepare(root,state,'S01','synthetic completion')
            self.assertEqual(new['active_stage'],'S02');self.assertEqual(state['active_stage'],'S01')
            self.assertEqual([x['status'] for x in new['stages']],['COMPLETE','ACTIVE']+['LOCKED']*7)
            validate_predecessors(new,root,C)
    def test_registry(self):self.assertEqual(validate_registry(C),C)
if __name__=='__main__':unittest.main()
