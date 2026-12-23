"""Unit tests for BioEdge-Kit TAF 4D Compliance Auditor."""

from __future__ import annotations

import copy
import json
import unittest
from pathlib import Path

from taf_auditor import audit_terminal, main

ROOT = Path(__file__).resolve().parent.parent


class TestTafAuditor(unittest.TestCase):
    def setUp(self) -> None:
        self.profile = json.loads((ROOT / "profiles/taf_4d_baseline.json").read_text(encoding="utf-8"))
        self.sample = json.loads((ROOT / "profiles/sample_bioedge_v54_report.json").read_text(encoding="utf-8"))

    def test_bioedge_reference_passes_all_10_checks_and_3_tiers(self) -> None:
        res = audit_terminal(self.sample, self.profile)
        self.assertTrue(res["taf_4d_compliant"])
        self.assertEqual(res["passed_count"], 10)
        self.assertEqual(res["total_checks"], 10)
        self.assertTrue(all(res["tier_eligibility"].values()))

    def test_uncoupled_cnn_fails_cross_age_and_so3(self) -> None:
        bad = copy.deepcopy(self.sample)
        bad["elderly_adl_fpr_pct"] = 2.78
        bad["so3_fpr_drift_pct"] = 62.30
        res = audit_terminal(bad, self.profile)
        self.assertFalse(res["taf_4d_compliant"])
        self.assertFalse(res["tier_eligibility"]["tier2_community_collab"])

    def test_heavy_mcu_fails_edge_budget(self) -> None:
        bad = copy.deepcopy(self.sample)
        bad["weight_kb"] = 192.05
        bad["mcu_kernel_latency_ms"] = 165.34
        bad["heap_churn_b"] = 1024
        res = audit_terminal(bad, self.profile)
        self.assertFalse(res["taf_4d_compliant"])
        self.assertEqual(res["passed_count"], 7)

    def test_tier3_requires_noncontact_backup(self) -> None:
        no_radar = copy.deepcopy(self.sample)
        no_radar["noncontact_backup_configured"] = False
        res = audit_terminal(no_radar, self.profile)
        self.assertTrue(res["taf_4d_compliant"])
        self.assertTrue(res["tier_eligibility"]["tier1_active_home"])
        self.assertTrue(res["tier_eligibility"]["tier2_community_collab"])
        self.assertFalse(res["tier_eligibility"]["tier3_solitary_institution"])

    def test_cli_exit_zero_on_reference(self) -> None:
        rc = main(["--telemetry", str(ROOT / "profiles/sample_bioedge_v54_report.json")])
        self.assertEqual(rc, 0)


if __name__ == "__main__":
    unittest.main()
