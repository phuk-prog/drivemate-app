import tempfile
import unittest
from pathlib import Path
from compare_gps import compare, read_probe

class ComparisonTests(unittest.TestCase):
    def probe(self, d, name, text):
        p = Path(d) / name
        p.write_text(text)
        return p
    def test_improvement_and_regression(self):
        with tempfile.TemporaryDirectory() as d:
            a = self.probe(d, "a", "x\tFAIL\t80\ny\tPASS\t10\nTOTAL\t2\tFAIL\t1\n")
            b = self.probe(d, "b", "x\tPASS\t10\ny\tFAIL\t80\nTOTAL\t2\tFAIL\t1\n")
            self.assertEqual([x["change"] for x in compare([a], [b])], ["IMPROVED", "REGRESSED"])
    def test_case_set_mismatch_blocks(self):
        with tempfile.TemporaryDirectory() as d:
            a = self.probe(d, "a", "x\tFAIL\t80\nTOTAL\t1\tFAIL\t1\n")
            b = self.probe(d, "b", "y\tPASS\t10\nTOTAL\t1\tFAIL\t0\n")
            with self.assertRaises(ValueError): compare([a], [b])
    def test_incomplete_and_duplicate_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            for s in ("x\tPASS\t1\n", "x\tPASS\t1\nx\tPASS\t1\nTOTAL\t2\tFAIL\t0\n",
                      "x\tPASS\tnan\nTOTAL\t1\tFAIL\t0\n"):
                p = self.probe(d, "a", s)
                with self.assertRaises(ValueError): read_probe(p)
if __name__ == "__main__":
    unittest.main()
