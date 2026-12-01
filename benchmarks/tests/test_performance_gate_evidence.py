import sys
import unittest
from pathlib import Path


SCRIPT = Path(__file__).parents[1] / "performance" / "check_performance_gate.py"
sys.path.insert(0, str(SCRIPT.parent))
from check_performance_gate import validate  # noqa: E402


def measured_manifest():
    return {
        "schema_version": 1,
        "status": "measured",
        "revision": "abc123",
        "generated_at": "2026-12-01T00:00:00Z",
        "host": {"cpu": "representative", "os": "linux"},
        "build": {"type": "Release", "flags": "-O3"},
        "workload": {"dataset": "contract", "seed": 42},
        "command": "ctest -R bench_performance_release_gates",
        "run_count": 5,
        "metrics": [
            {
                "benchmark": "BM_CacheStats_FailClosed",
                "kind": "counter_max",
                "field": "invalid_success_percent",
                "maximum": 0.0,
            }
        ],
    }


class PerformanceGateEvidenceTest(unittest.TestCase):
    def test_unmeasured_baseline_fails_closed(self):
        with self.assertRaisesRegex(ValueError, "UNMEASURED"):
            validate(
                {
                    **measured_manifest(),
                    "status": "unmeasured",
                    "revision": "",
                    "generated_at": "",
                },
                {"benchmarks": []},
                None,
            )

    def test_missing_result_fails_closed(self):
        with self.assertRaisesRegex(ValueError, "missing benchmark metric"):
            validate(measured_manifest(), {"benchmarks": []}, "abc123")

    def test_counter_regression_fails_closed(self):
        with self.assertRaisesRegex(ValueError, "exceeds maximum"):
            validate(
                measured_manifest(),
                {
                    "benchmarks": [
                        {
                            "name": "BM_CacheStats_FailClosed_mean",
                            "invalid_success_percent": 1.0,
                        }
                    ]
                },
                "abc123",
            )

    def test_zero_error_counter_passes(self):
        verdicts = validate(
            measured_manifest(),
            {
                "benchmarks": [
                    {
                        "name": (
                            "BM_CacheStats_FailClosed/repeats:5_mean"
                        ),
                        "invalid_success_percent": 0.0,
                    }
                ]
            },
            "abc123",
        )
        self.assertEqual(len(verdicts), 1)
        self.assertTrue(verdicts[0].startswith("PASS "))

    def test_ambiguous_repeated_results_fail_closed(self):
        with self.assertRaisesRegex(ValueError, "missing benchmark metric"):
            validate(
                measured_manifest(),
                {
                    "benchmarks": [
                        {
                            "name": "BM_CacheStats_FailClosed/100/repeats:5_mean",
                            "invalid_success_percent": 0.0,
                        },
                        {
                            "name": "BM_CacheStats_FailClosed/1000/repeats:5_mean",
                            "invalid_success_percent": 0.0,
                        },
                    ]
                },
                "abc123",
            )

    def test_revision_mismatch_fails_closed(self):
        with self.assertRaisesRegex(ValueError, "does not match"):
            validate(
                measured_manifest(),
                {
                    "benchmarks": [
                        {
                            "name": "BM_CacheStats_FailClosed",
                            "invalid_success_percent": 0.0,
                        }
                    ]
                },
                "different",
            )

    def test_insufficient_repetitions_fail_closed(self):
        manifest = measured_manifest()
        manifest["run_count"] = 4
        with self.assertRaisesRegex(ValueError, "run_count"):
            validate(manifest, {"benchmarks": []}, "abc123")


if __name__ == "__main__":
    unittest.main()
