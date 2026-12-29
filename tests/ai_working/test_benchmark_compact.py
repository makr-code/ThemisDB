import contextlib
import copy
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[2] / "benchmarks/ai_working/benchmark_compact.py"
SPEC = importlib.util.spec_from_file_location("benchmark_compact", SCRIPT)
BENCH = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BENCH)


class BenchmarkTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform in ("linux", "darwin"), "benchmark requires getrusage")
    def test_corpus_sizes_and_worker_inventory(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            corpus = BENCH.make_corpus(root, 12)
            files = list((root / "ai_working").glob("*.md"))
            self.assertEqual(len(files), 12)
            self.assertEqual(corpus["size_bytes_histogram"],
                             {"512": 4, "4096": 4, "16384": 4})
            self.assertEqual(corpus["total_bytes"], sum(p.stat().st_size for p in files))
            result = BENCH.run_worker(root, 12)
            self.assertGreater(result["elapsed_seconds"], 0)
            self.assertGreater(result["peak_rss_bytes"], 0)
            with self.assertRaises(subprocess.CalledProcessError):
                BENCH.run_worker(root, 13)

    def test_percentile_and_regression_boundary(self):
        self.assertEqual(BENCH.percentile95(list(range(1, 21))), 19)
        case = {"corpus": {"count": 1000}, "p95_seconds": 1.15,
                "samples": [{"elapsed_seconds": 1.0}] * 20}
        report = {"schema_version": 1, "workload": "x", "runner": "r",
                  "environment": {}, "runs": 20, "cases": [case],
                  "source_sha256": {"benchmark": "a" * 64, "compactor": "b" * 64}}
        baseline = copy.deepcopy(report)
        self.assertTrue(BENCH.compare(report, baseline)[0]["passed"])
        case["p95_seconds"] = 1.151
        self.assertFalse(BENCH.compare(report, baseline)[0]["passed"])
        for key in ("runner", "environment", "runs", "workload"):
            incompatible = copy.deepcopy(baseline)
            incompatible[key] = None
            with self.subTest(key=key), self.assertRaises(ValueError):
                BENCH.compare(report, incompatible)
        for value in (0, -1, float("nan"), "1", None):
            invalid = copy.deepcopy(baseline)
            invalid["cases"][0]["samples"][0]["elapsed_seconds"] = value
            with self.subTest(value=value), self.assertRaises(ValueError):
                BENCH.compare(report, invalid)
        with self.assertRaises(ValueError):
            BENCH.compare(report, [])
        for sources in (None, {}, {"benchmark": "z" * 64, "compactor": "b" * 64},
                        {"benchmark": "c" * 64, "compactor": "b" * 64}):
            invalid = copy.deepcopy(baseline)
            invalid["source_sha256"] = sources
            with self.subTest(sources=sources), self.assertRaises(ValueError):
                BENCH.compare(report, invalid)
        changed_compactor = copy.deepcopy(baseline)
        changed_compactor["source_sha256"]["compactor"] = "c" * 64
        self.assertFalse(BENCH.compare(report, changed_compactor)[0]["passed"])

    @unittest.skipUnless(sys.platform in ("linux", "darwin"), "benchmark requires getrusage")
    def test_report_and_baseline_cli_flow(self):
        with tempfile.TemporaryDirectory() as temp:
            baseline = Path(temp) / "baseline.json"
            result = Path(temp) / "result.json"
            with patch.object(BENCH, "COUNTS", (12, 24)), contextlib.redirect_stdout(io.StringIO()):
                with patch.object(sys, "argv", [str(SCRIPT), "--runner", "test",
                                               "--runs", "2", "--output", str(baseline)]):
                    self.assertEqual(BENCH.main(), 0)
                data = json.loads(baseline.read_text())
                self.assertEqual(len(data["source_sha256"]["compactor"]), 64)
                self.assertEqual([case["corpus"]["count"] for case in data["cases"]], [12, 24])
                self.assertEqual(len(data["cases"][0]["samples"]), 2)
                for case in data["cases"]:
                    for sample in case["samples"]:
                        sample["elapsed_seconds"] = 1e-12
                baseline.write_text(json.dumps(data))
                with patch.object(sys, "argv", [str(SCRIPT), "--runner", "test", "--runs", "2",
                                               "--baseline", str(baseline), "--output", str(result)]):
                    self.assertEqual(BENCH.main(), 1)
            comparison = json.loads(result.read_text())["comparison"]
            self.assertTrue(all(not case["passed"] for case in comparison))


if __name__ == "__main__":
    unittest.main()
