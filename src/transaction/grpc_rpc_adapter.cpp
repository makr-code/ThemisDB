/**
 * @file grpc_rpc_adapter.cpp
 * @brief gRPC transport adapters for distributed 2PC/3PC RPC bridges.
 *
 * The current core gRPC schema has no participant PREPARE contract and its
 * transaction lifecycle RPCs use participant-local transaction IDs.  These
 * adapters therefore fail closed: PREPARE votes ABORT and Phase-2 throws
 * without opening a gRPC channel.  This is intentional until a first-class
 * participant protocol binds the coordinator transaction identity to prepared
 * writes and carries the authoritative COMMIT metadata.
 *
 * @version 0.0.2
 * @note Wave: Wave 9 Block 2 (W9-7..W9-9); mTLS credential support added Wave 10 (W10-A)
 */

// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "transaction/grpc_rpc_adapter.h"
#include "utils/logger.h"

#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace themis::transaction {

// ─────────────────────────────────────────────────────────────────────────────
// W9-7 — GrpcRpcPhase1Adapter::make()
// ─────────────────────────────────────────────────────────────────────────────

DistributedTransactionManager::RpcPhase1Fn GrpcRpcPhase1Adapter::make(
    const std::map<std::string, std::string>& node_addresses,
    std::chrono::milliseconds                  timeout,
    std::optional<MtlsConfig>                  mtls)
{
    (void)timeout;
    (void)mtls;

    return [node_addresses](
               const std::string& node_id,
               const std::string& txn_id,
               const std::set<std::string>& /*affected_keys*/) -> bool
    {
        const bool configured_remote = node_addresses.find(node_id) != node_addresses.end();
        if (!configured_remote) {
            THEMIS_WARN("GrpcRpcPhase1Adapter: no address for node_id={} txn={} — voting ABORT",
                        node_id, txn_id);
            return false;
        }

        THEMIS_WARN(
            "GrpcRpcPhase1Adapter: node={} txn={} has no implemented participant PREPARE "
            "RPC; ordinary BeginTransaction cannot prove prepared writes — voting ABORT",
            node_id, txn_id);
        return false;
    };
}

// ─────────────────────────────────────────────────────────────────────────────
// W9-8 — GrpcRpcPhase2Adapter::make()
// ─────────────────────────────────────────────────────────────────────────────

DistributedTransactionManager::RpcPhase2Fn GrpcRpcPhase2Adapter::make(
    const std::map<std::string, std::string>& node_addresses,
    std::chrono::milliseconds                  timeout,
    std::optional<MtlsConfig>                  mtls)
{
    (void)node_addresses;
    (void)timeout;
    (void)mtls;

    return [](
               const std::string& node_id,
               const std::string& txn_id,
               bool               do_commit,
               std::optional<int64_t> commit_timestamp_ns)
    {
        (void)commit_timestamp_ns;
        const char* operation = do_commit ? "COMMIT" : "ABORT";
        THEMIS_WARN(
            "GrpcRpcPhase2Adapter: node={} txn={} {} cannot be delivered: the core "
            "gRPC lifecycle RPCs are not bound to the participant transaction identity "
            "and the COMMIT timestamp contract is incomplete",
            node_id, txn_id, operation);
        throw std::runtime_error(
            "GrpcRpcPhase2Adapter: Phase-2 " + std::string(operation) +
            " has no safe core gRPC delivery contract for node=" + node_id +
            " txn=" + txn_id);
    };
}

}  // namespace themis::transaction
