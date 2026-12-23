---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-22"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# Acceleration API guide

## Purpose and ownership

This page describes the main C++ integration contracts for acceleration consumers. The authoritative declarations and Doxygen comments are in [`include/acceleration/`](../../include/acceleration/); this guide is explanatory and must not supersede them. A pointer returned by the process-wide registry is registry-owned; callers must not delete it.

## Backend contract

`IComputeBackend` defines backend identity (`name()`, `type()`), availability, capabilities, lifecycle (`initialize()`, `shutdown()`), and diagnostic accessors. Specialized interfaces add operation contracts:

| Interface | Operation family | Main inputs / outputs |
|---|---|---|
| `IVectorBackend` | Distance and batched KNN | Query/corpus pointers, counts, dimension, `k`, metric selection; returns distances or per-query neighbors |
| `IGraphBackend` | Batched BFS and shortest paths | Adjacency data, starts/ends, optional weights, vertex/pair counts |
| `IGeoBackend` | Batched distance and point-in-polygon | Coordinate arrays and polygon coordinates; returns per-input results |
| `IMatrixBackend` | Matrix multiplication | `MatrixKernelParams` and optional opaque stream; returns an integer status |

Most operation methods return results directly. Callers must validate the inputs required by their selected operation and inspect structured error/status results where available; an empty container alone is not a universal success indicator.

## Registry and device APIs

- `BackendRegistry::instance()` provides the singleton registry. `registerBackend()` takes ownership of a `std::unique_ptr<IComputeBackend>`.
- `getBest*Backend()` returns a non-owning pointer or `nullptr` if no interface is available. `select*BackendFor()` additionally applies `CapabilityRequirements`.
- `getAvailableBackends()` and `getFallbackOrder()` expose registered types and the fixed preference sequence. `initializeRuntime()` initializes discovery and selection; `shutdownAll()` shuts down registered backends.
- `PluginLoader` always requires signed backend plugins from pinned X.509 signer certificates. The default loader reads comma-separated fingerprints from `THEMIS_PLUGIN_TRUSTED_SIGNER_FINGERPRINTS`; an empty setting rejects all plugin loads. Callers may instead inject fingerprints into its constructor.
- `BackendRegistry::loadPlugins()` returns the number of newly admitted libraries; a repeat scan of identical providers returns zero and does not invoke their factory again or register additional backends. Admission deduplicates by canonical path and signed content hash. A second definition with the same plugin name but different signed content, or changed contents at an already admitted canonical path, is rejected.
- Registry plugin scan/load operations are serialized with one another and `shutdownAll()`. Plugin verification, factory calls, and backend construction run without `registryMutex_`; the resulting backend pointers are published together under its exclusive lock so selection sees the old or new registry state, not a partially admitted batch. Exceptions from factory/creation callbacks roll back that plugin's pending backends and loader entry; other valid directory plugins continue to admission. `loadPlugins()` excludes rolled-back admissions, and `loadPlugin()` returns `false` for a new admission that was rolled back while retaining `true` for an identical already registered provider. Canonical-path conflicts are checked before content-hash deduplication.
- Same-thread mutating reentry from plugin factories, backend metadata/availability callbacks, backend shutdown, and backend/plugin destruction is rejected before it can enter a recursive admission or unload sequence. This guard covers `registerBackend()`, `loadPlugins()`, `loadPlugin()`, `autoDetect()`, `initializeRuntime()`, and `shutdownAll()`; read-only selection remains available. Shutdown clears selections and detaches registry backends under `registryMutex_`, then invokes callbacks, destruction, and library unload outside it while retaining the admission gate.
- A standalone `PluginLoader` callback may be the first access to `BackendRegistry::instance()`: built-in registry construction remains allowed during that constructor, while all later callback reentry remains rejected. Direct loader unload keeps its mutation lock/guard through plugin destruction and library closure, so no load can create a second provider instance during teardown.
- `BackendRegistry` and `PluginLoader` pointer getters return borrowed pointers. Their internal locks protect the lookup/snapshot operation only; they do not pin object lifetime after return or make later pointer use safe against shutdown/unload. Callers must not delete these pointers. The existing caller-quiescence/lifetime contract remains an open roadmap item.
- The plugin factory remains the existing `CreateBackendPlugin` C entry point and `CreatePluginFunc` signature; no factory ABI change is required for idempotent admission.
- `EnhancedPluginSecurityVerifier` rejects hash-only authorization and requires pinned signer identity at signature verification levels; `allowUnsigned` cannot bypass the policy.
- `DeviceManager::probeDevices()` returns a cached vector of `DeviceCapabilityInfo`; `refresh()` performs immediate re-enumeration. `getBestDevice()` chooses the healthy accelerator with the most reported free VRAM, otherwise CPU fallback. Its cache TTL is 60 seconds.

## Multi-device vector execution

`MultiGPUVectorBackend::Config::deviceBackend` selects one homogeneous backend
family per instance: `AUTO` prefers CUDA, then HIP, Vulkan, and CPU; explicit
selection is also supported. When `deviceIds` is empty, the first `numDevices`
available IDs for that backend are selected. Supplied IDs must be unique and
non-negative; Vulkan IDs are physical-device indices, while CUDA/HIP IDs use
their runtime numbering. `minDevices` controls `isAvailable()` and
`allowCPUFallback` controls per-shard fallback after device absence, backend
initialization failure, or runtime operation failure.

Each shard owns one backend instance and a contiguous corpus range. Distance
results are merged by original vector offset. KNN results are computed locally,
remapped to global vector indices, then sorted and trimmed to `k`. Shard work is
fanned out concurrently, while calls to an individual backend instance are
serialized. `shards()` reports the actual backend and CPU-fallback state;
`activeDeviceCount()` is the active shard count, including CPU-fallback shards.
CUDA/HIP collectives are used only when their backend is selected and at least
two accelerator shards initialize; otherwise the merge is host-side. A failed
shard returns an empty result if fallback is disabled or the fallback operation
also fails. `shutdown()` must not race with compute calls.

## AI dispatcher API

`AiHardwareDispatcher::run(AiInferenceRequest&)` returns `AiInferenceResult`, including `success`, `error`, `backend_used`, `ep_used`, output tensor/shape, and latency. The request's host FP32 input pointer and `input_elements` must describe valid caller-owned storage for the duration of the call. `runOn()` requests one backend directly; it does not provide the retry chain of `run()`.

`run()` and `runOn()` report non-vector tasks as failures when no real model
backend executes. The CPU fallback supports vector-similarity kernels, but it
must not return the input as a synthetic identity "inference" result. Failed
results have empty output tensors/shapes.

For a vector-similarity request, additionally provide non-null query and corpus pointers, positive query/vector/dimension counts, `input_elements == similarity_num_queries * similarity_dim`, and positive `similarity_top_k`. Counts and products must fit the kernel's signed-`int` element range; overflow, narrowing, and distance-matrix sizes outside that range are rejected before allocation or dispatch. Any failed vector-similarity dispatch returns `success == false` with an explanatory `error` and empty output, shape, index, and distance buffers; backend identity remains available for diagnostics. The dispatcher caps `k` at the corpus count and returns flattened top-K indices and distances.

## Compatibility and failure behavior

`BACKEND_CONTRACT_VERSION` encodes major and minor API compatibility. The declaration requires consumers to check it together with `KERNEL_INVOCATION_INTERFACE_VERSION`; both must match before a shared library is treated as compatible. The current backend contract value is `100` (v1.0).

Capability selectors may return `nullptr`; inference may return a failed result after exhausting providers; and a backend may report an unhealthy or degraded `BackendHealthStatus`. Registry selection uses registered/available backends, requested capability flags, and the most recent discovery snapshot; the module does not continuously attest vendor-reported capabilities or automatically evict a backend after every runtime error. Callers should surface failed/degraded results and must not assume a GPU exists. See [TRUST.md](./TRUST.md) for plugin-related API boundaries and [EMBEDDING.md](./EMBEDDING.md) for embedding/similarity integration.

## Source references

- [Backend and registry declarations](../../include/acceleration/compute_backend.h)
- [Device manager declaration](../../include/acceleration/device_manager.h)
- [Multi-device backend declaration](../../include/acceleration/multi_gpu_backend.h)
- [CUDA backend declaration](../../include/acceleration/cuda_backend.h)
- [HIP backend declaration](../../include/acceleration/hip_backend.h)
- [Vulkan backend declaration](../../include/acceleration/vulkan_backend.h)
- [AI dispatcher request/result](../../include/acceleration/ai_hardware_dispatcher.h)
- [Plugin interface](../../include/acceleration/plugin_loader.h)

**Exact model backend not verifiable from final document text alone.**
