#!/usr/bin/env python3
"""Measure the existing ai_working compactor on deterministic synthetic corpora."""

import argparse
import contextlib
from datetime import datetime, timezone
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import platform
import statistics
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
COMPACTOR = ROOT / "scripts" / "ai-working-compact.py"
SIZES = (512, 4096, 16384)
COUNTS = (1000, 10000)
WORKLOAD = "compact-warm-v1"


def percentile95(samples):
    return sorted(samples)[math.ceil(len(samples) * 0.95) - 1]


def make_corpus(root, count):
    work = root / "ai_working"
    work.mkdir()
    sizes = {}
    for i in range(count):
        size = SIZES[i % len(SIZES)]
        header = f"# Artifact {i:05d}\n".encode()
        content = (header + b"Working artifact content.\n" * (size // 25 + 1))[:size]
        path = work / f"{('AQL', 'SECURITY', 'WAVE_A', 'MISC')[i % 4]}_{i:05d}.md"
        path.write_bytes(content)
        os.utime(path, (1577836800, 1577836800))
        sizes[str(size)] = sizes.get(str(size), 0) + 1
    return {"count": count, "size_bytes_histogram": sizes,
            "total_bytes": sum(int(size) * n for size, n in sizes.items())}


def worker(root, count):
    # A fresh process gives ru_maxrss a per-run high-water mark.
    import resource

    spec = importlib.util.spec_from_file_location("ai_working_compact", COMPACTOR)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    with open(os.devnull, "w") as sink, contextlib.redirect_stdout(sink):
        started = time.perf_counter()
        result = module.main(["--repo-root", str(root), "--compact"])
        elapsed = time.perf_counter() - started
    if result:
        raise RuntimeError(f"compactor exited with status {result}")
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    if sys.platform != "darwin":
        peak *= 1024
    manifest = json.loads((root / "ai_working/compact/MANIFEST.json").read_text())
    if manifest["status"] != "complete" or len(manifest["sources"]) != count:
        raise RuntimeError("compactor did not produce the expected complete inventory")
    print(json.dumps({"elapsed_seconds": elapsed, "peak_rss_bytes": peak}))


def run_worker(root, count):
    result = subprocess.run(
        [sys.executable, str(Path(__file__).resolve()), "--worker", str(root), str(count)],
        check=True, capture_output=True, text=True,
    )
    return json.loads(result.stdout)


def compare(report, baseline):
    if not isinstance(baseline, dict):
        raise ValueError("invalid baseline: expected an object")
    for key in ("schema_version", "workload", "runner", "environment", "runs"):
        if report[key] != baseline.get(key):
            raise ValueError(f"incompatible baseline: {key} differs")
    sources = baseline.get("source_sha256")
    if (not isinstance(sources, dict) or set(sources) != {"benchmark", "compactor"}
            or any(not isinstance(value, str) or len(value) != 64
                   or any(c not in "0123456789abcdef" for c in value)
                   for value in sources.values())):
        raise ValueError("invalid baseline: source fingerprints")
    if sources["benchmark"] != report["source_sha256"]["benchmark"]:
        raise ValueError("incompatible baseline: benchmark source differs")
    old_cases = baseline.get("cases")
    if not isinstance(old_cases, list) or len(old_cases) != len(report["cases"]):
        raise ValueError("incompatible baseline: cases differ")
    comparisons = []
    for case, old in zip(report["cases"], old_cases):
        if not isinstance(old, dict) or case["corpus"] != old.get("corpus"):
            raise ValueError("incompatible baseline: corpus differs")
        samples = old.get("samples")
        if (not isinstance(samples, list) or len(samples) != report["runs"]
                or any(not isinstance(s, dict)
                       or type(s.get("elapsed_seconds")) not in (int, float)
                       or not math.isfinite(s["elapsed_seconds"])
                       or s["elapsed_seconds"] <= 0 for s in samples)):
            raise ValueError("invalid baseline latency samples")
        old_p95 = percentile95([s["elapsed_seconds"] for s in samples])
        ratio = case["p95_seconds"] / old_p95
        comparisons.append({"count": case["corpus"]["count"],
                            "baseline_p95_seconds": old_p95,
                            "ratio": ratio, "passed": ratio <= 1.15})
    return comparisons


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", help="Stable identifier for the physical runner and storage setup")
    parser.add_argument("--output", type=Path, help="Write the JSON report to this path")
    parser.add_argument("--baseline", type=Path, help="Compare against a saved report and enforce the 15%% limit")
    parser.add_argument("--runs", type=int, default=20, help="Measured runs per corpus (default: 20)")
    parser.add_argument("--worker", nargs=2, metavar=("ROOT", "COUNT"), help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sys.platform not in ("linux", "darwin"):
        parser.error("peak RSS measurement requires Linux or macOS")
    if args.worker:
        worker(Path(args.worker[0]), int(args.worker[1]))
        return 0
    if not args.runner or not args.runner.strip() or not args.output:
        parser.error("--runner and --output are required")
    if args.runs < 2:
        parser.error("--runs must be at least 2")
    if args.baseline and args.output.resolve() == args.baseline.resolve():
        parser.error("--output must not overwrite --baseline")

    report = {
        "schema_version": 1, "workload": WORKLOAD, "runner": args.runner,
        "environment": {"system": platform.system(), "release": platform.release(),
                        "machine": platform.machine(), "python": platform.python_version()},
        "source_sha256": {
            "benchmark": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
            "compactor": hashlib.sha256(COMPACTOR.read_bytes()).hexdigest(),
        },
        "generated_at": datetime.now(timezone.utc).isoformat(), "runs": args.runs,
        "cases": [],
    }
    baseline = json.loads(args.baseline.read_text(encoding="utf-8")) if args.baseline else None
    with tempfile.TemporaryDirectory(prefix="themis-ai-working-bench-") as temp:
        for count in COUNTS:
            root = Path(temp) / str(count)
            root.mkdir()
            corpus = make_corpus(root, count)
            run_worker(root, count)  # prime the filesystem and generated outputs
            samples = [run_worker(root, count) for _ in range(args.runs)]
            latencies = [sample["elapsed_seconds"] for sample in samples]
            report["cases"].append({
                "corpus": corpus, "samples": samples,
                "p50_seconds": statistics.median(latencies),
                "p95_seconds": percentile95(latencies),
                "peak_rss_bytes": max(sample["peak_rss_bytes"] for sample in samples),
            })
    if baseline is not None:
        report["comparison"] = compare(report, baseline)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    return int(any(not item["passed"] for item in report.get("comparison", [])))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        print(f"benchmark failed: {exc}", file=sys.stderr)
        sys.exit(2)
