---
Author: "ThemisDB Team"
Created: "2026-12-14"
Last Updated: "2026-12-14"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Offline legacy vector inventory and mapping validation

`themis-vector-legacy-assessment` is an offline production prerequisite for
legacy-vector migration planning. It exposes assessment, strict mapping
validation, and isolated schema-v2 staging:

```text
cmake --build <build-dir> --target themis-vector-legacy-assessment
themis-vector-legacy-assessment assess --source <closed-or-isolated-db> --report <outside-db>/inventory.json
themis-vector-legacy-assessment validate-mapping --inventory <inventory.json> --mapping <operator-mapping.json>
themis-vector-legacy-assessment stage --source <closed-or-isolated-db> --inventory <inventory.json> --mapping <operator-mapping.json> --plan <stage-plan.json> --destination <new-db>
```

`stage` is deliberately staging-only. It creates a new RocksDB destination and
never adopts, replaces, dual-reads, cuts over, rolls back, or activates source
data. The destination must not exist. Any validation or I/O failure deletes only
that explicitly created destination.

## Assessment

`assess` opens the closed or isolated RocksDB source through
`DB::OpenForReadOnly` and inventories exact `vec:`-prefixed records from one
RocksDB snapshot. Only the **default column family** is scanned. The report has
hexadecimal key identifiers, key/value SHA-256 hashes, sizes, and unresolved
TVOWN-claim classifications. It contains no vector payloads or decoded owner
values.

Protect the report: key identifiers can still disclose application identifiers.
The report must be outside and separate from the source. Existing reports are
never overwritten. Publication uses a temporary file and a hard link, so the
report filesystem must support hard links.

The source must be closed or isolated. Native read-only open and a RocksDB
snapshot do not fence a live writer. The snapshot digest covers all current
records in the default column family; historical values that were overwritten
cannot be recovered. Other column families are opened only as required to open
the database and are not inventoried.

Every record remains `unresolved`. A structurally valid TVOWN value is only a
claim and key spelling is never parsed to infer tenant, collection, index, or
ownership.

## Operator mapping

An operator must independently create and supply the authority mapping. The
tool does not infer it, adopt existing TVOWN values as authority, or derive scope
from legacy keys. The mapping format is:

```json
{
  "format": "themis.vector.legacy-authority-mapping.v1",
  "source_snapshot_id": "<inventory source.snapshot_id>",
  "records": [
    {
      "key_hex": "<exact inventory key_hex>",
      "key_sha256": "<exact inventory key_sha256>",
      "value_sha256": "<exact inventory value_sha256>",
      "tenant_id": "<authoritative value>",
      "collection": "<authoritative value>",
      "logical_index_name": "<authoritative value>",
      "logical_pk": "<authoritative value>"
    }
  ]
}
```

Validation requires every inventoried vector exactly once and checks the exact
snapshot ID, key bytes, key hash, and value hash. It rejects stale, incomplete,
duplicate, ambiguous-target, malformed, or unknown mappings. Validation is
read-only; it does not produce a migration manifest.

## Explicit stage plan

The plan is operator-supplied; namespace, dimension, metric, vector field and
generation metadata are never inferred. One object is required for each mapped
`(tenant_id, collection, logical_index_name)` namespace:

```json
{
  "format": "themis.vector.legacy-stage-plan.v1",
  "namespaces": [
    {
      "tenant_id": "<approved target tenant>",
      "collection": "<approved target collection>",
      "logical_index_name": "<approved target index>",
      "dimension": 384,
      "metric": "COSINE",
      "vector_field": "embedding",
      "generation_contract": {
        "embedding_model_id": "model-id",
        "embedding_model_hash": "model-release-or-content-hash",
        "embedding_dim": 384,
        "chunking_profile_id": "chunk-profile",
        "chunking_profile_hash": "chunk-profile-hash",
        "index_schema_version": "2.0",
        "ann_backend": "hnsw"
      }
    }
  ]
}
```

`metric` is `COSINE`, `L2`, or `DOT`. `ann_backend` must be exactly `hnsw` or
`brute-force`, matching the build. Schema-v2 production staging currently
supports only the plaintext `embedding` vector field. Each mapping record must
resolve to exactly one plan namespace; duplicate namespaces and unused plan
namespaces are rejected. Every namespace must receive at least one mapping.

Staging calls mapping validation first, rechecks the complete source inventory,
opens the source read-only, decodes each exact value as a `BaseEntity`, and
rejects missing, nonfinite, wrong-dimension and encoded/quantized vectors. It
preserves ordinary source fields, uses the mapped logical PK, and replaces any
source ownership claim with exact mapped TVOWN v1. Records are written only
through `VectorIndexManager::initScoped()` and manager-owned adds, so the
destination receives v2 keys, schema-v2 manifests, generation counters, count,
digest and the complete contract.

Before reporting success, the tool destroys its managers, closes and reopens the
destination, initializes the same contract, rebuilds and searches every staged
record, then closes the destination again. A JSON summary reports
`complete_reopen_validated` and `staging_only_not_runtime_cutover`.

## Explicit limitations

Staging establishes a self-validated new generation, not authoritative serving
readiness. It provides no source live-writer fencing or replacement, source-value
recovery, runtime adoption, dual-read, cutover, rollback, gRPC publication, or
ANN snapshot identity. Those remain separate gates.
