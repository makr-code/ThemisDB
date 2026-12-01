---
Author: "ThemisDB Team"
Created: "2026-12-01"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# LLM-L-Wiki future enhancements

## Scope

- Establish whether `src/llm_l_wiki/` has an approved owner, purpose, and set of
  supported workflows before introducing runtime behavior.
- If approved, implement only the smallest build-integrated behavior needed by
  those workflows, with direct tests and source-backed documentation.
- Keep this path distinct from [`src/llm_wiki/`](../llm_wiki/README.md) and
  `plugins/themisdb_llm_wiki/`; their implementation and guarantees are not
  inherited here.

## Design Constraints

- Do not infer a runtime contract from the empty
  `wikipedia/wiki_workspace_orchestrator.cpp` or from adjacent modules.
- Maintainer approval must define ownership, scope, users, non-goals, and
  source/data boundaries before implementation begins.
- Any selected retrieval, indexing, model, or persistence dependency must have
  an explicit owner and failure/lifecycle contract.
- Do not introduce a guessed API, duplicate an adjacent module's API, or add
  an unapproved legacy fallback or compatibility shim.

## Required Interfaces

No callable interface is currently established. Before consumers are added, an
approved design must specify:

- operation ownership and inputs, including validation and size bounds;
- output shape, ordering, source identity, revision, and provenance;
- authorization and workspace isolation requirements;
- invalid-input, dependency-failure, timeout, cancellation, and partial-result
  behavior;
- ownership/lifetime, concurrency, side effects, and compatibility/versioning;
- a public or internal interface backed by implementation and direct contract
  tests.

## Implementation Notes

- Treat owner approval and the API/data contract as a stop/go gate; these
  decisions are not settled by this proposal.
- For an approved capability, add a real module target and non-empty
  implementation, then register direct tests before claiming behavior.
- Preserve source identity and revision through any future ingestion and
  retrieval path; define deletion, retention, replay, and rebuild behavior
  before persistent data is stored.
- Update [architecture](ARCHITECTURE.md), [API status](API.md),
  [implementation inventory](IMPLEMENTATION.md), and the [module
  roadmap](ROADMAP.md) with source-backed behavior and evidence in the same
  change.

## Test Strategy

- Add direct unit and contract tests for the approved interface and its input,
  output, ownership, and error semantics.
- Cover malformed, empty, oversized, duplicate, stale, and contradictory
  inputs, along with dependency failure and cancellation when applicable.
- Test unauthorized access and workspace isolation wherever the contract
  handles scoped data.
- For any retrieval or generated answer capability, use a versioned,
  human-reviewed evaluation set and report retrieval quality, answer
  correctness, and citation support separately.
- Add integration or recovery tests only for behavior that is actually
  implemented; do not reuse neighboring-module test results as evidence.

## Performance Targets

No runtime latency, throughput, scale, or memory target is currently supported
by measurements. After the owner defines representative workloads and supported
hardware, set measurable targets for ingestion/query latency, throughput,
resource bounds, and freshness, then record reproducible baselines and
configuration. Proposed evaluation thresholds in the [roadmap](ROADMAP.md)
remain hypotheses until approved and measured.

## Security / Reliability

- Define source admission, prompt/data separation, provenance, retention, and
  deletion requirements before accepting or persisting workspace content.
- Enforce and test caller authorization and cross-workspace isolation at the
  actual access boundary.
- Exercise malformed and adversarial retrieved content, conflicting/stale
  sources, dependency outage, partial writes, restart/replay, and rollback as
  appropriate to the approved design.
- Do not claim security controls, safe outputs, availability, or recoverability
  without source-backed behavior and direct evidence.

## References

- [Module overview](README.md)
- [Architecture boundary](ARCHITECTURE.md)
- [API status](API.md)
- [Implementation inventory](IMPLEMENTATION.md)
- [Security boundary](SECURITY.md)
- [Trust and evidence model](TRUST.md)
- [Module roadmap](ROADMAP.md)
- [Repository documentation guidelines](../../.github/MODULE_DEVELOPER_DOCUMENTATION_GUIDELINES.md)
