---
Author: "ThemisDB Team"
Created: "2026-11-27"
Last Updated: "2026-11-27"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Offline legacy graph assessment and staging

This is an offline, **staging-only** tool. It does not activate a runtime graph
generation, change graph readers/writers, repair records, or modify the source
database.

## Build and run

The target is available in a normal ThemisDB build:

```text
cmake --build <build-dir> --target themis-graph-legacy
themis-graph-legacy assess --source <read-only-db> --report <inventory.json>
themis-graph-legacy stage --source <same-db> --inventory <inventory.json> \
  --mapping <reviewed-mapping.json> --destination <new-staging-db>
```

`assess` uses RocksDB's `DB::OpenForReadOnly` and scans a snapshot of the
**default column family only**, failing if iterator status is not healthy. The
digest covers every key and value in that column family, not the whole database.
Other column families are opened but not inventoried. Candidate records are
sorted by RocksDB byte order and contain exact key/value hashes. Legacy
delimiter parsing is never used to assign ownership.
Recognized graph keys start unresolved; candidate v2 keys are also reported as
unverified. Historical values already overwritten or records no longer present
cannot be reconstructed from a present-day snapshot.

The operator must use a closed, quiescent database or an isolated checkpoint.
The tool does **not** fence a live writer: a read-only RocksDB open alongside a
writer does not establish a safe, stable source. Apply the same precondition
to every `stage` and resume invocation; a snapshot sequence check is not a
cross-process writer fence.

Do not substitute `RocksDBWrapper::Config::read_only` for this tool's native
read-only open: the current TransactionDB wrapper rejects that configuration
instead of providing read-only access.

## Human-reviewed mapping

Create the mapping only after independent review against authoritative source
bytes (for example a verified backup restored to a separate database). It must
be bound to the exact inventory and snapshot and explicitly identify every
candidate record. The compact JSON SHA-256 digest excludes `mapping_sha256`
itself. An example mapping is:

```json
{
  "format": "themis.graph.legacy-mapping.v1",
  "reviewed": true,
  "reviewer": "operator-id",
  "inventory_sha256": "<inventory digest>",
  "snapshot_id": "<inventory source snapshot_id>",
  "records": [
    {
      "source_key_hex": "6e6f64653a67726170683a6e6f6465",
      "source_value_sha256": "<inventory value_sha256>",
      "family": "property",
      "kind": "node",
      "components_hex": ["6772617068", "6e6f6465"]
    }
  ],
  "mapping_sha256": "<SHA-256 of compact, key-sorted JSON with this field omitted>"
}
```

Component fields are raw bytes encoded as hex; there is no parsing of the
legacy key. The tool rejects missing/duplicate source mappings, duplicate v2
targets, malformed candidate codec keys, a changed source snapshot, and
unreviewed or modified mapping files. It writes the original value bytes to a
new separate RocksDB path using the candidate `graph:v2:` codec.

Staging progress and each destination write are committed in one atomic
graph-authorized batch to the isolated destination. Resume by repeating the same `stage` command with
the same source, inventory, mapping, and destination. `--max-records N` can
durably pause after N additional mappings to fit a maintenance window. Resume
verifies already staged values; unexpected pre-existing staging keys cause a
fail-closed error. A paused run returns exit code 3; errors return 2. Before
status becomes `staging_complete_validated`, the tool scans and validates the
whole destination against the exact mapping.

The focused `test_graph_legacy_assessment_IndexFocusedTests` suite includes an
abrupt termination of its own staging CLI child on an isolated database. It
checks the recovered manifest against the exact written prefix and then
resumes and checks the full destination and source. WAL growth is only a
termination trigger; the test fails unless recovery proves a nonempty,
incomplete prefix. This does not select a particular instruction or prove
power-loss durability.

The output remains a separate staging generation. It is not a production
migration: no cross-process writer fence or enforced source quiescence, recovery
of overwritten legacy values, runtime reader/writer conversion, activation
protocol, or rollback/serving validation is provided here. Backup restore and
verification APIs can validate/restore backup payloads, but do not by
themselves establish graph-key ownership or prove that a historical collision
has not destroyed data.
