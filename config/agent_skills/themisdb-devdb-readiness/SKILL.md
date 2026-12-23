---
name: themisdb-devdb-readiness
description: Assess bounded DevDB readiness from host-authorized health, identity, manifest, and snapshot evidence.
metadata:
  AI_Used: true
  AI_Models: "unknown"
  AI_Contributor: "GitHub Copilot"
  Human_Review: false
  Human_Author: "unknown"
---

> AI provenance: Exact model backend not verifiable from this document alone.

# Assess ThemisDB DevDB readiness

Use this skill for a stated readiness question. It does not expose health,
manifest or collection tools.

1. Require host-authorized availability and identity evidence. A healthy
   process alone does not prove catalog completeness, setup state or freshness.
2. Check only the explicitly admitted manifests and selected samples needed
   for the question. Keep issue/PR counts, file/commit completeness, graph
   hydration and repository snapshots as separate claims.
3. Report observed values and failed or unavailable checks separately. Never
   infer a full corpus from one successful exact read or an empty result.
4. The VSIX maintains its own Setup phase and MCP activation evidence. This
   runtime skill cannot read that extension state or enable it; report the
   missing host observation rather than assuming equivalence.

Loading this skill grants no endpoint, tenant, collection, graph, vector, write
or administrative capability.
