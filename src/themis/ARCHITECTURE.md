---
Author: "ThemisDB Contributors"
Created: "2026-02-24"
Last Updated: "2026-12-01"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
---

Exact model backend not verifiable from final document text alone.

# Architecture - Themis Core Module

<!-- Status: current | validated: 2026-05-31 -->
<!-- Links: README.md · ROADMAP.md · FUTURE_ENHANCEMENTS.md -->

## Overview

The themis core module composes build/runtime identity behavior, license and edition gating, secure module load/verification, dependency resolution, and wire protocol runtime behavior into a bounded foundation subsystem.

## Provider / consumer boundary

**Current:** The canonical [`ModuleLoader`](module_loader.cpp) provides module
activation to host code including [`main_server.cpp`](../main_server.cpp) and
consumes [`ModuleSecurityVerifier`](module_security.cpp), which delegates to
the acceleration plugin verifier. The host owns the loader lifetime; its
normal path does not establish process isolation or universal revocation
checking. Signer-pin provisioning and configuration inconsistencies are
described in [base trust](../base/TRUST.md); source presence and
[`tests/themis`](../../tests/themis/) registrations do not prove a passing
deployment.

The [`themis::wire` server](wire_protocol_server.cpp) is a distinct
Protobuf-aware implementation from the JSON server in
[`src/network`](../network/wire_protocol_server.cpp), despite an old source
comment describing the implementations as the same. Its legacy
username/namespace authentication assertion is rejected. A separately
versioned credential envelope is accepted only on explicitly trusted encrypted
ingress through `WireAuthenticationFn`; a provider-derived `WirePrincipal` then
passes every protected operation through `WireAuthorizationFn` before backend
dispatch. An allowed decision creates an immutable `WireRequestContext`; AQL,
geo, time-series, and graph callbacks receive that exact principal snapshot and
context-free legacy callbacks are not an authenticated fallback. Tenant
mismatches, missing providers, provider exceptions and explicit
policy denial fail closed.
Missing query, geo, time-series, or graph backends return an explicit degraded
`503` response rather than throwing from an asynchronous callback. Build
inclusion does not establish an active listener or accessible backend.

**Target:** Align artifact identity, trusted pins, policy and fail-closed
activation with [ROADMAP.md](ROADMAP.md), independently of per-operation
authorization and explicit protocol exposure in the
[server design](../server/MODULAR_SERVER_IMPLEMENTATION_PLAN.md#extension-and-trust-boundaries--proposed).

## Main Execution Planes

1. Runtime identity and gating plane
- build info, edition manager, and license verification behavior

2. Secure module lifecycle plane
- loader, hash/signature verifier, security policy, and dependency resolver behavior

3. Wire runtime plane
- wire protocol server session and dispatch behavior

## Core Contracts

| Contract | Behavior |
|---|---|
| runtime identity contract | deterministic build/configuration metadata behavior |
| gating contract | explicit license/edition feature decision behavior |
| module lifecycle contract | bounded secure load/verify/dependency behavior |
| wire contract | explicit wire server startup/session error behavior |

## Failure Semantics

- license and edition failures return explicit deny outcomes.
- module hash/signature/dependency failures remain deterministic and diagnosable.
- platform loader failures are explicit per target platform.
- wire server faults remain observable through runtime diagnostics.

## Sourcecode Verification (Module: themis/architecture)

- Verified files:
  - src/themis/build_info.cpp
  - src/themis/edition_manager.cpp
  - src/themis/license_info.cpp
  - src/themis/module_loader.cpp
  - src/themis/module_hash_verifier.cpp
  - src/themis/module_signature_verifier.cpp
  - src/themis/module_dependency_resolver.cpp
  - src/themis/wire_protocol_server.cpp
- Verified architecture claims:
  - identity/gating + secure lifecycle + wire runtime plane split
  - explicit failure boundaries for license, loader, and wire faults
  - module-local ownership of themis core behavior
---

### Direct Downstream Consumers (modules that use this module)

| Module | Via | Notes |
|--------|-----|-------|
| `core` | `include/themis/base/interfaces/query_interface.h`, `include/themis/base/interfaces/storage_interface.h`, `include/themis/base/interfaces/index_interface.h`, `include/themis/base/interfaces/security_interface.h` | Core initialization builders (`index_initialization.h`, `query_engine_builder.h`, `security_initialization.h`, `storage_initialization.h`) implement Themis base interfaces for the composition root |
| `geo` | `include/themis/gpu/device_discovery.h` | `DeviceDetector` uses the Themis GPU device discovery surface for GPU-accelerated geo operations (`include/geo/device_detector.h`) |
| `governance` | `include/themis/export.h` | Governance diagnostics and operational audit headers re-export the Themis DLL-export macro (`include/governance/governance_diagnostics.h`, `include/governance/operational_audit.h`) |
| `gpu` | `include/themis/export.h` | GPU backend dispatch diagnostics header uses the Themis export macro (`include/gpu/gpu_backend_dispatch_diagnostics.h`) |
| `graph` | `include/themis/export.h` | Knowledge graph reasoner header uses the Themis export macro for public symbol visibility (`include/graph/knowledge_graph_reasoner.h`) |
| `index` | `include/themis/gpu/unified_memory.h`, `include/themis/export.h` | GPU memory oversubscription manager uses Themis unified memory; graph index uses the Themis export macro (`include/index/gpu_memory_oversubscription.h`, `include/index/graph_index.h`) |
