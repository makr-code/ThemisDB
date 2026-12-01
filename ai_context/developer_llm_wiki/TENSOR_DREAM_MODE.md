---
Author: "ThemisDB Team"
Created: "2026-11-23"
Last Updated: "2026-11-23"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
Source_Level: "level1"
SOT_Domain: "module-behavior"
Canonical_References:
  - "include/tensor/dream_candidate_store.h"
  - "src/tensor/dream_candidate_store.cpp"
  - "tests/tensor/test_tensor_dream_candidate_store.cpp"
  - "tests/tensor/CMakeLists.txt"
  - "src/tensor/ROADMAP.md"
  - "src/tensor/THEMIS_BRAIN_MEMORY_COMPARATIVE_PAPER.md"
source: "include/tensor/dream_candidate_store.h; src/tensor/dream_candidate_store.cpp; tests/tensor/test_tensor_dream_candidate_store.cpp; tests/tensor/CMakeLists.txt"
source_class: "secondary"
source_weight: 60
---

> Exact model backend not verifiable from final document text alone.

# Tensor Dream-Mode — Developer LLM Wiki

This page summarizes the implemented Dream-Mode candidate-store boundary. It is
secondary context: the public header and implementation define behavior, tests
define the covered cases, and the tensor roadmap and comparative paper define
the broader intended gates. This store does not implement the complete
Dream-Mode workflow or close those gates.

## Candidate-store contract

[`DreamCandidateStore`](../../include/tensor/dream_candidate_store.h) accepts a
non-empty candidate ID, non-null JSON payload, and provenance with exactly the
required true labels `synthetic=true`, `dream_mode=true`, and a non-blank
`run_id`. An existing candidate ID cannot be overwritten. Invalid input is
rejected; read and export return no value when an item is missing or fails
validation.

The default constructor uses an in-memory backend. Callers may inject an
`ITensorStorageBackend`; records are stored as versioned envelopes beneath the
dedicated `__dream_candidate__:v1:` namespace, with candidate IDs hex-encoded
in keys. Reads re-parse and revalidate the provenance and checksum. Persistence
across process restarts depends on selecting a durable backend; the focused
tests only demonstrate retention across store instances sharing a backend.

The store has no production truth-store dependency and exposes no production
write or promotion API. The dedicated key prefix isolates candidate records
logically, but does not establish a separate physical database or access-control
boundary. Candidate insertion and import use the backend's atomic
`putIfAbsent()` operation. The in-memory backend serializes this operation;
the RocksDB backend uses a transaction lock. Custom backends inherit an
fail-closed default that rejects inserts and must override it with an atomic
operation before writes are accepted; implementations shared across processes
need a storage-native atomic operation.

## Promotion firewall and rollback boundary

`DreamPromotionController` is the fail-closed boundary for controlled pilot
activation. It requires a matching run ID, a non-blank manifest reference,
human approval reference, candidate IDs, a promotion-eligible report, and
`pass` status for every required gate before calling the injected
`IDreamPromotionTarget`. The target contract keeps transfer inside a controlled
pilot boundary; the controller has no production truth-store handle.

Activation always creates a durable rollback checkpoint before transfer or
activation. Target implementations must provide atomic transfer and atomic
rollback semantics. `rollbackPilot()` is required to restore the checkpoint,
quarantine suspect synthetic artifacts, and emit the post-rollback manifest
update as one commit boundary. Completed rollback evidence is retained by the
controller and repeated rollback/deactivation requests are idempotent.

## Envelope and integrity boundaries

`exportArtifact()` emits a version-1 JSON envelope containing the candidate ID,
payload, provenance labels, checksum algorithm, and checksum.
`importArtifact()` requires the exact envelope and provenance keys, validates
field types and required labels, then verifies the checksum before writing the
artifact to the configured backend. Reads and exports also verify the stored
artifact; malformed persisted records fail closed.

The checksum is FNV-1a 64-bit over the serialized envelope without the checksum
fields. It detects accidental content changes but is not cryptographic, does
not authenticate a producer, and must not be used as evidence of trust or
authorization. `run_id` is checked only for non-blank content; the store does
not verify that it belongs to a persisted `DreamOrchestrator` run. The envelope
checksum is not authentication and no trusted promotion path is implemented.

## Tests and evidence limits

[`test_tensor_dream_candidate_store.cpp`](../../tests/tensor/test_tensor_dream_candidate_store.cpp)
covers successful store/read/export/import with provenance retention, missing
or false labels, whitespace run IDs, null payloads, malformed envelopes,
checksum mismatch, duplicate IDs, default-backend per-instance isolation,
shared-backend re-open, namespace isolation, and rejection of a corrupted
persisted envelope. It also checks large unsupported schema versions,
persisted import round trips, and concurrent duplicate writes through a shared
in-memory backend. A RocksDB-conditional integration case writes to one
temporary database, verifies the candidate key is absent from a separate truth
database, reopens the candidate database, then validates the persisted
provenance and checksum. That case is skipped when RocksDB support is disabled;
registration and source coverage do not establish that it has executed.
[`tests/tensor/CMakeLists.txt`](../../tests/tensor/CMakeLists.txt) discovers
`test_*.cpp` and registers the focused test target. Registration and source
coverage do not establish that the CTest target has built or passed.

The in-memory tests do not establish process-restart durability; the
RocksDB-conditional test covers close/reopen persistence when executed.
Neither establishes integration with the orchestrator, production retrieval
isolation, cryptographic authenticity,
utility/nonregression, or ethics-gate behavior. The module roadmap continues
to track broader Dream-Mode work under WP-BRAIN-04 and BRAIN-GATE-02; do not
infer completion from this candidate-store component.

## Canonical references

- [Candidate store API](../../include/tensor/dream_candidate_store.h)
- [Candidate store implementation](../../src/tensor/dream_candidate_store.cpp)
- [Focused tests](../../tests/tensor/test_tensor_dream_candidate_store.cpp)
- [Tensor roadmap](../../src/tensor/ROADMAP.md)
- [Dream-Mode architecture and issue packet](../../src/tensor/THEMIS_BRAIN_MEMORY_COMPARATIVE_PAPER.md)
