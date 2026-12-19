---
Author: "ThemisDB Contributors"
Created: "2026-12-19"
Last Updated: "2026-12-19"
Status: "draft"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source level: "level1"
SOT domain: "benchmark-reference-workloads"
---

# MAP-Bench Contract

MAP-Bench (`arXiv:2611.38913v1`) is the candidate reference workload for
ThemisDB's native multi-model Graph-RAG claim. Its 19 read-only analytical
pipelines cover relational, document, graph and vector models on semantically
linked OpenAlex entities.

The repository contract pins the inspected upstream revision and the H/A/V/G
query catalog, but remains `blocked`. No result is a MAP-Bench result until:

1. MAP-S/M/L artifacts have immutable source and SHA-256 manifests.
2. Dataset use and any required upstream script reuse receive legal review.
   The upstream repository currently declares no license.
3. Every query is translated to native AQL with checked result semantics.
4. Vector queries retain result identity or recall validation around ANN.
5. Graph traversals, shortest paths, document access and relational filtering
   are validated end to end.
6. Cold and hot runs use independent invocations with median latency.
7. Server CPU, memory, I/O, storage and GPU metrics are attached.
8. Native AQL plans and query-writing effort are retained.

`mapbench_contract.json` is the bounded integration SOT. It records the
upstream paper/revision, 19 query patterns, expected models, cache protocol and
currently failed capability gates. `validate_contract.py` validates the
catalog shape and prints the contract hash without downloading data or code.

Validate locally:

```powershell
python benchmarks\map_bench\validate_contract.py
```

This contract does not vendor upstream scripts or OpenAlex-derived datasets and
does not license their use. The current component MMDB benchmark remains
synthetic, internal and non-comparable.

Exact model backend not verifiable from final document text alone.
