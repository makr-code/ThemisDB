---
Author: "ThemisDB Team"
Created: "2026-12-16"
Last Updated: "2026-12-16"
Status: "active"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "unknown"
---

Exact model backend not verifiable from final document text alone.

# Remove ReplicateData entity-write bypass

## Affected files

- WAL gRPC service API and implementation
- Main-server gRPC wiring
- Entity RAID direct-replication path
- Shard RPC client write-entity API
- Focused gRPC and Paxos tests

## Acceptance criteria

- `ReplicateData` cannot mutate storage and returns `UNIMPLEMENTED`.
- `ApplyWalBatch` remains the canonical gRPC receiver.
- No entity-write callback is accepted or stored by `WalGrpcService`.
- No production RAID or shard client call invokes `ReplicateData`.
- Focused build succeeds without unrelated formatting changes.

## Validation scope

- Compile the affected CMake target(s) only.
- Inspect CMake diagnostics if the build fails.

## Validation result

- Source-level invariants pass: no production `EntityWriteFn`, `writeEntity`,
  or client `ReplicateData` call remains; `git diff --check` passes.
- `windows-release` configuration is blocked because the `vcpkg` submodule is
  uninitialized and its toolchain file is absent.
- The `community-release` fallback configuration is blocked by missing system
  ZLIB. VS Code CMake diagnostics reported no additional project diagnostics.
