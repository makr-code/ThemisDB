#!/usr/bin/env python3
"""Run metadata benchmarks in independent processes and aggregate evidence."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import platform
import re
import subprocess
import sys
import time
from pathlib import Path
from typing import Any


def percentile(values: list[float], quantile: float) -> float:
    ordered = sorted(values)
    if not ordered:
        raise ValueError("cannot calculate a percentile for an empty sample")
    if len(ordered) == 1:
        return ordered[0]
    position = (len(ordered) - 1) * quantile
    lower = math.floor(position)
    upper = math.ceil(position)
    if lower == upper:
        return ordered[lower]
    fraction = position - lower
    return ordered[lower] * (1.0 - fraction) + ordered[upper] * fraction


def validate_manifest(manifest: dict[str, Any]) -> None:
    if manifest.get("schema_version") != 1:
        raise ValueError("unsupported manifest schema_version")
    if not manifest.get("benchmark_executable"):
        raise ValueError("benchmark_executable is required")
    cases = manifest.get("cases")
    if not isinstance(cases, list) or not cases:
        raise ValueError("manifest cases must be a non-empty list")
    minimum = int(manifest.get("minimum_process_repetitions", 5))
    if minimum < 1:
        raise ValueError("minimum_process_repetitions must be positive")
    seen: set[str] = set()
    for case in cases:
        case_id = case.get("id")
        if not case_id or case_id in seen:
            raise ValueError(f"duplicate or missing case id: {case_id!r}")
        seen.add(case_id)
        required_repetitions = int(case.get("required_repetitions", minimum))
        if required_repetitions < minimum:
            raise ValueError(f"{case_id}: required_repetitions is below the manifest minimum")
        if not case.get("benchmark_filter"):
            raise ValueError(f"{case_id}: benchmark_filter is required")
        try:
            re.compile(case["benchmark_filter"])
        except re.error as error:
            raise ValueError(f"{case_id}: invalid benchmark_filter: {error}") from error
        expected_threads = case.get("expected_threads")
        if expected_threads is not None and int(expected_threads) < 1:
            raise ValueError(f"{case_id}: expected_threads must be positive")


def _rss_kib(process: subprocess.Popen[str]) -> int | None:
    try:
        status = Path(f"/proc/{process.pid}/status").read_text(encoding="utf-8")
    except (FileNotFoundError, OSError):
        return None
    for line in status.splitlines():
        if line.startswith("VmHWM:"):
            return int(line.split()[1])
    return None


def run_case(
    executable: Path,
    case: dict[str, Any],
    output_dir: Path,
    repetitions: int | None,
    min_time: str,
    allow_non_release: bool,
) -> dict[str, Any]:
    required = int(case["required_repetitions"])
    process_repetitions = repetitions or required
    if process_repetitions < required:
        raise ValueError(
            f"{case['id']}: requested {process_repetitions} repetitions, "
            f"but {required} are required"
        )

    runs: list[dict[str, Any]] = []
    benchmark_context: dict[str, Any] | None = None
    output_dir.mkdir(parents=True, exist_ok=True)
    for index in range(process_repetitions):
        raw_path = output_dir / f"{case['id']}.{index + 1}.json"
        command = [
            str(executable),
            f"--benchmark_filter={case['benchmark_filter']}",
            f"--benchmark_min_time={min_time}",
            "--benchmark_repetitions=1",
            "--benchmark_format=console",
            f"--benchmark_out={raw_path}",
            "--benchmark_out_format=json",
        ]
        stderr_path = output_dir / f"{case['id']}.{index + 1}.stderr.log"
        peak_rss_kib: int | None = None
        with stderr_path.open("w", encoding="utf-8") as stderr_file:
            process = subprocess.Popen(
                command,
                stdout=subprocess.DEVNULL,
                stderr=stderr_file,
                text=True,
            )
            while process.poll() is None:
                sampled_rss = _rss_kib(process)
                if sampled_rss is not None:
                    peak_rss_kib = max(peak_rss_kib or 0, sampled_rss)
                time.sleep(0.01)
            process.wait()
        if process.returncode != 0:
            raise RuntimeError(
                f"{case['id']} process {index + 1} failed; see {stderr_path}"
            )
        result = json.loads(raw_path.read_text(encoding="utf-8"))
        if benchmark_context is None:
            benchmark_context = result.get("context", {})
            if (
                benchmark_context.get("themis_build_type", "").lower()
                != "release"
                and not allow_non_release
            ):
                raise RuntimeError(
                    "ThemisDB benchmark code is not Release; use --allow-non-release "
                    "only for explicitly non-release diagnostics"
                )
        samples = [
            item
            for item in result.get("benchmarks", [])
            if item.get("run_type") != "aggregate" and
            "error_occurred" not in item
        ]
        if len(samples) != 1:
            raise RuntimeError(
                f"{case['id']} process {index + 1} produced "
                f"{len(samples)} benchmark samples"
            )
        sample = samples[0]
        expected_label = case.get("expected_label")
        if expected_label is not None and sample.get("label") != expected_label:
            raise RuntimeError(
                f"{case['id']}: expected label {expected_label!r}, "
                f"got {sample.get('label')!r}"
            )
        expected_threads = case.get("expected_threads")
        if expected_threads is not None and sample.get("threads") != expected_threads:
            raise RuntimeError(
                f"{case['id']}: expected {expected_threads} threads, "
                f"got {sample.get('threads')}"
            )
        runs.append({
            "process_index": index + 1,
            "command": command,
            "real_time": sample["real_time"],
            "cpu_time": sample["cpu_time"],
            "time_unit": sample["time_unit"],
            "iterations": sample["iterations"],
            "items_per_second": sample.get("items_per_second"),
            "peak_rss_whole_process_kib": peak_rss_kib,
            "raw_result": str(raw_path),
        })

    units = {run["time_unit"] for run in runs}
    if len(units) != 1:
        raise RuntimeError(f"{case['id']}: inconsistent time units across processes")
    real_times = [float(run["real_time"]) for run in runs]
    cpu_times = [float(run["cpu_time"]) for run in runs]
    rss_values = [
        float(run["peak_rss_whole_process_kib"])
        for run in runs
        if run["peak_rss_whole_process_kib"] is not None
    ]
    throughput_values = [
        float(run["items_per_second"])
        for run in runs
        if run["items_per_second"] is not None
    ]
    return {
        "id": case["id"],
        "classification": case.get("classification", "unknown"),
        "benchmark_context": benchmark_context,
        "process_repetitions": process_repetitions,
        "time_unit": units.pop(),
        "across_process_real_time": {
            "p50": percentile(real_times, 0.50),
            "p95": percentile(real_times, 0.95),
            "p99": percentile(real_times, 0.99),
            "min": min(real_times),
            "max": max(real_times),
        },
        "across_process_cpu_time": {
            "p50": percentile(cpu_times, 0.50),
            "p95": percentile(cpu_times, 0.95),
            "p99": percentile(cpu_times, 0.99),
        },
        "whole_process_peak_rss_kib": (
            {
                "p50": percentile(rss_values, 0.50),
                "p95": percentile(rss_values, 0.95),
                "p99": percentile(rss_values, 0.99),
                "scope": "includes fixture population and benchmark runtime",
                "sample_count": len(rss_values),
            }
            if rss_values
            else None
        ),
        "items_per_second": (
            {
                "p50": percentile(throughput_values, 0.50),
                "p95": percentile(throughput_values, 0.95),
                "p99": percentile(throughput_values, 0.99),
            }
            if throughput_values
            else None
        ),
        "runs": runs,
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--binary-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--case", action="append", dest="cases")
    parser.add_argument("--repetitions", type=int)
    parser.add_argument("--min-time", default="0.05s")
    parser.add_argument("--allow-non-release", action="store_true")
    args = parser.parse_args()

    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    validate_manifest(manifest)
    executable = args.binary_dir / manifest["benchmark_executable"]
    if os.name == "nt" and not executable.suffix:
        executable = executable.with_suffix(".exe")
    if not executable.is_file():
        raise FileNotFoundError(executable)
    selected = {value for value in args.cases or []}
    cases = [
        case
        for case in manifest["cases"]
        if not selected or case["id"] in selected
    ]
    if selected and len(cases) != len(selected):
        missing = selected - {case["id"] for case in cases}
        raise ValueError(f"unknown case selection: {sorted(missing)}")

    raw_dir = args.output.parent / f"{args.output.stem}.raw"
    results = [
        run_case(
            executable,
            case,
            raw_dir,
            args.repetitions,
            args.min_time,
            args.allow_non_release,
        )
        for case in cases
    ]
    benchmark_build_types = {
        result["benchmark_context"].get("themis_build_type")
        for result in results
    }
    repo_root = args.manifest.parent.parent.parent
    try:
        git_revision = subprocess.run(
            ["git", "-C", str(repo_root), "rev-parse", "HEAD"],
            check=True,
            capture_output=True,
            text=True,
        ).stdout.strip()
        git_dirty = bool(
            subprocess.run(
                ["git", "-C", str(repo_root), "status", "--porcelain"],
                check=True,
                capture_output=True,
                text=True,
            ).stdout.strip()
        )
    except (FileNotFoundError, subprocess.CalledProcessError):
        git_revision = None
        git_dirty = None
    evidence = {
        "schema_version": 1,
        "module": manifest["module"],
        "generated_at_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "seed": manifest.get("seed"),
        "executable": str(executable.resolve()),
        "executable_sha256": hashlib.sha256(
            executable.read_bytes()
        ).hexdigest(),
        "git_revision": git_revision,
        "git_dirty": git_dirty,
        "environment": {
            "hostname": platform.node(),
            "platform": platform.platform(),
            "machine": platform.machine(),
            "python": platform.python_version(),
            "logical_cpu_count": os.cpu_count(),
            "peak_rss_sampling": (
                "/proc/<pid>/status VmHWM polling"
                if Path("/proc").is_dir()
                else "unavailable (RSS fields are null)"
            ),
        },
        "gates": {
            "absolute_p99_threshold": None,
            "approved_representative_hardware": False,
            "pass_claim": False,
            "release_binary_verified": (
                benchmark_build_types == {"release"}
                and git_dirty is False
            ),
            "non_release_override_used": args.allow_non_release,
        },
        "results": results,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {args.output}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, RuntimeError, FileNotFoundError, json.JSONDecodeError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        raise SystemExit(2)
