import unittest
from startup_preflight import classify_probe,wait_gone
RAW='Status: ok\nLaunchState: WARM\nActivity: com.drivemate.app/.MainActivity\nTotalTime: 500\nWaitTime: 505\nComplete\n'
class PilotTests(unittest.TestCase):
    def test_correct_warm(self):self.assertEqual(classify_probe(RAW,'WARM','123','123',True)['total_time_ms'],500)
    def test_wrong_class(self):
        with self.assertRaises(ValueError):classify_probe(RAW.replace('WARM','HOT'),'WARM','123','123',True)
    def test_pid_change(self):
        with self.assertRaises(ValueError):classify_probe(RAW,'WARM','123','456',True)
    def test_not_foreground(self):
        with self.assertRaises(ValueError):classify_probe(RAW,'WARM','123','123',False)
    def test_cold_already_live(self):
        with self.assertRaises(ValueError):classify_probe(RAW.replace('WARM','COLD'),'COLD','123','456',True)
    def test_bounded_wait(self):
        now=[0.0];pids=iter(['123','123',''])
        obs,ok=wait_gone(lambda:next(pids),lambda:now[0],lambda dt:now.__setitem__(0,now[0]+dt))
        self.assertTrue(ok);self.assertEqual(len(obs),3)
    def test_never_terminates(self):
        now=[0.0];obs,ok=wait_gone(lambda:'123',lambda:now[0],lambda dt:now.__setitem__(0,now[0]+dt),limit=.4)
        self.assertFalse(ok);self.assertAlmostEqual(now[0],.4)
if __name__=='__main__':unittest.main()
