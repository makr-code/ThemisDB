#!/usr/bin/env python3
"""Fail-closed validator for the performance module benchmark evidence."""

from __future__ import annotations

import argparse
import json
import math
import sys
from pathlib import Path
from typing import Any


def load_object(path: Path) -> dict[str, Any]:
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError(f"{path}: expected a JSON object")
    return data


def require_manifest_fields(manifest: dict[str, Any]) -> list[dict[str, Any]]:
    if manifest.get("schema_version") != 1:
        raise ValueError("baseline schema_version must be 1")
    required = (
        "status",
        "revision",
        "generated_at",
        "host",
        "build",
        "workload",
        "command",
        "run_count",
        "metrics",
    )
    missing = [field for field in required if field not in manifest]
    if missing:
        raise ValueError(f"baseline missing fields: {', '.join(missing)}")
    for field in ("revision", "generated_at", "command"):
        if not isinstance(manifest[field], str) or not manifest[field]:
            raise ValueError(f"baseline {field} must be a non-empty string")
    for field in ("host", "build", "workload"):
        if not isinstance(manifest[field], dict) or not manifest[field]:
            raise ValueError(f"baseline {field} must be a non-empty object")
    if (
        isinstance(manifest["run_count"], bool)
        or not isinstance(manifest["run_count"], int)
        or manifest["run_count"] < 5
    ):
        raise ValueError("baseline run_count must be an integer >= 5")
    metrics = manifest["metrics"]
    if not isinstance(metrics, list) or not metrics:
        raise ValueError("baseline metrics must be a non-empty array")
    return metrics


def benchmark_by_name(results: dict[str, Any]) -> dict[str, dict[str, Any]]:
    rows = results.get("benchmarks")
    if not isinstance(rows, list):
        raise ValueError("results benchmarks must be an array")
    by_name: dict[str, dict[str, Any]] = {}
    for row in rows:
        if not isinstance(row, dict) or not isinstance(row.get("name"), str):
            raise ValueError("results contain an invalid benchmark row")
        if "error_occurred" in row:
            raise ValueError(f"{row['name']}: benchmark reports an error")
        by_name[row["name"]] = row
    return by_name


def select_row(
    by_name: dict[str, dict[str, Any]], benchmark: str
) -> dict[str, Any]:
    if benchmark in by_name:
        return by_name[benchmark]
    candidates = [
        row
        for name, row in by_name.items()
        if (
            name == f"{benchmark}_mean"
            or (
                name.startswith(f"{benchmark}/")
                and name.endswith("_mean")
                and "/repeats:" in name
            )
        )
    ]
    if len(candidates) == 1:
        return candidates[0]
    raise ValueError(f"missing benchmark metric: {benchmark}")


def finite_number(value: Any, label: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{label} is not numeric")
    number = float(value)
    if not math.isfinite(number):
        raise ValueError(f"{label} is not finite")
    return number


def validate(
    manifest: dict[str, Any],
    results: dict[str, Any],
    expected_revision: str | None,
) -> list[str]:
    if manifest.get("schema_version") != 1:
        raise ValueError("baseline schema_version must be 1")
    status = manifest.get("status")
    if status != "measured":
        raise ValueError(
            f"baseline status is {status!r}; release gate is UNMEASURED"
        )
    metrics = require_manifest_fields(manifest)
    if expected_revision and manifest["revision"] != expected_revision:
        raise ValueError(
            f"baseline revision {manifest['revision']!r} does not match "
            f"{expected_revision!r}"
        )

    by_name = benchmark_by_name(results)
    verdicts: list[str] = []
    for metric in metrics:
        if not isinstance(metric, dict):
            raise ValueError("metric entry must be an object")
        benchmark = metric.get("benchmark")
        kind = metric.get("kind")
        if not isinstance(benchmark, str) or not benchmark:
            raise ValueError("metric benchmark must be a non-empty string")
        row = select_row(by_name, benchmark)

        if kind == "counter_max":
            counter = metric.get("field")
            maximum = finite_number(metric.get("maximum"), f"{benchmark}.maximum")
            value = finite_number(row.get(counter), f"{benchmark}.{counter}")
            if value < 0.0 or maximum < 0.0:
                raise ValueError(f"{benchmark}.{counter} must be non-negative")
            if value > maximum:
                raise ValueError(
                    f"{benchmark}.{counter}={value} exceeds maximum {maximum}"
                )
            verdicts.append(f"PASS {benchmark}.{counter}={value} <= {maximum}")
            continue

        if kind == "cpu_time":
            baseline = finite_number(metric.get("cpu_time"), f"{benchmark}.cpu_time")
            tolerance = finite_number(
                metric.get("max_regression_percent"),
                f"{benchmark}.max_regression_percent",
            )
            value = finite_number(row.get("cpu_time"), f"{benchmark}.cpu_time")
            if value < 0.0 or baseline <= 0.0 or tolerance < 0.0:
                raise ValueError(
                    f"{benchmark}: cpu time and baseline must be non-negative/positive"
                )
            limit = baseline * (1.0 + tolerance / 100.0)
            if row.get("time_unit") != "ns":
                raise ValueError(f"{benchmark}: cpu_time must be reported in ns")
            if value > limit:
                raise ValueError(
                    f"{benchmark} cpu_time={value}ns exceeds regression limit {limit}ns"
                )
            verdicts.append(f"PASS {benchmark} cpu_time={value}ns <= {limit}ns")
            continue

        raise ValueError(f"{benchmark}: unsupported metric kind {kind!r}")
    return verdicts


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--baseline", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--expected-revision")
    args = parser.parse_args()

    try:
        manifest = load_object(args.baseline)
        if manifest.get("status") != "measured":
            validate(manifest, {}, args.expected_revision)
        verdicts = validate(
            manifest,
            load_object(args.results),
            args.expected_revision,
        )
    except (OSError, json.JSONDecodeError, ValueError) as exc:
        print(f"PERFORMANCE GATE: FAIL: {exc}", file=sys.stderr)
        return 1

    for verdict in verdicts:
        print(verdict)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
