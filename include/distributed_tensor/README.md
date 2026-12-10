# Distributed Tensor Public Headers

**Last Updated:** 2026-12-10
**Source level:** Level 1 — public API
**SOT domain:** api-contract
**Canonical references:** `include/distributed_tensor/*.h`, `src/distributed_tensor/CMakeLists.txt`
**Related:** Issue #7341

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot Coding Agent
Human_Review: false
Human_Author: unknown
Exact model backend not verifiable from final document text alone.
-->

`include/distributed_tensor/` contains the public C++ interfaces for the
distributed tensor module. The canonical module implementation and status
documentation is in [`../../src/distributed_tensor/README.md`](../../src/distributed_tensor/README.md)
and [`../../src/distributed_tensor/ROADMAP.md`](../../src/distributed_tensor/ROADMAP.md).

## Public headers

| Header | Declared interface area |
|---|---|
| `artifact_manifest.h` | Artifact manifests, shard placements, integrity receipts, reconstruction metadata |
| `distributed_planner.h` | Distributed retrieval plans, summary-first routing and exact-on-demand request interfaces |
| `graph_summary_projection.h` | Versioned, bounded adapter-similarity projection codec for graph validation |
| `integrity_verification.h` | Integrity receipts, hash algorithm enumeration, verification engine interfaces |
| `recovery_manager.h` | Recovery strategies and manager interface |
| `shard_placement.h` | Placement constraints, node capacity and placement strategy |
| `tensor_artifact_classes.h` | Artifact classes, lifecycle and artifact metadata |
| `tensor_infrastructure.h` | Node/infrastructure management interfaces |
| `tensor_storage_strategy.h` | Quantization assessment, memory mapping and storage strategy APIs |
| `tensor_training_coordinator.h` | In-process training-job coordinator and worker callback interface |

These are declarations, not a guarantee that every strategy or integration is
enabled in a production deployment. Consult the corresponding header and the
module CMake source list for current details.

`GraphSummaryProjectionCodec` accepts only its explicit
`themis.tensor.adapter-similarity/v1` wire format. It does not interpret
arbitrary tensor bytes; successful decoding produces advisory adapter
candidates that still require `GraphTruthValidator` evidence.

The public types described here remain in `themis::distributed_tensor`.
Source-private manifest/class definitions and summary-first planner types in
`src/distributed_tensor/include/` use the separate
`themis::distributed_tensor::detail` namespace and are not substitutes for
these public interfaces.

**Integrity caveat:** The module CMake target uses the root-level
`src/distributed_tensor/integrity_verification.cc` uses OpenSSL EVP SHA-256
when OpenSSL Crypto is available and fails closed otherwise. Its versioned
receipt format binds the artifact ID, manifest content hash/version, and
declared shard digests, not all metadata or raw shard bytes. Callers must use
`verify_shard()` to check raw bytes; neither operation authenticates a
producer. `ArtifactManifest::compute_manifest_hash()` remains a separate
non-cryptographic checksum. The nested
`src/distributed_tensor/src/integrity_verification.cc` implementation is not
part of the target.

**Training contract:** `TensorTrainingCoordinator` runs callbacks
synchronously in-process and permits only one active `runNextJob()` call.
Its public operations are synchronized while the object is alive; callbacks
run without the coordinator mutex. Cancellation marks queued or active work
immediately but cannot interrupt a callback already in progress. A job keeps
the worker registrations captured when execution starts, so replacing a
worker affects only later jobs. The caller must keep the coordinator alive
until all concurrent operations return. This is not networked or distributed
worker execution. The synchronization member changes the public class layout;
consumers must rebuild and the coordinator is no longer copyable or movable.

## Minimal API example

```cpp
#include "distributed_tensor/artifact_manifest.h"

themis::distributed_tensor::ArtifactManifest manifest(
    "artifact-1", themis::distributed_tensor::ArtifactClass::PRIMARY);
manifest.set_version("v1");
```

## Build

The module CMake target is `themis_distributed_tensor`; its configured public
headers are listed in `src/distributed_tensor/CMakeLists.txt`. The repository
does not define the previously documented `themis-distributed_tensor` target
alias or the sample `createDistributedPlanner()` API.

After configuring a repository build with this module enabled:

```sh
cmake --build <build-dir> --target themis_distributed_tensor
```

## C++ standard

The public `tensor_storage_strategy.h` includes `<span>` and exposes
`std::span`, so consumers of the installed headers require C++20. The
`themis_distributed_tensor` CMake target declares `cxx_std_20` as a `PUBLIC`
compile feature, which propagates the requirement to CMake consumers linking
that target.

## Related documentation

- [`../../src/distributed_tensor/README.md`](../../src/distributed_tensor/README.md)
- [`../../src/distributed_tensor/ARCHITECTURE.md`](../../src/distributed_tensor/ARCHITECTURE.md)
- [`../../src/distributed_tensor/ROADMAP.md`](../../src/distributed_tensor/ROADMAP.md)
