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

# Kubernetes Operator Architecture

## Kontext

`operator/cmd` starts the controller-runtime manager and health probes.
`operator/internal/controller` reconciles the `vcc.io/v1alpha1` `ThemisDB`
custom resource into a StatefulSet, headless Service, ConfigMap and
PodDisruptionBudget.

The implementation is a replication-topology operator surface, not yet a
complete deployment controller for every CRD field.

## Provider / consumer boundary

**Provides:** reconciliation for StatefulSet, Service, replication ConfigMap
and PDB resources; status phases and topology conditions derived from Pods.

**Consumes:** Kubernetes objects and Pod annotations/conditions. The controller
does not currently establish a source-backed management-API connection for
topology/leadership data.

**Contract:** owner references and finalizers protect owned resources.
Status is derived from readiness, pod annotations and conditions. The
reconciler does not prove that the annotations or environment variables are
consumed by the ThemisDB runtime.

## Runtime wiring observed in source

- The StatefulSet image is
  `ghcr.io/makr-code/themisdb:<spec.version>`.
- A pod has container ports `7070` and metrics `4318`.
- Health is probed with `GET /health` on port `7070`; readiness uses
  `GET /ready` on the same port.
- Data is mounted at `/var/lib/themisdb` through a PVC named `data`.
- Replication settings are passed as `THEMISDB_*` environment variables.
- A replication ConfigMap is created but is not mounted or attached to the
  Pod template by the inspected controller.
- The controller comment above `reconcileReplicationConfigMap` says Pods mount
  that ConfigMap, but the StatefulSet builder mounts only the `data` PVC; the
  comment is not evidence of runtime configuration wiring.
- No production caller for the `THEMISDB_*` names was found under `src/`;
  absence of a runtime consumer prevents claiming effective replication
  configuration.

These values must be reconciled with the Docker runtime contract, which uses
HTTP `8080`, health/error `9090`, and RocksDB data at
`/var/lib/themis/data`. The operator currently has no source-backed evidence
that these contracts map to the same server binary build.

## CRD versus runtime behavior

The CRD declares sharding, security, monitoring and backup fields. The
inspected StatefulSet and reconciliation loop do not establish runtime use for
all of these fields:

- sharding/gossip settings are not reflected by the inspected Pod contract;
- MTLS, RBAC and field-encryption flags are not a substitute for configuring
  Kubernetes Secrets or runtime authentication;
- Grafana/OpenTelemetry and backup settings do not create deployment resources;
- image, replicas, resources, topology spread, PVC and basic replication
  variables are part of the currently generated Pod/StatefulSet shape.

## Failure domains

- A ready Kubernetes Pod with wrong or ignored runtime configuration is not
  evidence of quorum or replication correctness.
- Missing or stale role/lag annotations become defaults:
  follower role and lag `0`; the status is therefore not a transport-verified
  topology.
- Updating a StatefulSet does not prove a Pod is using the CRD result until
  runtime readiness and topology evidence exist.
- LastHeartbeat is synthesized at reconciliation time rather than sourced
  from a ThemisDB heartbeat.
- The ConfigMap update is not mounted into Pods, so the map alone has no
  runtime effect.

## Explicit non-goals

- No claim that the operator performs leader election or failover itself.
- No claim that CRD security/monitoring/backup fields are already effective.
- No claim that Pod readiness equals storage quorum or write availability.
- No universal wrapper or generic reconciliation abstraction is required.

## Source references

- `operator/cmd/main.go`
- `operator/api/v1alpha1/types.go`
- `operator/internal/controller/themisdb_controller.go`
- `operator/internal/controller/themisdb_controller_test.go`
- `operator/internal/controller/reconciler_integration_test.go`
