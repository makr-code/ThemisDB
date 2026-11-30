---
Author: "ThemisDB Team"
Created: "2026-11-30"
Last Updated: "2026-11-30"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Agent Skills architecture

## Provider and consumer boundary

The registry provides metadata discovery and explicit instruction/resource
reads to a host. The host supplies trusted roots and limits, handles errors,
and decides whether to expose the separate LLM ToolRegistry adapter. The
adapter retains a shared registry and uses the existing mode allow/deny
checks; package text grants no capabilities. `excerpt` neither calls the
registry nor receives implicit access through skill content.

The core target depends on yaml-cpp and shared utility contracts, not on LLM
or Excerpt. The `themis::llm` namespace remains unchanged, although the
registry and adapter have separate public headers and targets. See the
[module README](README.md) for source migration and shared error-registry
linkage requirements.

## Data, failure and trust boundaries

Each configured root contains package directories with a `SKILL.md` manifest.
A successful `refresh()` atomically publishes a metadata snapshot; a failed
refresh preserves the previous snapshot. Loading and resource reads validate
their selected paths and bounded content, returning structured errors. The
snapshot is not an immutable package revision, and resource files are not
pinned to a revision.

Registry content is untrusted. Configured roots, package contents and parents
must be protected against untrusted modification because validation and open
are not atomic. Reads may buffer ahead during discovery. Neither discovery nor
loading runs scripts, authorizes tools or persists package state in ThemisDB.
Revision pinning, path race mitigation and end-to-end authorization are tracked
in the [roadmap](ROADMAP.md).
