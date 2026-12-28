import json
import tempfile
import unittest
from pathlib import Path

from benchmarks.release_baseline_builder import (
    aggregate_results,
    load_llm_e2e_identities,
    load_inputs_metadata,
    load_manifest,
    render_markdown_report,
    select_included_benchmarks,
)
from benchmarks.release_baseline_compare import compare_baselines


class ReleaseBaselineBuilderTest(unittest.TestCase):
    def test_aggregates_repeated_nonfinite_safe_metrics(self):
        with tempfile.TemporaryDirectory() as directory:
            first = Path(directory) / "r1.json"
            second = Path(directory) / "r2.json"
            first.write_text(json.dumps({"benchmarks": [
                {"name": "BM_Write", "real_time": 10.0,
                 "cpu_time": 8.0,
                 "generated_tokens_per_second": 20.0,
                 "time_unit": "ns"}
            ]}), encoding="utf-8")
            second.write_text(json.dumps({"benchmarks": [
                {"name": "BM_Write", "real_time": 14.0,
                 "cpu_time": 10.0,
                 "generated_tokens_per_second": 24.0,
                 "time_unit": "ns"}
            ]}), encoding="utf-8")
            data, files, rows = aggregate_results([first, second])
            self.assertEqual(files, 2)
            self.assertEqual(rows, 2)
            self.assertEqual(data["BM_Write"]["real_time"], 12.0)
            self.assertEqual(
                data["BM_Write"]["statistics"]["real_time"]["count"], 2)
            self.assertEqual(
                data["BM_Write"]["statistics"]["real_time"]["release_status"],
                "insufficient_samples")
            self.assertEqual(
                data["BM_Write"]["generated_tokens_per_second"], 22.0)

    def test_excludes_google_benchmark_aggregate_rows(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "result.json"
            path.write_text(json.dumps({"benchmarks": [
                {"name": "BM_Write", "real_time": 10.0, "time_unit": "ns"},
                {"name": "BM_Write/repeats:3_mean", "real_time": 10.0,
                 "run_type": "aggregate", "time_unit": "ns"},
            ]}), encoding="utf-8")
            data, _, rows = aggregate_results([path])
            self.assertEqual(rows, 1)
            self.assertEqual(
                data["BM_Write"]["statistics"]["real_time"]["count"], 1)

    def test_markdown_report_is_deterministic_from_baseline(self):
        baseline = {
            "version": "1.2.3",
            "branch": "develop",
            "commit": "abc123",
            "profile": "test",
            "source_file_count": 1,
            "source_benchmark_rows": 3,
            "benchmarks": {
                "BM_Write": {
                    "time_unit": "ns",
                    "statistics": {
                        "real_time": {
                            "median": 10.0,
                            "p99": 11.0,
                            "cv_pct": 1.0,
                            "release_status": "stable",
                        }
                    },
                }
            },
        }
        first = render_markdown_report(baseline)
        second = render_markdown_report(baseline)
        self.assertEqual(first, second)
        self.assertIn("# ThemisDB Release Baseline 1.2.3", first)
        self.assertIn("stable: 1", first)

    def test_manifest_required_for_ready_baseline(self):
        baseline = {
            "version": "1.2.3",
            "branch": "develop",
            "commit": "abc123",
            "profile": "test",
            "source_file_count": 1,
            "source_benchmark_rows": 3,
            "benchmarks": {
                "BM_Write": {
                    "time_unit": "ns",
                    "statistics": {
                        "real_time": {
                            "median": 10.0,
                            "p99": 11.0,
                            "cv_pct": 1.0,
                            "release_status": "stable",
                        }
                    },
                }
            },
        }
        self.assertIn(
            "Release status: Conditionally Ready",
            render_markdown_report(baseline),
        )
        baseline["comparison_contract_sha256"] = "contract"
        self.assertIn(
            "Release status: Ready",
            render_markdown_report(baseline),
        )

    def test_rejects_manifest_profile_and_context_mismatches(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            manifest = root / "contract.json"
            manifest.write_text(json.dumps({
                "contract_version": 1,
                "profile": "other-profile",
                "workload": {},
                "hardware": {},
                "runtime": {},
                "execution": {"min_repetitions": 3},
                "included_benchmarks": ["BM_*"],
                "comparison_metrics": ["real_time"],
            }), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "does not match"):
                load_manifest(manifest, "expected-profile")

            first = root / "first.json"
            second = root / "second.json"
            common = {
                "num_cpus": 8,
                "mhz_per_cpu": 3000,
                "caches": [],
                "library_version": "v1",
                "library_build_type": "release",
                "json_schema_version": 1,
                "host_name": "host",
            }
            first.write_text(json.dumps({
                "context": common,
                "benchmarks": [],
            }), encoding="utf-8")
            changed = dict(common)
            changed["num_cpus"] = 16
            second.write_text(json.dumps({
                "context": changed,
                "benchmarks": [],
            }), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "context mismatch"):
                load_inputs_metadata([first, second])

    def test_manifest_selects_only_comparison_scope(self):
        benchmarks = {"BM_Read": {}, "BM_Write": {}, "Other": {}}
        selected = select_included_benchmarks(
            benchmarks,
            {
                "included_benchmarks": ["BM_Read", "BM_Write"],
                "comparison_metrics": ["real_time"],
            },
        )
        self.assertEqual(set(selected), {"BM_Read", "BM_Write"})
        with self.assertRaisesRegex(ValueError, "matched no benchmark"):
            select_included_benchmarks(
                benchmarks, {
                    "included_benchmarks": ["Missing*"],
                    "comparison_metrics": ["real_time"],
                }
            )

    def test_repository_comparison_contracts_are_loadable(self):
        contracts = (
            Path(__file__).parents[1]
            / "baselines"
            / "contracts"
        )
        for path in sorted(contracts.glob("*.json")):
            with self.subTest(contract=path.name):
                manifest = load_manifest(
                    path,
                    json.loads(path.read_text(encoding="utf-8"))["profile"],
                )
                self.assertIsNotNone(manifest)
                self.assertTrue(manifest["included_benchmarks"])
                self.assertTrue(manifest["comparison_metrics"])

    def test_llm_e2e_aggregation_rejects_heterogeneous_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            def write(path: Path, prompt_sha: str) -> None:
                path.write_text(json.dumps({
                    "themisdb_llm_e2e": {
                        "kind": "themisdb.llm-http-e2e",
                        "workload_id": "workload",
                        "release_evidence_ready": True,
                        "source": {"commit": "a" * 40, "dirty": False},
                        "server": {"binary_sha256": "b" * 64},
                        "model_file_sha256": "c" * 64,
                        "model_manifest": {"model_id": "m", "sha256": "c" * 64},
                        "hardware_manifest": {
                            "name": "host",
                            "platform": "test",
                            "cpu": "cpu",
                            "gpu": "gpu",
                            "ram_bytes": 1,
                        },
                        "request": {
                            "sha256": prompt_sha,
                            "prompt_sha256": prompt_sha,
                            "model": "m",
                            "max_tokens": 32,
                            "temperature": 0.0,
                            "top_p": 1.0,
                            "route": "/api/v1/llm/inference",
                            "measured_requests": 20,
                            "concurrency": 1,
                        },
                        "summary": {},
                    },
                }), encoding="utf-8")

            first = root / "first.json"
            second = root / "second.json"
            write(first, "d" * 64)
            write(second, "e" * 64)
            with self.assertRaisesRegex(ValueError, "identity mismatch"):
                load_llm_e2e_identities([first, second])

    def test_llm_e2e_aggregation_rejects_unqualified_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "run.json"
            path.write_text(json.dumps({
                "themisdb_llm_e2e": {
                    "release_evidence_ready": False,
                },
            }), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "not qualified"):
                load_llm_e2e_identities([path])

    def test_wordpress_package_contract_and_example_are_consistent(self):
        baselines = Path(__file__).parents[1] / "baselines"
        schema = json.loads(
            (baselines / "wordpress-package.schema.json").read_text(
                encoding="utf-8"
            )
        )
        example = json.loads(
            (baselines / "wordpress-package.example.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(schema["properties"]["schema_version"]["const"], 1)
        self.assertEqual(example["schema_version"], 1)
        self.assertTrue(example["files"])
        self.assertRegex(
            example["comparison_contract_sha256"],
            r"^[a-fA-F0-9]{64}$",
        )
        for entry in example["files"]:
            self.assertNotIn("..", entry["path"])
            self.assertFalse(Path(entry["path"]).is_absolute())
            self.assertRegex(entry["sha256"], r"^[a-fA-F0-9]{64}$")

    def test_comparison_rejects_different_contracts_and_unstable_cases(self):
        def baseline(commit: str, contract: str, status: str = "stable"):
            return {
                "commit": commit,
                "comparison_contract_sha256": contract,
                "benchmarks": {
                    "BM_Write": {
                        "time_unit": "ns",
                        "real_time": 10.0,
                        "statistics": {
                            "real_time": {
                                "p99": 12.0,
                                "release_status": status,
                            }
                        },
                    }
                },
            }

        with self.assertRaisesRegex(ValueError, "comparison contracts differ"):
            compare_baselines(baseline("a", "one"), baseline("b", "two"))

        comparison = compare_baselines(
            baseline("a", "same"), baseline("b", "same", "watch")
        )
        self.assertFalse(comparison["comparison_ready"])
        self.assertEqual(len(comparison["skipped_benchmarks"]), 1)

        candidate = baseline("b", "same")
        candidate["benchmarks"]["BM_Extra"] = {
            "time_unit": "ns",
            "real_time": 1.0,
            "statistics": {"real_time": {
                "p99": 1.0,
                "release_status": "stable",
            }},
        }
        comparison = compare_baselines(baseline("a", "same"), candidate)
        self.assertFalse(comparison["comparison_ready"])
        self.assertEqual(comparison["missing_from_reference"], ["BM_Extra"])


if __name__ == "__main__":
    unittest.main()
