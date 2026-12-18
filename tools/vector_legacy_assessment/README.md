---
Author: "ThemisDB Team"
Created: "2026-12-11"
Last Updated: "2026-12-11"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Offline legacy vector inventory

`themis-vector-legacy-assessment` creates a read-only inventory of legacy
`vec:` records. It never writes to the source database, assigns a collection
from key spelling, migrates records, or treats TVOWN metadata as authorization.
Every candidate remains `unresolved`, including records with a structurally
valid TVOWN v1 claim.

Build and run:

```text
cmake --build <build-dir> --target themis-vector-legacy-assessment
themis-vector-legacy-assessment assess --source <closed-or-isolated-db> --report <outside-db>/vector-inventory.json
themis-vector-legacy-assessment validate-mapping --inventory <inventory-json> --mapping <mapping-json>
themis-vector-legacy-assessment stage --source <closed-or-isolated-db> --inventory <inventory-json> --mapping <mapping-json> --destination <new-staging-db>
```

The report contains exact candidate keys in hexadecimal plus key/value hashes
so a later human-reviewed mapping can bind to the assessed bytes. It does not
include vector payloads or decoded owner values. Protect the report because key
bytes may still contain application identifiers. The snapshot digest covers all
keys and values in the default column family; other column families are not
inventoried.

Use a closed database or an isolated checkpoint. Native read-only open and a
RocksDB snapshot do not fence a live writer. The report path must be outside
and separate from the source database; existing reports are never overwritten.
Publishing uses a temporary file and a hard link, so the report filesystem
must support hard links. This tool is only an assessment prerequisite. It does
not establish an authoritative owner mapping, recovery of overwritten records,
a migration protocol, or gRPC readiness.

`validate-mapping` requires every inventoried vector record exactly once and
matches key/value hashes plus snapshot ID. It rejects stale, duplicate,
incomplete or malformed authority mappings.

`stage` writes a separate staging RocksDB database containing scoped `v2:vec:`
records and TVOWN v1 metadata. It creates namespace manifests/generation sidecars
and stops before runtime cutover. It does not infer ownership, dual-read legacy
and staged namespaces, fence live writers, or replace the source database.
