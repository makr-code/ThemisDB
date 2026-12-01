---
Author: "ThemisDB Team"
Created: "2026-10-09"
Last Updated: "2026-12-01"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

> Exact model backend not verifiable from final document text alone.

# ThemisDB Helm Chart

A Helm chart for deploying ThemisDB - Multi-Model Database with ACID Transactions on Kubernetes.

## Prerequisites

- Kubernetes 1.23+
- Helm 3.8+
- PV provisioner support in the underlying infrastructure (if persistence is enabled)
- [Prometheus Operator](https://github.com/prometheus-operator/prometheus-operator) (optional, required for ServiceMonitor)
- [VPA controller](https://github.com/kubernetes/autoscaler/tree/master/vertical-pod-autoscaler) (optional, required for VPA)
- Grafana with [grafana-sc-dashboard sidecar](https://github.com/grafana/helm-charts/tree/main/charts/grafana) (optional, required for automatic dashboard import)

## Installation

### Add the repository (when available)

```bash
helm repo add themisdb https://makr-code.github.io/ThemisDB
helm repo update
```

### Install the chart

```bash
helm install themisdb themisdb/themisdb
```

### Install from local directory

```bash
helm install themisdb ./helm/themisdb
```

## Configuration

See `values.yaml` for the full list of configurable parameters.

### Core parameters

| Parameter | Description | Default |
|-----------|-------------|---------|
| `replicaCount` | Number of replicas | `1` |
| `image.repository` | Container image repository | `themisdb/themisdb` |
| `image.tag` | Container image tag | `Chart.AppVersion` |
| `service.type` | Kubernetes service type | `ClusterIP` |
| `service.port` | HTTP API service port | `8080` |
| `service.metricsPort` | Prometheus metrics port | `9091` |
| `persistence.enabled` | Enable persistent storage | `true` |
| `persistence.size` | PVC size | `10Gi` |
| `resources.limits.memory` | Memory limit | `2Gi` |
| `resources.limits.cpu` | CPU limit | `1000m` |
| `podDisruptionBudget.enabled` | Create a PodDisruptionBudget | `false` |
| `podDisruptionBudget.minAvailable` | Minimum pods available during a voluntary disruption | `1` |
| `topologySpreadConstraints` | Spread replicas across configured topology domains | `[]` |

### Autoscaling (HPA)

| Parameter | Description | Default |
|-----------|-------------|---------|
| `autoscaling.enabled` | Enable HPA | `false` |
| `autoscaling.minReplicas` | Minimum replicas | `1` |
| `autoscaling.maxReplicas` | Maximum replicas | `10` |
| `autoscaling.targetCPUUtilizationPercentage` | CPU target | `75` |
| `autoscaling.targetMemoryUtilizationPercentage` | Memory target | `80` |

### Vertical Pod Autoscaler (VPA)

| Parameter | Description | Default |
|-----------|-------------|---------|
| `vpa.enabled` | Enable VPA | `false` |
| `vpa.updateMode` | VPA update mode (`Off` / `Initial` / `Recreate` / `Auto`) | `"Off"` |
| `vpa.minAllowed.cpu` | Minimum CPU recommendation | `100m` |
| `vpa.minAllowed.memory` | Minimum memory recommendation | `256Mi` |
| `vpa.maxAllowed.cpu` | Maximum CPU recommendation | `4000m` |
| `vpa.maxAllowed.memory` | Maximum memory recommendation | `8Gi` |

### Metrics & ServiceMonitor

| Parameter | Description | Default |
|-----------|-------------|---------|
| `metrics.enabled` | Enable metrics endpoint | `true` |
| `metrics.serviceMonitor.enabled` | Create ServiceMonitor (requires Prometheus Operator) | `false` |
| `metrics.serviceMonitor.namespace` | Namespace for ServiceMonitor | release namespace |
| `metrics.serviceMonitor.interval` | Scrape interval | `30s` |
| `metrics.serviceMonitor.scrapeTimeout` | Scrape timeout | `10s` |
| `metrics.serviceMonitor.bearerTokenSecret` | Secret containing the `THEMIS_METRICS_TOKEN` bearer token | `{name: "", key: "token"}` |
| `metrics.prometheusRule.enabled` | Create PrometheusRule alerts (requires Prometheus Operator) | `false` |
| `metrics.prometheusRule.runbookUrl` | Link attached to alert annotations | chart README monitoring section |
| `metrics.prometheusRule.alerts.*.threshold` | Availability/error/saturation threshold as applicable | alert-specific |
| `metrics.prometheusRule.alerts.replicationLag.thresholdMs` | Replication lag threshold in milliseconds | `5000` |

### NetworkPolicy

| Parameter | Description | Default |
|-----------|-------------|---------|
| `networkPolicy.enabled` | Enable NetworkPolicy | `true` |
| `networkPolicy.prometheusNamespace` | Namespace allowed to scrape metrics | `"monitoring"` |
| `networkPolicy.allowAllIngress` | Allow all ingress (no podSelector filter) | `false` |
| `networkPolicy.storageEgressPorts` | TCP peer ports allowed in both directions between release pods | `[8766]` |
| `networkPolicy.storageUdpEgressPorts` | UDP peer ports allowed in both directions between release pods | `[8769]` |
| `networkPolicy.additionalIngressPeers` | Additional NetworkPolicy peers for API ingress | `[]` |
| `networkPolicy.dnsNamespaceSelector` / `dnsPodSelector` | Cluster DNS destination selectors | `kube-system` / `k8s-app=kube-dns` |
| `networkPolicy.allowHttpsEgress` | Allow HTTPS (443) egress | `false` |

### Grafana Dashboard ConfigMaps

| Parameter | Description | Default |
|-----------|-------------|---------|
| `grafana.dashboards.enabled` | Create Grafana dashboard ConfigMaps | `false` |
| `grafana.dashboards.namespace` | Namespace for ConfigMaps | release namespace |
| `grafana.dashboards.label` | Label key for Grafana sidecar discovery | `grafana_dashboard` |
| `grafana.dashboards.labelValue` | Label value | `"1"` |
| `grafana.dashboards.categories.llm` | Include LLM dashboards | `true` |
| `grafana.dashboards.categories.performance` | Include Performance dashboards | `true` |
| `grafana.dashboards.categories.security` | Include Security dashboards | `true` |
| `grafana.dashboards.categories.operations` | Include Operations dashboards | `true` |
| `grafana.dashboards.categories.compliance` | Include Compliance dashboards | `true` |
| `grafana.dashboards.categories.plugins` | Include Plugin dashboards | `false` |
| `grafana.dashboards.categories.bt4` | Include BT4/FLARE dashboards | `false` |

### Service Mesh (Istio)

| Parameter | Description | Default |
|-----------|-------------|---------|
| `serviceMesh.istioInject` | Inject Istio sidecar | `false` |
| `serviceMesh.trustSidecarMTLS` | Delegate mTLS to Envoy | `false` |
| `serviceMesh.drainTimeoutMs` | Envoy drain timeout on shutdown | `5000` |

## Image

Official community image on Docker Hub: `themisdb/themisdb`

The chart default already uses this repository. Override `image.repository` only if you want
to deploy from a different registry (for example a private mirror):

```yaml
image:
  repository: registry.example.com/themisdb/themisdb
  tag: latest
```

## Production availability and network policy profile

The chart defaults use one replica, no disruption budget or scheduling
constraints, and an enabled NetworkPolicy. To opt in to the production HA
baseline, use the separate profile:

```bash
helm install themisdb ./helm/themisdb \
  --namespace production --create-namespace \
  --values ./helm/themisdb/values-production.yaml
```

The profile sets three replicas, `minAvailable: 2`, preferred pod anti-affinity,
and hostname topology spread. It also enables the ServiceMonitor and
PrometheusRule monitoring resources. Development defaults keep both optional
Operator resources disabled. Both profiles' NetworkPolicy permits API traffic
to `service.targetPort` from all pods in the release namespace, metrics traffic from the configured
monitoring namespace, and traffic from any source on the health port. Add
`networkPolicy.additionalIngressPeers` for ingress controllers or clients in
other namespaces. Ingress and egress on the configured TCP/UDP peer ports are
restricted to pods of the same release in the same namespace. Egress also
permits cluster DNS on TCP/UDP 53; HTTPS is denied unless explicitly enabled.
Other traffic is denied by this policy, but Kubernetes policies are additive:
other policies selecting these pods may allow more. The unrestricted health
rule is port-scoped because node-originated probe identity varies by CNI; the
base profile probes the API port, while the production profile probes the
health port. Verify probes, DNS selector labels, client access, and required
peer ports against the target cluster and CNI before rollout. Setting
`networkPolicy.enabled=false` omits this chart's policy, relaxing isolation
unless another policy selects the pods.

Run the chart checks with:

```bash
helm lint helm/themisdb
helm lint helm/themisdb -f helm/themisdb/values-production.yaml
python3 -m unittest discover -s helm/themisdb/tests -v
helm/themisdb/tests/smoke-kind.sh
```

These checks run in the `Gate: Helm Chart` workflow for chart changes on
supported branches.
The Kind smoke disables the Operator custom resources because the test cluster
does not install Prometheus Operator CRDs; their production rendering and
selectors are covered by the Python chart tests.

The NetworkPolicy tests verify the rendered allow/deny rules; validate actual
packet enforcement with the CNI used by the target cluster. The Kind smoke test
checks API-server admission and installed resources; the default Kind CNI does
not verify NetworkPolicy packet enforcement.

The chart's single `Deployment` storage volume is not converted into per-pod
storage by this profile. Production operators must provision and validate a
storage/replication design suitable for multiple replicas before rollout.

## Prometheus Operator integration

The production profile requires the Prometheus Operator CRDs
(`ServiceMonitor` and `PrometheusRule`) and a Prometheus instance whose
`serviceMonitorSelector` and `ruleSelector` match the chart or configured
`metrics.*.labels`. Keep the ServiceMonitor in the monitoring namespace only
when Prometheus selects that namespace; the chart's `namespaceSelector`
continues to discover Services in the release namespace. The named Service
port `metrics` maps to the application HTTP container port, where `/metrics`
is served, so scrape traffic must reach `service.targetPort` (`8080` by
default).

The ThemisDB metrics endpoint rejects non-loopback clients unless they provide
the bearer token configured as `THEMIS_METRICS_TOKEN`. Create that Secret and
inject it into ThemisDB, then point the ServiceMonitor at the same Secret:

```bash
kubectl -n production create secret generic themisdb-monitoring \
  --from-literal=token='<strong-random-token>'

helm upgrade --install themisdb ./helm/themisdb \
  --namespace production \
  --values ./helm/themisdb/values-production.yaml \
  --set metrics.serviceMonitor.bearerTokenSecret.name=themisdb-monitoring \
  --set-string 'themisdb.env[0].name=THEMIS_METRICS_TOKEN' \
  --set-string 'themisdb.env[0].valueFrom.secretKeyRef.name=themisdb-monitoring' \
  --set-string 'themisdb.env[0].valueFrom.secretKeyRef.key=token'
```

Place the monitoring Secret in the ServiceMonitor namespace because Prometheus
Operator reads bearer-token references from that namespace. If it differs from
the release namespace, create an identically named Secret there and use a
separately managed secret for `THEMIS_METRICS_TOKEN` in the release namespace.

### Monitoring alert response

The production PrometheusRule includes:

| Alert | Meaning | Immediate response |
|-------|---------|--------------------|
| `ThemisDBUnavailable` | Fewer than `minAvailable` targets are scrapeable | Check pods, readiness, the ServiceMonitor selection, token, and NetworkPolicy |
| `ThemisDBHighErrorRate` | `vccdb_errors_total / vccdb_requests_total` exceeds the configured ratio | Inspect 4xx/5xx response causes, deployments, dependencies, and recent configuration |
| `ThemisDBCPUSaturated` / `ThemisDBMemorySaturated` | Container use exceeds the configured fraction of its Kubernetes limit | Confirm load and throttling/OOM events, then scale or rebalance before changing limits |
| `ThemisDBReplicationLagHigh` | Replication exceeds the configured millisecond threshold | Check peer health, WAL transport, storage latency, and catch-up; follow the [failover runbook](../../docs/production/RUNBOOKS/FAILOVER_RUNBOOK.md) if lag threatens consistency |

CPU and memory alerts require `cAdvisor`/kubelet container metrics and
`kube-state-metrics` resource-limit series in the selected Prometheus. Disable
or customize the replication alert when the deployed topology does not expose
`themisdb_replication_lag_max_ms`. Alert expressions, durations, severities,
and thresholds are configurable under
`metrics.prometheusRule.alerts`. Validate every alert in staging with a real
scrape and a controlled threshold breach; an enabled endpoint alone is not
evidence of alert coverage.

## Upgrading

```bash
helm upgrade themisdb themisdb/themisdb
```

### Upgrade notes

**0.1.x → 0.2.x**
- `service.metricsPort` default changed from `4318` to `9091` (Prometheus-compatible).
  If you relied on the OTel HTTP port `4318` as the scrape target, update your
  `values.yaml` accordingly.
- ServiceMonitor now references the named port `metrics` on the Service.
  Ensure `metrics.serviceMonitor.enabled=true` and the Prometheus Operator is installed.
- This version introduced optional `NetworkPolicy`, `VPA`, and Grafana
  `ConfigMaps`. The current chart enables NetworkPolicy by default.

### NetworkPolicy default change

Fresh installs and upgrades that adopt the current chart defaults create a
NetworkPolicy even without `values-production.yaml`. Existing values, including
values retained by `helm upgrade --reuse-values`, may still set
`networkPolicy.enabled=false`. Review effective values before upgrading.
Clients outside the release namespace, nonstandard DNS, and external services
may stop working until their access is configured and validated. For a
deliberate opt-out set `networkPolicy.enabled=false`; this removes the chart's
isolation policy and requires an alternative protection or an accepted risk.

### Production profile upgrade and rollback

Applying `values-production.yaml` to an existing release changes the Deployment
to three replicas and creates a PDB and NetworkPolicy. Confirm that at least
three suitable nodes are available, configure `additionalIngressPeers` and DNS
selectors for the cluster, and ensure the data volume supports the planned
replica/replication model before upgrading. Existing clients outside the
release namespace may lose API access until explicitly allowlisted. The PDB
can block voluntary node drains when fewer than two pods are healthy; resolve
readiness issues before maintenance rather than bypassing the budget.

Rollback with the previous values file or `helm rollback <release> <revision>`.
Helm removes the profile's PDB and NetworkPolicy when rolling back to values
that disable them; network isolation is therefore relaxed and replica count
returns to the selected prior value. Confirm the application and client paths
after rollback. Do not treat Helm rollback as a data rollback.

## Uninstalling

```bash
helm uninstall themisdb
```

> Note: This will not delete the PersistentVolumeClaim. To fully remove the data:
> ```bash
> kubectl delete pvc -l app.kubernetes.io/name=themisdb
> ```

## Dependencies

This chart has no hard Helm dependencies, but the following operators unlock optional features:

| Feature | Operator / Component |
|---------|---------------------|
| `metrics.serviceMonitor` | [Prometheus Operator](https://github.com/prometheus-operator/prometheus-operator) |
| `vpa` | [VPA controller](https://github.com/kubernetes/autoscaler/tree/master/vertical-pod-autoscaler) |
| `grafana.dashboards` | [Grafana chart](https://github.com/grafana/helm-charts) with `sidecar.dashboards.enabled=true` |
| `serviceMesh.istioInject` | [Istio](https://istio.io/) control plane |

## License

Apache License 2.0 - See [LICENSE](../../LICENSE) for details.
