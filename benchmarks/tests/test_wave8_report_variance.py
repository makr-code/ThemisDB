"""Tests for Wave 8 repeated-run variance aggregation."""

import contextlib
import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "wave8"))

from report_variance_w8 import (
    aggregate_benchmarks,
    evaluate_gates,
    print_report,
)


class Wave8VarianceAggregationTests(unittest.TestCase):
    benchmark_name = "W8C/DCH08_FlakeDetection_cv_3pct_gate"

    def test_cv_uses_iteration_rows_and_ignores_aggregate_rows(self):
        iteration_name = f"{self.benchmark_name}/min_time:0.500/repeats:7/real_time"
        aggregate_name = f"{iteration_name}_mean"
        aggregated = aggregate_benchmarks({
            "benchmarks": [
                {
                    "name": iteration_name,
                    "run_type": "iteration",
                    "real_time": 90.0,
                    "flake_cv_pct": 45.0,
                },
                {
                    "name": iteration_name,
                    "run_type": "iteration",
                    "real_time": 110.0,
                    "flake_cv_pct": 65.0,
                },
                {
                    "name": aggregate_name,
                    "run_type": "aggregate",
                    "aggregate_name": "mean",
                    "real_time": 100.0,
                    "flake_cv_pct": 0.0,
                },
            ]
        })

        stats = aggregated[self.benchmark_name]
        self.assertEqual(stats["n"], 2)
        self.assertEqual(stats["mean"], 100.0)
        self.assertAlmostEqual(stats["cv_pct"], 14.1421356237)
        self.assertEqual(stats["ctr_flake_cv_pct"], 55.0)

        result = evaluate_gates(aggregated, {
            "soft_gates": [{
                "id": "SGATE-W8-04",
                "benchmark": self.benchmark_name,
                "metric": "flake_cv_pct",
                "threshold": 3.0,
                "direction": "lower_is_better",
            }]
        })[0]
        self.assertEqual(result["measured"], stats["cv_pct"])
        self.assertFalse(result["passed"])

    def test_single_iteration_cannot_pass_cv_gate(self):
        aggregated = aggregate_benchmarks({
            "benchmarks": [{
                "name": self.benchmark_name,
                "run_type": "iteration",
                "real_time": 100.0,
            }]
        })

        result = evaluate_gates(aggregated, {
            "soft_gates": [{
                "id": "SGATE-W8-04",
                "benchmark": self.benchmark_name,
                "metric": "flake_cv_pct",
                "threshold": 3.0,
                "direction": "lower_is_better",
            }]
        })[0]
        self.assertIsNone(result["measured"])
        self.assertFalse(result["passed"])

    def test_warning_report_is_encodable_in_windows_legacy_console(self):
        aggregated = aggregate_benchmarks({
            "benchmarks": [
                {
                    "name": f"{self.benchmark_name}/repeats:7/real_time",
                    "run_type": "iteration",
                    "real_time": 90.0,
                },
                {
                    "name": f"{self.benchmark_name}/repeats:7/real_time",
                    "run_type": "iteration",
                    "real_time": 110.0,
                },
            ]
        })
        gate_results = evaluate_gates(aggregated, {
            "soft_gates": [{
                "id": "SGATE-W8-04",
                "benchmark": self.benchmark_name,
                "metric": "flake_cv_pct",
                "threshold": 3.0,
                "direction": "lower_is_better",
            }]
        })

        with contextlib.redirect_stdout(io.StringIO()) as output:
            print_report(aggregated, gate_results, [])

        rendered = output.getvalue()
        rendered.encode("cp1252")
        self.assertIn("[WARN]", rendered)


if __name__ == "__main__":
    unittest.main()
