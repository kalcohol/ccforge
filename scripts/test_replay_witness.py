#!/usr/bin/env python3
"""Check journal handling on a small, real parallel-backend witness."""

import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import replay_witness as tool


class WitnessTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.task = next(t for t in tool.tiers.select("quick")
                        if t["name"] == "weak_election_stutter.m06_fair_weak_start.sc")
        with tempfile.TemporaryDirectory() as tmp:
            record = tool.runner.worker((cls.task, str(Path(tmp) / "trace"), "parallel_backend"))
        cls.record = json.loads(json.dumps(record))
        cls.expected = tool.reference()

    def replay(self, *rows):
        return tool.replay(map(json.dumps, rows), [self.task], self.expected)

    def test_executes_saved_choices(self):
        with patch.object(tool.model, "replay_saved", wraps=tool.model.replay_saved) as step:
            self.assertEqual(self.replay(self.record), (1, 1, 1))
            step.assert_called_once()
        with patch.object(tool.model, "replay_saved", return_value=False):
            with self.assertRaisesRegex(ValueError, "failed to replay"):
                self.replay(self.record)

    def test_tier_and_completion(self):
        with self.assertRaisesRegex(ValueError, "missing"):
            self.replay()
        for rows in [(self.record, self.record), (dict(self.record, complete=False),),
                     (dict(self.record, task={}),), (dict(self.record, name="unknown"),)]:
            with self.subTest(records=len(rows)), self.assertRaises(ValueError):
                self.replay(*rows)

    def test_witness_must_be_present_in_both_projections(self):
        lost = copy.deepcopy(self.record)
        lost["coverage"] = [c for c in lost["coverage"] if not c.startswith("fair.witness.")]
        with self.assertRaisesRegex(ValueError, "inconsistent"):
            self.replay(lost)
        lost["semantic"]["coverage"] = lost["coverage"]
        with self.assertRaisesRegex(ValueError, "difference"):
            self.replay(lost)


if __name__ == "__main__":
    unittest.main()
