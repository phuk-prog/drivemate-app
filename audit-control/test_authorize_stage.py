import copy
import json
import unittest
from pathlib import Path
from authorize_stage import authorize, STAGES

# Independent synthetic gate state so these tests remain valid as the real
# audit advances. No synthetic test evidence enters canonical stage state.
STATE={"schema":"drivemate-sequential-stage-state-v3","active_stage":"S01",
       "stages":[{"id":s,"status":"ACTIVE" if s=="S01" else "LOCKED","completion_evidence":[]} for s in STAGES]}

class GateTests(unittest.TestCase):
    def test_current_stage(self):
        self.assertEqual(authorize(STATE,"S01",["S01","S04"]),"S01")
    def test_later_stage_denied(self):
        for stage in ("S02","S04","S09"):
            with self.assertRaises(ValueError): authorize(STATE,stage,[stage])
    def test_map_gate_denied(self):
        with self.assertRaises(ValueError): authorize(STATE,"S01",["S02"])
    def test_multiple_active_denied(self):
        s=copy.deepcopy(STATE);s["stages"][1]["status"]="ACTIVE"
        with self.assertRaises(ValueError): authorize(s,"S01",["S01"])
    def test_jump_without_completion_denied(self):
        s=copy.deepcopy(STATE);s["active_stage"]="S02";s["stages"][1]["status"]="ACTIVE"
        with self.assertRaises(ValueError): authorize(s,"S02",["S02"])
    def test_completion_without_evidence_denied(self):
        s=copy.deepcopy(STATE);s["active_stage"]="S02";s["stages"][1]["status"]="ACTIVE";s["stages"][0]["status"]="COMPLETE"
        with self.assertRaises(ValueError): authorize(s,"S02",["S02"])
    def test_only_next_gate_opens(self):
        s=copy.deepcopy(STATE);s["active_stage"]="S02";s["stages"][1]["status"]="ACTIVE";s["stages"][0].update(status="COMPLETE",completion_evidence=["synthetic-gate-self-test-only"])
        self.assertEqual(authorize(s,"S02",["S02"]),"S02")
        with self.assertRaises(ValueError): authorize(s,"S03",["S03"])
    def test_reordered_stage_denied(self):
        s=copy.deepcopy(STATE);s["stages"][0],s["stages"][1]=s["stages"][1],s["stages"][0]
        with self.assertRaises(ValueError): authorize(s,"S01",["S01"])
if __name__=="__main__":unittest.main()
