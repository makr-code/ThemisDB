---
Author: "ThemisDB Team"
Created: "2026-02-24"
Last Updated: "2026-11-30"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Architecture - GPU Module

<!-- Source-reviewed: 2026-11-30; no runtime validation performed -->
<!-- Links: README.md · ARCHITECTURE.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md · PRODUCTION_REQUIREMENTS.md · PERFORMANCE_EXPECTATIONS.md · SECURITY.md -->

## Overview

The GPU module composes resource governance, backend abstraction, execution orchestration, and fallback safety into a bounded acceleration subsystem for ThemisDB.

## Main Execution Planes

1. Resource and policy plane
- VRAM quota enforcement and pool lifecycle behavior
- feature/policy gates and edition-aware constraints

2. Device and backend plane
- device discovery and capability probing
- backend adapters for CUDA/ROCm/Vulkan (as configured)

3. Execution and acceleration plane
- stream/launcher orchestration and accelerated query/training operations
- topology, P2P, and partition-aware dispatch decisions

4. Safety and operations plane
- circuit-breaker fallback and degraded-mode behavior
- metrics/profiling/admin operational observability surfaces

## Source-traced GPU resource lifecycles

This section follows the implemented admission, physical-memory, residency,
transfer, and release paths for the index, LLM, and LoRA consumers. It does not
cover acceleration-kernel algorithms or claim runtime/hardware validation.
Provider, consumer, and helper describe local composition roles; these paths do
not imply a universal allocator base class or a single physical-memory owner.

### Shared accounting provider versus physical allocation

[`themis::gpu::GPUMemoryManager`](../../include/themis/gpu/memory_manager.h)
implements [`IVRAMPolicy`](../../include/themis/gpu/ivram_policy.h). Its
mutex-protected `TryAllocateGPU` records an admission reservation and returns a
boolean; it does not allocate device memory, discover free physical capacity,
or return an allocation-specific handle. Each ledger record contains only
`size_bytes`, a caller tag, and an optional `tenant_id`. Neither the physical
device/backend nor host/device/pinned location, alignment, model generation, or
allocation owner is captured in that record. `DeallocateGPU` identifies a
reservation by byte count (and optionally tenant), not by the original tag or
unique allocation identity; equal-size reservations can therefore be
indistinguishable to release. The record and release behavior are implemented
in [`gpu_memory_manager_edition.cpp`](gpu_memory_manager_edition.cpp#L431-L563).

The edition-wide cap is a policy budget, not a reading of physical device free
memory. `isGPUEnabled()` reflects whether the configured edition cap is
non-zero. Callers must separately perform physical allocation and maintain
local device/location accounting; those values are not interchangeable with
the canonical ledger or hardware telemetry.
These allocation/admission entry points are synchronous and take no
cancellation token or deadline. The source does not establish an allocation
timeout or cancellable wait; the kernel SLA guard is not an allocator deadline.
Only the active LLM path below contains an explicit recovery-and-retry attempt.

### Index consumer: per-index admission and backend residency

[`GPUVectorIndex::Impl`](../index/gpu_vector_index.cpp#L50-L97) stores IDs and
vectors in CPU-side `std::vector` containers. When `maxVRAM_MB` is configured,
initialization creates a process-local `gpu_vector_index_<counter>` tag and
registers it as the canonical manager's *tenant* quota
([initialization](../index/gpu_vector_index.cpp#L246-L319)). `addVector` and
the pure-new batch path charge `dimension * sizeof(float)` per vector through
the tenant-aware admission overload; remove, load, and shutdown release those
counts ([insert/remove](../index/gpu_vector_index.cpp#L530-L649),
[batch](../index/gpu_vector_index.cpp#L1236-L1321),
[load/shutdown](../index/gpu_vector_index.cpp#L1645-L1701),
[shutdown](../index/gpu_vector_index.cpp#L330-L370)). This tag is per index,
not the authenticated/request tenant, and the estimate is not coupled to a
backend allocation. GPU data is marked dirty and uploaded later on the search
path; `getStatistics()` can report the logical `vramAllocatedBytes` over
backend statistics ([stats](../index/gpu_vector_index.cpp#L1735-L1751)).
Consequently, a configured per-index limit does not establish a per-tenant
limit or a byte-accurate measure of device-resident buffers/transfers. A
failed batch or index load can also return after earlier inserts have changed
index state; rollback/partial-result semantics need an explicit contract.

In the modular source list, the index implementation is gated by
`THEMIS_ENABLE_GPU`, while CUDA/HIP/Vulkan backend sources use their own
feature gates ([ModularBuild.cmake](../../cmake/ModularBuild.cmake#L545-L550)).
The canonical policy implementation is also listed in the modular base source
set even when the full GPU source group is disabled
([base source](../../cmake/ModularBuild.cmake#L344-L355),
[full GPU group](../../cmake/ModularBuild.cmake#L2184-L2215)). In the
non-modular build, the policy implementation is in the core source list,
`GPUVectorIndex` is feature-gated, and CUDA operations select the real or stub
source by `THEMIS_ENABLE_CUDA`
([core sources](../../cmake/CMakeLists.txt#L3264-L3272),
[index source](../../cmake/CMakeLists.txt#L2182-L2187)). These source-list
conditions are not proof that a particular build profile compiled or selected
a backend.

### LLM consumer: device allocation, spill, restore, and teardown

[`ActiveVRAMAllocator`](../llm/active_vram_allocator.cpp#L110-L154) owns an
LLM `GPUMemoryManager` and selects a resolved device. Its allocation path
aligns bytes, creates an owner/allocation key, and passes the selected device
to the manager ([allocation](../llm/active_vram_allocator.cpp#L185-L241)).
The LLM manager first requests an edition-wide canonical reservation, then
checks its own per-device capacity and uses `cudaMalloc` when a CUDA runtime is
available ([device allocation](../llm/gpu_memory_manager.cpp#L1786-L1926)).
It records device ID and an RAII `MemoryHolder`, which frees on that device
([allocation record](../llm/gpu_memory_manager.cpp#L1871-L1926),
[holder](../llm/gpu_memory_manager.cpp#L60-L138)). In non-CUDA/simulation
builds, the device-specific overload uses `malloc` but still records VRAM
bytes; this is logical allocator evidence, not physical-GPU allocation
evidence. The canonical reservation receives the model key as a tag, not a
tenant identity or device attribution.

The active allocator can attempt one allocation, run its configured OOM
recovery path, and retry once ([retry](../llm/active_vram_allocator.cpp#L255-L278)).
LRU spilling requests pinned CPU memory, copies synchronously, then releases
the GPU allocation; restore allocates again and copies back
([spill](../llm/active_vram_allocator.cpp#L752-L820),
[restore](../llm/active_vram_allocator.cpp#L443-L487)). The current copy helper
returns `void`: a failed `cudaMemcpy` logs and then calls `std::memcpy` on the
same pointers, while spill/restore proceed to free or publish the other
location without a checked transfer outcome
([copy helper](../llm/active_vram_allocator.cpp#L63-L88)). The allocation
handle does not retain a per-call device ID, and restore uses the allocator's
resolved device rather than the original allocation argument
([handle](../../include/llm/active_vram_allocator.h#L35-L67),
[restore](../llm/active_vram_allocator.cpp#L443-L475)). The inspected path uses
synchronous copies; it carries no stream/event completion token for external
asynchronous users. Callers must not infer that an arbitrary consumer has
finished using a pointer when it is evicted or freed. A pinned-host request can
fall back to ordinary `malloc` memory
([CPU allocation](../llm/gpu_memory_manager.cpp#L845-L880)); the actual
location must therefore be retained rather than inferred from the request.

The active allocator owns the manager with `unique_ptr`; the manager destructor
clears its RAII allocations and calls `shutdownGPU`, whose CUDA path resets each
available device ([owner](../llm/active_vram_allocator.cpp#L114-L156),
[manager teardown](../llm/gpu_memory_manager.cpp#L407-L425),
[device reset](../llm/gpu_memory_manager.cpp#L589-L625)). The effect on
unrelated CUDA owners sharing those devices has not been established.

In `ModularBuild.cmake`, the active allocator and base LLM memory manager are
in the LLM source list; `gpu_memory_manager.cpp` has conditional CUDA code,
while the LoRA-specific source group below is separately gated by
`THEMIS_ENABLE_GPU` ([LLM sources](../../cmake/ModularBuild.cmake#L1365-L1381),
[memory/LoRA sources](../../cmake/ModularBuild.cmake#L1449-L1469)). CUDA
allocation requires `THEMIS_ENABLE_CUDA`; the no-CUDA branch is not hardware
evidence.

### LoRA consumer: aligned blocks and cached physical residency

[`VRAMAllocator::allocate`](../llm/lora_framework/vram_allocator.cpp#L577-L636)
reserves the *requested* byte count before taking its allocator mutex and
rounding the size up to alignment. It then returns a free pool block or
allocates a backend block. On physical-allocation failure it releases the
rounded size; normal `deallocate` also releases the stored block size
([deallocation](../llm/lora_framework/vram_allocator.cpp#L644-L679)). Since
the canonical record is byte-count matched, a non-aligned request can leave
its reservation behind when rollback/release uses the rounded size. Conversely,
when a block is marked free, canonical accounting is released even though the
physical block remains in the pool until coalescing or `reset()`
([pool reuse/coalescing](../llm/lora_framework/vram_allocator.cpp#L1038-L1069),
[reset](../llm/lora_framework/vram_allocator.cpp#L828-L841)). The current
ledger therefore does not distinguish live bytes from pool-resident bytes.
Backend initialization selects CUDA/HIP device 0; its Vulkan allocator creates
host-visible, host-coherent mapped buffers rather than a device-local-only
buffer ([backend selection](../llm/lora_framework/vram_allocator.cpp#L451-L518),
[Vulkan memory properties](../llm/lora_framework/vram_allocator.cpp#L75-L90)).
The fixed `"lora-vram"` tag is not tenant or allocation identity. `VRAMTensor`
stores a non-owning allocator pointer, so its owner must outlive the tensor
([tensor lifetime](../llm/lora_framework/vram_allocator.cpp#L1075-L1144)).

`vram_allocator.cpp` is included only when `THEMIS_ENABLE_GPU` is enabled in
the modular LLM source list; concrete CUDA/HIP/Vulkan behavior has further
backend compile/runtime gates. The implementation uses synchronous
backend-specific copies in this allocator; no stream completion relationship
is represented here.

### Cross-chain performance and evidence limits

Canonical admission is serialized by one mutex. Release scans the active
reservation vector (and the tenant overload first totals matching entries),
so the source establishes an O(number of recorded reservations) release path,
not a measured latency bound ([admission/release](gpu_memory_manager_edition.cpp#L431-L563)).
The selected consumers also keep separate local counters and device allocations;
they can incur additional bookkeeping, host-to-device/device-to-host copies,
and pool-resident memory beyond the canonical reservation. No p95/p99 or
break-even claim is made here. The
[`FUTURE_ENHANCEMENTS.md`](FUTURE_ENHANCEMENTS.md) `<1 µs` lock-free policy-gate
and O(1) amortized tenant-lookup entries remain targets, not implementation or
benchmark evidence: the inspected admission path takes a mutex, and release
scans the active-record vector. Budget telemetry must distinguish configured
limits, admitted bytes, physical bytes by device, host-pinned bytes, and cached
pool residency before those values can support operational decisions.

## Core Contracts

| Contract | Behavior |
|---|---|
| resource contract | bounded allocation and deterministic quota behavior |
| backend contract | explicit capability-aware backend selection and execution |
| acceleration contract | backend-specific execution; fallback behavior depends on the caller-supplied path |
| operations contract | explicit telemetry/profiling/admin/coordination behavior |

## Provider / consumer boundary

- **Provides:** [GPUQueryAccelerator](../../include/themis/gpu/query_accelerator.h)
  offers query operations; [OLAP](../analytics/olap.cpp) owns an instance
  when configured and calls aggregate for supported functions at or above its row
  threshold. [GPUMemoryManager](../../include/themis/gpu/memory_manager.h)
  provides admission accounting to the selected index, LLM, and LoRA callers
  described above, not physical allocation.
- **Consumes:** [GPUModule](gpu_module.cpp) accepts a launcher backend and a
  separate CPU fallback callback; launcher, policy and audit behavior are
  feature-flag dependent. In the [modular build](../../cmake/ModularBuild.cmake)
  discovery and safe-fail are included for geo, while additional GPU sources
  are gated by `THEMIS_ENABLE_GPU`. The
  [non-modular build](../../cmake/CMakeLists.txt) selects
  [CUDA operations](cuda_operations.cpp) or the
  [stub](cuda_operations_stub.cpp) by `THEMIS_ENABLE_CUDA`.
- **Contract:** Accounting is mutex-protected, may reject a reservation, and
  leaves physical memory lifetime and rollback to the caller. The reservation
  record/release key has no unique allocation ID, device, backend, or memory
  location. Tenant quotas require tenant IDs; tags alone are not tenant
  isolation, and the vector index currently uses a process-local index tag in
  the tenant slot. Selected LLM/LoRA callers omit tenant IDs. Safe-fail invokes
  a supplied CPU callback only when enabled and returns failure if it is absent
  or fails ([source](safe_fail.cpp)). Its `reset()` writes configuration under
  a mutex but execution and memory checks read fields outside it: concurrent
  reconfiguration is not established safe. The
  [P2P CPU path](p2p_transfer.cpp) simulates transfer with host `memcpy`;
  the CUDA stub has no-op operations. Neither proves device execution.
  The [WASM-named sandbox](wasm_kernel_sandbox.cpp) currently simulates
  execution and does not establish isolation of untrusted kernels.
- **Target:** Resolve the source-backed allocation identity, residency,
  failure, and ownership gaps in the [roadmap](ROADMAP.md); resolve the
  reconfiguration race and validate real failure paths, tenant enforcement,
  and hardware results separately;
  registered [tests](../../tests/gpu/CMakeLists.txt) are not execution proof.

## Failure Semantics

- unsupported or unavailable GPU capability paths may fail or invoke a caller-supplied fallback; CPU computation is not universal.
- safety policy or quota violations fail before unsafe execution proceeds.
- backend/stream failures are surfaced through their owning path; fallback execution and its bounds are not universal.

## Sourcecode Verification (Module: gpu/architecture)

- Verified files:
  - src/gpu/gpu_module.cpp
  - src/gpu/gpu_memory_manager_edition.cpp
  - include/themis/gpu/ivram_policy.h
  - include/themis/gpu/memory_manager.h
  - src/gpu/device_discovery.cpp
  - src/gpu/stream_manager.cpp
  - src/gpu/launcher.cpp
  - src/gpu/safe_fail.cpp
  - src/gpu/query_accelerator.cpp
  - src/gpu/rocm_backend.cpp
  - src/gpu/vulkan_backend.cpp
  - src/gpu/p2p_transfer.cpp
  - src/llm/gpu_memory_manager.cpp
  - src/llm/lora_framework/vram_allocator.cpp
  - src/llm/active_vram_allocator.cpp
  - src/index/gpu_vector_index.cpp
  - include/llm/active_vram_allocator.h
- Verified architecture claims:
  - explicit resource/backend/execution/operations planes
  - fallback/degraded behavior boundaries in selected paths
  - module-local ownership of GPU orchestration surfaces
  - canonical IVRAMPolicy reservation contract and selected index/LLM/LoRA consumers
  - source-level allocation, spill, pool-residency, and shutdown boundaries
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `themis` | `include/gpu/cuda_raii.h`, `include/gpu/gpu_backend_dispatch_diagnostics.h` | `themis/gpu/stream_manager.h` wraps CUDA RAII lifetime management; `themis/gpu/gpu_backend_dispatch_diagnostics.h` re-exports the GPU backend diagnostics surface (`include/themis/gpu/stream_manager.h`, `include/themis/gpu/gpu_backend_dispatch_diagnostics.h`) |
