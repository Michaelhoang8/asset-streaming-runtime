"""Reject plausible evidence tampering instead of trusting its declared pass flags."""

import copy
import json
import tempfile
import unittest
from pathlib import Path

from scripts.verify_evidence import verify

ROOT = Path(__file__).resolve().parents[1]


class EvidenceTamperingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.original = json.loads((ROOT / "evidence/experiment.json").read_bytes())

    def rejects(self, change):
        altered = copy.deepcopy(self.original)
        change(altered)
        with tempfile.TemporaryDirectory(prefix="asset-evidence-test-") as directory:
            path = Path(directory) / "altered.json"
            path.write_text(json.dumps(altered), encoding="utf-8")
            with self.assertRaises(AssertionError):
                verify(ROOT, path)

    def test_unmodified_execution_is_accepted(self):
        self.assertTrue(verify(ROOT, ROOT / "evidence/experiment.json")["passed"])

    def test_forged_source_fingerprint_is_rejected(self):
        self.rejects(lambda data: data.update(source_manifest_sha256="0" * 64))

    def test_forged_receipt_is_rejected(self):
        self.rejects(lambda data: data["runs"][0]["receipts"][0].update(sha256="0" * 64))

    def test_incorrect_memory_ledger_is_rejected(self):
        self.rejects(lambda data: data["runs"][0]["trace"][0].update(buffer_bytes=1))

    def test_unaccounted_live_buffer_is_rejected(self):
        self.rejects(lambda data: data["runs"][0]["statistics"].update(buffer_bytes=1))

    def test_inflated_throughput_is_rejected(self):
        self.rejects(lambda data: data["runs"][0].update(validated_mib_per_second=999999))

    def test_failed_check_cannot_be_labeled_success(self):
        self.rejects(lambda data: data["runs"][0]["checks"][0].update(passed=False))

    def test_duplicate_receipt_cannot_hide_missing_file(self):
        self.rejects(lambda data: data["runs"][0]["receipts"].__setitem__(1, data["runs"][0]["receipts"][0]))


if __name__ == "__main__":
    unittest.main()
