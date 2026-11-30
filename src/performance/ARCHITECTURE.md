---
Author: "ThemisDB Team"
Created: "2026-05-31"
Last Updated: "2026-11-30"
Status: "active"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_Sources:
  - "src/performance/*.cpp"
  - "include/performance/*.h"
  - "CMakeLists.txt"
  - "cmake/CMakeLists.txt"
Related_Issue: "#7366"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Architecture — Performance Module

## Boundary and composition

The module contains independent measurement/export, optimization, memory/cache,
algorithm, and optional hardware/I/O components. It does not impose a single
module-wide execution pipeline: calling modules choose and compose the public
interfaces declared under [`../../include/performance`](../../include/performance).
`performance_api_contract.h` supplies shared result/error types for some
interfaces; individual APIs also use exceptions, booleans, or errno results.

## Provider / consumer boundary

- **Provides:** [`WorkloadAdaptiveOptimizer`](../../include/performance/workload_adaptive_optimizer.h)
  accepts observations and supplies strategies and a callback; the
  [HTTP server](../server/http_server.cpp) constructs it, feeds observations,
  wires it to RAG learning and stops auto-adaptation during shutdown.
  [`PerQueryCostModel`](../../include/performance/phase3/per_query_cost_model.h)
  records cost observations and calibrates a query cost model; the
  [query optimizer](../query/query_optimizer.cpp) accepts a shared model via
  attachment, which alone does not establish a configured instance.
  [Storage](../storage/rocksdb_wrapper.cpp) uses prefetch hints. These are
  in-process interfaces, not proof of remote publication.
- **Consumes:** Callers supply observations and own the decision to enact
  recommended resources. `QueryGuard` borrows its model and records on
  destruction, including when not explicitly ended; keep the model alive and
  do not infer successful query completion from a record.
  [`async_metrics_exporter.cpp`](async_metrics_exporter.cpp) samples
  thread-local SPSC buffers and passes collected entries to serializers.
  [CMake](../../cmake/CMakeLists.txt), runtime flags, platform and host
  capability gate optional paths; see
  [feature inventory](../../include/performance/README.md).
- **Contract:** The optimizer's public methods are documented thread-safe;
  its background thread is stopped by `disable_auto_adapt()` or destruction.
  The metrics exporter joins its thread on stop but does not perform a final
  drain; full buffers drop entries. A snapshot of raw buffer pointers can
  outlive a departing producer, and a drain larger than the retained-history
  limit can request an erase beyond existing entries: both are source-derived
  safety risks, not verified failures. The
  [roadmap](ROADMAP.md#provider-boundary-safety-follow-up) tracks validation.
  Observations and operation labels can expose workload information; tenant
  isolation, authorization, retention and cardinality controls belong to the
  embedding service, not these interfaces.
- **Optional paths and evidence:** The
  [accelerator implementation](hardware_accelerator.cpp) describes its GPU
  dispatch as CPU-simulated even when `used_hw_path` is set; it is not proof of
  GPU execution. Cache compression can fall back to passthrough
  ([source](advanced_cache_manager.cpp)); unsupported PMU paths include
  zero-valued stubs ([source](phase4/pmu_counters.cpp)). A missing plugin or
  optional feature is not a loaded provider. Focused
  [metrics](../../tests/performance/test_cycle_metrics.cpp) and
  [io_uring](../../tests/performance/phase4/test_io_uring_zero_copy.cpp) test
  sources are not evidence of a current passing run.
- **Target:** Proposed safety and evaluation work stays in the
  [roadmap](ROADMAP.md); measured benefit, durable metrics and guaranteed
  cancellation are not current contracts.

## Dataflows

### Measurement and export

When enabled by compile definitions, cycle macros use the cycle-counter
interface and the collector records operation measurements into per-thread
buffers. The asynchronous collector periodically drains those buffers into a
bounded retained history; the Prometheus and CHIMERA serializers consume
collected entries. Disabled macros expand to no-ops where specified in
`cycle_metrics_config.h`. A missing export is not a measured zero.

### Workload adaptation and feedback

Callers supply workload observations to `WorkloadPredictor` or query observations
to `WorkloadAdaptiveOptimizer` and `phase3::PerQueryCostModel`. These return
forecasts, strategy choices, or calibration inputs. Applying a suggested
thread-pool/cache size or optimizer calibration is a caller responsibility;
the prediction is not evidence that an external resource was resized or that
performance improved.

### Optional memory and hardware paths

Callers check compile-time support, runtime controls, and host/OS capabilities
before using NUMA allocation, accelerator dispatch, io_uring, PMU, or
persistent-memory facilities. A capability check, explicit error, or documented
fallback is API-specific. Do not equate requested configuration with use of an
accelerated path.

## Build and verification boundary

Measurement and optional-I/O CMake options are declared in root
`CMakeLists.txt`; allocator/cache options are also declared in
`cmake/CMakeLists.txt`. Header comments mention additional feature names, but
not every such name is verified as a configured CMake option or active target
path. See [`../../include/performance/README.md`](../../include/performance/README.md)
for the verified option inventory.

Focused test registration is described in
[`../../tests/performance/README.md`](../../tests/performance/README.md). The
module test CMake file includes root-level tests and recursively registers
phase3/phase4 sources with path-derived names.
Benchmark registration is described in
[`../../benchmarks/performance/README.md`](../../benchmarks/performance/README.md).

## Direct consumer examples

Verified direct references include the cache allocator header, the index
adapter's DiskANN wrapper, query optimizer cost-model attachment, storage
prefetch hints, and server/RAG includes of adaptive interfaces. These are
integration points, not proof that every optional runtime path is enabled in a
given build.

Exact model backend not verifiable from final document text alone.
