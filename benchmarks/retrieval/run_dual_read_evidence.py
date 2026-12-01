#!/usr/bin/env python3
"""Run and wrap the synthetic dual-read validator evidence benchmark."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
from datetime import datetime, timezone


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    binary = args.binary.resolve()
    output = args.output.resolve()
    if not binary.is_file():
        parser.error("--binary must be an existing file")

    fixture = Path(__file__).with_name("dual_read_fixture.json").resolve()
    raw_output = output.with_suffix(output.suffix + ".raw.json")
    output.parent.mkdir(parents=True, exist_ok=True)
    command = [
        str(binary),
        f"--benchmark_out={raw_output}",
        "--benchmark_out_format=json",
        "--benchmark_counters_tabular=true",
    ]
    subprocess.run(command, check=True)

    raw = json.loads(raw_output.read_text(encoding="utf-8"))
    revision = subprocess.run(
        ["git", "rev-parse", "HEAD"],
        cwd=Path(__file__).resolve().parents[2],
        check=True,
        capture_output=True,
        text=True,
    ).stdout.strip()
    cpu = platform.processor() or platform.machine()
    manifest = {
        "schema_version": 1,
        "evidence_class": "validator-overhead-synthetic-adapter",
        "production_slo": False,
        "generated_at": datetime.now(timezone.utc).isoformat(),
        "revision": revision,
        "source_sha256": sha256(Path(__file__).with_name(
            "bench_dual_read_validator.cpp").resolve()),
        "fixture_sha256": sha256(fixture),
        "raw_result_sha256": sha256(raw_output),
        "fixture": json.loads(fixture.read_text(encoding="utf-8"))[
            "fixture_version"
        ],
        "environment": {
            "system": platform.system(),
            "release": platform.release(),
            "machine": platform.machine(),
            "processor": cpu,
            "cpu_count": os.cpu_count(),
            "benchmark_context": raw.get("context", {}),
        },
        "repetitions": 5,
        "raw_result": str(raw_output),
        "quality_metrics": ["recall_at_10", "ndcg_at_10", "mrr_at_10"],
        "latency_metrics": ["p50_us", "p95_us", "p99_us", "real_time"],
        "thresholds": None,
        "limitations": [
            "Deterministic in-process adapter; no production index or network.",
            "No owner-ratified workload, hardware, quality, latency, or memory SLO.",
            "The benchmark must not be used as a release-performance baseline.",
        ],
    }
    output.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, subprocess.CalledProcessError, json.JSONDecodeError) as error:
        print(f"retrieval evidence run failed: {error}", file=sys.stderr)
        raise SystemExit(1) from error
