#!/usr/bin/env python3
"""Compare release baselines produced under an identical benchmark contract."""

from __future__ import annotations

import argparse
import json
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


def compare_baselines(
    reference: dict[str, Any],
    candidate: dict[str, Any],
) -> dict[str, Any]:
    reference_contract = reference.get("comparison_contract_sha256")
    candidate_contract = candidate.get("comparison_contract_sha256")
    if not reference_contract or not candidate_contract:
        raise ValueError(
            "both baselines require a comparison_contract_sha256; "
            "generate them with --manifest"
        )
    if reference_contract != candidate_contract:
        raise ValueError(
            "comparison contracts differ; hardware, workload, runtime, "
            "model or execution policy is not identical"
        )
    reference_identity = reference.get("input_identity")
    candidate_identity = candidate.get("input_identity")
    if reference_identity != candidate_identity:
        raise ValueError(
            "baseline input identities differ; model, hardware, request, "
            "source or server binary is not identical"
        )

    comparisons: list[dict[str, Any]] = []
    skipped: list[dict[str, str]] = []
    reference_benchmarks = reference.get("benchmarks", {})
    candidate_benchmarks = candidate.get("benchmarks", {})
    for name in sorted(reference_benchmarks.keys() & candidate_benchmarks.keys()):
        left = reference_benchmarks[name]
        right = candidate_benchmarks[name]
        if left.get("time_unit") != right.get("time_unit"):
            skipped.append({
                "benchmark": name,
                "reason": "time unit mismatch",
            })
            continue
        required_metrics = reference.get("comparison_manifest", {}).get(
            "comparison_metrics", ["real_time"]
        )
        left_stats = left.get("statistics", {}).get("real_time")
        right_stats = right.get("statistics", {}).get("real_time")
        missing_or_unstable = [
            metric
            for metric in required_metrics
            if (
                left.get("statistics", {}).get(metric, {}).get(
                    "release_status"
                ) != "stable"
                or right.get("statistics", {}).get(metric, {}).get(
                    "release_status"
                ) != "stable"
            )
        ]
        if missing_or_unstable or not left_stats or not right_stats:
            skipped.append({
                "benchmark": name,
                "reason": (
                    "required comparison metrics missing or not stable: "
                    + ", ".join(missing_or_unstable)
                    if missing_or_unstable
                    else "real_time statistics missing"
                ),
            })
            continue
        if (
            left_stats.get("release_status") != "stable"
            or right_stats.get("release_status") != "stable"
        ):
            skipped.append({
                "benchmark": name,
                "reason": "one or both baselines are not stable",
            })
            continue

        metrics: dict[str, Any] = {}
        comparable = False
        for metric in required_metrics:
            left_value = left.get(metric)
            right_value = right.get(metric)
            if not isinstance(left_value, (int, float)) or not isinstance(
                right_value, (int, float)
            ):
                continue
            comparable = True
            metrics[metric] = {
                "reference": float(left_value),
                "candidate": float(right_value),
                "candidate_to_reference_ratio": (
                    float(right_value) / float(left_value)
                    if left_value
                    else None
                ),
            }
        if comparable:
            comparisons.append({
                "benchmark": name,
                "time_unit": left.get("time_unit"),
                "metrics": metrics,
                "reference_real_time_p99": left_stats.get("p99"),
                "candidate_real_time_p99": right_stats.get("p99"),
            })

    missing_reference = sorted(candidate_benchmarks.keys() - reference_benchmarks.keys())
    missing_candidate = sorted(reference_benchmarks.keys() - candidate_benchmarks.keys())
    return {
        "reference_commit": reference.get("commit"),
        "candidate_commit": candidate.get("commit"),
        "comparison_contract_sha256": reference_contract,
        "comparable_benchmarks": comparisons,
        "skipped_benchmarks": skipped,
        "missing_from_reference": missing_reference,
        "missing_from_candidate": missing_candidate,
        "comparison_ready": (
            bool(comparisons)
            and not skipped
            and not missing_reference
            and not missing_candidate
        ),
    }


def render_markdown(comparison: dict[str, Any]) -> str:
    lines = [
        "# Benchmark Baseline Comparison",
        "",
        f'- Reference: `{comparison["reference_commit"]}`',
        f'- Candidate: `{comparison["candidate_commit"]}`',
        f'- Contract: `{comparison["comparison_contract_sha256"]}`',
        f'- Comparable benchmarks: {len(comparison["comparable_benchmarks"])}',
        f'- Skipped benchmarks: {len(comparison["skipped_benchmarks"])}',
        f'- Comparison ready: '
        f'{"yes" if comparison["comparison_ready"] else "no"}',
        "",
        "| Benchmark | Reference median | Candidate median | Ratio | P99 ref/candidate | Metrics |",
        "|---|---:|---:|---:|---:|---|",
    ]
    for row in comparison["comparable_benchmarks"]:
        real_time = row["metrics"]["real_time"]
        details = "; ".join(
            f'{metric}={values["reference"]:.6f}/'
            f'{values["candidate"]:.6f}'
            for metric, values in row["metrics"].items()
            if metric != "real_time"
        )
        lines.append(
            f'| {row["benchmark"]} | '
            f'{real_time["reference"]:.6f} | '
            f'{real_time["candidate"]:.6f} | '
            f'{real_time["candidate_to_reference_ratio"]:.4f} | '
            f'{row["reference_real_time_p99"]:.6f}/'
            f'{row["candidate_real_time_p99"]:.6f} | '
            f'{details} |'
        )
    if comparison["skipped_benchmarks"]:
        lines += ["", "## Skipped", ""]
        for skipped in comparison["skipped_benchmarks"]:
            lines.append(
                f'- `{skipped["benchmark"]}`: {skipped["reason"]}'
            )
    return "\n".join(lines) + "\n"


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser()
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--report", type=Path)
    return parser


def main() -> int:
    args = build_parser().parse_args()
    reference = json.loads(args.reference.read_text(encoding="utf-8"))
    candidate = json.loads(args.candidate.read_text(encoding="utf-8"))
    result = compare_baselines(reference, candidate)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(
        json.dumps(result, indent=2, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    (args.report or args.output.with_suffix(".md")).write_text(
        render_markdown(result), encoding="utf-8"
    )
    return 0 if result["comparison_ready"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
