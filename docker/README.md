---
Author: "ThemisDB Team"
Created: "2025-12-14"
Last Updated: "2026-12-20"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

> Exact model backend not verifiable from final document text alone.

# ThemisDB Docker Guide

This directory contains the repository's Docker assets for builds, local execution, and release-oriented container workflows.

## Canonical build entrypoint

The release workflows build [Dockerfile.unified](Dockerfile.unified). The root
[../Dockerfile](../Dockerfile) is an alternative local build entrypoint.

## Scope

- root Docker image build for local and CI builds
- cache-aware vcpkg and BuildKit setup
- runtime and compose support for development/test workflows
- edition-specific support files under [community](community), [enterprise](enterprise), and [hyperscaler](hyperscaler)

## Base Image Versioning Strategy

### Root and release Dockerfiles

- `../Dockerfile` and `Dockerfile.unified` pin Ubuntu 24.04 by manifest digest in
  their build/runtime stages. Monitoring images are already digest-pinned.
- The release runtime stage upgrades inherited Ubuntu packages after its bounded
  APT index refresh, before installing runtime dependencies. This applies available
  fixes to base packages such as `libc-bin`; refresh or upgrade failures stop the
  build. Digest pinning alone does not guarantee current security patches.
- Dependabot checks `/` and `/docker` weekly and opens update pull requests
  against `develop`; updates are not auto-merged.
- The release workflow signs the staged multi-architecture digest with keyless
  Cosign, verifies its GitHub Actions identity, then publishes release tags only
  when the promoted tags retain that signed digest. SLSA provenance remains a
  separate attestation.

### Ethics AI Dockerfile (Dockerfile.ethics-ai)

- **Base image:** `python:3.11-slim`
- **Rationale:** Python slim images receive regular patch updates within the major.minor version
- **Benefit for cross-compilation:** Allows automatic Python 3.11.x security patches across platforms
- **Note:** `-slim` is preferred over `-slim-bookworm` to allow flexibility in underlying Debian version

## Local build

From the repository root:

```bash
docker buildx build --progress=plain --load \
  --platform linux/amd64 \
  -f docker/Dockerfile.unified \
  -t themisdb:test \
  --build-arg THEMIS_EDITION=COMMUNITY \
  --build-arg ENABLE_LLM=OFF \
  --build-arg FORCE_CPU_ONLY=ON \
  .
```

This is the recommended smoke test for validating the root build path with cache-aware BuildKit layers.
The root build also keeps sccache data in an architecture-specific BuildKit
cache mount, so repeated or interrupted builds can reuse completed compiler
results without sharing artifacts across target architectures.

Both the root Dockerfile and `docker/Dockerfile.unified` enable MCP at build
time by default. Set `--build-arg ENABLE_MCP=OFF` to disable it; the Minimal
edition forces MCP off. MCP-enabled images also contain the DevDB stdio adapter
and Python runtime. Compilation does not start or expose the native MCP server.
The existing developer database currently uses the separate host-side adapter.
The root Docker build disables the optional Chimera adapters and their tests;
it does not copy the external Chimera sources into the build image.

### CI parity and optional multi-arch

`release-docker-image.yml` now defaults to `linux/amd64` for faster, more reliable release-consumer builds.
To reproduce that path locally:

```bash
docker buildx build --progress=plain --load \
  --platform linux/amd64 \
  -f docker/Dockerfile.unified \
  -t themisdb:ci-amd64 \
  --build-arg THEMIS_EDITION=COMMUNITY \
  --build-arg FORCE_CPU_ONLY=ON \
  .
```

When you explicitly need a multi-arch image (for example pre-release validation), run:

```bash
docker buildx build --progress=plain --push \
  --platform linux/amd64,linux/arm64 \
  -f docker/Dockerfile.unified \
  -t ghcr.io/<owner>/themisdb:multiarch-test \
  --build-arg THEMIS_EDITION=COMMUNITY \
  --build-arg FORCE_CPU_ONLY=ON \
  .
```

## Buildx Builder starten

`docker buildx start` ist kein gültiger Buildx-Befehl. Wenn ein benannter Builder gestoppt ist, starte ihn mit Bootstrap:

```bash
docker buildx ls
docker buildx inspect themisdb-multiarch --bootstrap
```

Falls der Builder noch nicht existiert, ihn zuerst anlegen und dann aktivieren:

```bash
docker buildx create --name themisdb-multiarch --use
docker buildx inspect themisdb-multiarch --bootstrap
```

Damit wird der Docker-Container-Builder gestartet und für `docker buildx build` bereitgestellt.

## Cache-aware build behavior

The current build uses BuildKit cache mounts for:

- apt package cache
- vcpkg downloads
- vcpkg buildtrees
- vcpkg packages

This avoids repeated re-downloads and keeps the Docker build reproducible across rebuilds.

## Important note about stale cache directories

A known failure mode is when a cached vcpkg directory already exists and the build tries to clone into it again:

```text
fatal: destination path '/opt/vcpkg' already exists and is not an empty directory.
```

The root Dockerfile handles this by checking for the repository metadata before cloning and by creating the cache directories before bootstrap.

## Runtime contract

Applies to images built from [Dockerfile.unified](Dockerfile.unified) (published image) and [../Dockerfile](../Dockerfile).

| Port  | Purpose | Notes |
|-------|---------|-------|
| 8080  | HTTP REST/AQL API, `/health`, `/metrics` | `THEMIS_PORT` / `server.port` |
| 9090  | Health/error service (`/health`, `/health/components`, `/errors`) | `THEMIS_HEALTH_PORT`, bound to `0.0.0.0` via `THEMIS_HEALTH_BIND_ADDRESS` |
| 50051 | gRPC (WAL shipping + ThemisDB API) | Starts only with `THEMIS_WAL_GRPC_ENABLE_MTLS=true` (+ cert/key/CA paths) or `THEMIS_WAL_GRPC_ALLOW_INSECURE=true` (dev only); `THEMIS_WAL_GRPC_HOST` / `THEMIS_WAL_GRPC_PORT` |
| 9091 | Bundled Prometheus UI/API | Opt-in monitoring only |
| 3000 | Bundled Grafana UI | Opt-in monitoring only |

Sub-servers and protocols:

| Component | Listener | Notes |
|-----------|----------|-------|
| MCP (`/v1/ai/*`, SSE/WebSocket transports) | HTTP port (8080) | No separate MCP port; stdio transport needs no port |
| WebSocket, SSE, GraphQL (`/graphql`) | HTTP port (8080) | – |
| gRPC-Web proxy (`POST /grpc-web/*`) | HTTP port (8080) | Forwards to `127.0.0.1:<THEMIS_WAL_GRPC_PORT>`; override with `THEMIS_GRPC_WEB_BACKEND`. Uses a plaintext channel, so it cannot reach an mTLS-only gRPC server |
| Tensor-fragment shard RPC | `sharding.tensor_fragment_rpc.listen_address` | Opt-in, mTLS required, no default; use a port other than 50051 (e.g. `0.0.0.0:50052`) and publish it yourself |
| HTTP/3 (QUIC) | – | Not enabled by `themis_server` |
| OTLP tracing (4318) | outbound | Client to a collector, not a listener |

Ports `18765`, `8765`, `8529` and `5432` are not served by the container; older compose files and docs that map them are obsolete.

| Path | Purpose |
|------|---------|
| `/etc/themis/config.yaml` | Default config ([config/config.yaml](config/config.yaml)); mount your own file read-only to replace it |
| `/var/lib/themis/data` | RocksDB data (`VOLUME`); `THEMIS_DATA_DIR` / `storage.rocksdb_path` |
| `/logs` | Audit logs (`audit.jsonl`, `retention_audit.jsonl`) of the published image |
| `/opt/themis/share/doc` | Matching `README.md`, `CHANGELOG.md`, quick-start, setup, release, versioning, and license documents, plus this guide as `DOCKER.md` |

The release workflow validates these documentation files inside every platform
image. It also renders [HUB_README.md](HUB_README.md) with the exact release tag
from the canonical [../packaging/PUBLISHING_METADATA.json](../packaging/PUBLISHING_METADATA.json) configuration. After
the signed multi-architecture manifest is published, it updates the Docker Hub
short description, repository Overview, and immutable-tag policy, then verifies
the configured categories and records portal-only manual fields (logo, source
link, collaborators, visibility, automated builds) in the job summary and
90-day evidence artifact.

Settings precedence: **CLI flag > environment variable > config file > built-in default**.

## Kubernetes operator boundary

The operator in `operator/` manages a CRD, StatefulSet, headless Service,
ConfigMap and PodDisruptionBudget. It is not yet proof of the Docker runtime
contract or of live replication correctness. The operator currently uses
different sample ports and a `/var/lib/themisdb` data mount than the documented
published container contract; its generated `THEMISDB_*` environment variables
and replication ConfigMap have no verified runtime consumer in the inspected
source tree. Treat status/leader/lag values as reconciliation observations,
not transport-measured quorum, until `OPERATOR-RUNTIME-01` and
`OPERATOR-TOPOLOGY-01` are complete.

| Setting | CLI | Environment | Config key |
|---------|-----|-------------|-----------|
| Config file | `--config` | `THEMIS_CONFIG` | – |
| Bind host | `--host` | `THEMIS_HOST` | `server.host` |
| HTTP port | `--port` | `THEMIS_PORT` | `server.port` |
| Data directory | `--data-dir` | `THEMIS_DATA_DIR` | `storage.rocksdb_path` |
| Worker threads | `--threads` | `THEMIS_WORKER_THREADS` | `server.worker_threads` |

Authentication-disabled operation is explicit development opt-in only:
`THEMIS_ALLOW_UNAUTHENTICATED=true`. Community images set this default in the
entrypoint only when the variable is absent; a caller-provided value is never
overwritten. Non-loopback production listeners must
configure authentication. Authenticated non-loopback listeners require TLS or
`THEMIS_TRUSTED_PROXY=true` behind a verified trusted-proxy topology.

An explicitly requested config file (`--config`/`THEMIS_CONFIG`) that cannot be read, or an invalid port/thread value, aborts startup. The image `CMD` is empty, so no CLI flag silently overrides your environment. The container healthcheck probes `http://127.0.0.1:${THEMIS_PORT:-8080}/health`; set `THEMIS_PORT` (not only `server.port`) when changing the port.

```bash
docker run -d --name themisdb \
  -p 8080:8080 -p 9090:9090 \
  -v themis_data:/var/lib/themis/data \
  -v "$(pwd)/config.yaml:/etc/themis/config.yaml:ro" \
  makrcode/themisdb:latest
```

Migration from images before this contract: data previously lived in `/app/data/themis_server` (not a volume). To keep an existing mount, set `-e THEMIS_DATA_DIR=/app/data/themis_server`. Mounts at `/data` or `/etc/themis/config/` were never read; move them to `/var/lib/themis/data` and `/etc/themis/config.yaml`.

### Bundled monitoring

The runtime images include Prometheus 3.14.0 and Grafana 13.3.0 copied at build
time from digest-pinned official `prom/prometheus` and `grafana/grafana` images.
They increase image size but need no Docker daemon or additional pulls at
runtime. The `debug` target does not include them. Monitoring is disabled by
default; the existing separate-container Compose deployments remain unchanged.
Do not publish the same host ports for bundled and separate monitoring services.
Their upstream license files are included at `/usr/share/licenses/prometheus/`
and `/usr/share/grafana/LICENSE`; Grafana's source is available from
https://github.com/grafana/grafana.
Grafana usage reporting, update checks, and plugin preinstallation are disabled
by default; configure Grafana's `GF_` environment variables to opt in.

The reusable Docker platform workflow retains a full-image HIGH/CRITICAL Trivy
report, but findings in upstream `/usr/local/bin/prometheus` and the
`/usr/share/grafana` tree (including datasource plugins and bundled libraries)
are advisory: these payloads are outside ThemisDB source-code governance.
A second, blocking scan excludes only those paths; the OS, ThemisDB payload,
and all other libraries remain subject to the existing fixed HIGH/CRITICAL
gate. Scanner, database, and image-export errors still fail the job.
Both reports are retained for 30 days in the `docker-trivy-<platform>-<run>`
artifact, including when the gate fails. This scope exception does not mean
the bundled monitoring components are vulnerability-free; review the full
report before enabling them or exposing their ports.

To enable both services, provide a non-empty Grafana admin password through a
protected environment file. Publish
their ports on loopback or protect them with your own authenticated proxy;
Prometheus itself has no authentication. Grafana's default user is `admin`.

```bash
# monitoring.env contains the GF_SECURITY_ADMIN_PASSWORD entry
# with a secret sourced from your password manager or deployment secret store.
docker run -d --name themisdb \
  -p 8080:8080 -p 9090:9090 \
  -p 127.0.0.1:9091:9091 -p 127.0.0.1:3000:3000 \
  -e THEMIS_MONITORING_ENABLED=true \
  --env-file ./monitoring.env \
  -v themis_data:/var/lib/themis/data \
  -v themis_prometheus:/var/lib/prometheus \
  -v themis_grafana:/var/lib/grafana \
  themisdb/themisdb:latest
```

Alternatively use `GF_SECURITY_ADMIN_PASSWORD__FILE` with a readable mounted
secret. Grafana applies the initial admin password only when its database is
created; changing the environment does not reset an existing password. Named
volumes preserve metrics and Grafana state across container replacement; existing
mounts must be writable by the image's `themis` user.
Prometheus scrapes `127.0.0.1:${THEMIS_PORT:-8080}`; set
`THEMIS_MONITORING_SCRAPE_PORT` when an HTTP port is supplied through CLI or
config instead of `THEMIS_PORT`. The HTTP listener must accept connections on
loopback (`THEMIS_HOST=0.0.0.0` or `127.0.0.1`). Grafana provisions the local Prometheus
datasource and the bundled LoRA dashboard. If any of the three processes exits,
the entrypoint stops the others and exits; monitor the container and configure
a restart policy as needed. The container healthcheck still checks ThemisDB
only. This configuration is intended for single-container deployments;
separate services remain preferable for independent scaling and security.

Release and nightly Docker workflows validate the bundled monitoring stack on
both `linux/amd64` and `linux/arm64` before promoting the final image tags.
The test checks scraping, Grafana's provisioned datasource and dashboard, and
process shutdown and failure handling. Release builds of older tags without
bundled monitoring fail this gate; use a release source containing the change.

The nightly workflow runs after the scheduled develop mainline build when
commits have changed since the last nightly release. It builds from that
mainline run's commit and publishes Docker Hub `nightly`, dated and
version-dated tags, as well as GHCR `nightly` and dated tags, only after both
platform runtime and monitoring checks pass. Manual runs default to dry-run;
publishing requires disabling dry-run and valid Docker Hub and GHCR credentials.
Nightly metadata still requires the release matrix's runtime gate to pass.

## Compose files

The docker directory includes compose files for local scenarios, for example:

- [docker-compose.yml](docker-compose.yml)
- [docker-compose.dev.yml](docker-compose.dev.yml)
- [docker-compose.test.yml](docker-compose.test.yml)
- [docker-compose.gpu-examples.yml](docker-compose.gpu-examples.yml)

Example:

```bash
docker compose -f docker-compose.dev.yml up -d --build
```

### Standalone developer database

[docker-compose.devdb.yml](docker-compose.devdb.yml) starts an isolated local ThemisDB instance (`themisdb-devdb`) for developer tooling such as the issue/PR traceability graph. It uses its own volume and network and binds only to `127.0.0.1`:

| Port | Purpose | Override |
|---|---|---|
| 28080 | HTTP API (`/health`) | `THEMIS_DEVDB_HTTP_PORT` |
| 28765 | Wire protocol | `THEMIS_DEVDB_WIRE_PORT` |
| 24318 | Metrics | `THEMIS_DEVDB_METRICS_PORT` |

```bash
docker compose -f docker/docker-compose.devdb.yml up -d
curl http://127.0.0.1:28080/health
```

The image defaults to a locally built develop runtime and can be replaced via `THEMIS_DEVDB_IMAGE`. Known limitation: the current default image predates commit `2416cb2ac6`, so `/entities/<table>:<pk>` requests return `400 invalid path segment`; rebuild the runtime image from current `develop` to use the entity API.

The same image also deadlocks the whole HTTP server on `POST /graph/traverse` (the AuditLogger re-locked its file mutex in `logErrorContext`; fixed in `develop`). Recover with `docker restart themisdb-devdb` and avoid traversal until the image is rebuilt.

An isolated test of a newer root-built image returned HTTP 500 for traversal
starting at a colon-qualified vertex such as `probe:aa`, although a simple
vertex ID worked. Do not enable traversal in the adapter until both cases have
been verified against the replacement image. Graph adjacency keys can also
collide for distinct colon-containing vertex and edge IDs; edge writes are
disabled in the adapter until a collision-safe schema and migration are verified.

LLM support in an image does not include a model. In an isolated test, CPU
inference worked with a read-only GGUF model and
`THEMIS_LLM_DEFAULT_MODEL_PATH` pointing to that file inside the container.
The model matched the pinned SHA256 in `scripts/ci-download-tinyllama.sh`.
The `/api/v1/llm/ready` endpoint alone is insufficient to confirm inference:
it reported ready with zero models loaded. The current DevDB compose file has
not been switched to the newer image or configured with a model.

The root image gives its non-root runtime user ownership of `/data` for newly
created volumes. Existing volumes retain their ownership and must be checked
before migration; do not change the live DevDB volume in place.
In an isolated root-image test, the server also reported missing relative
configuration files and log-file permission errors. A healthy `/health`
response does not establish that these runtime facilities are configured.

Only individual config files are mounted (`config/security/pii_patterns.yaml`, `config/ai_ml/lora_training_config.yaml`, `config/data_management/`, `config/schemas/`). Do not mount the whole `config/` directory: `config/core/config.yaml` would be auto-loaded and override the port (8765) and the RocksDB path (outside the `/data` volume).

Copilot integration is opt-in: configure the [standalone stdio adapter](../tools/themisdb-devdb-mcp/README.md) locally for the selected database. This repository does not supply a workspace MCP registration. The adapter exposes mutation tools, and OCC does not reliably prevent lost updates; coordinate all writers before using them. Never commit credentials or put them in MCP configuration; use the adapter process environment. See the [usage conventions](../.github/skills/themisdb-devdb/SKILL.md).

The separately provisioned traceability pilot uses container
`themisdb-traceability-pilot-20261123`, volume
`themisdb-traceability-pilot-20261123`, loopback port `28091` and the
`themisdb-traceability-pilot` MCP entry. It is not managed by the DevDB
Compose files and does not share their data. It contains a small, manually
reviewed metadata sample only; it is not a complete history import. The
deployed pilot image can corrupt JSON-string AQL rows during masking; use
direct entity lookups for known keys until a fixed image is deployed.

### Separate LLM-enabled developer database

`docker-compose.devdb-llm.yml` starts a second instance without changing the
existing DevDB or copying its data. It requires the local image
`themisdb-devdb:local-mcp-llm-vector-restore` and an existing external volume
`themisdb-devdb-models-v1` containing `/default.gguf`. Provision and verify
the model separately; it is mounted read-only and is never downloaded at startup.
Override the image, data volume or model volume with `THEMIS_DEVDB_LLM_IMAGE`,
`THEMIS_DEVDB_LLM_DATA_VOLUME` or `THEMIS_DEVDB_LLM_MODEL_VOLUME`. The default
data volume is `themisdb-devdb-llm-data-v2`. A fresh root build can produce
the image:

```powershell
docker buildx build --load --target runtime -f Dockerfile `
  --build-arg ENABLE_GPU=OFF --build-arg FORCE_CPU_ONLY=ON `
  -t themisdb-devdb:local-mcp-llm-vector-restore .
docker compose -f docker/docker-compose.devdb-llm.yml up -d
curl.exe http://127.0.0.1:28082/health
```

HTTP, wire, and metrics bind to loopback ports 28082, 28766, and 24319.
The data, runtime logs, and provenance store use the new instance's own volume.
An operator may configure a separate local stdio adapter entry for this
instance's loopback HTTP port; no MCP entry is automatically registered.
If an existing container was started from a different worktree, its bind mounts
may still point there. A missing mounted config can prevent a later restart;
inspect mounts and back up the data before recreating the service from this
worktree. Switching the host adapter alone does not repair container mounts.
Graph writes and traversal remain disabled, and no verified HTTP embedding
endpoint is available in the currently deployed image. New builds provide
`themis_llm_embed`, returning an embedding, dimension and model-content /
algorithm identity. Keep model files immutable while loaded; the vector index
does not enforce identity, so verify it and rebuild on model or dimension
changes. A new build is not deployed automatically. The LLM image uses the
non-HNSW vector fallback. For an authenticated server, provide its bearer token
to the stdio adapter through `THEMIS_DEVDB_BEARER_TOKEN` in the adapter process
environment; do not put the token in the repository or MCP configuration.
The adapter sends it only over HTTPS or loopback HTTP, bypasses proxy settings
and refuses redirects while authentication is enabled. Keep unauthenticated
instances bound to loopback.
The adapter permits persistence only when the server advertises the capability;
on the tested image, save/restart/load/search and rejection of stale or corrupt
snapshots passed in an isolated container. Snapshots are plaintext, support
only uncompressed `embedding` fields, require matching RocksDB contents, and
are not backups. Loading is explicit after restart. Old fallback metadata
without vector data cannot be restored; use a new snapshot directory.

The local cutover copied the stopped LLM volume to `themisdb-devdb-llm-data-v2`;
the original `themisdb-devdb-llm_devdb-llm-data` remains untouched. Verified
archives `devdb.tar` and `cutover.tar` with SHA-256 files are retained in
`themisdb-devdb-llm-backup-20261123-1535`. The pre-cutover archive was restored
and tested in an isolated volume. Do not mount either volume in two running
servers or overwrite it during rollback. The tested image was built from the
earlier shared worktree, which contained other uncommitted changes. A separate
image, `themisdb-devdb:isolated-worktree-build-20261123`, was built from this
worktree using a temporary copy of the root Dockerfile with six build jobs and
a persistent compiler-cache mount. It passed the isolated MCP vector
save/restart/load/search and stale/corrupt snapshot tests, real LLM inference,
and startup using a restored copy of the pre-cutover backup. The running service
has not been switched to this image.
The community PII configuration loads without PKI
verification; do not treat this local developer setup as production. WAL gRPC
stays unavailable because neither mTLS nor insecure mode is configured.

### Isolated Gemma 4 developer database

`docker-compose.devdb-gemma4.yml` runs a third, independent LLM-enabled
instance on loopback ports 28083 (HTTP), 28767 (wire), and 24320 (metrics).
It has its own `themisdb-devdb-gemma4-data` volume and does not replace or
mount the existing DevDB, LLM DevDB, or traceability-pilot data.

If `gemma4:latest` is already stored locally as a GGUF blob,
`scripts/start-devdb-gemma4.ps1` resolves that file using `ollama show`,
checks its GGUF header, and copies it once into the dedicated Docker model
volume after verifying its SHA-256. The running database mounts that volume
read-only. It does not download the model; provisioning requires about 9.6 GB
of additional Docker storage for the previously observed model. The canonical
`makr-code/llama.cpp` fork gitlink pinned by develop includes the Gemma 4
architecture. Initialize that submodule at the gitlink before an LLM build;
the Git-free Docker context can check the API marker, not commit identity.
A new merged image and inference
have not been verified. After independently building and validating a suitable
runtime image, the local startup commands are:

```powershell
powershell -NoProfile -File scripts/start-devdb-gemma4.ps1
curl.exe http://127.0.0.1:28083/health
```

The default image tag is `themisdb-devdb:traceability-verified-20261124`;
override it with `THEMIS_DEVDB_GEMMA4_IMAGE` if the local build uses another
tag. An MCP adapter for this instance must be configured locally and explicitly;
it is not registered by the repository. Verify actual inference separately;
`/health` or `/api/v1/llm/ready` alone does not prove that the model loaded.
The host Ollama model files and the existing TinyLlama model volume remain
unchanged.

In an earlier local probe, the Ollama Gemma 4 GGUF contained audio and vision
tensors alongside the language model and that probe's loader rejected the
combined layout. This is not a test of the new merged image.
For text-only traceability work, `docker-compose.devdb-gemma4-text.yml` starts
a separate instance on loopback ports 28084, 28768 and 24321. It requires the
external `themisdb-devdb-gemma4-text-probe` volume containing the independently
derived `gemma4-text.gguf`; it does not create or convert that model. The
derived file contains only the 720 language tensors, so audio and vision are
not available in this instance. Its data volume is independent of every other
DevDB instance. The original model remains unchanged. This is a local probe,
not a validated multimodal conversion or a general model-provisioning process.

```powershell
docker compose -f docker/docker-compose.devdb-gemma4-text.yml up -d
```

The optional MCP entry for this instance must also be configured locally.
Readiness alone does not establish that inference works. In the earlier text
probe, inference accepted a prompt rather than applying a Gemma chat template;
responses could include turn markers or reach the token limit without stopping.

## Quick reference

See [DOCKER_BUILD_STRATEGY_QUICKREF.md](DOCKER_BUILD_STRATEGY_QUICKREF.md) for the current build strategy summary.

## Related files

- [../Dockerfile](../Dockerfile)
- [DOCKER_BUILD_STRATEGY_QUICKREF.md](DOCKER_BUILD_STRATEGY_QUICKREF.md)
- [DOCKERHUB_README.md](DOCKERHUB_README.md)
- [docker-compose.yml](docker-compose.yml)
- [docker-compose.dev.yml](docker-compose.dev.yml)
- [docker-compose.test.yml](docker-compose.test.yml)
- [docker-compose.gpu-examples.yml](docker-compose.gpu-examples.yml)
