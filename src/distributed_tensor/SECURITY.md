# Distributed Tensor Module Security Notes

**Last Updated:** 2026-12-06
**Source level:** Level 1 — module implementation
**SOT domain:** security
**Canonical references:** `include/distributed_tensor/integrity_verification.h`, `include/distributed_tensor/distributed_planner.h`, `include/distributed_tensor/graph_summary_projection.h`, `include/distributed_tensor/shard_rpc_fragment_fetcher.h`, `include/sharding/shard_rpc_client.h`, `include/sharding/shard_rpc_server.h`, `proto/sharding/shard_rpc.proto`, `include/distributed_tensor/tensor_storage_strategy.h`, `src/distributed_tensor/integrity_verification.cc`, `src/distributed_tensor/CMakeLists.txt`, `src/sharding/shard_rpc_client.cpp`, `src/sharding/shard_rpc_server.cpp`
**Related:** Issue #7341

<!--
AI_Used: true
AI_Models: unknown
AI_Contributor: GitHub Copilot Coding Agent
Human_Review: false
Human_Author: unknown
Exact model backend not verifiable from final document text alone.
-->

## Scope and evidence boundary

The public API declares artifact-integrity verification, retrieval planning,
and storage-strategy interfaces. The storage-strategy header explicitly
describes the handled tensor data as advisory and says it must not override
graph-verified query results. The planner header exposes graph-validator and
fallback-related interfaces.

## Integrity implementation limitation

The active module target's CMake source list includes
`src/distributed_tensor/integrity_verification.cc`. It now uses OpenSSL EVP
SHA-256 when OpenSSL Crypto is found at configure time and fails closed when
that dependency is unavailable. Only SHA-256 is accepted; unsupported
algorithms, malformed digests, missing shard digests, duplicate shard IDs, and
legacy demonstration-hash receipts are rejected. Receipt inputs use a
versioned domain tag, length-prefixed fields, and sorted shard IDs.

The receipt binds the artifact ID, manifest content hash and version, and
declared shard digests—not all manifest metadata or the shard bytes themselves.
Callers must use `verify_shard()` to check raw bytes. Neither operation
authenticates who produced the data or receipt. The separate nested
`src/distributed_tensor/src/integrity_verification.cc` remains outside the
module target; its separate EPIC-3 test and benchmark compile it only when
OpenSSL Crypto is found. `ArtifactManifest::compute_manifest_hash()` is a
separate non-cryptographic checksum and is not an integrity or authenticity guarantee.
The SHA-256 changes and their regressions have not been built or tested in this
task, so production security properties remain unverified.

The training coordinator is also limited: `TensorTrainingCoordinator` invokes
registered `ITensorTrainingWorker::processShard` callbacks synchronously
in-process. It does not implement network transport or distributed worker
coordination.

The optional `ShardRPCFragmentFetcher` path uses bounded gRPC streaming over
verified mTLS. The client checks the configured peer ID and DNS SAN, stream
identities and sequence, a single final frame, size/digest metadata, and the
requested byte/deadline limits. The adapter then recomputes SHA-256 and compares
the bytes with the trusted manifest digest. This detects mismatch against that
manifest; it does not authenticate the manifest producer or grant authorization
to its contents.

The server requires an explicit X.509 identity-to-principal-and-tenant binding
and an explicit local shard ID. Each principal is restricted to one configured
tenant, and the startup publisher must use the exact principal/tenant pair.
When
`sharding.tensor_fragment_rpc.enabled` is set, `main_server.cpp` supplies a
thread-safe RocksDB reader backed by `ShardArtifactFragmentStore`. Its key is
the versioned `(principal_id, shard_id, artifact_id)` tuple, separate from
`TensorNetworkStorageEngine` field keys. The store checks size metadata before
loading payload bytes and verifies the stored SHA-256; the manifest-bound
adapter performs the final comparison against the trusted manifest. The
principal-to-tenant mapping is static operator-managed host policy, not a
dynamic authorization service. Publishers must persist bytes before
advertising the matching placement. Missing TLS credentials, tenant IDs, or
identity bindings fail startup closed. The host integration was built and a
local minimal-profile startup smoke exercised publication, but production
configuration, graceful shutdown, and power-loss behavior remain unverified.
`LocalProjectionPublisher` requires a trusted caller to supply an authenticated
tenant, tenant-bound principal, authoritative shard/node and summary provenance.
The manifest record explicitly identifies `source_kind` as
`operator_snapshot_label` and `source_revision` as `none`; this is an operator
label contract, not an exact backend/source revision claim. Publication uses
one synchronous RocksDB transaction for the payload fragment, local manifest
record and remote-readable manifest fragment. Identical retries remain
idempotent, mismatched immutable state fails the batch, and `revoke()` writes
a durable revocation for the payload and manifest-fragment IDs.
Local and mTLS reads stop serving revoked IDs after commit. Revocation does not
erase existing copies held by consumers and is not propagated cluster-wide.
The store also persists a first-publication timestamp with the immutable
fragment/manifest batch. `ListTensorArtifacts` derives principal and tenant
authorization from the verified client certificate binding, scans a bounded
tenant/shard catalog, and filters stale or durably revoked entries. The
consumer-selected age window is bounded to 365 days; `loadRemote()` defaults
to 24 hours. An identical replay does not refresh the timestamp, and older
records without a catalog timestamp are not discoverable. This timestamp
measures local publication age only: it is not a source revision, proof of
backend snapshot consistency, or producer-authenticity guarantee. Revocation
is local to the serving store and does not invalidate already-held copies or
propagate cluster-wide.
`loadRemote()` binds the record to the configured mTLS peer and validates its
content-bound artifact ID and expected tenant, principal, shard and node. It
first requires catalog membership within the requested freshness window, then
verifies the fetched projection's digest, scope and candidate keys. It does
not authenticate the original producer or establish exact source freshness;
the catalog's age is only local publication time. The publisher
checks the scope tenant prefix and requires each candidate key to match its
tenant, domain and base-model fields; these checks do not establish provenance
or caller authorization.
`publishFromGraph()` also checks query metadata from the tenant-scoped graph
snapshot; the graph, scoring callbacks, principal binding, freshness and
exclusion of concurrent graph mutations remain trusted host responsibilities.
The Linux mTLS test suite passed 8/8 directly and 1/1 in CTest on retry. Its
fixture case composes the RocksDB fragment reader and manifest-bound adapter,
including wrong-digest and unbound-client rejection; it does not verify
production host startup composition.

Graph validation accepts only the bounded, versioned
`themis.tensor.adapter-similarity/v1` projection. The decoder rejects unknown
versions, malformed or non-canonical payloads, oversized fields, invalid
UTF-8/control characters, and non-finite or out-of-range scores. The planner
also checks request/result identity and the fetcher's manifest-digest
verification claim, merges only matching scopes, and requires validated
evidence meeting the configured graph-score threshold with supporting graph
nodes. Arbitrary tensor payloads and transport success alone never establish
graph truth.

This boundary still depends on a trusted manifest and a conforming fetcher;
the format does not authenticate its publisher or authorize graph assertions.
An opt-in `main_server` startup publisher emits one configured projection from
persisted tenant adapters. Exact backend snapshot consistency, continuous
refresh, and cluster-wide revocation propagation remain open. Windows Debug
catalog tests passed 6/6; Linux gRPC catalog validation and production host
lifecycle remain unverified. These controls are not production guarantees.

More generally, declarations do not establish that every runtime path enforces
advisory-only behavior or that the module has passed a security review. The
test configurations include integrity-related sources, but no tests or
security checks were executed for this implementation task.

## Risks to validate

- Verify integrity checks against corruption, malformed manifests, and
  inconsistent shard metadata.
- Verify that advisory tensor data cannot override authoritative graph results
  on every consuming path.
- Verify behavior when the graph validator or fragment fetcher is absent or
  reports failure.
- Validate recovery and concurrency behavior under fault injection before
  making availability or fail-closed guarantees.

## Current status

Security properties and production guarantees remain unverified. No tests,
security scans, or runtime experiments were run for the SHA-256 change.
Historical security and phase-gate reports are not current validation evidence
unless their referenced artifacts are checked.

## References

- [`../../include/distributed_tensor/integrity_verification.h`](../../include/distributed_tensor/integrity_verification.h)
- [`../../include/distributed_tensor/distributed_planner.h`](../../include/distributed_tensor/distributed_planner.h)
- [`../../include/distributed_tensor/tensor_storage_strategy.h`](../../include/distributed_tensor/tensor_storage_strategy.h)
- [`ROADMAP.md`](ROADMAP.md)
