---
Author: "ThemisDB Team"
Created: "2026-10-30"
Last Updated: "2026-12-26"
Status: active
AI_Used: true
AI_Models: unknown
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: level1
SOT_Domain: api-contract
Canonical_Sources:
  - "include/index/ann_frontdoor.h"
  - "src/index/ann_frontdoor.cpp"
  - "include/index/vector_index.h"
  - "src/index/detail/vector_write_validation.h"
  - "include/index/vector_auto_buffer.h"
  - "src/index/vector_auto_buffer.cpp"
  - "tests/index/test_vector_write_validation.cpp"
  - "include/index/gpu_vector_index.h"
  - "include/index/index_manager.h"
  - "include/index/index_manifest_v1.h"
  - "include/index/index_error_codes.h"
  - "include/index/secondary_index.h"
  - "include/index/index_list_read_operation.h"
  - "include/index/index_list_read_endpoints.h"
  - "include/index/vector_index_list_read_operation.h"
  - "include/server/scoped_vector_writer_registry.h"
  - "include/index/inverted_index.h"
  - "src/index/secondary_index.cpp"
  - "src/index/index_list_read_operation.cpp"
  - "src/index/vector_index_list_read_operation.cpp"
  - "src/index/endpoints/mcp_index_list_read.cpp"
  - "src/index/endpoints/mcp_vector_index_list.cpp"
  - "src/index/inverted_index.cpp"
  - "tests/index/test_secondary_index_generation.cpp"
  - "tests/index/test_secondary_index_staged_writes.cpp"
  - "tests/index/test_ann_frontdoor.cpp"
  - "include/index/property_graph.h"
  - "src/index/property_graph.cpp"
  - "tests/graph/test_property_graph_batch_key_guard.cpp"
Related: "Issue #7125; DOC-WEEKLY-2026-44"
---

Exact model backend not verifiable from final document text alone.

# Index API reference

`PropertyGraphManager::deleteNode()` validates node, edge and reciprocal
adjacency records using one storage snapshot before committing its cascade.
It rejects inconsistent scanned records, but callers must exclude concurrent
graph writers; legacy key ownership is not established by this check.

PropertyGraph edge writes reject empty required edge identifiers/endpoints and
the `:` key separator in graph ID, edge ID, endpoints or optional type. The
batch form rolls back if any record is invalid. `deleteEdge()` validates the
stored edge identity and key components before enqueuing deletion, while
`deleteNode()` rejects ambiguous caller graph/node components. These are
fail-closed guards against creating or acting on ambiguous keys; they do not
repair legacy records or fence concurrent, raw-storage or old-binary writers.

## Explicit fresh Developer DB graph-key mode

`GraphIndexManager` defaults to the existing legacy storage mode. Hosts may
explicitly select `GraphIndexManager::StorageMode::FreshV2` with
`storage.graph_storage_mode: "fresh-v2"` or
`THEMIS_GRAPH_STORAGE_MODE=fresh-v2`. This mode is v2-only for GraphIndex edge
documents and outgoing/incoming adjacency:

- separator-bearing edge and endpoint identifiers are length-prefixed;
- no legacy key is interpreted as a v2 key and no legacy fallback is used;
- first activation accepts only an entirely empty RocksDB database and writes
  the `themis:graph-storage-mode=fresh-v2` ownership marker;
- restarts accept the marked database and reject detected legacy graph keys;
- `PropertyGraphManager` is unavailable on a marked v2 database;
- FreshV2 stores edge topology only, so legacy graph-node property documents
  are never read and MCP reports node-property lookup as unsupported.

This is not a migration, dual-read, compatibility or rollback facility. An
unmarked non-empty database fails constructor/startup clearly and must be
created as a separate fresh Developer DB.

## Bounded graph traversal provider

`GraphIndexManager::boundedBfs()` publishes the discovered BFS parent relation
without changing its existing node/depth fields: every non-root node now names
its exact parent vertex and edge, while `edges` contains the corresponding
decoded edge ID, endpoints and graph scope. `boundedShortestPath()` performs a
direct hop-bounded breadth-first search under one RocksDB snapshot and the
selected Legacy or FreshV2 storage contract. It validates exact start/target
node documents, stops immediately when the target is discovered, and returns
edge records in path order.

Both providers enforce vertex, edge, timeout and work-meter bounds during
storage access. Limit or cancellation failures do not publish partial results.
New callers may classify failures through
`Status::boundedTraversalError()` while continuing to inspect the unchanged
`ok` and `message` fields. Neither bounded provider calls the unbounded
Dijkstra/BFS APIs or crosses storage modes.

## Purpose and reader

This page is for developers calling public interfaces declared under
`include/index/`. It summarizes the currently declared module contracts.
Declarations and implementation take precedence over a generic `IIndex`
summary or a stale contract narrative when they disagree.

## `SecondaryIndexManager::Status`

`SecondaryIndexManager::Status` preserves the original typed storage error in
`storage_error` when storage I/O, iterator, corruption, backend, timeout, or
database lifecycle failures cross the index boundary. New consumers must:

- check `ok` before using paired results;
- map `Outcome::Unavailable` to service-unavailable/retryable behavior;
- treat `Outcome::Failure` as an operation or data error;
- keep forwarding `storage_error` code/context rather than reconstructing the
  failure from `message`.

Index scans discard accumulated results on storage failure. MVCC equality reads
use the transaction's isolation model and merge only that transaction's staged
overlay. Secondary-index primary keys are decoded from the exact index prefix:
everything after that prefix is the raw primary key, so `:` and `%` remain part
of the key rather than being reparsed as separators. TTL keys use the fixed
20-character timestamp field followed by the same raw primary-key suffix.
TTL delete paths merge the transaction iterator's committed/staged view and
preserve typed iterator errors. Savepoint rollback restores the transaction's
secondary-index overlay together with the RocksDB savepoint.

Malformed matching committed or staged keys are corruption failures. The
addition of `Outcome::Unavailable` and `storage_error`, plus the typed
`::themis::Error` member, changes the rebuilt `Status` C++ object layout;
applications linking ThemisDB as C++ code must be rebuilt together with
matching index headers and libraries.

## `AnnFrontdoor`

Declared in [`ann_frontdoor.h`](../../include/index/ann_frontdoor.h).

- `registerBackend(scope_id, backend, kind)` installs a non-null `IAnnIndex`;
  null is rejected with `std::invalid_argument`. Registration and scope
  registration must complete before concurrent queries.
- `registerVectorIndexManager()` requires a non-null pointer. A null tiered
  manager is allowed and disables tier routing.
- `planStrategy()`, `planRetrieval()`, and `explainStrategy()` expose the
  planned route; planning is not a guarantee of implementation availability
  or target recall/latency.
- `search(query_vector, dim, k, context)` rejects a null pointer or `dim == 0`
  with `std::invalid_argument`. `k <= 0` selects `Config::default_k`; if that
  is still invalid, search returns an empty result carrying configuration
  error fields. Results include route/fallback metadata and distributed shard
  counts.
- Search caps the result count at `k` and removes negative and NaN distances.
  Consumers must still check errors/degradation and partial-result metadata.
  Positive infinity is not filtered by the current validation code.

The declared strategies are HNSW, ScaNN, DiskANN, distributed, and flat brute
force; scope kinds include Generic, Adapter, Package, ShardSummary, Document,
Chunk, and Entity. Config defaults are source-defined in the header and are
not deployment SLAs.

## `VectorIndexManager`

Declared in [`vector_index.h`](../../include/index/vector_index.h). It
initializes an entity namespace with a dimension and `L2`, `COSINE`, or `DOT`
metric. Main operations include direct and manager-owned entity add/update/remove
plus external WriteBatch and transaction overloads that currently reject
mutations, `searchKnn()`, radius and filtered searches,
incremental reindex, storage rebuild, explicit save/load, statistics, and
shutdown. Check the returned `Status` (or status/statistics pair); do not
assume an error leaves a newly requested state available.
If cache publication fails after a direct or owned-batch write, the manager
rejects further cache-dependent operations; `getVectorCount()` throws. Storage
may already be committed, or a write may remain staged in an encrypted buffer
or an owned batch. The manager's external WriteBatch and MVCC add/update/delete
overloads now return an error before staging because their wrappers have no
commit-aware cache publication contract; the supplied batch/transaction and
manager remain unchanged. `write_staged` is false for these rejected calls.
This fail-closed boundary does not fence raw storage writers or other managers.
The direct overloads remain supported.
For `initScoped()` managers, explicit `saveIndex()`/`loadIndex()` support is
limited to the single-file `scoped-ann-snapshot.json` format and a complete
generation contract. A scoped save requires a previously absent target
directory and never overwrites it. Load requires an initialized manager and
accepts the snapshot only when scope, index parameters, backend, complete
contract, generation, manifest count/digest and every current PK/storage hash
match. The snapshot contains no ANN binary or authority vectors; load rebuilds
the cache and built-in HNSW state from current RocksDB content. Legacy
`meta.txt`/`index.bin` and unscoped HNSW restore remain rejected.
Direct, rotated and non-empty owned batch adds/updates require the vector
field name `embedding`; other names are rejected before mutation, including
when encryption or quantization is enabled. Empty owned batches remain no-ops.
`VectorAutoBuffer` rejects custom field adds/updates before enqueue in every
compression mode. If configuration changes to a custom field while writes are
queued, flush retains them until a supported configuration is restored; removes
remain independent of the field. This guard does not repair previously stored
custom-field records or establish complete search visibility after restart.
Unscoped empty-cache full-scan KNN uses the canonical `vec:<object>:` storage
prefix. Scoped managers do not use an ad-hoc storage scan for query candidates.
Radius-count estimation reports a count or sampling failure instead of
returning an empty estimate.
HTTP batch insert uses a manager-owned batch instead of external staging.
For unscoped managers, `rebuildFromStorage()` and `incrementalReindex()`
currently return an error without modifying the index: the legacy stored key
format cannot prove namespace ownership or a coordinated generation.

`initScoped(identity, objectName, ...)` is a separate, manager-bound API for
tenant/collection isolation. It encodes `tenant_id`, `collection`, the separate
logical index name, and logical PK as length-prefixed components in a
versioned `v2:vec:` physical key. This top-level prefix is disjoint from legacy
`vec:<object>:<pk>` keys. Delimiter bytes therefore do not create
aliases, and v1 `vec:<object>:<pk>` records are never read as fallback.
Scoped direct and manager-owned batch writes require strict TVOWN v1 metadata
whose tenant, collection and logical PK match the configured identity and
entity. A versioned namespace descriptor binds the tenant, collection, logical
index, dimension and metric. Its `:generation` sidecar is created atomically
with the descriptor at generation zero; each successful scoped direct or
manager-owned batch mutation advances it once in the same RocksDB transaction
or write batch. Empty batches and rejected writes do not advance it. Existing
scoped data without a v2 manifest, schema-v1 manifests (even with a sidecar),
or manifests without a valid generation are rejected rather than adopted or
migrated. Schema v2 atomically stores `entry_count`, `content_sha256`, and a
`generation_contract`; every successful scoped direct or owned-batch mutation
updates the records, generation and manifest together. Startup and
`rebuildFromStorage()` validate manifest, generation and the exact v2 prefix
from one RocksDB snapshot, including count, deterministic digest, keys,
entities, owner tuples, dimensions and finite vector values. Rebuild also
rejects a generation changed since this manager initialized.
Point reads and deletes use the same physical namespace; deletes also validate
the stored owner record. The cache and built-in HNSW are manager-local, so
candidate generation begins within that one namespace. An active scoped manager
holds a `RocksDBWrapper`-local lease over the exact vector prefix, descriptor
and generation key. Generic overlapping writes and a second same-namespace
manager are rejected at staging or commit, including previously staged
mutations. Close, reopen and checkpoint/backup restore are refused while that
lease remains active. The separate RocksDB directory ownership lock prevents a
second cooperating wrapper/process from opening the same directory, but path
aliases, network/cluster filesystem semantics and access outside the wrapper
contract remain unproved. `VectorGenerationContract` binds embedding model
ID/hash and dimension, chunk profile ID/hash, index schema, and ANN backend.
The explicit overload requires a complete matching contract; the legacy
overload creates a coherent unbound/default v2 contract with no model or chunk
identity. Partial caller-supplied contracts are never persisted. Focused
RocksDB backup coverage verifies restoration of the scoped record set, schema-v2
manifest count/digest, generation sidecar, and searchable rebuilt cache after the
manager releases its lease. Count/digest validation still does not provide an
ANN snapshot guarantee or higher-level backup orchestration. Scoped
`incrementalReindex()`, encrypted storage, alternative ANN backends and
snapshot save/restore remain unsupported. gRPC `VectorSearch` uses only an
exact host-configured scoped provider; filtered vector and dense hybrid remain
`UNIMPLEMENTED`.

## MCP scoped vector-index listing

`VectorIndexListReadOperation` is the canonical `vector_index_list` MCP path.
It retains the exact host-owned `ScopedVectorWriterRegistry`, `PolicyEngine`,
authentication provider and configured database tenant. The registry exposes
`listForTenant()` as a tenant-filtered snapshot, not as a global inventory.
An explicit `collection` grant is checked before exact registry lookup; an
omitted filter checks every returned tenant-local collection and publishes only
authorized bindings. The operation then verifies the binding's tenant,
collection and logical name against the real manager's
`getNamespaceIdentity()`, `getObjectName()`, `getDimension()`, `getMetric()` and
`getVectorCount()`. Credential and policy fences remain live through value
construction.

The result contains at most one entry per authorized scoped binding and reports
truthful `initialized` state. Null registries, absent bindings, uninitialized or
legacy/unscoped managers, manager/registry identity mismatch, stale
authorization, stale credentials and inconsistent vector counts are typed
failures rather than empty success. The legacy/global `VectorIndexManager`
owned by `HttpServer` is not an enumeration fallback.

The tenant-filtered registry snapshot is the implemented multi-index
preparation for multiple configured scoped managers. A later administrator
system-wide inventory is a separate feature: it requires a distinct
`vector:index:inventory` capability, an explicit completeness/source-generation
contract, and a reviewed global authorization policy. It must never be inferred
from this tenant tool or from the legacy manager.

## MCP global vector-index inventory

`vector_index_inventory` is a distinct administrative MCP tool with capability
owner `index`. Network MCP first applies its existing `admin` admission. The
operation then requires a live `vector:index:inventory` AuthMiddleware
credential fence before touching `ScopedVectorWriterRegistry`; no tenant
collection policy is used as a substitute for this explicit global grant.

`limit` is an optional positive initial page size capped by
`server.mcp_vector_inventory_page_limit`. Continuations accept only the
opaque `cursor`; the caller cannot supply an offset or replace the cursor's
fixed limit. At most one continuation cursor exists in the operation and it
expires after `server.mcp_vector_inventory_cursor_ttl_seconds` (default 60).
Unknown, expired, identity-stale and source-stale cursors are explicit errors.

Each result contains `completeness` (`complete` or `partial`), the exact
`source_generation`, paged `indexes`, `issues` and `next_cursor`. A failure
returns `completeness: failed`, a stable error code and no indexes. Every valid
entry preserves registry `tenant_id`, `collection`, `logical_index_name` and
manager object/namespace/dimension/metric/vector-count metadata. Missing or
mismatched bindings are reported as partial issues. Source mutation after
snapshot capture is `VECTOR_INDEX_INVENTORY_GENERATION_MISMATCH`.

This operation uses no secondary-index metadata, legacy/global
`VectorIndexManager`, ANN probe, readiness inference or fallback. Ordinary
`vector_index_list` remains the unchanged tenant-scoped read.

## Offline legacy vector assessment tool

`tools/vector_legacy_assessment` provides the production-safe assessment
boundary that precedes any legacy-vector migration. The
`themis-vector-legacy-assessment assess` command opens a closed or isolated
RocksDB database read-only, captures one snapshot, and inventories exact
`vec:` keys from the default column family. The report contains hexadecimal key
identifiers, key/value SHA-256 hashes, sizes and TVOWN-claim classifications;
it does not contain vector payloads or decoded ownership. Every candidate stays
`unresolved`, including structurally valid TVOWN values. Reports are published
outside the source by hard link from a temporary file and existing files are
never overwritten.

`validate-mapping` accepts only a mapping explicitly supplied by an operator.
It binds every inventoried key exactly once to the inventory snapshot and exact
key/value hashes, and rejects stale, incomplete, duplicate, ambiguous-target or
malformed authority mappings. It does not parse legacy key spelling or TVOWN
claims to infer owners, and it emits no migration manifest.

`stage` additionally accepts an explicit
`themis.vector.legacy-stage-plan.v1`. Each mapped target namespace supplies
dimension, metric, the `embedding` vector field, and a complete
`VectorGenerationContract`; the ANN backend must match the build and schema is
`2.0`. Mapping records must resolve exactly once to a plan namespace, and unused
or duplicate plan namespaces fail. The destination must not exist and must be
separate from the source. Staging revalidates the source snapshot, decodes exact
`BaseEntity` values, rejects missing/nonfinite/wrong-dimension or encoded vector
representations, preserves ordinary fields, maps the new primary key, and
overrides ownership with exact mapped TVOWN v1.

Records are written only with contract-bearing `initScoped()` and manager-owned
adds. Success requires close/reopen, same-contract initialization, rebuild and
per-record search checks; the resulting managers and DB are closed. Failure
removes only the destination explicitly created by that invocation. This is a
staging-only API: it does not source-fence or replace, adopt, dual-read, cut
over, roll back, publish gRPC readiness, or establish ANN snapshot identity.
Only the default source column family is inventoried and reports contain
sensitive identifiers.

The server host treats `vector_index.scoped_collections` as an opt-in
contract-bearing startup configuration. It validates all collection entries
before opening RocksDB, requires `embedding_model_id`,
`embedding_model_hash`, `embedding_dim`, `chunking_profile_id`,
`chunking_profile_hash`, `index_schema_version=2.0`, and
`ann_backend`, and initializes only through the explicit contract overload.
The configured dimension must match the shared `vector_index.dimension`, and
the backend must be `hnsw` or `brute-force` according to the current build.
The scoped managers are retained for lifecycle guards and exposed only through
the exact tenant/collection resolver used by gRPC `VectorSearch`. If no scoped
collections are configured, legacy unscoped startup remains unchanged and the
scoped vector resolver remains empty. `FilteredVectorSearch` and dense
`HybridSearch` remain disabled.

The exact distance/result semantics, preconditions, overloads, and defaults
are declared in the header. Search filter forms differ: whitelist IDs,
post-filter attributes, secondary-index prefilters, and evaluator-aware
methods are not interchangeable. Evaluator-aware behavior is restricted by
the header's JSON-context contract; unsupported evaluator types can fall back
to the unfiltered search path. Do not use a search filter as an authorization
boundary.

`searchWithRotation(..., RequestContext, StopReason*)` is the bounded RoPE
variant. It checks stop state before and after positional rotation, then passes
the context to KNN and discards results when stopped. Rotation and synchronous
ANN backend calls are checkpoint-only; cooperative cache/storage scans poll.
The legacy overload remains unbounded.

`VectorIndexManager::Status` now carries `complete`, `backend`, and `fallback`
for search outcomes. A selected ANN backend never silently changes to an
unqualified cache/storage result. ScaNN and DiskANN identify their backend;
exact whitelist/filter fallback is named `brute-force` with `fallback:true`.
Fewer returned ANN candidates than the requested available population, or an
evaluator candidate budget that cannot prove the requested filtered top-k, is
published as `ok=true, complete=false` with the partial candidates and a
reason. Backend and storage failures remain `ok=false` with no candidates.
Malformed, undecodable, undecryptable, missing, or wrong-dimension scan and
allowlist candidates are search errors rather than silently omitted records.
For the empty-cache unscoped brute-force path, callback decode/decryption
failures and terminal RocksDB iterator status produce `ok=false`,
`complete=false`, and no candidates. The same evidence is preserved by the
legacy post-filtered HNSW and brute-force paths; an exhausted filtering
budget is `complete=false` rather than an unqualified fallback success. Direct
callers must inspect `ok` and `complete` independently before using returned
candidates.
The manager initializes FAISS only when the build exposes
`THEMIS_HAS_FAISS`, only on an empty unscoped namespace, and only for L2 or
COSINE. FAISS-HNSW publishes writes immediately; IVF remains explicitly pending
until the configured `40 * nlist` training set is present, then publishes the
real ID-mapped index. Pending training, runtime errors, unsupported metrics and
unsupported snapshot paths are failed statuses with no result set; they never
change to HNSW or brute-force implicitly. GPU requests through this interface
fail closed because Vulkan remains the primary GPU path; this integration does
not select CUDA first.

DiskANN initialization requires both `THEMIS_ENABLE_DISKANN` and a writable
runtime graph path. Existing, unverified graph/metadata files are rejected.
Deletion and snapshot restore remain fail-closed until generation-bound
contracts are implemented.

Build availability is part of the public runtime outcome. A FAISS request in a
build without `THEMIS_HAS_FAISS`, and a DiskANN request without
`THEMIS_ENABLE_DISKANN`, fail during configuration with the backend reported as
`faiss-unavailable` or `diskann-unavailable`. The bounded contract test is
`tests/index/test_vector_backend_contract.cpp`; focused presets
`ann-disabled`, `ann-faiss-enabled`, and `ann-diskann-enabled` exercise those
paths. The manager never treats a CUDA request as an alternative dispatch path;
Vulkan remains the primary GPU implementation.

## `GPUVectorIndex`

Declared in [`gpu_vector_index.h`](../../include/index/gpu_vector_index.h).
`initialize(dimension)` fails for a non-positive dimension. Requested backend
availability is build/runtime dependent. `Config::allowCPUFallback=true`
allows CPU failover on backend failure; `false` fails closed when the requested
backend cannot initialize. Operation methods return booleans or result
vectors, so callers should distinguish empty/no-result outcomes from
successful retrieval via available lifecycle/status information. The
configuration and statistics include active backend and memory/oversubscription
observations.

CPU fallback tests do not establish numerical parity on GPU hardware.

After successful GPU initialization, the same flag governs runtime search
failures: single and batch operations return empty results when fallback is
disabled, and otherwise search the retained CPU-side vector store.
Representative-device parity remains pending in the
[module roadmap](ROADMAP.md).

Direct graph edge rewrites approved under `INDEX-AUD-GI-01` accept the legacy
`_sensitive=true` selector and preserve its `_weight`/`metadata` encryption
semantics. The persisted rewritten entity instead uses `encrypt_fields` and no
longer contains `_sensitive`. Reads do not perform this migration. The
`INDEX-AUD-GI-02` caller-owned transaction overload remains fail-closed. Under
`INDEX-AUD-GI-03`, pre-v2.0 adjacency keys remain accepted by the graph parsers;
aggregate reads use that same path. Full storage migration and removal are
still pending v2.6.0 inventory evidence; approval by makr-code does not itself
claim that existing records have been converted.

## `IndexManager`

Declared in [`index_manager.h`](../../include/index/index_manager.h). The
facade injects optional evaluator/storage dependencies and wires concrete
managers when RocksDB is set. It exposes create/get/drop/list/type,
capability/statistics, and tenant-scoped variants for secondary, vector, and
graph indexes. Index creation can fail when backing storage has not been
initialized. Tenant-prefixed logical names are isolation namespaces, not
authentication or authorization.

This facade is not the common transport DDL provider in the current host
composition. HTTP index handlers and the MCP tool handlers call
`SecondaryIndexManager` directly; `HttpServer` removes MCP `create_index` and
`drop_index` from the network registry. RPC `create_index`/`drop_index` only
write/delete `_idx_meta:` descriptors, which its index-operations listing reads
back. These RPC descriptors are not installed secondary indexes. The adapter
semantics and remaining facade gaps are documented in
[`ARCHITECTURE.md`](ARCHITECTURE.md#generic-indexmanager-adapter-boundary).

## MCP index-list read

`makeIndexListReadOperation()` binds the host-owned database,
`SchemaManager`, `SecondaryIndexManager`, and metadata security provider into
one `IndexListReadOperation`. Index owns the explicit `list_indexes` MCP
registration. The operation trusts only transport-issued principal/tenant
state, requires exact `READ_SCHEMA` on `*`, and returns typed unavailable,
denied, deadline, cancellation, or backend outcomes. On success it returns the
index-stat records from the shared managers; it never falls back to an empty
list for provider failure or authorization denial.

The MCP adapter supplies no deadline or stop token. Network admission and
pre-dispatch credential revalidation remain at the MCP edge, while the
operation repeats exact authorization before synchronous provider access.
`McpServer::attachDatabase()` does not construct a secondary-index manager.
B1 compilation is recorded; effective ingress and E2E results remain pending.

## Full-text index lifecycle and search

`SecondaryIndexManager::createFulltextIndex()` in
[`secondary_index.h`](../../include/index/secondary_index.h) currently rejects
a table with existing relational entities; it does not backfill them.
`dropFulltextIndex()` removes its metadata and active-state markers, not its
posting, term-frequency or document-length keys. The regular transactional
entity-write path stages those full-text entries with the relational record,
but the separately injected [`InvertedIndex`](../../include/index/inverted_index.h)
uses direct per-key writes and a reverse-token key. These implementations share
key families but do not share lifecycle or atomicity guarantees.

`scanFulltextWithScores()` requires every query token and returns BM25-ranked
primary keys. The request-aware overload polls cancellation/deadline state
between work units; synchronous RocksDB reads and sorting remain
non-interruptible. Its posting scans are checked, but metadata and
term-frequency/document-length reads use the statusless `get()` API. The result
limit is applied after candidate materialization, scoring and full sorting, so
it does not bound candidate work or peak memory. Current scoring derives corpus
size and average document length from the query-token candidate union rather
than global index statistics; do not treat it as corpus-wide BM25 calibration.

## `SecondaryIndexManager` transaction writes

The caller-owned MVCC transaction overloads of `put()` and `erase()` return a
failed `Status` when reading the existing entity, decoding it, or staging an
entity/index mutation fails. These failures are not swallowed as success.
Because an error can occur after earlier writes were staged in the transaction,
the caller must roll back and must not commit that transaction.

The caller-owned write-batch and transaction `put()`/`erase()` overloads reject
handles belonging to a different `RocksDBWrapper` object before staging any
mutation. This rejection leaves existing handle contents untouched; it does not
roll them back. Other failures may occur after staging, so callers must roll back.
The wrapper must outlive the manager and its handles and must not be moved while
they are in use. Object identity is not a database-generation or ownership proof.

Secondary-index handles observe read-your-writes: a later operation reads the
final staged entity and index key state instead of only the committed database.
Regular, composite, sparse and partial unique checks include both committed and
staged entries, including staged deletes. The first index mutation acquires a
`RocksDBWrapper`-level secondary-write lock held until commit/rollback, so direct
and caller-owned batch/transaction writes through that wrapper serialize their
unique check-and-stage window. A failed secondary-index operation makes the
handle non-committable, including validation, index staging, preimage read and
corrupt-preimage failures; callers must roll it back (or destroy it). A commit
attempt made after such an error returns `false`. This in-process protocol does
not authorize the operation and does not fence raw storage writes or a separate
wrapper/process. Checked regular, composite, sparse and partial unique-prefix
scan errors reject the write instead of treating an incomplete scan as absence.

### Secondary-index exact-key reads

`scanKeysEqual()`, `scanKeysEqualComposite()` and `scanKeysEqualPartial()` return
a failed `Status` with an empty key vector when their index metadata cannot be
read or prefix iteration fails. An empty vector with a successful `Status`
means that the scan completed and found no matches. The API currently carries
the storage diagnostic in `Status::message`; it does not expose a structured
storage error code.

This fail-closed result applies to regular/sparse equality, composite equality
and partial equality. Range, anchored-range, geo and full-text result
propagation are not covered by this guarantee and remain tracked in the index
roadmap.

### Secondary-index metadata cache

Each `RocksDBWrapper` owns its metadata cache; index managers and the schema
manager using that wrapper share invalidations. Close clears the cache, move
transfers it, and destruction releases it. Managers hold a reference to their
wrapper and must be recreated after moving it. Close, move and destruction
must be serialized with index operations.

The former `SecondaryIndexMetadataCache::instance()` API was removed; callers
must use `db.secondaryIndexMetadataCache()` and rebuild against the changed
wrapper layout. Statistics and TTL settings are now per wrapper. An invalidation
prevents an older metadata scan from repopulating the cache, but does not stop
an already-running write using old metadata. Callers must externally serialize
index create/drop operations with writes and transactions using that schema.
For transactional writes, a valid cached snapshot with no index definitions
skips index-entry maintenance after the relational entity is staged. Cache
misses and snapshots containing any supported index type retain the ordinary
maintenance path; the existing schema serialization requirement is unchanged.

Batch and transaction `put()`, `erase()`, and rebuild callers validate the
complete table metadata snapshot before staging relational or index mutations.
Regular/composite/sparse markers accept `regular`, `unique`, and the retained
historical empty non-unique marker. Range metadata must be `r1`; geo metadata
must be `geo`; TTL metadata must be a complete positive `int64` decimal value;
partial metadata is `predicate` with optional exact `|unique` suffix; full-text
metadata is the complete JSON schema emitted by `createFulltextIndex()`. Every
discovered index must also have its corresponding `active` state. Missing or
malformed required state/configuration, malformed cached snapshots, and TTL
expiry overflow return an error without falling back to default constraints or
configuration.

## Secondary-index create and drop lifecycle

Regular, composite, range and sparse `create*Index()` paths scan existing
relational entities with checked iterators and stage old-key cleanup, backfill
entries, metadata and active state in one RocksDB `WriteBatch`. Unique builds
also check for duplicate values before publication. This makes the batch commit
atomic at RocksDB's write boundary, not an isolated build: the scan-to-commit
interval has no shared writer fence, so concurrent entity mutations can race
with the backfill.

Geo, partial and full-text creation currently reject a table that already has
relational entities instead of backfilling it. Drop cleanup is also
type-dependent: regular, composite, sparse, geo, partial and full-text drops
remove metadata/state without deleting all index entries. Range drop scans
legacy and v1 prefixes into a write batch, but uses void scans whose iterator
errors are not fully surfaced. `rebuildIndex()` is status-returning and uses
the online shadow protocol so an abort or storage/parse failure cannot replace
the published generation. `rebuildIndexOnline()` holds the same
secondary-index writer gate for the complete build, stages shadow entries, and
atomically promotes them in one batch. `Status` distinguishes `Success`,
`InProgress`, `Unsupported`, and `Failure`; metadata, entity validation, scan,
write, uniqueness and publication failures therefore cannot be mistaken for a
completed build. Retry clears incomplete shadow state before rebuilding.
Range cutover removes legacy and v1 keys together. Full-text cutover publishes
postings, TF and document-length families as one generation.
The declarations and focused test source establish implementation coverage,
but not a passing CTest result. Fault, concurrent-writer, restart and
production-backend acceptance remains owned by the [roadmap](ROADMAP.md).

Create/drop are synchronous; creation and online cutover can retain O(N)
entries in a write batch, and unique builds additionally keep an O(N) value
set. Rebuild also persists a shadow generation before atomic cutover.
These APIs expose no common cancellation or memory-budget contract. These are
implementation constraints, not lifecycle guarantees for callers; see the
[index roadmap](ROADMAP.md).

## Manifest and error interfaces

[`IndexManifestV1`](../../include/index/index_manifest_v1.h) offers JSON
serialization/parsing, history rotation, previous-version lookup, and a
rollback-availability predicate. It is explicitly not thread-safe. It does
not itself persist into RocksDB or execute rollback. See
[`index_manifest_v1.cpp`](index_manifest_v1.cpp) for the actual serialization.

[`index_error_codes.h`](../../include/index/index_error_codes.h) defines
backend, rebuild, and distribution error categories. Use a structured error
when the calling interface returns one; do not map a partial result to full
success without checking its metadata.

## Secondary range-index caveat

`SecondaryIndexManager::createRangeIndex()` writes a v1 range-index metadata
marker, atomically removes legacy/v1 range entries for that table and column,
and backfills existing relational records into the versioned range key space.
The range codec is separate from `encodeKeyComponent()` and supports exact
decimal/exponent classification plus numeric-before-text ordering. Values
outside the supported typed numeric contract remain text values.

Direct `SecondaryIndexManager::scanKeysRange()` recognizes v1 metadata and
uses the exact relational-scan comparator for v1 ranges while the key format
is migration-hardened. It retains a read-only legacy prefix fallback for
existing indexes that have not yet been recreated or migrated. Range-index
maintenance uses the v1 key builder for subsequent puts and deletes. Dropping
the index removes both legacy and v1 key prefixes atomically.

The v1 lifecycle state is persisted as `ridxstate:<table>:<column>` with
`active`, `rebuilding`, or `invalid` values. `rebuilding` and `invalid` states
make range scans unavailable until rebuild completion or explicit repair.

`QueryEngine` range predicates and `ORDER BY` still use exact collection scan
paths while direct range-index compatibility and migration hardening are
validated; this prevents unsafe legacy key ordering from changing query
results. The remaining migration and storage-backed validation work is tracked
in the [index roadmap](ROADMAP.md).

## Spatial-index statistics

`SpatialIndexManager::getStats()` counts entries and Morton buckets from the
bucket-list keys. Per-primary-key sidecar records are storage mirrors and are
excluded from both counts, so each bucket-list entry contributes once to
`entry_count`. This does not deduplicate duplicate records within a bucket.

## Contract validation and canonical references

Focused contract tests: [`test_ann_frontdoor.cpp`](../../tests/index/test_ann_frontdoor.cpp),
[`test_index_manager_di.cpp`](../../tests/index/test_index_manager_di.cpp),
[`test_index_manifest_v1.cpp`](../../tests/index/test_index_manifest_v1.cpp),
and [`test_gpu_vector_index_llm_paths_focused.cpp`](../../tests/index/test_gpu_vector_index_llm_paths_focused.cpp).
Their CTest registrations are in
[`tests/index/CMakeLists.txt`](../../tests/index/CMakeLists.txt).
The generic [`INDEX_CONTRACT.md`](../../include/index/INDEX_CONTRACT.md)
contains descriptions that do not all match current header fields; verify
claims against the declarations and implementation linked above before relying
on it as a contract.
