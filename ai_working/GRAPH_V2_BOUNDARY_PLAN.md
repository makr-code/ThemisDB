---
Author: "ThemisDB Contributors"
Created: "2026-12-31"
Last Updated: "2027-01-01"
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
   reconstruction on exact `graphId` keys. FreshV2 scoped edge reads verify the
   stored `_graph` identity and return absence for a wrong scope without
   disclosing the document bytes.
4. Add focused legacy and FreshV2 end-to-end assertions for separator-bearing
   IDs, graph scope, type filtering, and hydration.
5. Keep top-level graph tests valid and build/run the exact AQL and FreshV2
   focused targets before recording the bounded roadmap truth.

## Review closure

- [x] Scoped FreshV2 edge reads fail closed on a wrong graph scope.
- [x] `TypeAndGraphScopeReachExecution` is a top-level test fixture case.
- [x] Exact focused builds completed and both registered CTests passed (2027-01-01).
