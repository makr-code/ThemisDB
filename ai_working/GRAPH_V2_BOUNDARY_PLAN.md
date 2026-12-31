---
Author: "ThemisDB Contributors"
Created: "2026-12-31"
Last Updated: "2026-12-31"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

> Exact model backend not verifiable from final document text alone.

# Graph-v2 Boundary Plan

## Scope

Close the production QueryEngine/AQL graph-v2 boundary after STO-KEY-01.
Preserve unrelated dirty work and do not change audit, SAGA, or storage ownership.

## Plan

1. Carry parsed `TYPE` through translation and every graph AQL dispatch.
2. Make graph traversal use the exact selected graph and read edge metadata
   through a mode-aware `GraphIndexManager` reader.
3. Keep recursive traversal, graph-scoped document hydration, and AQL
   reconstruction on exact `graphId` keys.
4. Add focused legacy and FreshV2 end-to-end assertions for separator-bearing
   IDs, graph scope, type filtering, and hydration.
5. Build the exact focused targets, run their registered CTests, and record the
   bounded roadmap truth.
