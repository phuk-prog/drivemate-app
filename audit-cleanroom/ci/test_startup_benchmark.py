import unittest
from startup_benchmark import parse_launch, metrics
RAW='Starting: Intent { cmp=com.drivemate.app/.MainActivity }\nStatus: ok\nLaunchState: COLD\nActivity: com.drivemate.app/.MainActivity\nTotalTime: 6649\nWaitTime: 6654\nComplete\n'
class TestStartup(unittest.TestCase):
    def test_parses(self):self.assertEqual(parse_launch(RAW,'COLD')['total_time_ms'],6649)
    def test_blocks_wrong_mode(self):
        with self.assertRaises(ValueError):parse_launch(RAW,'HOT')
    def test_blocks_missing(self):
        with self.assertRaises(ValueError):parse_launch(RAW.replace('TotalTime: 6649',''),'COLD')
    def test_blocks_zero(self):
        with self.assertRaises(ValueError):parse_launch(RAW.replace('6649','0'),'COLD')
    def test_blocks_other_activity(self):
        with self.assertRaises(ValueError):parse_launch(RAW.replace('Activity: com.drivemate.app','Activity: other.app'),'COLD')
    def test_p95(self):self.assertEqual(metrics(list(range(1,21)))['p95'],19)
    def test_no_data(self):self.assertEqual(metrics([]),{'n':0})
if __name__=='__main__':unittest.main()
