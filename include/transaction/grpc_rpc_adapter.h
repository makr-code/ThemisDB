/**
 * @file grpc_rpc_adapter.h
 * @brief gRPC transport adapters for the distributed 2PC/3PC RPC bridges.
 *
 * Provides `GrpcRpcPhase1Adapter` and `GrpcRpcPhase2Adapter`, which produce
 * `DistributedTransactionManager::RpcPhase1Fn` / `RpcPhase2Fn` callables with
 * the final safety behavior of the currently unsupported core gRPC bridge.
 *
 * ## Architecture note — W9 Block 2 (W9-7..W9-9)
 *
 * The `DistributedTransactionManager` exposes two static injection points:
 *   - `setRpcPhase1Fn(fn)` — called per remote participant during Phase-1
 *   - `setRpcPhase2Fn(fn)` — called per remote participant during Phase-2
 *
 * The callbacks fail closed because the core service has no participant
 * PREPARE operation and its lifecycle transaction IDs are not bound to the
 * coordinator's distributed transaction identity.
 *
 * ## Proto service used
 *
 * `ThemisCoreService::BeginTransaction` only opens a fresh local transaction;
 * it does not prepare supplied writes.  Phase-1 therefore always votes ABORT.
 * `RollbackTransaction` expects that fresh local numeric ID, so sending a
 * coordinator ID could target the wrong identity and ABORT also fails closed.
 * COMMIT remains unsupported because no authoritative coordinator timestamp
 * is represented by the request.
 *
 * @version 0.1.0
 * @note Maturity: fail-closed API contract; no functional 2PC gRPC transport
 * @note Wave: Wave 9 Block 2 (W9-7..W9-9); mTLS added Wave 10 (W10-A)
 */

// Copyright 2025 ThemisDB
// Licensed under MIT License

#pragma once

#include "transaction/distributed_transaction_manager.h"

#include <chrono>
#include <map>
#include <optional>
#include <string>

namespace themis::transaction {

// ─────────────────────────────────────────────────────────────────────────────
// W10-A — mTLS credential configuration
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Mutual-TLS credential bundle for gRPC channel creation.
 *
 * The fields remain part of the callback-factory contract for a future
 * participant protocol.  They are not consumed while the adapters reject every
 * PREPARE/decision call before channel creation.
 *
 * @note For production deployments populate from files or a secret manager —
 *       never hard-code PEM material in source code.
 */
struct MtlsConfig {
    /// PEM-encoded root CA certificate used to verify the server's certificate.
    std::string ca_cert_pem;
    /// PEM-encoded client certificate presented to the server.
    std::string client_cert_pem = {};
    /// PEM-encoded client private key corresponding to @p client_cert_pem.
    std::string client_key_pem;
    /**
     * @brief Optional TLS server-name override.
     *
     * Reserved for a future participant transport; currently no channel is
     * created and this value is not applied.
     */
    std::string target_name_override;
    /**
     * @brief Allow the explicit development/test-only insecure fallback.
     *
     * This remains false in production.  It is not currently consumed because
     * no supported callback opens a channel; it is retained for a future,
     * reviewed participant transport.
     */
    bool allow_insecure = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// W9-7 — Phase-1 PREPARE gRPC adapter
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Factory for a fail-closed Phase-1 callback.
 *
 * Usage:
 * @code
 * #ifdef THEMIS_HAS_CORE_GRPC
 *     DistributedTransactionManager::setRpcPhase1Fn(
 *         GrpcRpcPhase1Adapter::make(node_addresses, 500ms));
 * #endif
 * @endcode
 *
 * No gRPC request is sent: `ThemisCoreService` has no implemented participant
 * PREPARE contract.  The callable always votes ABORT, including in gRPC-enabled
 * builds, until a first-class protocol is available.
 */
class GrpcRpcPhase1Adapter {
public:
    /**
     * @brief Create a `RpcPhase1Fn` callable.
     *
     * @param node_addresses  Map from node_id → "host:port". All node IDs,
     *                        including configured ones, vote ABORT.
     * @param timeout         Retained for callback-factory compatibility; no
     *                        gRPC deadline is created while PREPARE is unsupported.
     * @param mtls            Retained for callback-factory compatibility; no
     *                        channel or credentials are created.
     * @return                Callable compatible with
     *                        `DistributedTransactionManager::RpcPhase1Fn`.
     */
    [[nodiscard]] static DistributedTransactionManager::RpcPhase1Fn make(
        const std::map<std::string, std::string>& node_addresses,
        std::chrono::milliseconds                  timeout,
        std::optional<MtlsConfig>                  mtls = std::nullopt);
};

// ─────────────────────────────────────────────────────────────────────────────
// W9-8 — Phase-2 COMMIT/ABORT gRPC adapter
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Factory for a fail-closed Phase-2 gRPC callback.
 *
 * No COMMIT or ABORT is delivered: the callback throws before opening a
 * channel because neither decision can safely bind to a prepared participant
 * transaction.
 *
 * Usage:
 * @code
 * #ifdef THEMIS_HAS_CORE_GRPC
 *     DistributedTransactionManager::setRpcPhase2Fn(
 *         GrpcRpcPhase2Adapter::make(node_addresses, 2000ms));
 * #endif
 * @endcode
 *
 * This explicit failure is preferable to claiming delivery to an unrelated
 * local transaction ID or a transaction with no durable PREPARE.
 */
class GrpcRpcPhase2Adapter {
public:
    /**
     * @brief Create a `RpcPhase2Fn` callable.
     *
     * @param node_addresses  Map from node_id → "host:port".
     * @param timeout         Retained for callback-factory compatibility; no
     *                        gRPC attempt or deadline is created.
     * @param mtls            Optional mTLS credential bundle (see
     *                        `GrpcRpcPhase1Adapter::make` for semantics).
     * @return                Callable compatible with
     *                        `DistributedTransactionManager::RpcPhase2Fn`;
     *                        COMMIT and ABORT always throw fail-closed.
     */
    [[nodiscard]] static DistributedTransactionManager::RpcPhase2Fn make(
        const std::map<std::string, std::string>& node_addresses,
        std::chrono::milliseconds                  timeout,
        std::optional<MtlsConfig>                  mtls = std::nullopt);
};

}  // namespace themis::transaction
