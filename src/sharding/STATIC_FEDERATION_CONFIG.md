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
configuration contract only; it is not wired into server startup or Raft
membership admission.

## Contract

`StaticFederationConfig::fromJson()` accepts exactly this version-1 shape:

```json
{
  "schema_version": 1,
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
sorted for deterministic output. Consumers may be empty.

`computeCatalogDigest()` hashes a deterministic catalog identity encoding;
it does not inspect model paths or verify model files. The overall
`canonicalSerialization()` is compact JSON with stable key and array order, and
`digest()` is lowercase SHA-256 over those exact bytes.

## Limits and Integration Blocker

The value is immutable through its public API and must be explicitly parsed by
a caller. Existing `DistributedGateway::buildRaftConfig()` constructs a
separate Raft configuration from gateway cluster nodes, while the production
server's shard startup path does not currently consume this federation
contract. There is therefore no safe production composition seam in this
slice. In particular, successful parsing does **not** prove cross-partition
authority, quorum ownership, runtime fencing, startup validation, or that a
Raft group is the sole authority for a domain. Wiring requires a separately
reviewed server/shard composition change that validates the configuration
before accepting relevant operations and binds each static shard voter list to
the actual Raft group configuration.

Focused source: [`test_static_federation_config.cpp`](../../tests/sharding/test_static_federation_config.cpp).
