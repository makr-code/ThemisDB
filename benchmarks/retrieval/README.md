---
Author: "ThemisDB Contributors"
Created: "2026-10-31"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "ThemisDB documentation orchestration assistant"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "CMakeLists.txt"
  - "bench_retrieval_dedicated_gates.cpp"
  - "bench_dual_read_validator.cpp"
  - "dual_read_fixture.json"
  - "run_dual_read_evidence.py"
  - "../../src/retrieval/README.md"
---

Exact model backend not verifiable from final document text alone.

# Retrieval benchmark directory

`bench_retrieval_dedicated_gates.cpp` builds the
`bench_retrieval_dedicated_gates` Google Benchmark executable when this
directory is included and the benchmark dependency is available. The file
contains synthetic key-to-shard hashing loops and a CPU/GPU-labeled pair of
in-process vector-summing stubs; the GPU-named function explicitly uses no
GPU. It does not call `themis_retrieval`, an index, a production router, or a
GPU backend.

The RT-BM labels and iteration throughput are not measured retrieval latency,
retrieval-engine throughput, GPU break-even results, or release performance
evidence. Do not use them as production baselines.

## Reproducible validator-overhead evidence

`bench_dual_read_validator.cpp` builds `bench_dual_read_validator`, links
`themis_retrieval`, and measures only the dual-read validation/evaluation layer
over a deterministic in-process adapter. It reports Recall@10, nDCG@10, MRR@10,
p50/p95/p99 operation latency, five repeated runs, and aggregate dispersion.
The fixed fixture and expected index/judgment identities are in
`dual_read_fixture.json`.

Run the benchmark and create a local evidence manifest:

```sh
python3 benchmarks/retrieval/run_dual_read_evidence.py \
  --binary build/benchmarks/retrieval/bench_dual_read_validator \
  --output /tmp/retrieval-evidence.json
```

The wrapper records the Git revision, source/fixture/raw-result hashes, host
fingerprint, Google Benchmark context, repeat count, and explicit
`production_slo: false`. It does not invent a release threshold. This evidence
class is `validator-overhead-synthetic-adapter`: no production index, server,
network, ANN, GPU, tenant authorization, or owner-approved SLO is measured.
