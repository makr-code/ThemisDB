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

# LLM-L-Wiki module

## Purpose and scope

`src/llm_l_wiki/` is a documentation and planning path, not a currently
implemented runtime module. This page is its entry point for maintainers
checking the source-backed status and the conditions required before adding
behavior.

It is distinct from [`src/llm_wiki/`](../llm_wiki/README.md) and the
`plugins/themisdb_llm_wiki/` plugin. Their code, APIs, build targets, tests,
and operational guarantees do not apply to `llm_l_wiki`.

## Current status

The checked-out path contains documentation and an empty
`wikipedia/wiki_workspace_orchestrator.cpp`. No `llm_l_wiki` public header,
module build target, direct test target, or benchmark is established. There is
no source-backed runtime flow or supported callable API, and no build, run, or
test command for this path.

Do not advertise retrieval, model support, embeddings, persistence, security
controls, measured performance, or production readiness for this path. Verify
the current branch's source and build inventory before relying on this
snapshot.

## Developer entry points

- [Architecture](ARCHITECTURE.md) — ownership boundary and absent runtime flow.
- [Implementation inventory](IMPLEMENTATION.md) — checked-out source, build,
  and test evidence.
- [API status](API.md) — current absence of a supported callable interface.
- [Module guide](MODULE_GUIDE.md) — safe inspection and contribution sequence.
- [Roadmap](ROADMAP.md) — approval gates, proposed phases, and readiness
  criteria.
- [Future enhancements](FUTURE_ENHANCEMENTS.md) — scope constraints for any
  future proposal.
- [Security](SECURITY.md) and [trust](TRUST.md) — controls and guarantees that
  are not established for this path.
- [Repository test-density matrix](../../tests/TEST_DENSITY_MATRIX.md) —
  module-owned test and benchmark inventory.

## Build and run

There is no build target or runnable application for `llm_l_wiki` in the
current inventory. A build or test of `llm_wiki`, its plugin, or the wider
repository is not evidence that this path builds or runs. If runtime behavior
is approved, add its build target, direct tests, and exact commands alongside
the implementation before documenting it as usable.

## Known limitations

- Module ownership, supported workflows, and the boundary from `llm_wiki` are
  unresolved.
- No source, API, model/index dependency, storage lifecycle, or authorization
  contract is established.
- No module-specific runtime, security, performance, or operational evidence
  exists in this path.

> AI-assisted documentation. Exact model backend not verifiable from final document text alone.
