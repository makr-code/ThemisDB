# Index roadmap-gap plan (2026-12-15)

## Scope

- Audit only:
  - `src/index/advanced_vector_index.cpp` FAISS stub note
  - `src/index/gpu_vector_index_vulkan.cpp` Vulkan stub note
  - `graph_index.cpp` paths marked `LEGACY PATH`
- Preserve concurrent index changes and do not modify generated root aggregates.

## Decision

Close the runtime half of the documented `GPUVectorIndex` fallback contract
(W9-16): once a requested GPU backend initialized, a later Vulkan/CUDA/HIP
search failure must return empty when `allowCPUFallback=false`. Retain optional
FAISS/Vulkan build gates and graph compatibility paths; no audited stub directly
duplicates this production fix.

## Acceptance criteria

- Single and batch GPU search obey `allowCPUFallback` after runtime failure.
- Existing CPU fallback remains available when explicitly enabled.
- No public API or graph compatibility behavior changes.
- Module `ROADMAP`, `ARCHITECTURE`, `README`, and `API` reflect the decision.
- Focused configure/build/test evidence is recorded.

## Approved graph migration extension

Human approval: **makr-code**, received 2026-12-15, limited to:

- `INDEX-AUD-GI-01`: pre-v2.1 `_sensitive` handling in direct edge writes.
- `INDEX-AUD-GI-02`: pre-v2.1 `_sensitive` handling in the separately fenced
  transaction path; current caller-owned path remains fail-closed.
- `INDEX-AUD-GI-03`: pre-v2.0 `graph:out`/`graph:in` formats and the aggregate
  fallback.

Activation:

- GI-01 applies only when a direct rewrite has `_sensitive=true`, no explicit
  `encrypt_fields`, and field encryption configured.
- GI-02 remains dormant behind the fail-closed caller-owned transaction path.
- GI-03 applies when reading pre-v2.0 adjacency keys.

Primary delta:

- GI-01 preserves `_weight`/`metadata` encryption but stores canonical
  `encrypt_fields` and removes `_sensitive` on the rewritten entity.
- GI-03 uses one canonical key parser and removes the duplicate aggregate-only
  interpretation.

Owner: index module. Removal target: **v2.6.0**, only after storage inventory
proves no legacy records remain. This approval does not establish migration
completion.
