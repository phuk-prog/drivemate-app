import unittest,copy,json,tempfile
from pathlib import Path
from validate_improvements import STAGES,load_register,validate_stage_review
def review():
    return {'status':'COMPLETE','reviewed_surfaces':['synthetic surface'],'evidence':['synthetic evidence'],'reviewer':'synthetic','limitations':'test only','finding_ids':['I-S01-001']}
def entry():
    return {'id':'I-S01-001','discovered_stage':'S01','assigned_stage':'S02','surface':'synthetic','kind':'PROPOSED_INVESTIGATION','priority':'MEDIUM','observation':'synthetic','recommendation':'synthetic','target_or_case':'synthetic','disposition':'assigned later','status':'DEFERRED','gate_impact':'NONBLOCKING','evidence':['synthetic']}
def fixture():
    return {'schema':'drivemate-continuous-review-v1','stage_reviews':{s:review() for s in STAGES},'entries':[entry()]}
class ReviewTests(unittest.TestCase):
    def test_outside_stage_logged_not_blocked(self):self.assertEqual(validate_stage_review(fixture(),'S01'),1)
    def test_owned_open_blocks(self):
        r=fixture();r['entries'][0].update(assigned_stage='S01',status='OPEN',gate_impact='BLOCKING')
        with self.assertRaises(ValueError):validate_stage_review(r,'S01')
    def test_missing_review_blocks(self):
        r=fixture();r['stage_reviews']['S01']['status']='IN_PROGRESS'
        with self.assertRaises(ValueError):validate_stage_review(r,'S01')
    def test_missing_entry_blocks(self):
        r=fixture();r['stage_reviews']['S01']['finding_ids']=[]
        with self.assertRaises(ValueError):validate_stage_review(r,'S01')
    def test_later_owner_must_disposition(self):
        with self.assertRaises(ValueError):validate_stage_review(fixture(),'S02')
    def test_verified_resolved(self):
        r=fixture();r['entries'][0].update(assigned_stage='S01',status='RESOLVED',gate_impact='BLOCKING',verification=['synthetic after evidence'])
        self.assertEqual(validate_stage_review(r,'S01'),1)
    def test_blocking_defer_denied(self):
        r=fixture();r['entries'][0]['gate_impact']='BLOCKING'
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);(root/'improvement-register.json').write_text(json.dumps(r))
            with self.assertRaises(ValueError):load_register(root)
    def test_zero_review_required(self):
        r=fixture();r['entries']=[];r['stage_reviews']['S01']['finding_ids']=[]
        with self.assertRaises(ValueError):validate_stage_review(r,'S01')
        r['stage_reviews']['S01']['zero_findings_reason']='Synthetic fixture reviewed.'
        self.assertEqual(validate_stage_review(r,'S01'),0)
if __name__=='__main__':unittest.main()
