"""BioEdge-Kit v1.0 — TAF 4-Dimension Compliance & 3-Tier Eligibility Auditor."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any


def audit_terminal(telemetry: dict[str, Any], profile: dict[str, Any]) -> dict[str, Any]:
    dims = profile["dimensions"]
    checks: list[dict[str, Any]] = []

    def add(dim: str, metric: str, value: Any, threshold: str, passed: bool) -> None:
        checks.append({
            "dimension": dim,
            "metric": metric,
            "value": value,
            "threshold": threshold,
            "passed": bool(passed),
        })

    # D1: Cross-age generalization fidelity
    d1 = dims["d1_cross_age_fidelity"]
    add("D1_CrossAge", "elderly_adl_fpr_pct", telemetry["elderly_adl_fpr_pct"],
        f"<= {d1['max_elderly_adl_fpr_pct']}%",
        telemetry["elderly_adl_fpr_pct"] <= d1["max_elderly_adl_fpr_pct"])
    add("D1_CrossAge", "simulated_fall_recall_pct", telemetry["simulated_fall_recall_pct"],
        f">= {d1['min_simulated_fall_recall_pct']}%",
        telemetry["simulated_fall_recall_pct"] >= d1["min_simulated_fall_recall_pct"])
    add("D1_CrossAge", "so3_fpr_drift_pct", telemetry["so3_fpr_drift_pct"],
        f"<= {d1['max_so3_fpr_drift_pct']}%",
        telemetry["so3_fpr_drift_pct"] <= d1["max_so3_fpr_drift_pct"])

    # D2: Multi-position robustness
    d2 = dims["d2_position_robustness"]
    f1_drop = round(float(telemetry["chest_f1_pct"]) - float(telemetry["wrist_f1_pct"]), 2)
    add("D2_Position", "wrist_vs_chest_f1_drop_pp", f1_drop,
        f"<= {d2['max_wrist_vs_chest_f1_drop_pp']} pp",
        f1_drop <= d2["max_wrist_vs_chest_f1_drop_pp"])

    # D3: Edge compute & memory efficiency
    d3 = dims["d3_edge_efficiency"]
    add("D3_EdgeBudget", "weight_kb", telemetry["weight_kb"],
        f"<= {d3['max_weight_kb']} KB",
        telemetry["weight_kb"] <= d3["max_weight_kb"])
    add("D3_EdgeBudget", "static_sram_kb", telemetry["static_sram_kb"],
        f"<= {d3['max_static_sram_kb']} KB",
        telemetry["static_sram_kb"] <= d3["max_static_sram_kb"])
    add("D3_EdgeBudget", "mcu_kernel_latency_ms", telemetry["mcu_kernel_latency_ms"],
        f"<= {d3['max_mcu_kernel_latency_ms']} ms",
        telemetry["mcu_kernel_latency_ms"] <= d3["max_mcu_kernel_latency_ms"])
    add("D3_EdgeBudget", "gate_skip_rate_pct", telemetry["gate_skip_rate_pct"],
        f">= {d3['min_gate_skip_rate_pct']}%",
        telemetry["gate_skip_rate_pct"] >= d3["min_gate_skip_rate_pct"])
    if d3.get("require_zero_heap_churn", True):
        add("D3_EdgeBudget", "heap_churn_b", telemetry["heap_churn_b"],
            "== 0 B", telemetry["heap_churn_b"] == 0)

    # D4: Secondary recheck noise suppression
    d4 = dims["d4_recheck_suppression"]
    add("D4_Recheck", "home_wrist_residual_fpr_pct", telemetry["home_wrist_residual_fpr_pct"],
        f"<= {d4['max_home_wrist_residual_fpr_pct']}%",
        telemetry["home_wrist_residual_fpr_pct"] <= d4["max_home_wrist_residual_fpr_pct"])

    all_passed = all(c["passed"] for c in checks)

    # Tier eligibility mapping
    t_cfg = profile["tiers"]
    tier1_ok = (
        all_passed
        and telemetry.get("tier1_tau085_fpr_pct", telemetry["elderly_adl_fpr_pct"]) <= t_cfg["tier1_active_home"]["max_elderly_adl_fpr_pct"]
        and telemetry.get("tier1_tau085_recall_pct", telemetry["simulated_fall_recall_pct"]) >= t_cfg["tier1_active_home"]["min_fall_recall_pct"]
    )
    tier2_ok = (
        all_passed
        and telemetry["elderly_adl_fpr_pct"] <= t_cfg["tier2_community_collab"]["max_elderly_adl_fpr_pct"]
        and telemetry["simulated_fall_recall_pct"] >= t_cfg["tier2_community_collab"]["min_fall_recall_pct"]
        and telemetry["home_wrist_residual_fpr_pct"] <= t_cfg["tier2_community_collab"]["max_home_wrist_fpr_pct"]
    )
    tier3_ok = (
        all_passed
        and telemetry["simulated_fall_recall_pct"] >= t_cfg["tier3_solitary_institution"]["min_fall_recall_pct"]
        and bool(telemetry.get("noncontact_backup_configured", False))
    )

    return {
        "model_name": telemetry.get("model_name", "Unknown"),
        "target_mcu": telemetry.get("target_mcu", "Unknown"),
        "passed_count": sum(1 for c in checks if c["passed"]),
        "total_checks": len(checks),
        "taf_4d_compliant": all_passed,
        "tier_eligibility": {
            "tier1_active_home": tier1_ok,
            "tier2_community_collab": tier2_ok,
            "tier3_solitary_institution": tier3_ok,
        },
        "checks": checks,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="BioEdge-Kit TAF 4D Compliance Auditor")
    parser.add_argument("--telemetry", required=True, help="Path to terminal telemetry JSON")
    parser.add_argument(
        "--profile",
        default=str(Path(__file__).resolve().parent.parent / "profiles" / "taf_4d_baseline.json"),
        help="Path to TAF 4D baseline JSON",
    )
    parser.add_argument("--json-out", default=None, help="Optional output path for JSON scorecard")
    args = parser.parse_args(argv)

    telemetry = json.loads(Path(args.telemetry).read_text(encoding="utf-8"))
    profile = json.loads(Path(args.profile).read_text(encoding="utf-8"))
    result = audit_terminal(telemetry, profile)

    print(f"Model: {result['model_name']} | MCU: {result['target_mcu']}")
    print(f"TAF 4D Checks: {result['passed_count']}/{result['total_checks']} PASSED | Compliant={result['taf_4d_compliant']}")
    for k, v in result["tier_eligibility"].items():
        print(f"  - {k}: {'ELIGIBLE' if v else 'NOT_ELIGIBLE'}")
    if args.json_out:
        Path(args.json_out).write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return 0 if result["taf_4d_compliant"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
