---
Author: "ThemisDB Team"
Created: "2026-12-14"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# Excerpt E2E Review Blockers Plan

## Acceptance criteria

- Publication derives every rights reference from exact persisted draft and
  synthesis source bindings and rejects caller-selected rights references.
- Rights and binding records are freshly validated and transactionally fenced
  until the approved publication commit.
- Synthesis disclosure validates every supporting and counterevidence excerpt,
  including each current binding and rights snapshot.
- Disclosure returns bytes only after a successful post-materialization
  revalidation; revocation during materialization remains fail-closed.
- Focused RocksDB and HTTP tests cover unrelated rights, synthesis evidence,
  revocation and post-materialization fencing.

## Affected files

- Excerpt binding/rights/draft stores and publication store.
- Disclosure materializer and HTTP disclosure/publication handlers.
- Tenant operation service for approved multi-record commit fences.
- Focused server repository, handler and HTTP integration tests.

## Verification

- Build the focused Excerpt server test targets for the configured Windows
  build profile.
- Run the focused CTests serially and report exact outcomes.
