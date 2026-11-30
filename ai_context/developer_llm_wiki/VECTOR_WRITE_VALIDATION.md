---
Author: "ThemisDB Team"
Created: "2026-11-24"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References: "include/index/vector_index.h; src/index/vector_index.cpp; src/index/detail/vector_write_validation.h; include/index/vector_auto_buffer.h; src/index/vector_auto_buffer.cpp; tests/index/test_vector_write_validation.cpp; include/index/ann_index.h; src/index/ann_index.cpp; src/index/ROADMAP.md"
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
snapshot artifacts; no verified ScaNN manager restore is available. Storage
rebuild and incremental reindex are rejected for every backend.
Prefix ambiguity may reject nested namespaces, and neither check fences other
managers or raw writers.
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
rejected before staging and therefore do not invalidate HNSW. HNSW initialization
rejects existing vectors and unbound snapshot artifacts; HNSW save, load and
reindex return errors until a verified generation and storage contract exist.
These guards do not fence other managers or raw writers.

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

Non-HNSW rebuild and incremental reindex now reject the operation without
changing the cache. Fixing the old scan prefix alone is unsafe for ambiguous
colon-containing namespace/key combinations. Alternative ANN rebuild/restore consistency
remains unverified.

The field guard does not address conflicting `embedding_encrypted`,
`embedding_q`, or lossless compression metadata supplied in an entity: read
paths can prefer those fields over the plaintext `embedding`. Nor does it fix
partial-cache search after writes following restart. Empty-cache full-scan KNN
uses `objectName + ":"`, whereas vector keys start with `vec:`, so it may miss
stored vectors after reopen. Fixing the prefix alone is unsafe without namespace
ownership and generation guarantees. These remain unresolved.
