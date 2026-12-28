#!/usr/bin/env python3
"""Aggregate repeated Google Benchmark JSON into a release baseline."""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import json
import math
import os
import platform
import statistics
import subprocess
from collections import defaultdict
from datetime import datetime, timezone
from pathlib import Path
from typing import Any


METRICS = (
    "real_time",
    "cpu_time",
    "items_per_second",
    "bytes_per_second",
    "generated_tokens_per_second",
    "prefill_ms",
    "decode_ms",
    "generated_tokens",
    "e2e_ms",
    "client_e2e_ms",
    "ttft_ms",
    "tpot_ms",
    "prompt_tokens",
)
AGGREGATE_SUFFIXES = ("_mean", "_median", "_stddev", "_cv")
CRITICAL_PATTERNS = (
    "WriteOnlyTransaction",
    "TwoPhaseCommitLatency/5",
    "BM_AttentionLoRA_Forward/4096",
    "BM_AttentionLoRA_Backward/4096",
    "RealModel_TextEmbedding_Generation",
    "RealModel_TextGeneration_50Tokens",
    "BM_VulkanDeviceMemoryBandwidth",
)


def percentile(samples: list[float], percentage: float) -> float:
    ordered = sorted(samples)
    index = int(math.ceil(len(ordered) * percentage / 100.0)) - 1
    return ordered[max(0, min(index, len(ordered) - 1))]


def metric_statistics(
    samples: list[float],
    min_samples: int = 3,
) -> dict[str, float | int | str]:
    median = statistics.median(samples)
    deviations = [abs(value - median) for value in samples]
    mean = statistics.mean(samples)
    cv_pct = (
        statistics.stdev(samples) / mean * 100.0
        if len(samples) > 1 and mean != 0.0
        else 0.0
    )
    return {
        "count": len(samples),
        "min": min(samples),
        "max": max(samples),
        "mean": mean,
        "median": median,
        "mad": statistics.median(deviations),
        "stddev": statistics.stdev(samples) if len(samples) > 1 else 0.0,
        "cv_pct": cv_pct,
        "release_status": (
            "insufficient_samples" if len(samples) < min_samples else
            "not_measurable" if median == 0.0 else
            "stable" if cv_pct <= 10.0 else
            "watch" if cv_pct <= 20.0 else
            "unstable"
        ),
        "p95": percentile(samples, 95),
        "p99": percentile(samples, 99),
    }


def aggregate_results(
    input_paths: list[Path],
    min_samples: int = 3,
) -> tuple[dict[str, Any], int, int]:
    grouped: dict[str, dict[str, list[float]]] = defaultdict(
        lambda: defaultdict(list)
    )
    units: dict[str, str] = {}
    files = 0
    rows = 0
    for path in input_paths:
        data = json.loads(path.read_text(encoding="utf-8"))
        files += 1
        for row in data.get("benchmarks", []):
            name = row.get("name", "")
            if not name or row.get("run_type") == "aggregate" or any(
                name.endswith(suffix) for suffix in AGGREGATE_SUFFIXES
            ):
                continue
            for metric in METRICS:
                value = row.get(metric)
                if isinstance(value, (int, float)) and math.isfinite(value):
                    grouped[name][metric].append(float(value))
            if row.get("time_unit"):
                units[name] = str(row["time_unit"])
            rows += 1

    benchmarks: dict[str, Any] = {}
    for name, metrics in sorted(grouped.items()):
        entry: dict[str, Any] = {"time_unit": units.get(name)}
        statistics_by_metric = {}
        for metric, values in metrics.items():
            if not values:
                continue
            stats = metric_statistics(values, min_samples)
            entry[metric] = stats["median"]
            statistics_by_metric[metric] = stats
        entry["statistics"] = statistics_by_metric
        benchmarks[name] = entry
    return benchmarks, files, rows


def git_value(*args: str) -> str:
    try:
        return subprocess.check_output(
            ["git", *args], text=True, stderr=subprocess.DEVNULL
        ).strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def load_inputs_metadata(input_paths: list[Path]) -> tuple[list[dict[str, Any]], list[str]]:
    hashes: list[str] = []
    contexts: list[dict[str, Any]] = []
    for path in input_paths:
        payload = path.read_bytes()
        hashes.append(hashlib.sha256(payload).hexdigest())
        data = json.loads(payload)
        context = data.get("context")
        if not isinstance(context, dict):
            raise ValueError(f"{path}: Google Benchmark context is missing")
        contexts.append(context)

    expected = {
        key: contexts[0].get(key)
        for key in (
            "host_name",
            "num_cpus",
            "mhz_per_cpu",
            "caches",
            "library_version",
            "library_build_type",
            "json_schema_version",
        )
    }
    for path, context in zip(input_paths[1:], contexts[1:]):
        for key, value in expected.items():
            if context.get(key) != value:
                raise ValueError(
                    f"{path}: benchmark context mismatch for {key!r}; "
                    "do not merge heterogeneous runs"
                )
    return contexts, hashes


def llm_e2e_identity(path: Path, data: dict[str, Any]) -> dict[str, Any] | None:
    evidence = data.get("themisdb_llm_e2e")
    if evidence is None:
        return None
    if not isinstance(evidence, dict):
        raise ValueError(f"{path}: themisdb_llm_e2e evidence must be an object")
    if evidence.get("release_evidence_ready") is not True:
        raise ValueError(
            f"{path}: LLM E2E input is not qualified release evidence"
        )
    source = evidence.get("source")
    server = evidence.get("server")
    request = evidence.get("request")
    summary = evidence.get("summary")
    if not all(isinstance(value, dict) for value in (
        source, server, request, summary, evidence.get("model_manifest"),
        evidence.get("hardware_manifest")
    )):
        raise ValueError(f"{path}: LLM E2E evidence is incomplete")
    identity = {
        "kind": evidence.get("kind"),
        "workload_id": evidence.get("workload_id"),
        "source_commit": source.get("commit"),
        "source_dirty": source.get("dirty"),
        "server_binary_sha256": server.get("binary_sha256"),
        "model_file_sha256": evidence.get("model_file_sha256"),
        "model_manifest": evidence.get("model_manifest"),
        "hardware_manifest": evidence.get("hardware_manifest"),
        "request": {
            key: request.get(key)
            for key in (
                "sha256",
                "prompt_sha256",
                "model",
                "max_tokens",
                "temperature",
                "top_p",
                "route",
                "measured_requests",
                "concurrency",
            )
        },
    }
    if (
        identity["source_dirty"] is not False
        or not identity["source_commit"]
        or not identity["server_binary_sha256"]
        or not identity["model_file_sha256"]
        or identity["request"]["measured_requests"] is None
    ):
        raise ValueError(f"{path}: LLM E2E identity fields are incomplete")
    return identity


def load_llm_e2e_identities(input_paths: list[Path]) -> dict[str, Any] | None:
    identities: list[dict[str, Any] | None] = []
    for path in input_paths:
        data = json.loads(path.read_text(encoding="utf-8"))
        identities.append(llm_e2e_identity(path, data))
    present = [identity for identity in identities if identity is not None]
    if not present:
        return None
    if len(present) != len(identities):
        raise ValueError("cannot mix LLM E2E evidence with non-LLM inputs")
    expected = present[0]
    for path, identity in zip(input_paths[1:], present[1:]):
        if identity != expected:
            raise ValueError(
                f"{path}: LLM E2E identity mismatch; do not merge "
                "heterogeneous model, request, hardware or runtime evidence"
            )
    return expected


def load_manifest(path: Path | None, profile: str) -> dict[str, Any] | None:
    if path is None:
        return None
    manifest = json.loads(path.read_text(encoding="utf-8"))
    if manifest.get("contract_version") != 1:
        raise ValueError("comparison manifest contract_version must be 1")
    if manifest.get("profile") != profile:
        raise ValueError("comparison manifest profile does not match --profile")
    required = ("workload", "hardware", "runtime", "execution")
    missing = [key for key in required if not isinstance(manifest.get(key), dict)]
    if missing:
        raise ValueError(
            "comparison manifest is missing object fields: " + ", ".join(missing)
        )
    minimum = manifest["execution"].get("min_repetitions")
    if not isinstance(minimum, int) or minimum < 3:
        raise ValueError(
            "comparison manifest execution.min_repetitions must be >= 3"
        )
    included = manifest.get("included_benchmarks")
    if not isinstance(included, list) or not included or not all(
        isinstance(pattern, str) and pattern for pattern in included
    ):
        raise ValueError(
            "comparison manifest included_benchmarks must be a non-empty "
            "list of exact names or patterns"
        )
    comparison_metrics = manifest.get("comparison_metrics")
    if (
        not isinstance(comparison_metrics, list)
        or not comparison_metrics
        or not all(metric in METRICS for metric in comparison_metrics)
    ):
        raise ValueError(
            "comparison manifest comparison_metrics must contain supported "
            f"metric names: {', '.join(METRICS)}"
        )
    return manifest


def canonical_manifest_hash(manifest: dict[str, Any] | None) -> str | None:
    if manifest is None:
        return None
    encoded = json.dumps(
        manifest, sort_keys=True, separators=(",", ":"), allow_nan=False
    ).encode("utf-8")
    return hashlib.sha256(encoded).hexdigest()


def select_included_benchmarks(
    benchmarks: dict[str, Any],
    manifest: dict[str, Any] | None,
) -> dict[str, Any]:
    if manifest is None:
        return benchmarks
    patterns = manifest["included_benchmarks"]
    selected = {
        name: value
        for name, value in benchmarks.items()
        if any(fnmatch.fnmatchcase(name, pattern) for pattern in patterns)
    }
    missing_patterns = [
        pattern
        for pattern in patterns
        if not any(fnmatch.fnmatchcase(name, pattern) for name in benchmarks)
    ]
    if missing_patterns:
        raise ValueError(
            "comparison manifest included patterns matched no benchmark: "
            + ", ".join(missing_patterns)
        )
    return selected


def deterministic_timestamp(
    input_paths: list[Path], requested: str | None
) -> str:
    if requested:
        return requested
    if source_date_epoch := os.environ.get("SOURCE_DATE_EPOCH"):
        try:
            return datetime.fromtimestamp(
                int(source_date_epoch), timezone.utc
            ).isoformat().replace("+00:00", "Z")
        except ValueError as error:
            raise ValueError(
                "SOURCE_DATE_EPOCH must be an integer timestamp"
            ) from error
    dates: list[str] = []
    for path in input_paths:
        value = json.loads(path.read_text(encoding="utf-8")).get(
            "context", {}
        ).get("date")
        if isinstance(value, str) and value:
            dates.append(value)
    return max(dates) if dates else "unknown"


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "inputs", nargs="+", type=Path,
        help="Google Benchmark JSON files containing repeated measurements")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument(
        "--report", type=Path,
        help="Markdown report path; defaults to --output with .md suffix")
    parser.add_argument("--version", required=True)
    parser.add_argument("--profile", required=True)
    parser.add_argument("--branch", default="develop")
    parser.add_argument(
        "--manifest",
        type=Path,
        help="Versioned comparison contract required for a Ready baseline")
    parser.add_argument(
        "--generated-at",
        help="Explicit ISO-8601 generation timestamp for reproducible output")
    return parser


def render_markdown_report(baseline: dict[str, Any]) -> str:
    statuses: dict[str, int] = {}
    unstable: list[tuple[float, str, str, float, float, str]] = []
    for name, value in baseline["benchmarks"].items():
        real_time = value.get("statistics", {}).get("real_time")
        if not real_time:
            continue
        status = real_time["release_status"]
        statuses[status] = statuses.get(status, 0) + 1
        if status in ("watch", "unstable"):
            unstable.append((
                real_time["cv_pct"], name, status,
                real_time["median"], real_time["p99"],
                value.get("time_unit", "")))

    blocking = 0
    required_metrics = (
        baseline.get("comparison_manifest", {}).get(
            "comparison_metrics", ["real_time"]
        )
        if baseline.get("comparison_manifest")
        else ["real_time"]
    )
    for value in baseline["benchmarks"].values():
        for metric in required_metrics:
            stats = value.get("statistics", {}).get(metric)
            if not stats or stats.get("release_status") != "stable":
                blocking += 1
    if baseline.get("comparison_contract_sha256") is None:
        overall = "Conditionally Ready"
    elif blocking:
        overall = "Not Ready"
    else:
        overall = "Ready"
    lines = [
        f'# ThemisDB Release Baseline {baseline["version"]}',
        "",
        f'- Commit: `{baseline["commit"]}`',
        f'- Branch: `{baseline["branch"]}`',
        f'- Profile: `{baseline["profile"]}`',
        f'- Comparison contract: '
        f'`{baseline.get("comparison_contract_sha256") or "missing"}`',
        f'- Source files: {baseline["source_file_count"]}',
        f'- Raw rows: {baseline["source_benchmark_rows"]}',
        f'- Benchmarks: {len(baseline["benchmarks"])}',
        f'- Release status: {overall}',
        "",
        "## Stability by real_time",
        "",
    ]
    for status in (
        "stable", "watch", "unstable",
        "insufficient_samples", "not_measurable"
    ):
        lines.append(f"- {status}: {statuses.get(status, 0)}")
    lines += [
        "",
        "## Critical gates",
        "",
        "| Benchmark | median | p99 | CV % | status |",
        "|---|---:|---:|---:|---|",
    ]
    for pattern in CRITICAL_PATTERNS:
        for name, value in baseline["benchmarks"].items():
            stats = value.get("statistics", {}).get("real_time")
            if pattern in name and stats:
                unit = value.get("time_unit", "")
                lines.append(
                    f'| {name} | {stats["median"]:.4f} {unit} | '
                    f'{stats["p99"]:.4f} {unit} | '
                    f'{stats["cv_pct"]:.2f} | '
                    f'{stats["release_status"]} |'
                )
    lines += ["", "## Watch/unstable cases", ""]
    for cv, name, status, median, p99, unit in sorted(
        unstable, reverse=True
    )[:30]:
        lines.append(
            f"- `{status}` {cv:.2f}% CV — `{name}`: "
            f"median {median:.4f} {unit}, p99 {p99:.4f} {unit}"
        )
    return "\n".join(lines) + "\n"


def main() -> int:
    args = build_parser().parse_args()
    manifest = load_manifest(args.manifest, args.profile)
    minimum_samples = (
        manifest["execution"]["min_repetitions"] if manifest else 3
    )
    contexts, source_hashes = load_inputs_metadata(args.inputs)
    input_identity = load_llm_e2e_identities(args.inputs)
    benchmarks, files, rows = aggregate_results(args.inputs, minimum_samples)
    benchmarks = select_included_benchmarks(benchmarks, manifest)
    if not benchmarks:
        raise SystemExit("no finite benchmark rows found")
    output = {
        "version": args.version,
        "branch": args.branch,
        "commit": git_value("rev-parse", "HEAD"),
        "profile": args.profile,
        "timestamp": deterministic_timestamp(args.inputs, args.generated_at),
        "comparison_contract_sha256": canonical_manifest_hash(manifest),
        "comparison_manifest": manifest,
        "input_identity": input_identity,
        "benchmark_context": contexts[0],
        "source_sha256": source_hashes,
        "hardware": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "processor": platform.processor(),
            "logical_cpu_count": os.cpu_count(),
        },
        "source_result_files": [str(path.resolve()) for path in args.inputs],
        "source_file_count": files,
        "source_benchmark_rows": rows,
        "benchmarks": benchmarks,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(
        json.dumps(output, indent=2, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    report_path = args.report or args.output.with_suffix(".md")
    report_path.write_text(
        render_markdown_report(output), encoding="utf-8")
    print(
        f"baseline={args.output} benchmarks={len(benchmarks)} "
        f"files={files} rows={rows} report={report_path}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
