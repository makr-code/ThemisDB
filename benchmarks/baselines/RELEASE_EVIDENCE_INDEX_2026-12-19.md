---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Last Updated: "2026-12-19"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level2"
SOT domain: "benchmark-release-evidence-index"
---

# Benchmark Release Evidence Index — 2026-12-19

## Purpose

This index routes readers to the current, bounded benchmark evidence. It does
not replace the JSON contracts, raw artifacts, module roadmaps, root
`ROADMAP.md`, or human release sign-off.

## Production Comparison Profiles

| Profile | Contract | Status | Scope |
|---|---|---|---|
| Read Fastpath | `contracts/read-fastpath-v1.json` | Ready | 10 reads/transaction, 1 thread |
| Real LLM | `contracts/real-llm-v1.json` | Ready | TinyLlama 1.1B Q4_0, RTX 3060 Vulkan |
| Transaction Core | `contracts/transaction-core-v1.json` | Ready | read, write, uniform contention 1/8/32 threads |
| Transaction Savepoints | `contracts/transaction-savepoints-v1.json` | Ready | nested 2/5/10, release 5 |

Production status is valid only for the exact contract, source SHA, raw-input
hashes and benchmark set recorded in the generated baseline JSON.

## Current Evidence

### Read

- Median: 33,29 µs per 10-read transaction in the first stable profile.
- Current transaction-core rerun median: 40,99 µs after integration on the
  newer `develop` state.
- The profiles are distinct artifacts and must not be merged without a direct
  same-contract rerun.

### Real LLM

- Model: TinyLlama 1.1B GGUF Q4_0.
- Generation median: 176,96 ms.
- Decode throughput median: 237,53 tokens/s.
- Real-time CV: 4,86 %.
- Model and prompt SHA-256 values are mandatory comparison fields.
- Bandwidth ceiling check: 360 GB/s / 637,699,456-byte GGUF ≈ 564.5 tokens/s;
  measured 237.53 tokens/s is approximately 42.1 % of this first-order upper
  bound. Prefill is about 3.0 % of E2E time.

### Contention Interpretation

Uniform-contention scaling is not linear. Relative to 1-thread throughput,
8-thread throughput is 11.6 % and 32-thread throughput 2.94 %. Relative to a
pure linear 8×/32× reference, the values are 1.46 % and 0.09 %. This indicates
strong conflict amplification in the deliberately uniform 64-key write set;
the separate median-service-time concurrency efficiencies are 11.1 % and
2.0 %. Little's Law is used only as a consistency check because retries and
service time change under contention; it is not an independent linear
throughput target.

### Transaction Core

- Uniform contention: 1 thread 8,32k tx/s; 8 threads 969 tx/s; 32 threads
  245 tx/s.
- Write-only median: 0,411 ms; 2.431 tx/s for ten staged Puts.
- All five cases in the contract are stable.

### Transaction Savepoints

- Nested depth 2: 115,78 µs, CV 4,63 %.
- Nested depth 5: 212,36 µs, CV 7,30 %.
- Nested depth 10: 285,36 µs, CV 8,99 %.
- Release 5: 273,95 µs, CV 9,77 %.
- Release 10 is intentionally diagnostic and excluded from the production
  contract because measured variation exceeded the stable threshold.

### LoRA Timing

- Kaiming initialization median: 3,29 µs, CV 6,40 %.
- Zero initialization median: 0,92 µs, CV 4,35 %.
- Attention construction 4096: 0,844 µs, CV 5,14 %.
- LoRA backward 256: 1,91 µs, CV 6,50 %.
- Initialization, construction and backward cases use explicit Real-Time
  sampling and longer steady-state iteration counts.

## Diagnostic-Only Evidence

- Hardware CPU, RAM, GPU and host-device transfer measurements are useful for
  profile characterization but do not by themselves establish an external
  comparison.
- Storage sequential I/O is diagnostic-only until each configured path is a
  distinct physical volume. Duplicate F: RAID paths are skipped.
- Graph GRG02/04/06 remain `watch`: sub-microsecond or short allocator-heavy
  paths retain scheduler variance above the production threshold.
- The broad 155-case mixed baseline remains `Conditionally Ready`; its
  `watch`, `unstable`, skipped and not-measurable cases must not be promoted
  through aggregation.

## External Research

See
[`EXTERNAL_BENCHMARK_COMPARISON_2026-12-19.md`](EXTERNAL_BENCHMARK_COMPARISON_2026-12-19.md)
for:

- RocksDB random-read proxy values;
- PostgreSQL/pgbench OLTP proxy values;
- TinyLlama/Ollama RTX 3060 proxy values;
- llama.cpp Vulkan RTX 3060 proxy values;
- pgvector retrieval values;
- MAP-Bench v1 as a blocked candidate contract, not measured evidence;
- direct/proxy/diagnostic classification.

External numbers are not winners or proof until a candidate produces the same
contract hash and passes the mismatch-rejecting comparator.

## WordPress Publication

The machine-readable consumer flow is defined in:

- [`WORDPRESS_BENCHMARK_PLUGIN_BRIEF.md`](WORDPRESS_BENCHMARK_PLUGIN_BRIEF.md)
- [`wordpress-package.schema.json`](wordpress-package.schema.json)
- [`wordpress-package.example.json`](wordpress-package.example.json)

Publication must remain draft-first, checksum-verified, capability-gated and
human-reviewed.

## Scientific Research Gate

The external-comparison report now classifies historical targets and narrative
speedups separately from same-SHA benchmark evidence. Before a public
scientific comparison:

- add confidence intervals and IQR/P25/P75;
- pin host CPU/RAM/storage/OS/driver/WAL settings;
- record warmup and independent process invocations;
- separate TTFT/prefill from decode/TPOT;
- add CDC-off/on and OCC-versus-locking ablations;
- require identical external candidate contracts.

## Reproduce and Compare

```powershell
python benchmarks/release_baseline_builder.py raw/*.json `
  --manifest benchmarks/baselines/contracts/<contract>.json `
  --output release_baselines/baseline.json

python benchmarks/release_baseline_compare.py `
  reference.json candidate.json `
  --output comparison.json
```

Required checks:

1. Identical `comparison_contract_sha256`.
2. Identical included benchmark set.
3. Stable required comparison metrics.
4. Matching Google Benchmark build/hardware context.
5. SHA-256-covered raw inputs.

## Release / Governance Boundary

- Contract `Ready` means comparable benchmark evidence for the bounded profile.
- It does not mean module GA, release GA, security approval, operational
  readiness or branch promotion.
- Root release posture remains governed by `ROADMAP.md` and
  `RELEASE_STRATEGY.md`.

Exact model backend not verifiable from final document text alone.
