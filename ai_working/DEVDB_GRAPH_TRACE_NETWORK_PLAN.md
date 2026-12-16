---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# DevDB Graph Trace Network Plan

## Acceptance criteria

- HTTP graph edge mutation has one typed GraphIndex owner for the edge
  document and both adjacency directions.
- A successful HTTP edge mutation is reported only after the authoritative
  graph transaction commits; no redundant generic key write can turn a
  committed operation into an error.
- Same-ID replacement of an edge updates endpoint/type identity atomically,
  removes old adjacency/type keys, and publishes topology only after commit.
- Commit, validation, notification, and topology failure paths are explicit;
  no ambiguous partial-success result is returned.
- Concurrent readers observe either the complete old topology or the complete
  new topology, never a mixed endpoint/type view.
- Focused real RocksDB tests cover create, replace, delete, repeated idempotent
  operations, injected commit failure, rollback, and concurrent read.
- Public/internal API Doxygen and graph architecture/roadmap/runbook docs stay
  synchronized.
- Graph writes remain fail-closed for invalid or legacy-ambiguous identities;
  this change does not introduce a legacy fallback or a parallel migration.

## Affected surfaces

- `src/server/graph_api_handler.cpp`
- `src/index/graph_index.cpp`
- `include/index/graph_index.h`
- Graph/HTTP focused tests and CMake registration
- `src/graph/ARCHITECTURE.md`, `API.md`, `ROADMAP.md`, and relevant wiki pages

## Validation

- Focused graph index and HTTP handler test targets.
- C++ symbol call hierarchy/reference checks before behavioral edits.
- Documentation metadata and wiki consistency gates.

## Out of scope

- Raw-storage cross-process fencing for third-party clients.
- Distributed graph migration/cutover.
- Vector/embedding generation and semantic retrieval.
- Enabling the standalone DevDB MCP graph mutation tools before this boundary is
  proven end to end.
