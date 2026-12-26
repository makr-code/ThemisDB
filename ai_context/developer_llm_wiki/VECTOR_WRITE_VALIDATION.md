---
Author: "ThemisDB Team"
Created: "2026-11-24"
Last Updated: "2026-12-13"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/index/vector_index.h; src/index/vector_index.cpp; src/index/detail/vector_write_validation.h; include/index/vector_auto_buffer.h; src/index/vector_auto_buffer.cpp; tests/index/test_vector_write_validation.cpp; include/index/ann_index.h; src/index/ann_index.cpp; include/ingestion/ingestion_manager.h; src/ingestion/ingestion_manager.cpp; include/ingestion/ingestion_sinks.h; src/ingestion/ingestion_sinks.cpp; src/ingestion/API.md; tests/ingestion/test_ingestion_filesystem_workflow_publication.cpp; tests/ingestion/test_ingestion_legal_domain.cpp; src/index/ROADMAP.md"
---

> Exact model backend not verifiable from final document text alone.

# Vector index write validation

`VectorIndexManager` rejects missing, non-finite and dimension-mismatched
vectors on direct and owned batch writes. External WriteBatch and MVCC
add/update/delete overloads instead reject every mutation before staging;
their wrappers lack commit-aware cache publication. Rotated writes ultimately
use the direct path. Invalid updates are rejected before their write.
Direct, rotated and non-empty owned batch writes also reject any selected
field other than `embedding`, regardless of encryption or quantization; empty
batches remain no-ops. This is not a migration of previously stored records.
Manager-owned `addBatch` writes to the cache and active HNSW or
ScaNN L2 backend after its storage commit. Other alternative ANN backends and
metrics are rejected before the batch commits. An ANN batch publication failure
blocks this manager's searches, statistics, point reads and snapshot saves; it
does not undo storage or fence other managers and raw writers.
Owned adds retain validated vectors before commit, increasing peak batch memory
but avoiding a second entity extraction after the commit.
ScaNN direct encrypted writes commit before ANN publication. Its direct and
owned-batch deletes require verified label mappings; externally managed ANN
writes and other ANN backend deletions are rejected before staging.
An exception while publishing an owned or direct write leaves this manager's
cache marked inconsistent; cache-dependent searches, statistics, point reads,
writes, snapshots and quantizer training are rejected, and `getVectorCount()`
throws. The error reports whether the write committed or remains in the
encrypted buffer. This is manager-local and is not a recovery mechanism.
Rejected external calls return an error with `write_staged=false` and leave the
supplied batch/transaction and manager unchanged.
The HTTP vector batch endpoint uses an owned batch: invalid inputs are counted,
whereas malformed or unreadable metadata-encryption policy and encryption
preparation failures reject the request before the batch write. A post-commit
publication failure returns HTTP 500 even though the batch may be durable.
Earlier buffered encrypted writes may have committed; other managers and raw
writers are not fenced.
Owned `updateBatch` and `removeBatch` commit storage before cache/backend
publication. All owned batches first commit any pending direct encrypted
writes; a later batch failure does not undo that earlier commit. Owned `addBatch` and
`updateBatch` encrypt their selected vector fields when enabled. No vector
mutation is staged through external batches or transactions, including when
HNSW is disabled. This avoids publishing uncommitted values but is a
fail-closed restriction, not a transaction-aware commit integration.
Writers reject malformed or unreadable
vector encryption configuration before mutation; configuration changes are not
synchronized across transactions or other managers. The public encryption
configuration getter and setter throw on invalid or unreadable configuration;
the setter also throws if its write fails. An absent setting is disabled, and
changing it does not migrate stored vectors. Backend publication remains
nontransactional:
reported publication failures occur after storage commit, and retries are not
guaranteed safe. The generic ANN interface has no deletion or guaranteed
replacement operation. ScaNN `add` replaces the same label before or after
training, including leaf reassignment and PQ recoding. Each insertion scans
existing labels, and successful manager batch status still does not establish
ANN consistency. ScaNN refuses to save untrained or mixed buffered/trained
state; its successful saves are neither atomic nor storage-generation bound.
Manager shutdown reports alternative ANN save failures; success does not
establish a generation-consistent snapshot. Failed lazy training preserves
buffered vectors and reports an error. ScaNN replaces the index after a
successful rebuild or a complete validated binary load; failed or numerically
overflowing training and malformed or truncated
loads leave the old state intact. Load validation does not bind the snapshot to
storage or model identity, and loaded searches do not use PQ codes. The manager rejects zero ScaNN leaf
counts, zero PQ subspaces and PQ bit counts outside 1–8.
ScaNN manager initialization refuses existing matching storage or unbound
snapshot artifacts; no verified ScaNN manager restore is available. Unscoped
storage rebuild and incremental reindex are rejected for every backend.
`initScoped()` supports exact-prefix snapshot rebuild only; scoped incremental
reindex remains unsupported. Prefix ambiguity may reject nested namespaces,
and neither check fences other managers or raw writers.
SQ8 writes replace the selected vector field, preserving other fields, and
`BaseEntity` decodes the resulting binary payload. This does not resolve the
separate cache and restore limitations described below.
Nonzero vectors with maximum magnitude below 127 times the smallest positive
normal float are rejected explicitly before staging or committing; zero vectors
and maximum finite floats are supported. This avoids flush-to-zero corrupting
the persisted scale.
On a cache miss, point lookup reads encrypted, SQ8 and plaintext vectors from
storage without populating the cache; it does not establish a complete index,
transactional visibility or namespace ownership.

HNSW publication failures invalidate this manager's HNSW state and subsequent
searches and aggregate statistics fail rather than use that state; point
lookup logs the error and returns no vector. External vector mutations are
rejected before staging and therefore do not invalidate HNSW. Unscoped HNSW
initialization rejects existing matching vectors and unbound snapshot
artifacts; unscoped save, load, rebuild, and reindex remain rejected until a
verified generation and storage contract exist. The separate scoped manager
path accepts only its exact v2 namespace and validates it from a snapshot
before publishing state. These guards do not fence other managers or raw
writers.

Non-HNSW allowlist KNN and radius searches use checked point reads for cache
misses, including encrypted and SQ8 payloads. Missing keys are skipped; read
or decoding errors fail the search without partial results. The reads do not
populate the cache or establish a multi-key snapshot. Raw storage writes and
other managers can still make cached values stale.

`VectorAutoBuffer` accepts operations into a buffer before storage commit.
Adds and updates reject custom vector fields before enqueue in all compression
modes. If the configured field changes while operations are queued, flush
retains queued writes until the field is restored; removes remain allowed.
Its scalar quantization modes reconstruct dimension-preserving float vectors;
they are lossy preprocessing, not compact storage. Non-finite inputs remain
unmodified so the index can reject them.
Its configured memory limit bounds the estimate for queued operations across
add, update and remove; it excludes other entity fields and allocator overhead.
If an operation would exceed the limit, an oversized operation is rejected,
or a capacity flush is attempted first. On flush failure the new operation is
not enqueued, while earlier operations may already have committed.
Flush batches adjacent operations of the same type in enqueue order and removes
each successfully reported batch from the queue before attempting the next.
On failure, the failed batch and subsequent operations remain queued; earlier
successful batches are not rolled back. Enqueue success is not a durable
write acknowledgement or evidence of ANN visibility. Size-triggered flush
failures return an error: the submitted operation is retained for retry, may
already have committed, and can be retried asynchronously. Callers must not
enqueue it again. If backend publication fails after a storage commit, the
retained batch can be replayed; that retry is not guaranteed safe. The batch
paths' existing cache, commit and failure-reporting limitations still apply.
`flushWithStatus` reports a failed batch or lock timeout separately from its
successful-prefix count. The HTTP and binary buffer handlers report vector
flush failures rather than treating a zero count as success. These results do
not establish ANN consistency.

These are input checks, not a durable model-identity or dimension contract.
Unlabelled requests remain unprotected; HTTP rejects explicit `model_id`.
External manager batch and transaction mutations are rejected before staging;
other managers and raw database writers are not synchronized. Cache state is
not a storage generation, a power-loss
guarantee, or proof of completeness after restart. Save/load, restart and
reindex do not establish protected
generations. Do not adopt or relabel unknown stored vectors as a migration.
See `src/index/ROADMAP.md` and `tests/index/test_vector_write_validation.cpp`.

The normal ingestion `VectorIndexSinkAdapter` additionally requires an
explicit typed tenant and target-collection context. It takes the logical PK
from the constructed vector entity, encodes the existing TVOWN v1 tuple, and
sets `vector_ownership` on that same entity before manager persistence. Focused
RocksDB-backed ingestion tests reject missing context before writes, decode the
stored field, and distinguish two collection encodings for the same PK. This
is used by the bounded filesystem workflow publication route only when the
host explicitly configures a persistent vector sink and matching owner context;
dry-run bypasses publication. Connector-only filesystem ingestion remains
extraction/counting only, and other connector types are not wired to this
route. No default tenant source is provided.

The explicit filesystem workflow can publish into a manager that the host has
already initialized with `initScoped()` and a complete generation contract.
Focused recovery coverage now proves the exact length-prefixed v2 key, no
legacy `vec:` key, exact TVOWN ownership and search after destruction, database
reopen and scoped rebuild. This is evidence for explicit host configuration
only: neither the adapter nor the connector derives scope from chunk IDs,
source metadata, file paths or index names. The path is not wired into
`main_server` or other connectors.

`VectorIndexManager` direct and manager-owned batch add/update paths enforce a
same-key overwrite guard: if either stored/pending or incoming entity has
`vector_ownership`, both must decode as valid TVOWN v1 values and have the exact
same `(tenant_id, collection, logical_pk)` identity. Corrupt/unknown values,
legacy/unowned-to-owned adoption, and owned-to-unowned downgrade are rejected
before the attempted write reaches storage/cache/ANN publication; unowned to
unowned replacement remains supported. Pending encrypted writes are included
in the check. This compares metadata; it neither proves arbitrary callers'
owner context is trusted nor establishes durable system-wide isolation. The
check is local to one manager instance and does not fence another manager or
raw storage writer.
Restore, rebuild, delete, raw storage writes, readers and ANN candidate
generation remain outside this guard, and no existing entities are migrated.
The adapter writes the vector before its source row, so a rejected ownership
change leaves the old source row untouched. The two storage writes are not
transactional: a source write failure is reported but does not roll back an
already committed vector. The adapter's local `findByChunkId()` cache reflects
that committed vector even when source materialization fails.

## Bounded scoped vector-manager slice

`VectorIndexManager::initScoped()` binds a manager to typed tenant and
collection identity plus a separate logical index name. It stores keys under
the versioned, length-prefixed `v2:vec:` namespace; existing unscoped `vec:`
records are never adopted or read as fallback. Scoped writes require exact
TVOWN v1 ownership. Startup and `rebuildFromStorage()` validate the exact
namespace from one RocksDB snapshot before replacing manager-local cache and
built-in HNSW state. Reads, deletes, and candidate generation use that manager's
namespace. Writes and recovery reject encrypted, SQ8, or lossless-compression
representation fields, including records that also contain a plaintext
embedding. Alternative ANN backends and `incrementalReindex()` remain
unsupported. Scoped snapshot save/restore is limited to a complete generation
contract and the storage-authoritative JSON format described below. A wrapper-local lease rejects
overlapping generic writes, previously staged mutations and a second
same-namespace manager. The lease covers the descriptor, vector prefix and
generation key and prevents close/reopen or checkpoint/backup replacement while
active. Separately, the database-directory lock rejects a second cooperating
wrapper/process for the same directory; bypasses, aliases and network/cluster
filesystem semantics remain unproved.

Focused RocksDB evidence now covers backup restoration after the lease is
released: restore is refused while a scoped manager remains active, then
rebuilds the exact schema-v2 manifest count/digest, generation sidecar and
two-record scoped search state. It separately covers immutable scoped JSON
snapshot publication and storage-authoritative load. This does not verify
orchestrator-level restore or ANN binary persistence.

The descriptor is atomically created with a versioned `:generation` sidecar at
zero. Each successful scoped direct mutation or manager-owned batch advances it
once in the same transaction/write batch and updates the schema-v2 manifest
entry count and SHA-256 content digest atomically; rejected writes and empty
batches do not. The manifest's `VectorGenerationContract` binds model ID/hash
and dimension, chunk profile ID/hash, index schema and ANN backend. The
explicit API requires all fields and rejects mismatches. The legacy overload
creates a coherent unbound/default v2 contract, while partial caller-supplied
contracts are not persisted. Startup and rebuild read descriptor, generation
and records from one snapshot and validate count/digest. Schema-v1 manifests
with a sidecar, malformed, unsupported, orphaned or descriptor-only state fail
closed without migration. `scoped-ann-snapshot.json` binds the complete
contract, scope, logical index, ANN parameters, generation, manifest count and
digest, plus every PK/storage hash under one deterministic payload checksum.
The destination must not exist and is never overwritten. Load requires an
initialized manager, checks the exact current RocksDB state and rebuilds
cache/HNSW only from storage; no snapshot vector or ANN binary is authority.
Power-loss directory durability, multi-process/cluster coordination and a
general backup/restore contract remain open.
The server host now prevalidates every non-empty
`vector_index.scoped_collections` entry before opening RocksDB, requires all
model/chunk/schema/backend fields, requires dimension agreement, and requires
the backend name to match the current build (`hnsw` or `brute-force`). Startup
uses the contract-bearing `initScoped` overload and retains those managers for
the process lifetime. `ScopedVectorWriterRegistry` now also implements the
read-side exact resolver used by gRPC `VectorSearch`; resolution accepts only
server-verified tenant plus authorized collection and never selects a client
index name or falls back to the global manager. Absent scoped configuration
therefore makes vector RPC resolution fail closed.
`test_vector_write_validation_IndexFocusedTests` passed 1/1 in the Windows
Debug isolated build on 2026-12-11. The optional CPU backend uses
`THEMIS_ENABLE_HNSW=ON` (default OFF), maps to the vcpkg `hnsw` feature before
toolchain installation, rejects GPU coexistence, and fails configuration if
hnswlib is unavailable. The Windows Debug HNSW-isolated build compiled the
focused target with `THEMIS_HNSW_ENABLED`; the same CTest passed 1/1, including
scoped-manager HNSW activation assertions.

The same host-owned registry also defines Batch B8's administrative inventory
provider. `inventorySnapshot()` is immutable and generation-bound; each
successful register/unregister and clear advances the source generation.
`VectorIndexInventoryOperation` is a separate MCP operation, not an extension
of tenant `vector_index_list`: it requires network `admin` admission plus an
AuthMiddleware `vector:index:inventory` fence before registry access, checks
every exact manager binding, and reports complete/partial/failed source state.
Its sole continuation cursor is opaque, expiring, principal/tenant/credential/
generation-bound and owns a fixed server limit; caller offsets are rejected.
Inventory publication never probes ANN readiness and never falls back to a
legacy/global manager, secondary indexes or inferred scope.

This enables gRPC `VectorSearch`, `FilteredVectorSearch`, and bounded dense
`HybridSearch` through the exact configured scoped manager. Dense
`HybridSearch` rejects document hydration and still does not select a client
index or search multiple collections.
TVOWN alone is metadata, not candidate isolation; the resolver's isolation
comes from the manager-bound scoped namespace.
`VectorBatchEncryption.PersistedOwnershipGuardRejectsCrossOwnerOverwriteAfterReopen`
closes and reopens RocksDB, constructs a new manager, and verifies that a
cross-owner overwrite is rejected without changing the stored entity while a
same-owner overwrite remains accepted. This proves persisted metadata comparison
only; it does not restore cache/ANN state, establish complete storage-generation
completeness, or provide general restart/recovery guarantees. Migration and
candidate-generation isolation remain unproved.

Unscoped non-HNSW rebuild and incremental reindex reject the operation without
changing the cache. Scoped rebuild is separately supported only with exact
namespace ownership and snapshot validation. Fixing the old scan prefix alone
is unsafe for ambiguous colon-containing namespace/key combinations.
Alternative ANN rebuild/restore consistency remains unverified.

For unscoped managers, the overwrite guard does not address conflicting
`embedding_encrypted`, `embedding_q`, or lossless-compression metadata supplied
in an entity; read paths can prefer those fields over plaintext `embedding`.
Scoped managers reject those representation fields. Unscoped empty-cache KNN
uses the canonical `vec:<object>:` prefix, but an ad-hoc scan does not establish
a coordinated storage generation or fence raw writers and other managers.
