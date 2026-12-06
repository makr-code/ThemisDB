---
Author: "ThemisDB Team"
Created: "2026-12-05"
Last Updated: "2026-12-05"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# Static Federation Configuration Contract

This page documents the standalone validated value type in
[`include/sharding/static_federation_config.h`](../../include/sharding/static_federation_config.h)
and its implementation in
[`static_federation_config.cpp`](static_federation_config.cpp). It is a static
configuration contract, not a server-startup policy.

## Contract

`StaticFederationConfig::fromJson()` accepts exactly this version-2 shape.
Version 1 is rejected; no migration or compatibility parser is provided.

```json
{
  "schema_version": 2,
  "cluster_id": "cluster-a",
  "authority_shard_id": "shard-a",
  "shards": [{"shard_id": "shard-a", "voters": ["node-a", "node-b"]}],
  "base_model_catalog": {
    "digest": "<catalog SHA-256>",
    "models": [{"model_id": "base-8b", "sha256": "<model SHA-256>"}]
  },
  "domains": [{
    "tenant_id": "tenant-1",
    "domain": "legal",
    "base_model_digest": "<model SHA-256>",
    "catalog_digest": "<catalog SHA-256>",
    "owner_shard": "shard-a",
    "consumer_shards": ["shard-b"]
  }]
}
```

All fields are mandatory. Unknown fields, duplicate JSON object keys, malformed
JSON, duplicate shard/model/domain identities, duplicate voters or consumers,
empty voter sets, invalid identifiers, uppercase/non-hex/non-64-byte digests,
unknown owner/consumer shard references, unknown base-model digests, and catalog
digest mismatches are rejected with `std::invalid_argument`. IDs are ASCII
identifiers, 1–128 bytes, beginning with an ASCII alphanumeric and continuing
with ASCII alphanumerics, `_`, `-`, `.`, or `:`. The model catalog contains
between one and four entries.

Each domain key is `(tenant_id, domain, base_model_digest)` and has one required
owner shard. Its consumer list must refer to configured shards, be unique, and
exclude the owner; validated voter, shard, model, domain, and consumer lists are
sorted for deterministic output. Consumers may be empty. `authority_shard_id`
must reference one configured shard, and its normalized voter list is exposed
as the pinned authority voter set. `matchesShardVoters()` checks that a caller's
initial Raft membership exactly matches the configured voter IDs.

`RaftShardManager::Config::static_federation_config` can bind this parsed value
to group initialization. When supplied, the manager rejects unknown groups or
any initial voter list that does not match exactly. It also requires a verified
mTLS peer-config resolver for multi-voter groups; that resolver must bind
configured member IDs to authenticated TLS identities. This check is local
configuration validation, not proof that all partitions use the same bootstrap
identity.

`computeCatalogDigest()` hashes a deterministic catalog identity encoding;
it does not inspect model paths or verify model files. The overall
`canonicalSerialization()` is compact JSON with stable key and array order, and
`digest()` is lowercase SHA-256 over those exact bytes.

## Limits and Integration Blocker

The value is immutable through its public API and must be explicitly parsed by
a caller. `cluster_id` and `authority_shard_id` make the intended authority
bootstrap identity explicit, while `matchesShardVoters()` detects only local
configuration mismatch. Neither operation authenticates the configuration or
proves that every partition uses the same identity. The production server
startup path does not currently construct/configure `RaftShardManager` with
this federation contract, so there is still no production authority wiring.
Existing `DistributedGateway::buildRaftConfig()` constructs a separate Raft
configuration from gateway cluster nodes and does not consume this contract.
Successful parsing and local membership validation do **not** prove committed
membership, cross-partition authority, quorum ownership, or runtime fencing.
Server startup must pin the trusted bootstrap identity and bind authenticated
peers and actual Raft membership to the exact authority voter set. Owner
transitions, training reservations and manifest publication must then share
the authority's single commit order.

Focused source: [`test_static_federation_config.cpp`](../../tests/sharding/test_static_federation_config.cpp).
