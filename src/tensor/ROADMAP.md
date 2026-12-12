---
Author: "ThemisDB Contributors"
Created: "2026-08-07"
Last Updated: "2026-12-12"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Tensor Module Roadmap

<!-- Status: [ ] open  [~] in progress  [x] done  [I] issue  [P] PR  [?] blocked  [!] unclear -->
<!-- Status: current | validated: 2026-11-07 -->
<!-- Current target, focused-test, and benchmark source lists are defined by the module CMake files; registration is not execution evidence. -->
<!-- Links: README.md · ARCHITECTURE.md · FUTURE_ENHANCEMENTS.md · FUTURE_TENSOR_ROPE.md · THEMIS_BRAIN_MEMORY_COMPARATIVE_PAPER.md -->

## Current Status

Implemented runtime surfaces include tensor index management, bridges, adapter persistence, and fingerprint similarity. Benchmark targets are registered, but current source-specific performance evidence is not established by the historical baseline reports; advanced structural and experimental surfaces continue hardening.

**Dream-Mode validation contract (2026-11-23):** the in-process report
aggregator now emits the five normalized gate statuses, records ethics/security
veto reasons, and blocks candidate transitions when required evidence is not
passing. It consumes caller-produced evaluation/ethics/security evidence and
stores reports only for the lifetime of the orchestrator; the individual
BRAIN-DREAM evidence gates and benchmark closure remain open.

**Dream-Mode manifest finalization (#6850):** finalization validates the complete
manifest against `DREAM_MODE_MANIFEST_SCHEMA.json`, requires an explicit decision,
nonblank rationale and approval reference, and audits rejected packets. Run and
gate evidence must match the orchestrator's stored state; promotion candidates
require fresh passing validation. This does not implement approver authentication,
durable evidence archival, production activation, or promotion transfer.

### TT index shape validation (2026-11-22)

`FlatTensorIndex` rejects malformed TT ranks and shapes on add/search, and
`.ttidx` loading rejects mode/core count and dimension mismatches, including
mixed mode shapes across entries. Failed loads preserve the current index
contents. Persisted files with inconsistent metadata must be rebuilt from
source vectors; focused regression sources are present but not runtime-validated.

## In Progress

- [~] **P1: Bound tenant-wide adapter snapshot reads** (Target: Q1 2027).
  `AdapterRepository::loadAdaptersSnapshot()` reads a consistent tenant
  prefix. `visitPrefixSnapshot()` now streams one key/value pair at a time
  from the same atomic backend snapshot, enforces record, aggregate-byte,
  per-record-byte, elapsed-time and cancellation limits, and fails closed
  rather than falling back to separate reads. `forEachAdapterSnapshot()`
  validates and decodes one descriptor at a time; the host publisher streams
  those records into its graph without retaining a second full decoded
  descriptor vector; the graph keeps exact trains in one owner map rather than
  duplicating each train in metadata entries. Host limits are configurable through
  `snapshot_max_records`, `snapshot_max_bytes`,
  `snapshot_max_record_bytes`, `snapshot_max_elapsed_ms`,
  `snapshot_max_decoded_bytes` and `snapshot_max_decoded_record_bytes`.
  Serialized defaults are 10,000 records, 256 MiB total, 32 MiB per record
  and 30 seconds; decoded defaults are 512 MiB aggregate and 64 MiB per record.
  The collecting `loadAdaptersSnapshot()` convenience remains bounded by
  those default limits but retains the decoded result. Acceptance: tests cover
  exact serialized and decoded boundaries, one-over-limit failure, elapsed
  time, cancellation, a corrupt record, tenant isolation and concurrent atomic
  multi-record replacement. The new storage-boundary, decoded-byte,
  cancellation and corrupt-record tests are source-only and have not been built
  or run, and no measured peak-memory result is established.
  `AdapterSnapshotLimits` applies aggregate
  and per-record logical TTTrain-byte budgets before vector allocations; these
  account for object storage and active elements but not allocator overhead,
  spare capacity, or derived graph state. Defaults are 512 MiB aggregate and
  64 MiB per record. Peak-RSS verification remains open.
  `tests/tensor/test_adapter_repository_snapshot.cpp` checks tenant isolation,
  reopen and that concurrent replacements do not yield a mixed snapshot; it
  is discovered by `tests/tensor/CMakeLists.txt`. The distributed-tensor
  roadmap records its isolated Windows CTest 1/1 pass; the test does not
  exercise the host publisher path. A multi-core source regression also checks
  that `TensorFingerprintGraph::entry()` returns the full `exact_train` after
  single-owner graph storage; it has not been built or run. `setFingerprintGraph()`
  now hydrates its staged graph from one bounded atomic snapshot, without
  retaining a separate full `PersistedAdapter` vector; the new regression
  verifies snapshot visitation and absence of list/get reads, but is source-only.
- [~] Consolidate tensor CMake ownership across monolithic and modular builds
  (Target: v2.5.0). `themis_tensor` is now registered before tests/benchmarks
  and independently of the enterprise-plugin switch. With
  `THEMIS_TENSOR_DEDUP_OWNER_SOURCES=ON` (default), sources already compiled
  into static owners and eligible shared owners (`WINDOWS_EXPORT_ALL_SYMBOLS`
  on Windows; non-hidden C++ visibility elsewhere) are excluded from
  `themis_tensor`, which links each owner privately instead. The storage/core
  owners do not link back to `themis_tensor`, so the dependency graph stays
  acyclic. Test-specific direct source additions use the same export check.
  Non-exporting shared owners still retain duplicates. CMake Tools built
  `themis_tensor` successfully in `build-msvc-windows-bench`; four focused
  Tensor test targets and `test_tensor_recompress` also built successfully.
  CTest execution is pending
  because CMake Tools returned a build-process failure for every test invocation.
- [x] hardening tensor index/bridge behavior under concurrent workload pressure (Target: Q3 2026) [COMPLETED 2026-08-07]
- [x] improving diagnostics consistency across tensor index, bridge, and graph operations (Target: Q3 2026) [COMPLETED 2026-08-07]
- [~] define and validate source-specific release guardrails for tensor fingerprint and dedup paths (Target: Q1 2027 — registered targets exist; representative evidence remains required)
- [x] federated and cross-shard tensor summaries (Completed 2026-07-06, Issue #5427)
- [x] phase-5+ tensor integration closure: durable fingerprint persistence, distributed training coordinator, CUDA compression/routing path, and workflow SLO observability (Completed 2026-07-22)
- [~] startup-scoped HTTP write/search for configured tensor indexes (Target: Q4 2026). `main_server.cpp` attaches the host-owned manager; authenticated routes derive tenant scope and require collection policy. Configured dimensions are retained across empty snapshot restores, and Flat statistics use the logical vector dimension. Source regressions cover Flat and HNSW restores, HTTP write/search and tenant isolation. Isolated Flat/HNSW smoke and public-factory ABI probes passed; HNSW-enabled tests, focused GTests and HTTP E2E execution remain pending. Dynamic create/list/drop routes are not part of this surface.

## Planned Features

### Native Hybrid Tensor Layers (Proposal; Target: Q2 2027)

- [ ] Qualify representation/storage, adapter/package/shard summaries and
  actual ggml/llama.cpp consumption as distinct capabilities
  (Target: Q2 2027 proposal).
- [ ] Bind artifact versions/shapes/dtype/rank/scaling, approximation error and
  lifetimes across AdaLoRA TT conversion and Multi-LoRA serving; test real
  scaled-update/output round-trips (Target: Q2 2027 proposal).
- [ ] Measure summary-first/exact-on-demand retrieval and native-vs-tensor
  ablations under shared context/resource budgets; preserve tenant policy,
  provenance and explicit transport/storage limits (Target: Q2 2027 proposal).

Apply the existing six implementation phases to these new gates; historical
completion notes do not prove direct tensor/KV injection, zero-copy execution,
distributed transport or end-to-end quality. See
[the layer plan](FUTURE_ENHANCEMENTS.md) and
[architecture](ARCHITECTURE.md).

### Research-driven v2.5.0 → v3.0.0 plan

This is a **proposed module plan**, not a release commitment; version allocation,
capacity, hardware and thresholds require maintainer approval. Its numbered waves
are tensor-local and do not replace the project Wave A–D or release gates in
the [root roadmap](../../ROADMAP.md) and
[release strategy](../../RELEASE_STRATEGY.md).

**Current maturity: HARDENING, not performance or release sign-off.** The
`themis_tensor` library contains indexing, TT ingestion, fingerprint and adapter
operations ([build](./CMakeLists.txt), [public contracts](../../include/tensor/README.md)).
`routeFor()` uses dimension-derived estimates while `createIndex()` creates a
flat TT index without consuming that route
([source](./tensor_index_manager.cpp)); fingerprint lookup scans entries
([source](./tensor_fingerprint_graph.cpp)). The default core bridge can be
in-memory rather than durable ([module README](./README.md)). CUDA dispatch can
fall back to CPU ([source](./tensor_compression_routing_accelerator.cpp)).
These behaviors constrain the promises made to users and operators.

Focused, concurrency and stress test sources are registered by
[tests/tensor/CMakeLists.txt](../../tests/tensor/CMakeLists.txt); no execution
result is established here. [Tensor benchmarks](../../benchmarks/tensor/CMakeLists.txt)
are conditional on `THEMIS_BUILD_BENCHMARKS`. The dedicated gate benchmark uses
in-process stubs, and the release-gate matmul uses a local helper; neither is
proof of production tensor performance
([dedicated](../../benchmarks/tensor/bench_tensor_dedicated_gates.cpp),
[release](../../benchmarks/tensor/bench_tensor_release_gates.cpp)). The
[integration baseline](../../benchmarks/tensor/bench_tensor_integration_baseline.cpp)
does call module classes and uses synthetic fixtures; case validity must still
be checked before interpreting results.

**Research-to-gap mapping.**

| Evidence | Implication for this module | Planned response |
|---|---|---|
| Oseledets, [Tensor-Train Decomposition](https://doi.org/10.1137/090752286) (2011): low-rank TT approximation and rounding | Rank, storage and reconstruction error trade off; dimension alone does not prove compressibility. `compress()` validates shape/rank/finite inputs, reports measured error and rejects non-finite/over-budget results; `compressTTTrain()` rejects unsupported TT rounding instead of reporting a fixed 2× ratio ([source](./compression_strategy.cpp)). | Wave 1 measures actual error/bytes; Wave 2 makes results truthful and evaluates routing. |
| Williams et al., [Roofline](https://doi.org/10.1145/1498765.1498785) (2009); Yang et al., [hierarchical Roofline](https://arxiv.org/abs/2009.05257) (2020) | Arithmetic intensity and measured bandwidth help distinguish memory and compute limits; neither predicts end-to-end latency. | Waves 1/3 measure actual operations, memory traffic and latency before optimization. |
| Micikevicius et al., [Mixed Precision Training](https://arxiv.org/abs/1710.03740) (2018); [PyTorch numerical accuracy](https://pytorch.org/docs/stable/notes/numerical_accuracy.html) | Reduced precision can change results and reduction order is not generally bitwise portable. Training evidence does not establish TT-retrieval quality. | Waves 2/4 compare reconstruction and retrieval against higher-precision references, including non-finite inputs. |
| [PyTorch benchmark guidance](https://github.com/pytorch/pytorch/blob/main/torch/utils/benchmark/README.md) and [reproducibility](https://pytorch.org/docs/stable/notes/randomness.html) | Warmup, synchronization, repeated runs and recorded environment matter; a seed alone does not guarantee cross-platform identity. | Wave 1 establishes a repeatable manifest and distributions, not a single headline result. |
| [Safetensors format](https://github.com/huggingface/safetensors#format); [PyTorch serialization security](https://pytorch.org/docs/stable/notes/serialization.html#weights-only-security) | Non-executable formats still need size and content checks; these sources do not establish that ThemisDB uses either format. | Wave 2 validates existing artifact readers, quotas and integrity; no format adoption is presumed. |

**Priorities:** v2.5.0: P0 evidence and safety (W1–W2), then P1 measured
performance/operability (W3). v3.0.0: P1 validated scalable retrieval and
interoperability (W4), then P1 deployment and governance closure (W5). Existing
TN-ROPE and BRAIN tracks remain separate hypotheses: only promote after their
own gates, not merely because a wave mentions them.

**Evidence protocol for all waves:** record commit, target and actual implementation,
compiler/build flags, CPU/GPU/driver, thread count, dataset/shape/rank/dtype,
seed, tenant distribution, cache state, warmup and timing scope. Use at least
20 independent runs per performance condition, reporting median and 95% confidence
interval of run-level effects; collect at least 10,000 individual operations per
condition for p95/p99, not percentiles of benchmark averages. Synchronize GPU
timings and report transfer-inclusive and kernel-only results separately. Archive
raw samples, commands, correctness checks and manifests. Compare paired runs on
the same hardware; baseline and proposed limits below are not measured results.

#### W1 — v2.5.0: trustworthy baseline (P0; 3–4 engineer-weeks)

- [~] **Goal/tasks:** build an inventory mapping each existing benchmark and
  focused test to its real implementation; add valid, bounded fixtures for TT
  ingest, exact and fingerprint top-10 search, adapter overwrite, and routing.
  Include 1k/10k/50k candidates, 1/10 tenants, warm/cold cache and rank/shape
  variation; compare exact search with a dense reference.
- **Dependencies:** storage/benchmark owners and representative CPU hardware;
  GPU hardware only for separately labeled GPU measurements.
- **Risk/trade-off:** synthetic data or stub paths can make a fast but irrelevant
  baseline; 50k exact scans may exceed test-resource budgets.
- **Validation/exit:** build `themis_tensor` and relevant focused targets, run
  tensor CTest cases and production-path benchmarks; archive manifests and raw
  distributions per protocol. 100% of reported cases identify the actual symbol
  and success/result count, and no stub-only case is a release-performance gate.
  Establish measured baseline B before approving numerical performance targets.

**Benchmark-to-source inventory:** The cases below are the implementations
currently present in
[`bench_tensor_integration_baseline.cpp`](../../benchmarks/tensor/bench_tensor_integration_baseline.cpp).
The test paths identify existing source-level coverage only; they are not
evidence that tests or benchmarks have been executed.

| Benchmark cases | Production implementation | Focused test source |
|---|---|---|
| `BM_TensorIngestionBridge_DecomposeRankOne1024` | `TensorIngestionBridge::decompose()` | [`test_tensor_ingestion_bridge.cpp`](../../tests/tensor/test_tensor_ingestion_bridge.cpp), TIB-09/11 |
| `MidLayerPlanning_*`, `MidLayerSummarization_SingleScope` | `TensorMidLayer::plan()`, `TensorMidLayer::summarize()` | [`test_tensor_mid_layer_integration.cpp`](../../tests/tensor/test_tensor_mid_layer_integration.cpp), [`test_tensor_mid_layer_abstractions.cpp`](../../tests/tensor/test_tensor_mid_layer_abstractions.cpp) |
| `FingerprintGraphFindSimilar_*`, `ExactTop10` | `TensorFingerprintGraph::findSimilar()` | [`test_tensor_phase3.cpp`](../../tests/tensor/test_tensor_phase3.cpp), TFG-03/07/10 |
| `FingerprintGraphFindSimilarByFingerprint_Top10`, `FingerprintTop10` | `TensorFingerprintGraph::findSimilarByFingerprint()` | [`test_tensor_phase3.cpp`](../../tests/tensor/test_tensor_phase3.cpp), TFG-06/09 |
| `FingerprintGraphAddAdapter` | `TensorFingerprintGraph::addAdapter()` | [`test_tensor_phase3.cpp`](../../tests/tensor/test_tensor_phase3.cpp), TFG-01 |
| `AdapterRepositoryStore`, `AdapterRepositoryFindSimilar` | `AdapterRepository::store()`, `AdapterRepository::findSimilarAdapters()` | [`test_tensor_phase3.cpp`](../../tests/tensor/test_tensor_phase3.cpp), AR-04/08/11/17/18 |
| `FederatedShardSummarization_*` | `TensorMidLayer::summarizeFederatedShards()` and its local `summarize()` calls | [`test_federated_tensor_summaries.cpp`](../../tests/tensor/test_federated_tensor_summaries.cpp), [`test_tensor_mid_layer_integration.cpp`](../../tests/tensor/test_tensor_mid_layer_integration.cpp) |
| `BM_CompressionStrategy_TTSVDDecomposition` | `TTDecompositionStrategy::compress()` | [`test_tensor_mid_layer_abstractions.cpp`](../../tests/tensor/test_tensor_mid_layer_abstractions.cpp), TT decomposition cases |
| `BM_RoutingStrategy_QualityBased`, `BM_RoutingStrategy_ShardAware` | `QualityBasedRouting::route()`, `ShardAwareRouting::route()` | [`test_tensor_mid_layer_abstractions.cpp`](../../tests/tensor/test_tensor_mid_layer_abstractions.cpp), `RoutingStrategyTest` |
| `BM_RedundancyDetection_SimilarityBased` | `SimilarityBasedDetector::detect()` (`SimilarityBasedRedundancyDetector` is its alias) | [`test_tensor_mid_layer_abstractions.cpp`](../../tests/tensor/test_tensor_mid_layer_abstractions.cpp), `RedundancyDetectionTest.SimilarityBased` |

Mid-layer planning/summarization, TT-SVD and redundancy cases now validate
their fixture outputs and stable result counts before timing. The redundancy
fixture bounds scores to `[0, 1]` and contains one close pair (50 inputs, one
redundant candidate, 49 unique candidates). Dense-match cases have separate
candidate-count regressions and are not represented by this benchmark fixture.

The federated benchmark measures in-process shard-scope summaries and result
merging only. `TensorMidLayer::summarizeFederatedShards()` does not provide
remote transport or remote-result verification, so these cases are not evidence
of distributed network performance.

#### W2 — v2.5.0: correctness and safety contracts (P0; 5–7 engineer-weeks)

- [~] **Goal/tasks:** fix `CompressionFactory` ownership/registration lifetime,
  replace or explicitly reject unsupported `compressTTTrain()` behavior, and
  report actual compression/error statistics without hiding tolerance violations.
  Keep `RedundancyMetrics` candidate-based across similarity, embedding,
  metadata and composite strategies; ensure unique-candidate counts remain
  bounded for dense matches. Reject null composite strategies and non-finite
  or out-of-range strategy weights at registration.
  Validate dimensions, multiplication overflow, rank, dtype, non-finite values and
  resource limits at artifact/ingestion boundaries. Define explicit durability,
  routing, CPU fallback, and failure diagnostics without changing the existing
  minor-version public contract; align docs and operator runbooks. Define
  collision-resistant encodings for tenant/collection/field and
  tenant/domain/base-model keys; make tenant deletion remove all persisted
  index state; specify snapshot atomicity and crash durability; and synchronize
  index lifetime across `flushAll()` and drop. Specify whether `AdapterMetadata`
  is persisted or rejected, and make graph registration/rebuild failures
  observable after backend writes. Make corrupt snapshot-load and file-delete
  failures distinguishable from success. Define whether
  `summarizeFederatedShards()` is in-process scope aggregation or uses a typed
  remote provider, and do not count a scope as participating without verified
  results. Bind RAG tenant/scope to an authorized request or enforce a
  tenant-isolated pipeline instance at the host boundary.
- **Dependencies:** W1; storage/security owners for artifact formats, quotas and
  persistence; public API review for any contract change.
- **Risk/trade-off:** correcting misleading metrics can expose existing caller
  assumptions; stricter validation can reject previously accepted artifacts.
- **Validation/exit:** focused unit/property tests and round-trip/corrupt/truncated,
  overflow, NaN/Inf, cross-tenant, concurrent register/create and restart/fault
  tests; additionally exercise cross-tenant path/key collisions, tenant drop
  followed by file-backed restart, concurrent flush/drop, backend-success plus
  graph-update failure, graph attachment after existing writes, and metadata
  rejection with no backend mutation when metadata is unsupported, or metadata
  round-trip when persistence is implemented; verify corrupt-file load and
  failed file-delete outcomes are not reported as successful empty-index
  creation or deletion. Verify the
  federated summary transport semantics and reject
  unauthorized RAG tenant/scope context. Run ASan/UBSan and TSan where
  supported. 100% of the enumerated
  invalid cases fail explicitly without partial publication; factory lifecycle
  has zero sanitizer findings. Dense-reference relative Frobenius error and
  actual bytes must match reported values within documented floating-point
  tolerance, including zero norm.

Tensor-boundary progress (2026-11-30): index identities and v2 snapshot paths
are collision-resistant; failed restore/delete is explicit; tenant drops remove
versioned files; checked scans and a single atomic WriteBatch remove matching
tenant database keys; flush/drop lifetime is serialized with atomic snapshot
replacement. Cross-resource cleanup is not transactional. Adapter graph
attachment rehydrates persisted records, graph
write failures roll back or throw, unsupported metadata is rejected, and
in-process scope aggregation no longer claims remote transport or empty-scope
participation. Focused regression tests are added, but build/test validation is
pending because CMake Tools returned process error `-1` without output and the
Problems panel reported no diagnostics. Host authorization and distributed
publisher/transport remain outside the tensor module boundary.

Tensor adapter-store progress (2026-12-02): explicit-tenant adapter overloads
now reject a tenant that differs from the repository's fixed namespace. The
serialized overload decodes and validates the TTTrain payload before using the
canonical store path; malformed bytes and mismatched tenants produce no backend
write. Focused source regressions cover both overload forms; runtime validation
remains pending.

Tensor redundancy-metric progress (2026-12-02): similarity, embedding and
metadata detectors now count redundant candidates rather than matching pairs,
keeping `unique_count` bounded for dense matches. Composite registration rejects
null strategies and non-finite or out-of-range weights. Focused regression
sources cover dense matching and invalid registration; C++ execution remains
pending.

Tensor baseline-fixture progress (2026-12-02): the integration benchmark now
uses a valid rank-one 1024-element TT-ingestion fixture plus valid TT trains for
exact and fingerprint top-10 queries, top-100 queries, adapter insertion, and
adapter overwrite. Query results and writes are checked;
insertion cleanup is outside the timed interval, and overwrite reuses one key to
bound storage. The production `QualityBasedRouting` and `ShardAwareRouting`
benchmarks now reject incomplete decisions and report input/decision counts;
the shard-aware case also reports and verifies its shard-hint count. Separate
exact/fingerprint top-10 matrix cases now register
1k/10k/50k candidates across one/ten tenants, report result counts and mode
dimensions, and check result counts on every measured query. Both cases now
register the full 24-profile cross-product of three candidate scales, two
tenant counts, two mode shapes and ranks 2/4. The source change is not benchmark
execution evidence; warm/cold-cache handling, benchmark execution, and raw
distributions remain pending. Mid-layer planning and summarization, TT-SVD,
similarity-based redundancy and 3/10-shard aggregation now preflight their
outputs, check stable results in the timed loop and report result counters.
The redundancy fixture has one near-equal pair; dense-match source regressions
cover candidate-level metrics in the similarity, embedding and metadata
detectors, but remain unexecuted. The AdapterRepository similarity
benchmark now verifies all 1,000 stored adapters and stable query result counts;
unconditional success-path stderr output was removed from that query method so
it does not contaminate the benchmark timing source. A focused source regression
now compares exact-search ranking and scores with a dense cosine reference;
runtime validation remains pending.

Cache-state boundary (2026-12-02): `findSimilar()` and
`findSimilarByFingerprint()` query the in-memory graph maps and precomputed
per-entry norms. `PersistentTensorFingerprintGraph` reads the storage
backend during `rehydrate()`, not during those query calls, and exposes no
query-cache eviction/reset control. Therefore the current search matrix cannot
produce a defensible storage-cache cold/warm comparison; any persistence
rehydration benchmark must be reported as a separate workload. Keep cache-state
coverage open until the measured path has an explicit, observable cache
boundary.

Tensor execution progress (2026-12-01): TT decomposition now rejects
zero/overflowing shapes, malformed dimensions, non-finite values and invalid
epsilon state; butterfly execution validates complete TT structure before
touching core storage and rejects fiber-resizing callbacks. Accelerator
`try*` APIs distinguish invalid, successful-empty and degraded CPU outcomes,
while compression guards no longer manufacture success from estimates or
missing payloads. Ingestion admission is capped without an unbounded spin, and
fallback compression has an eight-attempt ceiling. Remaining release evidence:
focused CTest execution, ASan/UBSan/TSan results, fault injection of the GPU
failure path, and release-profile benchmark manifests.

#### W3 — v2.5.0: measured performance and operations (P1; 4–6 engineer-weeks)

- [ ] **Goal/tasks:** profile the W1 graph/ingest/adapter hot paths, use Roofline
  only where counters are available, and address the measured bottleneck. Add
  bounded concurrency/backpressure and observable CPU/GPU/fallback and persistence
  state; document recovery, rollback and supported configuration.
- **Dependencies:** W1 baseline and W2 correctness/security; observability and
  storage owners, representative hardware.
- **Risk/trade-off:** throughput optimizations can worsen tail latency, memory,
  recall or deterministic behavior; GPU availability is not universal.
- **Validation/exit:** concurrent read/write and fault-injection/soak suites plus
  CPU/GPU parity when hardware exists. On each agreed W1 workload, p95/p99 and
  throughput regress by no more than 10% versus B, with paired 95% intervals
  reported; peak RSS and error/fallback counts are recorded and no unbounded
  growth is observed in a 1-hour steady-state soak. Alert and runbook paths are
  exercised; missing GPU evidence blocks GPU claims, not CPU measurements.

#### W4 — v3.0.0: scalable retrieval and interoperability (P1; 8–12 engineer-weeks)

- [ ] **Goal/tasks:** prototype candidate generation for fingerprint scans and
  data-driven routing against the W1 exact/dense oracle; evaluate TT rank and
  quality, profile rotation using TN-ROPE-01..07, and versioned artifact/API
  migration with explicit read/write compatibility. Keep experimental paths
  disabled until their acceptance gates are met.
- **Dependencies:** W1–W3, search/index/storage and optional accelerator owners;
  dataset rights and release-owner approval for any major-version contract.
- **Risk/trade-off:** ANN pruning and quantization can lose recall; new formats
  can strand existing artifacts; RoPE evidence is a hypothesis, not a guarantee.
- **Validation/exit:** paired fixed-manifest evaluation on at least two datasets,
  including a production-like set when approved: Recall@10 >= 0.95 relative to
  exact top-10 and nDCG@10 loss <= 0.5 percentage points; compare p95/p99, memory
  and throughput to W1 at 10k/50k. Promote a new path only if its 50k p95 is at
  least 20% lower than the exact baseline with the 95% interval excluding zero,
  without breaching quality gates. Test old/new artifact migration, mismatch
  rejection and rollback; TN-ROPE additionally retains its existing stricter gates.

#### W5 — v3.0.0: resilience, governance and release handoff (P1; 4–6 engineer-weeks)

- [ ] **Goal/tasks:** finalize threat model, tenant isolation, quota and corruption
  controls, provenance and compatibility policy; rehearse recovery, upgrade and
  rollback; deliver evidence bundle, ownership and on-call runbook. Evaluate
  BRAIN tracks only through their separately defined safety gates.
- **Dependencies:** W2–W4 and security, storage, operations and release sign-off;
  project-level gates in root release strategy remain authoritative.
- **Risk/trade-off:** major migration and distributed dependencies increase
  operational complexity; without an agreed dataset or deployment budget, hold.
- **Validation/exit:** deterministic fault/restart and mixed-version migration
  tests, tenant-isolation and malformed-input fuzz corpus, sanitizer and security
  review; zero unresolved critical/high findings in the changed tensor paths or
  an approved exception. 100% of planned scenarios have evidence and a named
  owner; `release_critical` on `develop`, required project resilience/security
  gates, retained benchmark artifacts and human release approval are prerequisites.

**Open assumptions and gaps:** estimates are engineering effort, not elapsed
calendar time, and exclude cross-team dependencies. Dataset selection, baseline B,
hardware, memory/latency budgets and release ownership are unapproved; targets
are proposed and must be revisited after W1, not presented as measured results.
The developer wiki has no dedicated `tensor` page (its distributed-tensor page
describes another module); its 2026-11-02 status reports 1,450 removed sources,
so freshness needs review. The root roadmap's open `themis_tensor` target item
conflicts with its declaration in the module CMake file; declaration alone does
not prove a successful build. Reconcile this aggregate with release owners.

### Short-term (3-6 months)
- [x] tighten deterministic behavior for tensor bridge and hybrid routing edge scenarios (Completed 2026-09-16 — test_tensor_highcardinality_stress.cpp, TensorSoak_BridgeRoutingReliability)
- [x] expand stress coverage for fingerprint graph concurrent read/write patterns (Completed 2026-09-16 — test_tensor_highcardinality_stress.cpp, ConcurrentGraphReadWrite/DedupReplayStress)
- [x] improve operator-facing diagnostics for tensor graph export and replay incidents (Completed 2026-09-16 — RUNBOOK_TENSOR_STORE.md)

### Mid-term (6-12 months)
- [~] re-baseline p95/p99 envelopes for tensor query and graph operation hot paths (Target: Q1 2027 — bench_tensor_dedicated_gates.cpp TN-BM-01..TN-BM-04 in place; hardware run required)
- [~] broaden benchmark depth for tensor index and dedup replay workload diversity (Target: Q1 2027 — bench_tensor_dedicated_gates.cpp TN-BM-01..TN-BM-04 in place)
- [x] harden long-run reliability under sustained tensor graph mutation/query traffic (Completed 2026-09-16 — test_tensor_store_soak.cpp)

### Tensor RoPE Track (Q4 2026 - Q1 2027)
- [ ] TN-ROPE-01 add rotation profile/version metadata and fail-closed mismatch validation across tensor ingestion and query paths (Target: Q4 2026)
- [ ] TN-ROPE-02 implement pre-TT rotation hook in tensor ingestion and kappa-gate pilot path (`TensorIngestionBridge::shouldDecompose`, `TensorIngestionBridge::decompose`) (Target: Q4 2026)
- [ ] TN-ROPE-03 implement query/index parity rotation in hybrid retrieval (`HnswTTBridge::add/search/searchFlat/extractSketch`) with persisted profile/version compatibility checks (Target: Q1 2027)
- [ ] TN-ROPE-04 run transform ablation: pair-rotation vs WHT/Radon/Greens using `TensorButterflyOperator::apply` comparators (Target: Q1 2027)
- [ ] TN-ROPE-05 run llama.cpp benefit study for `generateRAG` tensor modes (`tensor_hybrid`, `tensor_prefix`) with profile-on/off evidence capture (Target: Q1 2027)
- [ ] TN-ROPE-06 run AdaLoRA benefit study (`exportToTT`, `roundAndReallocate`, `findSimilarAdapters`) with fixed-seed rank-efficiency and quality comparison (Target: Q1 2027)
- [ ] TN-ROPE-07 produce reproducible evidence packet (metrics, CI artifacts, decision record) and close/no-close recommendation for production rollout (Target: Q1 2027)

### Neurocognitive Bridge Track (Q4 2026 - Q2 2027)
- [ ] BRAIN-DEC-01 resolve replay scheduling ownership and publish accepted decision record (Target: Q4 2026)
- [ ] BRAIN-DEC-02 resolve homeostasis policy scope (tensor-local first with exported utility signals) and publish accepted decision record (Target: Q4 2026)
- [ ] BRAIN-DEC-03 resolve deterministic arbitration tie-break chain and publish accepted decision record (Target: Q4 2026)
- [ ] BRAIN-DEC-04 resolve edition activation core safety envelope and publish accepted decision record (Target: Q4 2026)
- [ ] WP-BRAIN-01 implement replay consolidation contract with scheduler orchestration and deterministic replay evidence packet (Target: Q1 2027)
- [ ] WP-BRAIN-02 implement homeostasis/forgetting policy with bounded-growth gates and contamination regressions (Target: Q1 2027)
- [ ] WP-BRAIN-03 implement routing arbitration kernel with deterministic tie-break tests and route-thrashing resilience checks (Target: Q2 2027)
- [ ] BRAIN-GATE-01 close BRAIN-REPLAY/BRAIN-HOMEO/BRAIN-ARBITER/BRAIN-SAFETY gate families with go/hold/no-go decision note (Target: Q2 2027)
- [ ] WP-BRAIN-04 evaluate machine-dreaming research mode (offline synthetic gap-filling) with strict isolation and provenance tags (`synthetic=true`, `dream_mode=true`) (Target: Q2 2027)
- [ ] BRAIN-GATE-02 close BRAIN-DREAM-ISOLATION/BRAIN-DREAM-LABEL-INTEGRITY/BRAIN-DREAM-UTILITY/BRAIN-DREAM-NONREGRESSION/BRAIN-DREAM-ETHICS-BOUNDARY gates with explicit research-only vs operational recommendation (Target: Q2 2027)

## Implementation Phases

### Phase 1: Design / API Contract
- [x] freeze tensor index/bridge/graph contracts for current major line (Completed 2026-07-29)
- [x] define explicit error taxonomy for tensor incident classes (Completed 2026-07-29)
- [ ] specify rotation profile contract (`none|fixed|relational|learned`) and metadata schema (`rotation_profile`, `rotation_version`, `rotation_params_hash`, `rotation_seed`) for tensor artifacts (Target: Q4 2026)
- [ ] document compatibility and migration rules for rotated/non-rotated tensor artifacts, including fail-closed conditions (Target: Q4 2026)
- [ ] publish accepted ADR-light records for BRAIN-DEC-01..04 and map each decision to module ownership + gate impact (Target: Q4 2026)

### Phase 2: Core Implementation
- [x] complete hardening for tensor index manager and bridge internals (Completed 2026-08-07)
- [x] align fingerprint and dedup-adjacent behavior to bounded runtime contracts (Completed 2026-08-07)
- [ ] implement ingestion-side rotation hook before pilot/full decomposition in `tensor_ingestion_bridge.cpp` with deterministic profile control (Target: Q4 2026)
- [ ] implement hybrid retrieval parity rotation and profile/version checks in `hnsw_tt_bridge.cpp` (`add`, `addFlat`, `search`, `searchFlat`, `save`, `load`) (Target: Q1 2027)
- [ ] implement replay consolidation lifecycle contract (scheduler orchestration + module-local executors) for tensor/training paths (Target: Q1 2027)
- [ ] implement tensor-local homeostasis policy contract with exported utility signals for cross-module composition (Target: Q1 2027)
- [ ] implement deterministic routing arbitration kernel for equal-confidence route conflicts (Target: Q2 2027)

### Phase 3: Error Handling and Edge Cases
- [x] standardize fail-safe behavior for bridge faults and graph export/replay errors (Completed 2026-08-07)
- [x] unify diagnostics across index, bridge, and fingerprint incident classes (Completed 2026-08-07)
- [ ] enforce explicit rejection of profile/context mismatch (e.g. relational profile without relation context) with operator-visible diagnostics (Target: Q4 2026)
- [ ] validate deterministic behavior for rotated artifact replay, rebuild, and mixed-version startup scenarios (Target: Q1 2027)
- [ ] enforce explicit BF-01..BF-05 failure taxonomy diagnostics for replay divergence, arbitration instability, over-pruning, and hidden fallback leakage (Target: Q1 2027)
- [ ] enforce machine-dreaming truth-path firewall: synthetic outputs must never flow into production truth planes without evidence-gated promotion (Target: Q2 2027)

### Phase 4: Tests
- [x] expand focused regressions for tensor index/bridge and fingerprint edge scenarios (Completed 2026-07-29 — test_tensor_contract_hardening_focused.cpp, TNCH-01..TNCH-16)
- [x] extend deterministic stress fixtures for concurrent tensor graph workloads (Completed 2026-07-29)
- [ ] add unit tests for profile determinism and metadata round-trip; add integration tests for ingestion->persist->query parity under each profile (Target: Q4 2026)
- [ ] add llama.cpp RAG integration tests for tensor profile on/off in `tensor_hybrid` and `tensor_prefix` modes (Target: Q1 2027)
- [ ] add AdaLoRA bridge integration tests for rotated export/import and rank-budget parity (`exportToTT`, `roundAndReallocate`, `findSimilarAdapters`) (Target: Q1 2027)
- [ ] add BRAIN-REPLAY-DET-01 deterministic replay equivalence focused tests with fixed seed/manifest protocol (Target: Q1 2027)
- [ ] add BRAIN-HOMEO-BOUND-01 bounded-growth + stale-neighbor contamination regression suites (Target: Q1 2027)
- [ ] add BRAIN-ARBITER-DET-01 deterministic tie-break and route-thrashing resilience tests (Target: Q2 2027)
- [ ] add BRAIN-SAFETY-CORE-01 fail-closed + rollback-proof + hidden-fallback-absence acceptance suite (Target: Q2 2027)
- [ ] add BRAIN-DREAM-ISOLATION and BRAIN-DREAM-LABEL-INTEGRITY focused tests for sandbox separation and provenance-tag persistence (Target: Q2 2027)
- [ ] add BRAIN-DREAM-NONREGRESSION and BRAIN-DREAM-ETHICS-BOUNDARY suites to verify no online hallucination increase and policy-constrained synthetic flow behavior (Target: Q2 2027)

### Phase 5: Performance and Hardening
- [x] lock benchmark-backed release gates for tensor hot paths (Completed 2026-07-29 — bench_tensor_release_gates.cpp, TRNRG-01..TRNRG-06)
- [~] validate p95/p99 and throughput behavior for the actual tensor implementation against release baselines (Target: Q1 2027 — historical measurements do not identify the tensor implementation)
- [ ] run ablation benchmarks for `none` vs `fixed` vs `relational` vs `learned` and pair-rotation vs WHT/Radon/Greens transform families (Target: Q1 2027)
- [ ] meet RoPE rollout gates: Recall@10 gain on >=1 production-like dataset, no required-set nDCG regression worse than -0.5%, latency budget compliance (Target: Q1 2027)
- [ ] run replay/homeostasis/arbitration benchmark families with statistical protocol (minimum run counts, confidence intervals, effect-size reporting) and reproducibility manifests (Target: Q2 2027)
- [ ] run machine-dreaming utility and nonregression benchmark families with fixed-manifest statistical protocol and fail-closed promotion criteria (Target: Q2 2027)

### Phase 6: Documentation and Acceptance
- [x] core tensor module docs aligned to source-verifiable behavior
- [x] roadmap/future planning separated from historical changelog entries
- [x] tensor_api_contract.h frozen contract header published (Completed 2026-07-29)
- [ ] publish evidence-backed RoPE decision record with explicit go/no-go recommendation and rollback plan (Target: Q1 2027)
- [ ] synchronize tensor/llama_cpp/training roadmap and future-enhancement references for the RoPE study outcomes (Target: Q1 2027)
- [ ] publish neurocognitive bridge decision packet (BRAIN-DEC-01..04 + WP-BRAIN-01..03 + gate outcomes) with edition-aware rollout recommendation (Target: Q2 2027)
- [ ] publish machine-dreaming decision packet with explicit classification (research-only or promotion-candidate), safety rationale, and rollback/deactivation guidance (Target: Q2 2027)

## Production Readiness Checklist

- [x] core tensor surfaces documented and source-verified
- [x] module-level security and failure behavior documented
- [x] benchmark mapping documented in performance expectations
- [x] tensor_api_contract.h frozen contract header (Phase 1 closure, 2026-07-29)
- [x] test_tensor_contract_hardening_focused.cpp — TNCH-01..TNCH-16 (Phase 4 closure, 2026-07-29)
- [~] bench_tensor_release_gates.cpp and bench_tensor_dedicated_gates.cpp are registered; source-specific representative measurements and review remain required
- [x] remaining hardening tasks closed for index/bridge/graph edge paths (Phase 2 closure, 2026-08-07)
- [~] release benchmark validation remains open until reproducible, source-specific evidence is recorded

## Known Issues and Limitations

- runtime behavior depends on tensor workload shape and bridge/index configuration.
- selected advanced structural paths remain in active hardening status.
- benchmark depth should continue expanding for broader tensor workload patterns.

## Wave 3 Gap-Closure Tracking (2026-08-31)

- [~] `compression_strategy.cpp` — `compress()` validates dense input and
  returns a deserializable TTTrain payload with serialized-byte size/ratio and
  measured error; `compressTTTrain()` explicitly rejects unsupported TT rounding
  rather than reporting a fixed 2× ratio. Focused source tests are present, with
  runtime validation pending (W2; Target: v2.5.0).
- [~] `tensor_error_handling.cpp` — fallback compression now accepts only
  successful results with a serialized payload, honors pushed strategy order,
  limits its built-in path to the working TT-SVD serializer, propagates thrown
  exceptions, and reports exhaustion instead of fabricating success or metrics.
  Focused source tests cover custom payload acceptance and payload-free/TTTrain
  failure; runtime validation remains pending (W2; Target: v2.5.0).
- [~] `compression_strategy.cpp` — registered implementations now have
  synchronized lookup/replacement and uniquely owned forwarding handles;
  existing handles retain the replaced implementation. Focused lifetime and
  concurrent-access tests are present, with runtime validation pending (W2;
  Target: v2.5.0).
- [~] `compression_strategy.cpp` — quantization, sampling, and hashing no longer
  report synthetic compression success or metrics without a serialized payload.
  Their dense and TTTrain operations fail explicitly until production encoders
  and payload contracts are implemented; all result metrics are zero and ratio
  estimates remain advisory.
  Focused source regressions cover all six unsupported operations; runtime
  validation remains pending (W2; Target: v2.5.0).
- [~] `tensor_error_handling.cpp` — `CompressionGuard` rejects success without a
  serialized payload, clears unsupported metrics, and returns its stored result
  rather than manufacturing fallback success or discarding measured failure
  details. Focused source regressions cover payload-free success and measured
  TT-SVD tolerance failure; runtime validation remains pending (W2;
  Target: v2.5.0).
- [~] `adapter_repository.h` — explicit-tenant overloads reject tenant
  mismatches, and the serialized overload decodes/validates TTTrain bytes
  before using canonical storage. Focused source regressions cover valid
  round-trip, malformed bytes, and tenant mismatch; runtime validation remains
  pending (W2; Target: v2.5.0).
- [~] `tensor_routing_strategy.cpp` — `RankBasedPrioritization` now parses
  strict UTC timestamps and rejects malformed, unsupported-offset, or future
  values as stale. `AdaptiveRouting` synchronizes metric recording/snapshots,
  filters invalid outcomes, selects by a consistent success/latency score, and
  breaks positive-score ties deterministically. Focused source tests cover
  timestamp, selection, copy, and concurrent access cases; runtime validation
  remains pending (W2–W4).

## Breaking Changes

`AdaptiveRouting::recordOutcome()` no longer declares `noexcept`, allowing
allocation and synchronization failures to propagate instead of terminating.
Direct calls remain source-compatible; callers storing a pointer to its former
`noexcept` member-function type must update that type. See the Unreleased
changelog entry for the migration note. The signatures of
`QuantizationStrategy`, `SamplingStrategy`, and `HashingStrategy` remain
unchanged, but their compression methods now reject calls instead of reporting
success without payloads; callers must use a payload-producing strategy or
provide a real implementation. Explicit-tenant `AdapterRepository::store()`
overloads now reject mismatched tenant arguments rather than writing under the
repository's configured namespace; callers must use a repository configured
for the intended tenant. See the Unreleased changelog entry.

## Paper Evidence Baseline (for TN-ROPE Track)

- RoFormer / RoPE positional rotation evidence: Su et al., 2021 (arXiv:2104.09864)
- Relational rotation evidence: RotatE, Sun et al., 2019 (arXiv:1902.10197)
- Rotation-before-compression ANN precedent: Optimized Product Quantization, Ge et al., 2013 (CVPR)
- TT rank/compression tradeoff fundamentals: Oseledets, 2011 (TT decomposition)
- AdaLoRA rank-allocation evidence: Zhang et al., 2023 (arXiv:2303.10512)
- Retrieval-to-generation quality linkage for llama.cpp study framing: Lewis et al., 2020 (RAG, arXiv:2005.11401)

Detailed mapping of hypothesis-to-paper and experiment IDs is maintained in [`FUTURE_TENSOR_ROPE.md`](./FUTURE_TENSOR_ROPE.md).

## Program Execution Model — Wave Context

This module is a **contributing module** in the program-level Wave A → B → C → D execution model.
It does not own a primary wave deliverable but must remain `release_critical`-green throughout all waves
and must deliver Wave D operability improvements in Q1 2027.
See [`../../ROADMAP.md`](../../ROADMAP.md) for the full wave model and exit criteria.

### Wave D Contribution for `tensor`
- [x] Deliver or validate distributed tracing, high-cardinality stress coverage, exporter reliability, and operator remediation hints as applicable to this module (Completed 2026-09-16 — test_tensor_highcardinality_stress.cpp, bench_tensor_dedicated_gates.cpp, RUNBOOK_TENSOR_STORE.md)
- [x] Contribute to or validate long-duration soak test coverage for this module's primary paths (Completed 2026-09-16 — tests/integration/test_tensor_store_soak.cpp)
- [x] Ensure runbook coverage for operator-critical scenarios in this module (Completed 2026-09-16 — docs/operability/RUNBOOK_TENSOR_STORE.md)

### Cross-Wave Requirements
- `release_critical` CI must remain green on `develop` throughout all waves (Target: ongoing)
- p95/p99 benchmarks must be refreshed on representative hardware before Wave D sign-off (Target: Q1 2027)
- No behavioral regression may be introduced into modules in Wave A/B/C scope from changes in this module.

### Program-Level Success Criteria (contribution)
- [x] This module's distributed/acceleration paths fail closed (Completed 2026-09-16 — bridge routing and dedup error handling validated in soak/stress)
- [~] Benchmark-backed p95/p99 baselines exist on representative hardware (Target: Q1 2027 — bench_tensor_dedicated_gates.cpp TN-BM-01..TN-BM-04; hardware run required)
- [x] Operator-critical paths have diagnostics, alerts, and runbooks (Completed 2026-09-16 — RUNBOOK_TENSOR_STORE.md)
