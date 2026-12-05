/**
 * @file grpc_rpc_adapter.cpp
 * @brief gRPC transport adapters for distributed 2PC/3PC RPC bridges.
 *
 * ## Bridge architecture (W9-7..W9-9)
 *
 * Phase-1 PREPARE is proxied via `ThemisCoreService::BeginTransaction` with
 * `options["2pc_prepare"] = "1"` and isolation=SERIALIZABLE.  This is a
 * deliberate bridge choice: the existing proto does not have a dedicated
 * `Prepare` RPC.  Once the service schema is extended with a first-class
 * `PrepareTransaction` RPC, this adapter should be updated to call it.
 *
 * Phase-2 maps directly to `CommitTransaction` / `RollbackTransaction`.
 *
 * All gRPC code lives inside guarded blocks that require both
 * `THEMIS_HAS_CORE_GRPC` and generated core proto stubs. When either condition
 * is missing (e.g. unit-test / headless builds), both adapters return
 * fail-closed callables that log a warning and vote ABORT / throw, preventing
 * silent data loss.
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
#include <thread>

// ── gRPC-specific includes (only when gRPC is compiled *and* proto stubs exist) ──
#if defined(THEMIS_HAS_CORE_GRPC) && __has_include("themis_core.grpc.pb.h") && \
    __has_include("themis_core.pb.h")
#include <grpcpp/grpcpp.h>
// Generated stub headers (produced by protoc from proto/themis_core.proto)
#include "themis_core.grpc.pb.h"
#include "themis_core.pb.h"
#define THEMIS_HAS_CORE_GRPC_PROTO 1
#else
#define THEMIS_HAS_CORE_GRPC_PROTO 0
#endif

namespace themis::transaction {

// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

namespace {

/// Milliseconds capped at the given deadline as a system_clock time_point.
inline std::chrono::system_clock::time_point makeDeadline(
    std::chrono::milliseconds ms) noexcept
{
    return std::chrono::system_clock::now() + ms;
}

/// Simple exponential-backoff delays for Phase-2 retries.
constexpr std::chrono::milliseconds kRetryDelays[3] = {
    std::chrono::milliseconds{100},
    std::chrono::milliseconds{200},
    std::chrono::milliseconds{400},
};

constexpr int kMaxRetries = 3;

#if THEMIS_HAS_CORE_GRPC_PROTO
/**
 * @brief Build gRPC channel credentials from an optional MtlsConfig.
 *
 * The distributed transaction transport is fail-closed: valid mTLS material is
 * required unless the caller explicitly opts into a local dev/test insecure
 * override via `allow_insecure=true`.
 *
 * @param mtls  Optional mTLS credential bundle.
 * @return      Shared pointer to `grpc::ChannelCredentials`.
 */
[[nodiscard]] inline std::shared_ptr<grpc::ChannelCredentials>
makeChannelCredentials(const std::optional<MtlsConfig>& mtls)
{
    if (mtls.has_value() &&
        !mtls->ca_cert_pem.empty() &&
        !mtls->client_cert_pem.empty() &&
        !mtls->client_key_pem.empty())
    {
        grpc::SslCredentialsOptions ssl_opts;
        ssl_opts.pem_root_certs    = mtls->ca_cert_pem;
        ssl_opts.pem_private_key   = mtls->client_key_pem;
        ssl_opts.pem_cert_chain    = mtls->client_cert_pem;
        return grpc::SslCredentials(ssl_opts);
    }

    if (mtls.has_value() && mtls->allow_insecure) {
        THEMIS_WARN("gRPC channel uses explicit dev/test insecure override; "
                    "this is intentionally disabled for production traffic");
        return grpc::InsecureChannelCredentials();
    }

    throw std::runtime_error(
        "Distributed transaction RPC requires valid mTLS material before it can "
        "open a secure channel; missing credentials are treated as a hard error.");
}

/**
 * @brief Build `grpc::ChannelArguments` from an optional MtlsConfig.
 *
 * If @p mtls carries a non-empty `target_name_override` the override is set
 * on the returned arguments object (useful for test environments where the
 * server certificate CN does not match the dial address).
 *
 * @param mtls  Optional mTLS credential bundle.
 * @return      Configured `grpc::ChannelArguments` (may be default-constructed).
 */
[[nodiscard]] inline grpc::ChannelArguments
makeChannelArguments(const std::optional<MtlsConfig>& mtls)
{
    grpc::ChannelArguments args;
    if (mtls.has_value() && !mtls->target_name_override.empty()) {
        args.SetSslTargetNameOverride(mtls->target_name_override);
    }
    return args;
}
#endif  // THEMIS_HAS_CORE_GRPC_PROTO

}  // namespace

// ─────────────────────────────────────────────────────────────────────────────
// W9-7 — GrpcRpcPhase1Adapter::make()
// ─────────────────────────────────────────────────────────────────────────────

DistributedTransactionManager::RpcPhase1Fn GrpcRpcPhase1Adapter::make(
    const std::map<std::string, std::string>& node_addresses,
    std::chrono::milliseconds                  timeout,
    std::optional<MtlsConfig>                  mtls)
{
#if THEMIS_HAS_CORE_GRPC_PROTO
    // Capture by value so the returned callable is self-contained and safe to
    // call from any thread after the creator scope has exited.
    return [node_addresses, timeout, mtls](
               const std::string& node_id,
               const std::string& txn_id,
               const std::set<std::string>& /*affected_keys*/) -> bool
    {
        auto it = node_addresses.find(node_id);
        if (it == node_addresses.end()) {
            THEMIS_WARN("GrpcRpcPhase1Adapter: no address for node_id={} txn={} — voting ABORT",
                        node_id, txn_id);
            return false;
        }

        const std::string& endpoint = it->second;

        // Build credentials and channel arguments from the mTLS config.
        // makeChannelCredentials() is fail-closed: missing PEM fields throw
        // unless the caller explicitly opts into a local test override.
        auto creds = makeChannelCredentials(mtls);
        auto args  = makeChannelArguments(mtls);
        auto channel = grpc::CreateCustomChannel(endpoint, creds, args);
        auto stub    = themis::core::ThemisCoreService::NewStub(channel);

        grpc::ClientContext ctx;
        ctx.set_deadline(makeDeadline(timeout));

        // Phase-1 PREPARE proxied via BeginTransaction.
        // options["2pc_prepare"]="1" signals to the remote node that this
        // Begin is actually a Phase-1 PREPARE, not a regular transaction open.
        // This is the bridge architecture: a dedicated PrepareTransaction RPC
        // should replace this when the proto schema is extended.
        themis::core::BeginTransactionRequest req;
        req.set_isolation_level(
            themis::core::BeginTransactionRequest::SERIALIZABLE);
        req.set_timeout_ms(static_cast<int32_t>(timeout.count()));
        (*req.mutable_options())["2pc_prepare"]    = "1";
        (*req.mutable_options())["2pc_txn_id"]     = txn_id;
        (*req.mutable_options())["2pc_coordinator"] = "local";

        themis::core::BeginTransactionResponse resp;
        grpc::Status status = stub->BeginTransaction(&ctx, req, &resp);

        if (!status.ok()) {
            THEMIS_WARN("GrpcRpcPhase1Adapter: node={} txn={} gRPC error [{}/{}] — voting ABORT",
                        node_id, txn_id,
                        static_cast<int>(status.error_code()),
                        status.error_message());
            return false;
        }

        if (!resp.success()) {
            THEMIS_WARN("GrpcRpcPhase1Adapter: node={} txn={} remote BeginTransaction success=false "
                        "(error: {}) — voting ABORT",
                        node_id, txn_id,
                        resp.has_error() ? resp.error().message() : "(none)");
            return false;
        }

        THEMIS_INFO("GrpcRpcPhase1Adapter: node={} txn={} Phase-1 PREPARE → COMMIT vote "
                    "(remote_txn_id={})",
                    node_id, txn_id, resp.transaction_id());
        return true;
    };

#else  // gRPC transport unavailable or generated core proto stubs missing — fail-closed stub

    return [node_addresses, timeout, mtls](const std::string& node_id,
                                          const std::string& txn_id,
                                          const std::set<std::string>&) -> bool
    {
        const bool configured_remote = node_addresses.find(node_id) != node_addresses.end();
        const bool insecure_allowed = mtls.has_value() && mtls->allow_insecure;

        if (node_addresses.empty() || !configured_remote) {
            THEMIS_WARN("GrpcRpcPhase1Adapter: gRPC transport unavailable "
                        "(THEMIS_HAS_CORE_GRPC undefined or themis_core.grpc.pb.h missing) — "
                        "node={} txn={} no reachable gRPC endpoint; voting ABORT",
                        node_id, txn_id);
            return false;
        }

        if (insecure_allowed) {
            THEMIS_WARN("GrpcRpcPhase1Adapter: gRPC transport unavailable "
                        "(THEMIS_HAS_CORE_GRPC undefined or themis_core.grpc.pb.h missing) — "
                        "node={} txn={} insecure test override set; voting ABORT",
                        node_id, txn_id);
            return false;
        }

        THEMIS_WARN("GrpcRpcPhase1Adapter: gRPC transport unavailable "
                    "(THEMIS_HAS_CORE_GRPC undefined or themis_core.grpc.pb.h missing) — "
                    "node={} txn={} configured remote target has no gRPC transport; fail-closed",
                    node_id, txn_id);
        throw std::runtime_error(
            "GrpcRpcPhase1Adapter: no gRPC transport available; missing credentials or compilation flag");
    };

#endif  // THEMIS_HAS_CORE_GRPC_PROTO
}

// ─────────────────────────────────────────────────────────────────────────────
// W9-8 — GrpcRpcPhase2Adapter::make()
// ─────────────────────────────────────────────────────────────────────────────

DistributedTransactionManager::RpcPhase2Fn GrpcRpcPhase2Adapter::make(
    const std::map<std::string, std::string>& node_addresses,
    std::chrono::milliseconds                  timeout,
    std::optional<MtlsConfig>                  mtls)
{
#if THEMIS_HAS_CORE_GRPC_PROTO

    return [node_addresses, timeout, mtls](
               const std::string& node_id,
               const std::string& txn_id,
               bool               do_commit,
               std::optional<int64_t> commit_timestamp_ns)
    {
        if (do_commit) {
            (void)commit_timestamp_ns;
            throw std::runtime_error(
                "GrpcRpcPhase2Adapter: CommitTransactionRequest cannot transport "
                "the authoritative coordinator timestamp; COMMIT is fail-closed");
        }
        if (commit_timestamp_ns) {
            throw std::runtime_error(
                "GrpcRpcPhase2Adapter: ABORT must not carry a COMMIT timestamp");
        }
        auto it = node_addresses.find(node_id);
        if (it == node_addresses.end()) {
            THEMIS_WARN("GrpcRpcPhase2Adapter: no address for node_id={} txn={} {} — skipping",
                        node_id, txn_id, do_commit ? "COMMIT" : "ROLLBACK");
            throw std::runtime_error(
                "GrpcRpcPhase2Adapter: unknown node_id=" + node_id);
        }

        const std::string& endpoint = it->second;
        const char*        phase2_op = do_commit ? "COMMIT" : "ROLLBACK";

        for (int attempt = 0; attempt < kMaxRetries; ++attempt) {
            // Build credentials and channel arguments from the mTLS config.
            // makeChannelCredentials() is fail-closed: missing PEM fields throw
            // unless the caller explicitly opts into a local test override.
            auto creds   = makeChannelCredentials(mtls);
            auto args    = makeChannelArguments(mtls);
            auto channel = grpc::CreateCustomChannel(endpoint, creds, args);
            auto stub    = themis::core::ThemisCoreService::NewStub(channel);
            grpc::ClientContext ctx;
            ctx.set_deadline(makeDeadline(timeout));

            grpc::Status status;
            bool         remote_success = false;
            std::string  remote_error = {};

            themis::core::RollbackTransactionRequest req;
            req.set_transaction_id(txn_id);
            themis::core::RollbackTransactionResponse resp;
            status         = stub->RollbackTransaction(&ctx, req, &resp);
            remote_success = status.ok() && resp.success();
            if (status.ok() && !resp.success() && resp.has_error()) {
                remote_error = resp.error().message();
            }

            if (remote_success) {
                THEMIS_INFO("GrpcRpcPhase2Adapter: node={} txn={} {} confirmed "
                            "(attempt {}/{})",
                            node_id, txn_id, phase2_op,
                            attempt + 1, kMaxRetries);
                return;  // ── success path ──────────────────────────────────
            }

            const bool is_last = (attempt + 1 == kMaxRetries);
            if (!status.ok()) {
                if (is_last) {
                    THEMIS_ERROR("GrpcRpcPhase2Adapter: node={} txn={} {} gRPC error [{}/{}] "
                                 "on final attempt {}/{} — giving up",
                                 node_id, txn_id, phase2_op,
                                 static_cast<int>(status.error_code()),
                                 status.error_message(),
                                 attempt + 1, kMaxRetries);
                } else {
                    THEMIS_WARN("GrpcRpcPhase2Adapter: node={} txn={} {} gRPC error [{}/{}] "
                                "on attempt {}/{} — retrying in {}ms",
                                node_id, txn_id, phase2_op,
                                static_cast<int>(status.error_code()),
                                status.error_message(),
                                attempt + 1, kMaxRetries,
                                kRetryDelays[attempt].count());
                }
            } else {
                // status.ok() but remote_success == false
                if (is_last) {
                    THEMIS_ERROR("GrpcRpcPhase2Adapter: node={} txn={} {} remote failure "
                                 "(error: {}) on final attempt {}/{} — giving up",
                                 node_id, txn_id, phase2_op, remote_error,
                                 attempt + 1, kMaxRetries);
                } else {
                    THEMIS_WARN("GrpcRpcPhase2Adapter: node={} txn={} {} remote failure "
                                "(error: {}) on attempt {}/{} — retrying in {}ms",
                                node_id, txn_id, phase2_op, remote_error,
                                attempt + 1, kMaxRetries,
                                kRetryDelays[attempt].count());
                }
            }

            if (!is_last) {
                std::this_thread::sleep_for(kRetryDelays[attempt]);
            }
        }

        // All retries exhausted.
        throw std::runtime_error(
            "GrpcRpcPhase2Adapter: Phase-2 " + std::string(phase2_op) +
            " failed for node=" + node_id + " txn=" + txn_id +
            " after " + std::to_string(kMaxRetries) + " attempts");
    };

#else  // gRPC transport unavailable or generated core proto stubs missing — fail-closed stub

    (void)node_addresses;
    (void)timeout;
    (void)mtls;

    return [](const std::string& node_id,
              const std::string& txn_id,
              bool               do_commit,
              std::optional<int64_t> commit_timestamp_ns)
    {
        (void)commit_timestamp_ns;
        THEMIS_WARN("GrpcRpcPhase2Adapter: gRPC transport unavailable "
                    "(THEMIS_HAS_CORE_GRPC undefined or themis_core.grpc.pb.h missing) — "
                    "node={} txn={} {} cannot be delivered (no gRPC transport)",
                    node_id, txn_id, do_commit ? "COMMIT" : "ROLLBACK");
        throw std::runtime_error(
            "GrpcRpcPhase2Adapter: no gRPC transport (THEMIS_HAS_CORE_GRPC undefined "
            "or themis_core.grpc.pb.h missing) "
            "for node=" + node_id + " txn=" + txn_id);
    };

#endif  // THEMIS_HAS_CORE_GRPC_PROTO
}

}  // namespace themis::transaction
