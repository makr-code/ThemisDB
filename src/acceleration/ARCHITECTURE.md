---
Author: "ThemisDB Team"
Created: "2026-10-29"
Last Updated: "2026-12-15"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Acceleration module architecture

## Purpose

The acceleration module provides runtime selection, capability probing and compute interfaces for consumers in ThemisDB. Fallback and failure behavior varies by call path; it is not uniformly fail-closed. The source implementation lives in `src/acceleration/`; the public contract is exposed through `include/acceleration/`.

## Primary runtime surfaces

| Surface | Key files | Role |
|---|---|---|
| Registry and contract | `backend_registry.cpp`, `compute_backend.cpp` | selects and exposes the active backend for vector/graph/geo operations |
| Device capability probing | `device_manager.cpp` | enumerates devices, caches the result, synthesizes a CPU fallback when necessary |
| AI routing | `ai_hardware_dispatcher.cpp` | routes AI inference requests to the best available backend or CPU fallback |
| Backend implementations | `cuda_backend.cpp`, `hip_backend.cpp`, `opencl_backend.cpp`, `cpu_backend.cpp`, `vulkan_backend_full.cpp` | backend-specific execution paths and runtime gating |
| Multi-device coordination | `multi_gpu_backend.cpp`, `nccl_vector_backend.cpp`, `rccl_vector_backend.cpp` | backend-specific per-device execution, bounded shard fan-out, global index merge, and CUDA/HIP collectives where available |
| Security and integrity | `plugin_loader.cpp`, `plugin_security.cpp`, `shader_integrity.cpp` | trust checks and runtime guardrails |
| Resource management | `vllm_resource_manager.cpp`, `tensor_core_matmul.cpp` | quota and resource-state management |

## Runtime control flow

1. `DeviceManager::probeDevices()` enumerates the current device set and caches the result for 60 seconds.
2. The result is normalized into `DeviceCapabilityInfo` values and can be overridden by `DeviceManager::setEnumerateFn()` in deterministic tests.
3. `BackendRegistry` selects registered typed backends using fixed priority, capability requirements and a cached discovery snapshot. Other consumers, including the GPU vector index, choose their own backend directly.
4. Selection is not proof of the backend that executed a particular operation, nor of successful fallback; see the chains below.
5. Plugin and shader checks apply to their respective loading/execution paths, not automatically to every compute operation.

## Multi-device vector execution

`MultiGPUVectorBackend::Config::deviceBackend` selects one homogeneous backend
family per instance: `AUTO` prefers CUDA, then HIP, Vulkan, and CPU; callers may
also select a backend explicitly. CUDA and HIP IDs use their runtime numbering.
Vulkan IDs are physical-device indices from Vulkan enumeration, with CPU-type
Vulkan devices excluded from accelerator selection.

The backend creates one owned `IVectorBackend` per shard. Corpus vectors are
partitioned into contiguous ranges; distance computation and local top-k search
run concurrently, then results are merged in original corpus-index order. A
failed or unavailable accelerator shard falls back to CPU only when
`allowCPUFallback` is enabled. `ShardDescriptor` records initialization-time
backend and fallback, not a later per-operation CPU fallback. NCCL/RCCL may
initialize when configured and available, but the inspected distance and KNN
paths merge on the host; initialization alone does not prove collective use.

## Safety and fallback model

- The baseline fallback is CPU; empty or unhealthy discovery snapshots produce a synthetic `CPU Fallback` device.
- `getBestDevice()` filters out unhealthy backends first and only falls back to CPU when no healthy alternative exists.
- Fail-closed behavior is a target, not a universal implementation property: some paths return empty or partial-looking values, or perform CPU fallback without a per-call status.
- Performance and feature availability remain hardware- and build-dependent. Any throughput claim should be treated as benchmark evidence, not a guarantee for all hosts.
- Vulkan multi-device selection is execution evidence only when SPIR-V pipelines initialize and shard descriptors report Vulkan; device enumeration with CPU fallback is not Vulkan performance evidence.

## Boundary expectations

| Direction | Contract |
|---|---|
| Consumed by | higher-level index, graph, geo, and AI runtime paths |
| Depends on | hardware drivers, optional SDKs, host capabilities, and runtime feature gates |
| Exposes | backend registry, device capability info, dispatch API, and result/error diagnostics |

## Provider / consumer boundary

- **Provides:** Typed vector, graph, geo and matrix backend interfaces and a
  registry ([header](../../include/acceleration/compute_backend.h)). The
  [GPU vector index](../index/gpu_vector_index.cpp) directly owns and calls
  CUDA/HIP backends under their respective gates; the
  [LLM resource manager](../llm/llama_resource_manager.cpp) also queries the
  registry. These call sites do not establish universal startup wiring.
- **Consumes:** The [registry](backend_registry.cpp) composes CPU backends,
  device discovery and optional backends/plugins. In the
  [modular build](../../cmake/ModularBuild.cmake), registry and CPU sources
  are in the base target, while CUDA/HIP sources are gated by
  `THEMIS_ENABLE_CUDA`/`THEMIS_ENABLE_HIP`; availability is also checked at
  runtime. [Plugin loading](plugin_loader.cpp) checks paths and signatures
  before loading; admission is not execution isolation or caller authorization.
- **Contract:** The registry owns registered backends, returns non-owning
  pointers, and destroys them at `shutdownAll()`; callers must not use them
  after shutdown. Registry locking does not by itself establish pointer
  lifetime across shutdown. In [AI dispatch](ai_hardware_dispatcher.cpp),
  vector similarity has a CPU computation fallback. Other CPU fallback
  requests return a structured unsupported-inference failure; an unexecuted
  input is never relabelled as successful model output.
  [Focused tests](../../tests/acceleration/test_ai_hardware_dispatcher.cpp)
  cover direct and chained missing-model behavior; test source is not
  execution evidence.
- **Target:** Clarify shutdown coordination, with failure and concurrency
  tests, in the [roadmap](ROADMAP.md). Backend
  parity and performance remain profile- and evidence-dependent.

## Source-backed functional dispatch contracts

These are source observations, not executed tests or evidence of production
request wiring. The incremental developer-wiki snapshot of 2026-11-30 is not
verified against this working tree. Direct typed composition is sufficient:
no common provider base, global result envelope, service locator or data bus
is proposed.

### Index caller → directly owned vector backend

[`MultiGPUVectorIndex`](../index/multi_gpu_vector_index.cpp) constructs one
[`GPUVectorIndex`](../index/gpu_vector_index.cpp) per configured device and
calls each index's `search`, merging `(id, distance, sourceGPU)` results. This
is a direct index API chain; no RocksDB or AQL request wiring is established by
these files. The modular build gates the index on `THEMIS_ENABLE_GPU`, and
CUDA/HIP implementations and kernels on their own flags
([build](../../cmake/ModularBuild.cmake)). The index bypasses the registry:
AUTO tries compiled CUDA, HIP, then Vulkan; `isAvailable()` and `initialize()`
gate an owned backend. The index owns host IDs/vectors and lazily rebuilt flat
CUDA/HIP caches, invalidated on insert/update/remove; deletion swaps the last
row, so returned backend row indices must be mapped through the same ID snapshot.
No generation token or synchronization contract for simultaneous mutation,
search and shutdown is established by this path.

The CUDA call receives borrowed host FP32 row-major `[Q, dim]` queries and
`[N, dim]` corpus; backend buffers and `[Q, N]` FP32 distance matrix are
allocated per call, with top-k `uint32`-compatible row indices and FP32
distances mapped to owned `SearchResult` IDs. The CUDA brute-force kernel
returns **squared L2** and cosine distance `1 - cosine`; the index CPU path
returns **sqrt(L2 squared)**. HIP's L2 kernel also returns squared L2; its
metric-aware call supports inner product while CUDA index dispatch uses CPU
for inner product. The index CPU inner-product distance is `max(0, -dot)`.
See [index search and conversion](../index/gpu_vector_index.cpp),
[CPU backend](cpu_backend.cpp), [CUDA kernel](cuda/vector_kernels.cu), and
[HIP backend](hip_backend.cpp). A separately pre-built CUDA HNSW engine
diverts `batchKnnSearch` before its brute-force validation and uses its stored
corpus, not the supplied corpus/metric; the direct index construction shown
does not build that engine. Corpus/metric/generation binding for other callers
is therefore not established ([CUDA implementation](cuda_backend.cpp)).

CUDA enqueues host/device copies and work on its stream, waits up to the
fixed five-second category-A timeout and returns host-owned results; it has no
cancellation argument here. HIP synchronizes its stream and copies results
back before return. Inputs must stay alive and unchanged through the call;
timeout does not itself prove outstanding device work has stopped or buffers
are safe to reclaim. Allocation, transfer and `[Q, N]` materialization are
source-based performance and resource risks, not measured regressions.
`allowCPUFallback` gates initialization and CUDA/HIP *batch* failure, but
single search falls through to CPU regardless, and unsupported CUDA inner
product invokes CPU directly. `activeBackend` describes initialization, not
the operation actually executed. The multi-index passes neither its requested
device ID into `gpuConfig.deviceId` nor that ID into the default CUDA/HIP
constructor, yet labels results with the requested ID. Confirm actual device
identity rather than treating that label as execution evidence.
[ACC-DISPATCH-01](ROADMAP.md#consumer-contract-closure-2026-11-30)
tracks the precise integration contract.

### Registry → sharded vector execution

The [registry](backend_registry.cpp) owns registered backends and exposes
borrowed pointers; constructor registration includes CPU vector/graph/geo/matrix,
optional backends are compile/runtime gated, and `autoDetect()` attempts
multi-GPU registration when at least two GPUs are detected. Typed selectors use
the first registered interface per backend type and fixed priority; selected
capability is not execution evidence. In-tree use of this vector selection in
the inspected scope is demonstrated by [tests](../../tests/acceleration/test_acceleration.cpp),
not by the GPU index above.

[`MultiGPUVectorBackend`](multi_gpu_backend.cpp) owns one backend and mutex
per shard, divides host corpus into contiguous ranges, launches one
`std::async` worker per nonempty shard, waits for futures, remaps local indices
to global rows and merges by increasing distance. Inputs remain caller-owned
through synchronous return; shutdown must not race with compute. It checks
distance-matrix shape, but KNN checks only the outer query count before
merging rows; a correctly sized vector of empty/short rows can be treated as
successful. Invalid input or a failed shard may also produce `Q` empty rows.
Runtime CPU retry uses a temporary CPU backend and does not update the
initialization-time shard descriptors. Thus a returned result/descriptor
cannot distinguish all per-shard CPU retries, partial rows and empty success.
Fan-out and matrices scale with concurrent requests and there is no
per-operation cancellation or queue bound in this implementation.
[ACC-DISPATCH-02](ROADMAP.md#consumer-contract-closure-2026-11-30)
tracks per-call outcomes, bounds and parity.

### Registry geo bridge → spatial backend

[`GeoAccelerationBridge`](geo_acceleration_bridge.cpp) self-registers if its
translation unit is linked and its static initializer runs; it is included in
the modular geo source list, but static-library link retention and selection
in a particular executable remain unverified. First-registration-per-type
matters: CPU geo is already registered and an available bridge may report CPU
or CUDA based on the spatial backend, not necessarily the device used by an
operation. The inspected registry geo consumer is
[test code](../../tests/acceleration/test_acceleration.cpp), not proof of
production query wiring.

`batchDistances` borrows four length-`count` double WGS84 degree arrays and
returns an owned FP32 vector: Haversine in kilometres when requested,
otherwise planar Euclidean coordinate degrees. This method computes on CPU
even if the bridge reports CUDA. `populateGeoDispatch()` exposes a separate
conditional CUDA launcher table, not a call made by `batchDistances`.
`batchPointInPolygon` borrows separate latitude/longitude arrays and
interleaved `[lat, lon]` polygon doubles, builds per-point geometries and
copies the polygon for each point, then consumes
[`SpatialBatchResults::mask`](../../include/geo/spatial_backend.h). It returns
owned `vector<bool>`; short masks are padded false and the bridge clears its
error. The [spatial backend](../geo/gpu_backend_stub.cpp) may use a GPU only
above its threshold, otherwise exact CPU; its mask has no per-element failure
status and caught exact-check errors become false. Thus neither bridge type
nor a full-length false mask proves GPU execution or successful evaluation.
Repeated polygon copies are a source-based `O(points × vertices)` memory/work
risk. [ACC-DISPATCH-03](ROADMAP.md#consumer-contract-closure-2026-11-30)
tracks bridge-specific completion and observability, rather than reopening
the generic geometry audit.

### Direct safe/future APIs: partial completion is not proven success

The default [`batchKnnSearchSafe`](compute_backend.cpp) compacts finite
queries, delegates to a concrete backend and maps rows to the original batch.
It indexes delegated results without checking row count and marks each valid
query successful; null nonempty query input is dereferenced before backend
validation. Existing [tests](../../tests/acceleration/test_acceleration_regression.cpp)
are direct callers, not established production wiring. Separately, the default
[`submitSimilarityKernel`](../../include/acceleration/compute_backend.h)
computes synchronously and returns an already-ready
[`ComputeFuture`](../../include/acceleration/compute_future.h); it reports the
requested precision although computation is FP32, computes squared L2 for
both L2 and COSINE, and checks cancellation only between queries. Cancellation
can leave empty rows without an explicit partial status. The ready future has
its own token, not the submitted token. These are source observations, not
claims about other backend overrides. See
[ACC-DISPATCH-04](ROADMAP.md#consumer-contract-closure-2026-11-30).

## Source validation

The architecture described here is consistent with the current runtime implementation in:
- `src/acceleration/backend_registry.cpp`
- `src/acceleration/device_manager.cpp`
- `src/acceleration/ai_hardware_dispatcher.cpp`
- `src/acceleration/multi_gpu_backend.cpp`
- `src/acceleration/graphics_backends.cpp`
- `src/acceleration/cuda_backend.cpp`
- `src/acceleration/hip_backend.cpp`
- `src/acceleration/plugin_loader.cpp`
- `src/acceleration/plugin_security.cpp`
- `src/acceleration/shader_integrity.cpp`
- `include/acceleration/compute_backend.h`
- `include/acceleration/device_manager.h`

## Open assumptions

- Advanced GPU performance or parity gates remain benchmark- and hardware-specific and must not be treated as blanket module guarantees.
- Optional backend paths still require host-side validation before they are described as fully production-ready for a given deployment.
