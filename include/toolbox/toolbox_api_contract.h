// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

/**
 * @file toolbox_api_contract.h
 * @brief Stable compatibility identifiers for the toolbox module.
 *
 * This header does not define the module's behavioral API. Canonical public
 * declarations and failure semantics live in the concrete toolbox headers.
 *
 * @section compatibility v2/v3 compatibility boundary
 * - Existing helper return types remain source-compatible.
 * - `IngestionToolbox::extractEntitySetResult()` preserves workflow errors;
 *   legacy extraction wrappers continue returning empty output on failure.
 * - `ContentToolboxBridge::BridgeResult::degraded` and per-stage state identify
 *   partial outcomes without changing the legacy `ok` flag's core-operation
 *   meaning.
 * - Toolbox construction fails on explicitly requested but invalid profiles or
 *   duplicate format registrations; no implicit compatibility fallback is
 *   used.
 *
 * @section failure-semantics Failure semantics
 * - Null required dependencies are rejected.
 * - A non-zero raw fingerprint cannot be computed from a null buffer.
 * - A bridge sink failure is observable and may follow a successful content
 *   or independent sink write. Callers must not blindly retry the whole call.
 * - No toolbox API provides a cross-store transaction, unbounded retry loop,
 *   or exactly-once persistence guarantee.
 *
 * @section evidence Evidence boundaries
 * Registration and unit completion are not release-performance evidence.
 * Reproducible validation criteria are documented in
 * `src/toolbox/ROADMAP.md` and `src/toolbox/PERFORMANCE_EXPECTATIONS.md`.
 */

#include <array>
#include <cstdint>

namespace themis::toolbox {

/// Error identifiers reserved for toolbox compatibility and migration.
enum class ToolboxError : int32_t {
    kEmptyInput           = 7500,
    kNoProcessor          = 7501,
    kProcessorFailed      = 7502,
    kEncodingUnsupported  = 7503,
};

/// Fixed-width 32-byte SHA-256 compatibility type.
using Fingerprint = std::array<uint8_t, 32>;

} // namespace themis::toolbox
