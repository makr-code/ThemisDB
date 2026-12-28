---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Last Updated: "2026-12-28"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level1"
SOT domain: "benchmark-baselines"
---

# Release Benchmark Baselines

Release baselines are generated from repeated Google Benchmark JSON. A baseline
without a comparison manifest is diagnostic only and cannot be labeled `Ready`.

## Comparison Contract

A production manifest must use `contract_version: 1` and provide four objects:

- `workload`: dataset identity/hash, operation mix, data scale and cache policy.
- `hardware`: CPU/GPU/storage/RAM identities and driver/firmware versions.
- `runtime`: database or model runtime, build flags, quantization and model
  checksum where applicable.
- `execution`: minimum repetitions, warmup, threads, batch and timeout policy.

Example:

```json
{
  "contract_version": 1,
  "profile": "windows-release-read-fastpath",
  "workload": {
    "name": "transaction-read-only",
    "reads_per_transaction": 10,
    "population": 1000,
    "cache_policy": "warm"
  },
  "hardware": {
    "cpu": "Intel Core i7-10700F",
    "gpu": "NVIDIA RTX 3060",
    "ram": "64 GiB",
    "storage": "F: RAID"
  },
  "runtime": {
    "build": "Release",
    "database": "ThemisDB 2.4.0",
    "model": null
  },
  "execution": {
    "min_repetitions": 15,
    "min_time_seconds": 1,
    "threads": 4,
    "warmup": "Google Benchmark default"
  },
  "included_benchmarks": [
    "TransactionBenchmarkFixture/ReadOnlyTransaction/real_time/threads:1"
  ],
  "comparison_metrics": [
    "real_time"
  ]
}
```

## Generate a Baseline

```powershell
python benchmarks/release_baseline_builder.py raw/*.json `
  --manifest benchmarks/comparison_contract.json `
  --output release_baselines/baseline.json `
  --version 2.4.0 `
  --profile windows-release-read-fastpath
```

The generator records source SHA-256 hashes, verifies that all raw-result
Google Benchmark contexts agree, and derives the timestamp from the newest
input context unless `--generated-at` or `SOURCE_DATE_EPOCH` is supplied.

`Ready` requires:

1. A comparison manifest.
2. At least `execution.min_repetitions` samples per metric.
3. No `watch`, `unstable`, `insufficient_samples`, or `not_measurable` case.
4. Matching raw-result hardware/build contexts.
5. Every metric named in `comparison_metrics` is stable.

## Compare Systems

Only baselines with the same `comparison_contract_sha256` are comparable:

```powershell
python benchmarks/release_baseline_compare.py reference.json candidate.json `
  --output comparison.json
```

The comparator exits with code 2 unless at least one stable common benchmark
exists and no common benchmark is skipped. Workload, hardware, runtime and model
settings are never inferred from benchmark names; they must be expressed in the
manifest.

## Versioned Production Profiles

- `contracts/read-fastpath-v1.json`: transactional read contract.
- `contracts/real-llm-v1.json`: fixed-model, fixed-prompt Q4_0 generation.
- `contracts/themis-llm-http-e2e-v1.json`: model-backed ThemisDB
  `/api/v1/llm/inference` E2E with source, hardware, server-binary, model
  digest, client latency and server TTFT/TPOT telemetry.
- `contracts/transaction-core-v1.json`: read, write and uniform contention.
- `contracts/transaction-savepoints-v1.json`: stable nested/release savepoint
  latency cases.
- `contracts/transaction-savepoints-v1.json` intentionally excludes
  `SavepointRelease/10`; it remains diagnostic because it has real commit/storage
  variance above the stable comparison threshold.

Hardware storage is diagnostic-only until each configured path is a distinct
physical volume. Duplicate NVMe/SATA paths are reported as skipped, and shared
F: RAID results are not eligible for production comparison.

## External Technical Context

Public references and non-contract comparisons are collected in
[`EXTERNAL_BENCHMARK_COMPARISON_2026-12-19.md`](EXTERNAL_BENCHMARK_COMPARISON_2026-12-19.md).
That report distinguishes `direct`, `proxy`, and `diagnostic` evidence and must
not be used as a Release/GA claim or as a replacement for the JSON contracts.

For the consolidated release-evidence map, use
[`RELEASE_EVIDENCE_INDEX_2026-12-19.md`](RELEASE_EVIDENCE_INDEX_2026-12-19.md).

## Interpretation

- `stable`: eligible for same-contract comparison.
- `watch`: diagnostic only; not comparison-eligible.
- `unstable`: blocker for release and comparison.
- `not_measurable`: explicit blocker when included in the production profile.
- `insufficient_samples`: rerun with the manifest's minimum repetitions.

## WordPress Publication

The machine-readable upload contract and implementation assignment for a
WordPress consumer plugin are documented in
[`WORDPRESS_BENCHMARK_PLUGIN_BRIEF.md`](WORDPRESS_BENCHMARK_PLUGIN_BRIEF.md).
The package schema is
[`wordpress-package.schema.json`](wordpress-package.schema.json); an illustrative
manifest is provided as
[`wordpress-package.example.json`](wordpress-package.example.json).

Exact model backend not verifiable from final document text alone.
