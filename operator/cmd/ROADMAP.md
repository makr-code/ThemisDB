---
Author: "ThemisDB Team"
Created: "2026-12-05"
Last Updated: "2026-12-06"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# Kubernetes Operator Roadmap

## Current Status

The operator owns a StatefulSet, headless Service, replication ConfigMap and
PodDisruptionBudget and publishes observed Pod/replication status. It also
has unit and fake-client integration tests. Source presence is not production
deployment evidence.

The current runtime contract is incomplete: no runtime consumer was found for
the emitted `THEMISDB_*` variables, the ConfigMap is not mounted, Pod ports
and paths differ from the published Docker runtime contract, and several CRD
fields do not create or configure corresponding runtime resources.

On 2026-12-06, `go test ./internal/controller` passed (0.211s) from the
`operator/` module. Its reconciler integration tests use controller-runtime's
`fake.Client`; they verify generated Kubernetes objects, not a live API server,
Pod startup, runtime configuration, HTTP probes or persistence across Pod
restart. The real-cluster acceptance below remains open.

This operator gap is `WR-16` in the cross-module
[Provider/Consumer Wiring Matrix](../../src/PROVIDER_CONSUMER_WIRING_GAPS.md).

## In Progress

- [ ] **P0: Align operator Pod contract with a real ThemisDB runtime
  (OPERATOR-RUNTIME-01)** (Target: v2.5.0). Define and implement the effective
  container image tag, HTTP/health/metrics ports, data mount, environment
  variables, config/secret mounts and lifecycle probes used by the built server.
  The CRD must not emit settings that the server ignores. Acceptance:
  deployed smoke cluster verifies image pull, `/health` and `/ready` paths,
  RocksDB persistence across Pod restart, effective data mount, PVC class,
  CRD-to-runtime config, Secret/RBAC/mTLS behavior and no mutation of
  unsupported fields. Record container and server versions used.
- [ ] **P0: Replace annotation-derived topology with verified runtime topology
  evidence (OPERATOR-TOPOLOGY-01)** (Target: v2.5.0). The controller currently
  defaults missing roles to follower and lag to zero, and synthesizes
  LastHeartbeat during reconciliation. Connect status to an explicit
  management API or remove topology claims. Acceptance: real Pod/API tests
  distinguish known leader, in-sync, lagging, failed, unknown, missing
  heartbeat and stale status; no stale topology remains ready after failure.
- [ ] **P1: Wire the replication ConfigMap or remove it as a runtime contract
  (OPERATOR-CONFIG-01)** (Target: v2.5.0). Either mount and consume the
  ConfigMap through the server contract or stop publishing it. Define precedence
  against `THEMISDB_*` environment variables and CLI/config-file settings.
  The comment above `reconcileReplicationConfigMap` currently claims the Pods
  mount the ConfigMap, while the StatefulSet builder declares only the data
  PVC mount; correct this source/documentation mismatch as part of the chosen
  contract rather than treating the comment as wiring evidence.

## Implementation Phases

### Phase 1: Design / API Contract
- [ ] Freeze the supported subset of ThemisDBSpec and state the required
  runtime mapping for image, storage, replication, security, monitoring,
  sharding and backup fields.
- [ ] Define ownership and precedence for Kubernetes Secrets, ConfigMaps,
  StatefulSet environment, CLI and runtime config.

### Phase 2: Core Implementation
- [ ] Apply only source-backed runtime fields; add explicit unsupported-field
  status instead of silently claiming activation.
- [ ] Align container ports, data mount and health/readiness endpoints with the
  released image.

### Phase 3: Error Handling and Edge Cases
- [ ] Cover pod deletion, image mismatch, PVC mismatch, partial rollout,
  unavailable topology API, stale status and failed CRD updates.
- [ ] Make status transition and PDB behavior explicit; do not infer quorum
  solely from Kubernetes Ready.

### Phase 4: Tests
- [ ] Keep fake-client tests plus a real Kubernetes integration/smoke cluster.
- [ ] Add tests for ConfigMap/Secret mounts, rolling update, PVC retention,
  Pod restart, leader change, lag, failover and delete-finalizer paths.

### Phase 5: Performance/Hardening
- [ ] Measure reconcile and status-update behavior under replica churn.
- [ ] Enforce bounded retry and explicit degraded behavior instead of
  reconciling from assumed topology.

### Phase 6: Documentation and Acceptance
- [ ] Publish a deployable CRD example with supported fields only.
- [ ] Record test cluster, Kubernetes version, image digest and measured
  readiness/rollout/failover outcomes.

## Production Readiness Checklist

- [ ] Real runtime Pod contract verified against release image
- [ ] Health/readiness/quorum evidence distinct
- [ ] Secret/config/PVC lifetime verified
- [ ] Topology API or explicit annotation contract published
- [ ] Real Kubernetes integration test pass retained
- [ ] Security review for RBAC, Secrets, image registry and network policy
- [ ] Operator benchmark/latency and churn evidence

## Known Issues & Limitations

- [!] CRD fields can appear declarative without runtime wiring.
- [!] Annotation-derived topology may be stale or fabricated.
- [!] ConfigMap and environment values are not proven to reach server logic.
- [!] Docker and operator port/data contracts have not been reconciled.

## Breaking Changes

- Adding required Secret/config/PVC contracts may require migration for
  existing CRs. Any `spec` field whose runtime behavior changes must include
  a versioning/migration note.
