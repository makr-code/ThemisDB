---
Author: "ThemisDB Team"
Created: "2026-12-13"
Last Updated: "2026-12-13"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Data-tool family checks

Use the running host's actual tool descriptions and authorization, not this
list, as the source for availability and supported arguments.

| Family | Checks before proposing an operation |
|---|---|
| Query and entity reads | Verify the authorized tenant and collection, schema, query language, read-only enforcement and result limits. A `LIMIT` alone does not make arbitrary query text safe. |
| Graph | Verify graph and edge scope, starting identifiers, direction, depth, result and traversal bounds. Distinguish incomplete traversal from absence of a path. |
| Vector, text and hybrid search | Verify that candidate generation itself is scoped to the authorized data, as well as result limits and scoring semantics. Do not rely on filtering global candidates afterward. |
| Time series | Verify metric and entity scope, time boundaries, sampling and units. Report empty windows and whether the operation provides a consistent snapshot. |
| Ingestion, mutation and administration | Require the specific authorized operation and any host-required approval. Describe uncertain commit or retry outcomes rather than repeating an operation automatically. |

If a capability or its scope is unverified, report it as unavailable for the
request. A separate executor must enforce every applicable boundary.
