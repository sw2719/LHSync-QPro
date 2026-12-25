"""Tests of tools/bench.py. Run: python -m unittest discover -s tests/tools"""

import os
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import bench  # noqa: E402


class BenchTest(unittest.TestCase):
    def test_recordings_takes_both_formats_in_name_order(self):
        with tempfile.TemporaryDirectory() as d:
            for n in ("20261224-212730.lhrec", "qlhs-20261219-202341.txt", "notes.txt", "a.lhrec.tmp"):
                open(os.path.join(d, n), "w").close()
            got = [os.path.basename(p) for p in bench.recordings([d, os.path.join(d, "missing")], "")]
            self.assertEqual(got, ["20261224-212730.lhrec", "qlhs-20261219-202341.txt"])
            self.assertEqual([os.path.basename(p) for p in bench.recordings([d], "qlhs")], ["qlhs-20261219-202341.txt"])

    def test_value_reads_counts_with_zero_for_absent(self):
        m = {"residual_med_deg": 0.2, "counts": {"jump_undone": 2}}
        self.assertEqual(bench.value(m, "residual_med_deg"), 0.2)
        self.assertEqual(bench.value(m, "counts.jump_undone"), 2)
        self.assertEqual(bench.value(m, "counts.pose_break_carried"), 0)
        self.assertIsNone(bench.value(None, "residual_med_deg"))

    def test_table_shows_changes_against_the_baseline_and_a_mean(self):
        runs = {"a.lhrec": {"residual_med_deg": 0.201, "acquisitions": 2},
                "b.txt": {"residual_med_deg": 0.25, "acquisitions": 1}}
        base = {"a.lhrec": {"residual_med_deg": 0.223, "acquisitions": 2}}
        lines = bench.table(runs, base)
        self.assertIn("recording", lines[0])
        a = next(line for line in lines if line.startswith("a.lhrec"))
        self.assertIn("0.201 (-0.022)", a)
        self.assertNotIn("(+0)", a)  # unchanged values show no change
        b = next(line for line in lines if line.startswith("b.txt"))
        self.assertIn("0.250", b)
        self.assertNotIn("(", b)  # no baseline for b
        self.assertTrue(lines[-1].startswith("mean"))


if __name__ == "__main__":
    unittest.main()
