<!--
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
Exact model backend not verifiable from final document text alone.
-->

# ThemisDB Docker Guide

This directory contains the repository's Docker assets for builds, local execution, and release-oriented container workflows.

## Canonical build entrypoint

The build entrypoint for Docker Desktop and `docker buildx` is the root [../Dockerfile](../Dockerfile). This file is the authoritative assembly path for local image builds.

The supporting files in this directory are deployment/configuration helpers and compose assets, not the main build file.

## Scope

- root Docker image build for local and CI builds
- cache-aware vcpkg and BuildKit setup
- runtime and compose support for development/test workflows
- edition-specific support files under [community](community), [enterprise](enterprise), and [hyperscaler](hyperscaler)

## Base Image Versioning Strategy

### Primary Dockerfile (Dockerfile.unified)

- **Base image:** `ubuntu:24.04`
- **Rationale:** pinned LTS base improves reproducibility between CI and Docker Desktop
- **Benefit for cross-compilation:** avoids implicit base-image drift between registries/runs
- **Security:** receives Ubuntu LTS security patches via package updates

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

Copilot integration: `.vscode/mcp.json` registers the stdio MCP adapter `tools/themisdb-devdb-mcp/` for this database; usage conventions are in `.github/skills/themisdb-devdb/SKILL.md`.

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
`.vscode/mcp.json` exposes it as `themisdb-devdb-llm` through the workspace
stdio adapter over its loopback HTTP port.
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

The local `gemma4:latest` Ollama model is already stored as a GGUF blob on the
host. `scripts/start-devdb-gemma4.ps1` resolves that file using `ollama show`,
checks its GGUF header, and copies it once into the dedicated Docker model
volume after verifying its SHA-256. The running database mounts that volume
read-only. It does not download the model; provisioning requires about 9.6 GB
of additional Docker storage. Gemma 4 requires an LLM-enabled image whose
llama.cpp pin includes its model architecture; the root Dockerfile and CMake
dependency pin must stay aligned, and the Docker build stages that pinned source
at the path consumed by CMake. Start it after building the runtime image:

```powershell
powershell -NoProfile -File scripts/start-devdb-gemma4.ps1
curl.exe http://127.0.0.1:28083/health
```

The default image tag is `themisdb-devdb:traceability-verified-20261124`;
override it with `THEMIS_DEVDB_GEMMA4_IMAGE` if the local build uses another
tag. The instance is also registered in `.vscode/mcp.json` as
`themisdb-devdb-gemma4`. Verify actual inference through that MCP server;
`/health` or `/api/v1/llm/ready` alone does not prove that the model loaded.
The host Ollama model files and the existing TinyLlama model volume remain
unchanged.

The local Ollama Gemma 4 GGUF contains audio and vision tensors alongside
the language model. The pinned llama.cpp loader rejects this combined layout.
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

The matching MCP server is `themisdb-devdb-gemma4-text`. The model loads lazily;
readiness alone does not establish that inference works. The current text
inference route accepts a prompt rather than applying a Gemma chat template;
responses may include turn markers or reach the token limit without stopping.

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
