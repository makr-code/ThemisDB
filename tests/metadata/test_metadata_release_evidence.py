#!/usr/bin/env python3
"""Unit coverage for the metadata process-level benchmark evidence runner."""

from __future__ import annotations

import importlib.util
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path


SCRIPT = (
    Path(__file__).resolve().parents[2]
    / "benchmarks"
    / "metadata"
    / "run_release_evidence.py"
)
SPEC = importlib.util.spec_from_file_location("metadata_release_evidence", SCRIPT)
assert SPEC and SPEC.loader
MODULE = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = MODULE
SPEC.loader.exec_module(MODULE)


class MetadataReleaseEvidenceTest(unittest.TestCase):
    def test_percentiles_are_interpolated_and_ordered(self) -> None:
        values = [1.0, 2.0, 3.0, 4.0, 5.0]
        self.assertEqual(MODULE.percentile(values, 0.50), 3.0)
        self.assertAlmostEqual(MODULE.percentile(values, 0.95), 4.8)
        self.assertAlmostEqual(MODULE.percentile(values, 0.99), 4.96)

    def test_manifest_rejects_insufficient_process_repetitions(self) -> None:
        manifest = {
            "schema_version": 1,
            "benchmark_executable": "bench_metadata_cache",
            "minimum_process_repetitions": 5,
            "cases": [{
                "id": "too-short",
                "benchmark_filter": "BM_Test",
                "required_repetitions": 4,
            }],
        }
        with self.assertRaisesRegex(ValueError, "below the manifest minimum"):
            MODULE.validate_manifest(manifest)

    def test_manifest_rejects_invalid_filter_regex(self) -> None:
        manifest = {
            "schema_version": 1,
            "benchmark_executable": "bench_metadata_cache",
            "minimum_process_repetitions": 5,
            "cases": [{
                "id": "bad-filter",
                "benchmark_filter": "(",
                "required_repetitions": 5,
            }],
        }
        with self.assertRaisesRegex(ValueError, "invalid benchmark_filter"):
            MODULE.validate_manifest(manifest)

    def test_repository_manifest_is_valid(self) -> None:
        manifest_path = SCRIPT.parent / "release_benchmark_manifest.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        MODULE.validate_manifest(manifest)
        ids = {case["id"] for case in manifest["cases"]}
        self.assertIn("METP-1-COLD-10000", ids)
        self.assertIn("METP-2-WARM-10000", ids)
        classifications = {
            item["classification"]
            for item in manifest["separately_classified_sources"]
        }
        self.assertIn("frozen_helper_only", classifications)

    @unittest.skipIf(os.name == "nt", "POSIX executable fixture")
    def test_run_case_records_independent_process_result(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            executable = root / "fake_benchmark"
            executable.write_text(
                "#!/usr/bin/env python3\n"
                "import json, sys\n"
                "out = next(x.split('=', 1)[1] for x in sys.argv if x.startswith('--benchmark_out='))\n"
                "payload = {'context': {'themis_build_type': 'release'}, 'benchmarks': [{\n"
                " 'name': 'BM_Fake/1', 'run_type': 'iteration', 'threads': 2,\n"
                " 'label': 'tables=1', 'real_time': 2.5, 'cpu_time': 2.0,\n"
                " 'time_unit': 'ms', 'iterations': 3, 'items_per_second': 400.0}]}\n"
                "open(out, 'w', encoding='utf-8').write(json.dumps(payload))\n",
                encoding="utf-8",
            )
            executable.chmod(0o755)
            case = {
                "id": "fake",
                "benchmark_filter": "^BM_Fake/1$",
                "classification": "real_schema_manager",
                "required_repetitions": 2,
                "expected_label": "tables=1",
                "expected_threads": 2,
            }
            result = MODULE.run_case(
                executable, case, root / "raw", 2, "0.01s", False
            )
            self.assertEqual(result["process_repetitions"], 2)
            self.assertEqual(result["across_process_real_time"]["p50"], 2.5)
            self.assertEqual(result["items_per_second"]["p50"], 400.0)


if __name__ == "__main__":
    unittest.main()
