---
Author: "ThemisDB Team"
Created: "2026-12-20"
Last Updated: "2026-12-20"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend not verifiable from final document text alone.

# ThemisDB

![ThemisDB logo]({{LOGO_URL}})

ThemisDB is a high-performance multi-model database with ACID transactions,
graph traversal, vector search, time-series support, and AQL query execution.

## Current release

- Version: `{{RELEASE_VERSION}}`
- Release notes: [{{RELEASE_VERSION}}]({{RELEASE_URL}})
- Source and changelog: [GitHub repository](https://github.com/makr-code/ThemisDB)
- Documentation: [ThemisDB README](https://github.com/makr-code/ThemisDB#readme)

## Quick start

```bash
docker run -d --name themisdb \
  -p 8080:8080 -p 9090:9090 \
  -v themisdb-data:/var/lib/themis/data \
  themisdb/themisdb:latest
```

Community images default to `THEMIS_ALLOW_UNAUTHENTICATED=true` so the
development-ready image starts without an external identity provider. This is
not a production security setting: configure token/JWT authentication and TLS
before exposing a non-loopback listener.

Health endpoints:

```bash
curl http://127.0.0.1:8080/health
curl http://127.0.0.1:9090/health
```

## Included release documentation

Published images contain `README.md`, `CHANGELOG.md`, `QUICKSTART.md`,
`SETUP.md`, `RELEASE_STRATEGY.md`, `VERSIONING.md`, `LICENSE`, and `DOCKER.md`
under `/opt/themis/share/doc`.

Read the Docker-specific runtime contract before deployment:

```bash
docker run --rm --entrypoint cat themisdb/themisdb:latest \
  /opt/themis/share/doc/DOCKER.md
```

For the full container configuration, security, monitoring, and upgrade
guidance, use the versioned
[Docker guide](https://github.com/makr-code/ThemisDB/tree/{{RELEASE_VERSION}}/docker/README.md).

## Supported tags

Release jobs publish versioned tags plus the appropriate `latest`, preview, or
nightly tags. Prefer an immutable version tag in production deployments and
pin the verified image digest for maximum reproducibility.

## Data and configuration

| Path | Purpose |
|---|---|
| `/var/lib/themis/data` | Persistent RocksDB data |
| `/etc/themis/config.yaml` | Default configuration |
| `/logs` | Audit and retention logs |
| `/opt/themis/share/doc` | Release documentation |

Configuration precedence is command-line argument, environment variable,
configuration file, then built-in default. Mount a reviewed configuration
file read-only and keep the data directory on persistent storage.
