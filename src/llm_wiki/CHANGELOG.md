---
Author: "ThemisDB Team"
Created: "2026-10-31"
Last Updated: "2026-12-07"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# LLM Wiki Changelog

Changes are recorded here when they are supported by repository evidence. The root [`CHANGELOG.md`](../../CHANGELOG.md) remains the project release record.

## [Unreleased]

### Changed

- Restored and reconciled the six governance documents requested by issue #8848, and recorded the remaining validation and maintainer handoff in [`AUDIT.md`](AUDIT.md).
- Aligned the compliance table and generated Soll-Ist evidence with the live `src/llm_wiki/` inventory.
- Added the available `llm_wiki` Doxygen artifact findings and the missing system-dependency blockers for a configured focused test run; neither is represented as a passing gate.
- Synced module navigation and status evidence with the checked-in governance documents, current implementation limits, and available validation artifacts.
- Replaced stale module descriptions with source-verified API, runtime, security, and performance behavior.
- Reconciled core runtime evidence: real heading-aware file ingestion,
  option-aware process-local lexical query ranking, explicit status/degradation
  signaling, fail-closed defaults, persisted provenance metrics, and explicit
  unsupported Wikipedia import behavior. Durable indexed retrieval remains a
  release gap.
- Reframed test and benchmark statements so inventory and synthetic benchmarks are not presented as proof of production readiness.
- Documented the static knowledge-sphere artifacts as not integrated into plugin runtime behavior and corrected optional RocksDB discovery wording to match CMake.
- Recorded the public thread-safety/lock-free-query contract mismatch with observed plugin synchronization as an unresolved gap.
- Reconciled the thread-safety contract with implementation: `wikiLint()` and
  `stats()` now serialize access through the plugin mutex; focused configured
  concurrency evidence remains pending.
- Recorded outstanding implementation and release-evidence gaps in [`MODULE_GAPS.md`](MODULE_GAPS.md).

### Verification

- Documentation validation and runtime test evidence are recorded in [`AUDIT.md`](AUDIT.md).

> Exact model backend not verifiable from final document text alone.
