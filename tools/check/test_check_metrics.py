#!/usr/bin/env python3
"""Regression tests for the existing scorecard's pass/fail gate."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).with_name("check_metrics.py")


class ScorecardGateTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.base = self.root / "baseline.json"
        self.run_output = self.root / "run.txt"
        self.expected = {
            "higher": {"value": 10, "better": "higher", "tolerance": 0.5},
            "lower": {"value": 10, "better": "lower", "tolerance": 0.5},
            "exact": {"value": 10, "better": "exact", "tolerance": 0},
        }
        self.base.write_text(json.dumps(self.expected), encoding="utf-8")

    def compare(self, lines):
        self.run_output.write_text(lines, encoding="utf-8")
        result = subprocess.run(
            [sys.executable, str(SCRIPT), str(self.run_output), str(self.base)],
            capture_output=True, text=True, check=False,
        )
        # A comparison must never modify the approved baseline.
        self.assertEqual(json.loads(self.base.read_text()), self.expected)
        return result

    def test_equal_and_within_tolerance(self):
        result = self.compare("METRIC higher 9.5\nMETRIC lower 10.5\nMETRIC exact 10\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_improved_and_new_metric(self):
        result = self.compare("METRIC higher 12\nMETRIC lower 8\nMETRIC exact 10\nMETRIC new 7\n")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("BETTER", result.stdout)
        self.assertIn("not judged", result.stdout)

    def test_lower_regression(self):
        result = self.compare("METRIC higher 10\nMETRIC lower 10.51\nMETRIC exact 10\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("WORSE", result.stdout)

    def test_higher_regression(self):
        result = self.compare("METRIC higher 9.49\nMETRIC lower 10\nMETRIC exact 10\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("WORSE", result.stdout)

    def test_exact_regression(self):
        result = self.compare("METRIC higher 10\nMETRIC lower 10\nMETRIC exact 11\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("WORSE", result.stdout)

    def test_missing_metric(self):
        result = self.compare("METRIC higher 10\nMETRIC lower 10\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("MISSING", result.stdout)

    def test_empty_output(self):
        result = self.compare("an unfinished run\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("no METRIC lines", result.stdout)

    def test_malformed_metric_cannot_satisfy_gate(self):
        result = self.compare("METRIC higher NaN\nMETRIC lower 10\nMETRIC exact 10\n")
        self.assertEqual(result.returncode, 1)
        self.assertIn("MISSING", result.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
