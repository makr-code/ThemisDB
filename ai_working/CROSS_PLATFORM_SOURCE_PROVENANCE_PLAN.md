---
Author: "ThemisDB Team"
Created: "2026-12-27"
Last Updated: "2026-12-27"
Status: "active"
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

Exact model backend: MAI Code 2 (`mai-code-2`).

# Cross-Platform Source and Binary Provenance

## Acceptance criteria

- Every tracked first-party source file in scope receives a deterministic
  manufacturer-bound source GUID derived from repository path; file IDs do not
  depend on content and remain stable across edits and line-ending changes.
- Source manifests record canonical raw and LF-normalized SHA-256 values, Git
  commit, repository, format version, and manufacturer GUID.
- Release lane manifests record the install-tree native binaries for Windows,
  Linux, and macOS, including file format, path, size, and SHA-256.
- A consolidated release manifest binds source inventory, lane manifests,
  package hashes, SBOM reference, and build/target identity.
- Release manifests are signed and verified with GitHub OIDC/Sigstore so a local
  build cannot claim official manufacturer provenance.
- Final release validation detects source, binary, package, or manifest tampering
  and fails closed before publication.
- The implementation uses the existing `release-mainline.yml` package identity,
  SLSA attestation, SBOM, and BuildInfo paths without a parallel signing
  subsystem.
- Focused tests cover deterministic IDs, duplicate detection, source and binary
  tampering, cross-platform binary recognition, manifest binding, and workflow
  signing/verification contracts.

## Non-goals

- The manufacturer GUID is not used as an encryption key or authentication
  secret.
- Source hashes are not embedded into the same source file, because that
  creates a self-referential hash.
- Private signing keys and local certificate material are not added to the
  public repository.
- Native Apple/Windows certificate enrollment is not invented in this batch;
  the common Sigstore blob attestation covers all operating systems, while the
  existing private plugin and platform signing paths remain available for
  editions that provision certificates.

## Affected files

- `scripts/ci/release_provenance.py`
- `scripts/ci/release_build_artifact.py`
- `.github/workflows/reusable-cmake-build.yml`
- `.github/workflows/release-mainline.yml`
- `tests/test_release_provenance.py`
- `tests/test_deployment_workflow_regressions.py`
- release/CI governance and Developer LLM Wiki documentation

## Verification

1. Focused provenance and deployment-contract pytest suite.
2. Python syntax and deterministic output checks.
3. `actionlint` on changed workflows.
4. Workflow security/fail-open/outcome policy tests.
5. `scripts/run-changed-scope.ps1 -PlanOnly` before focused CTest selection.
