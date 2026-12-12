/**
 * @file shard_rpc_server.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <memory>
#include <cstdint>
#include <vector>
#include <functional>
#include <optional>
#include <chrono>
#include <nlohmann/json.hpp>
#include "sharding/shard_rpc_client.h"

namespace themisdb::sharding {
class RaftConsensus;
}

namespace themis::llm::lora {
class AdapterManifestStateMachine;
}

namespace themis::sharding {

class ShardTransferStore;

/**
 * @brief gRPC Server for handling inter-shard RPC requests
 * 
 * v1.3.4: Added for multi-node cluster deployments
 * Handles incoming RPC requests from other shards:
 * - Distributed transactions (2PC: prepare, commit, abort)
 * - Data replication
 * - Health checks
 */
class ShardRPCServer {
public:
    /**
     * @brief Health information returned by health check
     */
    struct HealthInfo {
        bool is_healthy = true;
        std::string version;
        uint64_t uptime_seconds = 0;
    };

    /**
     * @brief Maps one authenticated gRPC X.509 identity value to a shard ID.
     * @param property_name Exact auth-context property name, such as
     *        `x509_common_name` or `x509_subject_alternative_name`.
     * @param property_value Exact value returned by gRPC for that property.
     * @param coordinator_shard_id Canonical shard ID allowed to issue PREPARE
     *        and terminal decisions for transactions it prepared.
     * @note Bindings are explicit; subject/SAN values are not normalized or
     *       treated as shard IDs unless configured here.
     */
    struct CoordinatorIdentityBinding {
        std::string property_name;
        std::string property_value;
        std::string coordinator_shard_id;
    };

    /**
     * @brief Maps an exact authenticated X.509 identity to a Raft member node ID.
     * @note The claimed candidate/leader ID in each Raft RPC must equal this
     *       mapping and be a member of the resolved Raft group's configuration.
     */
    struct RaftIdentityBinding {
        std::string property_name;   ///< Exact authenticated gRPC X.509 property name.
        std::string property_value;  ///< Exact certificate identity value for that property.
        std::string node_id;         ///< Configured Raft member ID represented by the certificate.
    };

    /**
     * @brief Maps one exact authenticated X.509 identity to a manifest-read principal and shard.
     * @note This binding authorizes metadata reads only. It is independent of
     *       transfer identity policy and does not establish committed Raft membership.
     */
    struct LoRAManifestReadIdentityBinding {
        std::string property_name;   ///< Exact authenticated gRPC X.509 property name.
        std::string property_value;  ///< Exact certificate identity value for that property.
        std::string shard_id;        ///< Logical manifest/Raft group permitted to this identity.
        std::string principal_id;    ///< Configured principal label bound to this certificate identity.
    };

    /**
     * @brief Maps one exact authenticated X.509 identity to owner-publish
     *        authorization for one tenant, node and base-model digest.
     * @note This is separate from manifest reads. A publish principal is never
     *       inferred from the Raft peer set or from request metadata.
     */
    struct LoRAManifestPublishIdentityBinding {
        std::string property_name;
        std::string property_value;
        std::string owner_shard_id;
        std::string principal_id;
        std::string tenant_id;
        std::string proposer_node_id;
        std::string base_model_sha256;
    };

    /**
     * @brief Owner-publish apply evidence returned to the RPC caller.
     */
    struct LoRAManifestPublishResult {
        bool applied = false;
        uint64_t raft_index = 0;
        uint64_t raft_term = 0;
        nlohmann::json projection;
        std::string error;
    };
    
    /**
     * @brief Configuration for the RPC server
     */
    /** @brief Runtime configuration for shard RPC server endpoint and TLS policy. */
    struct Config {
        std::string listen_address;     // Address to listen on (e.g., "0.0.0.0:50051")
        
        // mTLS is mandatory in production. Server certificate and key are always
        // required when enabled; a CA file is additionally required for client verification.
        bool enable_mtls = true;
        std::string tls_cert_path;      // Path to server certificate (PEM format)
        std::string tls_key_path;       // Path to server private key (PEM format)
        std::string tls_ca_cert_path;   // Path to CA certificate for client verification (PEM format)
        bool tls_require_client_cert = true;
        /**
         * @brief Trusted X.509 identity-to-shard mappings for transaction RPCs.
         * @note Multiple identity values may map to the same shard to support
         *       certificate rotation. Unmapped or ambiguously mapped identities
         *       are rejected before the request handler runs. For COMMIT and
         *       ABORT requests must also carry this same coordinator ID; the
         *       participant checks it against the coordinator recorded at PREPARE.
         */
        std::vector<CoordinatorIdentityBinding> coordinator_identity_bindings;

        /// Explicit X.509 identities allowed to act as transfer principals;
        /// the binding's ID is checked against the durable assignment.
        std::vector<CoordinatorIdentityBinding> transfer_identity_bindings;

        /// Optional shared staging store. Without it, transfer RPCs fail closed.
        std::shared_ptr<ShardTransferStore> transfer_store;

        /**
         * @brief Maps an exact authenticated X.509 identity to one tenant-bound storage principal.
         * @note Multiple identity values may map to the same principal only when
         *       they all name the same tenant; one principal cannot span tenants.
         */
        struct FragmentFetchIdentityBinding {
            std::string property_name;   ///< Exact authenticated X.509 property name.
            std::string property_value;  ///< Exact value provided by gRPC authentication.
            std::string principal_id;    ///< Storage authorization principal for this identity.
            std::string tenant_id;       ///< Tenant exclusively authorized for this principal.
        };

        /**
         * @brief Reads immutable bytes from the authoritative local payload store.
         * @param principal_id Authenticated principal resolved from mTLS identity.
         * @param shard_id Local shard ID configured on this server.
         * @param artifact_id Opaque artifact ID; never interpreted as a path.
         * @param max_bytes Request's enforced response-size ceiling.
         * @return Payload and its lowercase SHA-256, or empty when not found.
         * @note Called concurrently by gRPC workers. Implementations must be
         *       thread-safe, return only data authorized for the principal's
         *       configured tenant, honor max_bytes, and never return partial data.
         */
        using TensorFragmentReader = std::function<std::optional<TensorFragmentPayload>(
            const std::string& principal_id,
            const std::string& shard_id,
            const std::string& artifact_id,
            uint64_t max_bytes)>;

        /**
         * @brief Opens a metadata-bound source for bounded-memory fragment streaming.
         * @param principal_id Authenticated principal resolved from mTLS identity.
         * @param shard_id Local shard ID configured on this server.
         * @param artifact_id Opaque artifact ID; never interpreted as a path.
         * @param max_bytes Request's enforced response-size ceiling.
         * @return Stream source and storage metadata, or empty when absent.
         * @note Called concurrently by gRPC workers. Implementations must be
         *       thread-safe, tenant-authorized and return a synchronous producer
         *       that emits exactly the declared size without retaining its sink.
         */
        using TensorFragmentStreamReader = std::function<
            std::optional<TensorFragmentStreamSource>(
                const std::string& principal_id,
                const std::string& shard_id,
                const std::string& artifact_id,
                uint64_t max_bytes)>;

        /**
         * @brief Enumerates a principal/tenant-scoped page of fresh publications.
         * @param principal_id Principal resolved from the verified mTLS identity.
         * @param tenant_id Tenant resolved from the same operator-managed binding.
         * @param shard_id Local shard served by this endpoint.
         * @param now_unix_ms Server wall-clock time at the request boundary.
         * @param max_age_ms Consumer freshness window, bounded by the protocol.
         * @param page_size Maximum catalog records to scan.
         * @param after_artifact_id Exclusive cursor from the preceding page.
         * @return Deterministically ordered entries and an exclusive continuation cursor.
         * @note Implementations must be thread-safe, tenant-scoped, bounded, and
         *       exclude stale and durably revoked artifacts.
         */
        using TensorArtifactCatalogReader = std::function<TensorArtifactCatalogPage(
            const std::string& principal_id,
            const std::string& tenant_id,
            const std::string& shard_id,
            uint64_t now_unix_ms,
            uint64_t max_age_ms,
            uint32_t page_size,
            const std::string& after_artifact_id)>;

        /// Explicit Raft-group resolver; called concurrently and must be thread-safe.
        /// Returning null rejects the RPC; resolver exceptions fail the RPC.
        std::function<std::shared_ptr<themisdb::sharding::RaftConsensus>(
            const std::string& raft_group_id)> raft_group_resolver;

        /// Exact X.509 identity-to-member mappings required when Raft is enabled.
        std::vector<RaftIdentityBinding> raft_identity_bindings;

        /**
         * @brief Resolve the exact manifest state machine registered as this Raft group's named consumer.
         * @param shard_id Requested logical Raft group ID.
         * @return The group's registered AdapterManifestStateMachine, or null to reject the RPC.
         * @note The resolver must return the same instance registered under
         *       `AdapterManifestStateMachine::kConsumerName` as a committed-entry
         *       consumer for this group; returning an unrelated local projection
         *       is a configuration error. Called concurrently and must be
         *       thread-safe. It is distinct from static federation and transfer
         *       authorization.
         */
        std::function<std::shared_ptr<themis::llm::lora::AdapterManifestStateMachine>(
            const std::string& shard_id)> lora_manifest_state_machine_resolver;

        /// Exact X.509 identity-to-principal/group bindings for manifest reads only.
        std::vector<LoRAManifestReadIdentityBinding>
            lora_manifest_read_identity_bindings;

        /// Exact X.509 owner-publisher bindings. At most one binding may match
        /// an authenticated peer, and it must equal all request metadata.
        std::vector<LoRAManifestPublishIdentityBinding>
            lora_manifest_publish_identity_bindings;

        /**
         * @brief Proposes and verifies a publish command in the owner Raft group.
         * @param shard_id Owner shard; must equal the authenticated binding.
         * @param payload Strict canonical publish payload.
         * @param timeout Positive local commit/apply deadline.
         * @return Commit/apply proof. The callback must not perform a direct
         *         consumer follow operation.
         */
        std::function<LoRAManifestPublishResult(
            const std::string& shard_id,
            const nlohmann::json& payload,
            std::chrono::milliseconds timeout)>
            lora_manifest_owner_publish_handler;

        /// Resolve the durable snapshot directory for the requested Raft group.
        std::function<std::shared_ptr<themisdb::sharding::RaftSnapshotManager>(
            const std::string& raft_group_id)> raft_snapshot_manager_resolver;

        /**
         * @brief Restore one verified snapshot before the server acknowledges installation.
         * @param raft Authenticated group's local consensus instance.
         * @param snapshots Manager where the verified snapshot file is installed.
         * @param leader_id Authenticated Raft member that sent the stream.
         * @param leader_term Sender's current Raft term.
         * @param snapshot Fully parsed snapshot with validated checksums;
         *        `data` remains Zstandard-compressed and must be decoded by the
         *        application restore implementation.
         * @return True only after application state, the durable Raft journal
         *         boundary/hard state, and any live 2PC decision store are
         *         restored and consistent; false rejects the install.
         * @note Implementations must make activation crash-recoverable and must
         *       not expose partial state. A false return or exception must leave
         *       application, 2PC, and Raft state unchanged; the server cannot
         *       roll back arbitrary side effects owned by the callback. The
         *       server verifies the resulting Raft boundary before returning
         *       a successful RPC response.
         */
        using RaftSnapshotInstallHandler = std::function<bool(
            themisdb::sharding::RaftConsensus& raft,
            themisdb::sharding::RaftSnapshotManager& snapshots,
            const std::string& leader_id,
            uint64_t leader_term,
            const themisdb::sharding::RaftSnapshot& snapshot)>;
        RaftSnapshotInstallHandler raft_snapshot_install_handler;

        /// Hard limit for received Raft snapshot stream bytes.
        uint64_t max_raft_snapshot_bytes = 512ULL * 1024ULL * 1024ULL;
        /// Maximum deadline accepted for snapshot installation RPCs.
        uint32_t raft_snapshot_max_deadline_ms = 300000;

        /// Local shard identity served by the fragment reader.
        std::string tensor_fragment_shard_id;
        /// Storage-owner callback. If absent, the fragment RPC is unavailable.
        TensorFragmentReader tensor_fragment_reader;
        /// Bounded-memory source; configure instead of the payload reader.
        TensorFragmentStreamReader tensor_fragment_stream_reader;
        /// Catalog callback. If absent, artifact discovery fails closed.
        TensorArtifactCatalogReader tensor_artifact_catalog_reader;
        /// Explicit client certificate identities mapped to a single-tenant principal.
        std::vector<FragmentFetchIdentityBinding> tensor_fragment_identity_bindings;
        /// Hard response limit enforced before streaming.
        uint64_t max_tensor_fragment_bytes = 64ULL * 1024ULL * 1024ULL;
        /// Maximum bytes sent in one gRPC response frame.
        uint32_t tensor_fragment_chunk_bytes = 1024U * 1024U;
        /// Hard server-side RPC deadline limit.
        uint32_t tensor_fragment_max_deadline_ms = 30000;
    };
    
    /**
     * @brief Handler interface for processing incoming RPC requests
     * 
     * Implement this interface to handle RPC requests in your application
     */
    class RequestHandler {
    public:
        virtual ~RequestHandler() = default;
        
        /**
         * @brief Handle prepare phase of 2PC
         * @param transaction_id Transaction ID
         * @param coordinator_shard_id ID of the coordinator shard
         * @param transaction_data Serialized transaction data
         * @return true to vote commit, false to vote abort
         * @note For gRPC requests, the server invokes this only after the authenticated
         *       peer's X.509 identity resolves through an explicit, unambiguous
         *       property/value binding to @p coordinator_shard_id. Missing or
         *       mismatched identities are rejected before this handler runs.
         */
        virtual bool onPrepare(
            const std::string& transaction_id,
            const std::string& coordinator_shard_id,
            const std::string& transaction_data
        ) = 0;
        
        /**
         * @brief Apply an authenticated coordinator's COMMIT decision.
         * @param transaction_id Transaction ID.
         * @param coordinator_shard_id Non-empty identity resolved from the authenticated
         *        X.509 peer; must match the coordinator bound at PREPARE.
         * @return true only when the transaction and recorded coordinator match;
         *         the default implementation rejects the request. Missing prepared
         *         state or a mismatched identity must also be rejected.
         */
        virtual bool onCommitFromCoordinator(
            const std::string& transaction_id,
            const std::string& coordinator_shard_id) {
            (void)transaction_id;
            (void)coordinator_shard_id;
            return false;
        }

        /**
         * @brief Apply an authenticated, timestamped coordinator COMMIT decision.
         * @param transaction_id Transaction ID.
         * @param coordinator_shard_id Authenticated coordinator identity.
         * @param commit_timestamp_ns Positive nanosecond timestamp from the durable
         *        coordinator decision.
         * @return True only when the exact durable timestamp was accepted.
         * @note The default rejects the request. Implementations must not replace
         *       a supplied timestamp with a local clock value.
         */
        virtual bool onCommitFromCoordinator(
            const std::string& transaction_id,
            const std::string& coordinator_shard_id,
            int64_t commit_timestamp_ns) {
            (void)transaction_id;
            (void)coordinator_shard_id;
            (void)commit_timestamp_ns;
            return false;
        }

        /** @brief Handle an internal, already-authorized COMMIT decision. */
        virtual bool onCommit(const std::string& transaction_id) = 0;
        
        /**
         * @brief Apply an authenticated coordinator's ABORT decision.
         * @param transaction_id Transaction ID.
         * @param coordinator_shard_id Non-empty identity resolved from the authenticated
         *        X.509 peer; must match the coordinator bound at PREPARE.
         * @return true only when the transaction and recorded coordinator match;
         *         the default implementation rejects the request. Missing prepared
         *         state or a mismatched identity must also be rejected.
         */
        virtual bool onAbortFromCoordinator(
            const std::string& transaction_id,
            const std::string& coordinator_shard_id) {
            (void)transaction_id;
            (void)coordinator_shard_id;
            return false;
        }

        /** @brief Handle an internal, already-authorized ABORT decision. */
        virtual bool onAbort(const std::string& transaction_id) = 0;
        
        /**
         * @brief Handle health check request
         * @return Health information
         */
        virtual HealthInfo onHealthCheck() = 0;

        /**
         * @brief Collect all active local wait-for edges for distributed deadlock detection.
         *
         * The coordinator calls this on every shard during each deadlock-detection
         * cycle to build a cluster-wide wait-for graph.  Each entry in the returned
         * vector represents a directed edge: @p waiting_transaction_id is blocked by
         * @p blocking_transaction_id on this shard.
         *
         * Default implementation returns an empty list (no local lock waits known).
         * Override in shards that maintain a local lock-wait state.
         */
        virtual std::vector<ShardRPCClient::WaitForEdge> onCollectWaitForEdges() {
            return {};
        }
    };
    
    /**
     * @brief Create a new ShardRPCServer
     * @param listen_address Address to listen on (e.g., "0.0.0.0:50051")
     */
    /** @brief Construct server using listen address only (default TLS config). */
    explicit ShardRPCServer(const std::string& listen_address);
    
    /**
     * @brief Create a new ShardRPCServer with configuration
     * @param config Server configuration including mTLS settings
     */
    /** @brief Construct server using explicit runtime configuration. */
    explicit ShardRPCServer(const Config& config);
    
    ~ShardRPCServer();
    
    // Disable copy and move
    ShardRPCServer(const ShardRPCServer&) = delete;
    ShardRPCServer& operator=(const ShardRPCServer&) = delete;
    ShardRPCServer(ShardRPCServer&&) = delete;
    ShardRPCServer& operator=(ShardRPCServer&&) = delete;
    
    /**
     * @brief Set the request handler for processing incoming RPCs
     * @param handler Pointer to handler (must remain valid while server is running)
     */
    void setRequestHandler(RequestHandler* handler);
    
    /**
     * @brief Starts the gRPC server after validating its transport credentials.
     * @return True when the listener starts; false when gRPC is unavailable, the
     *         configuration is unsafe, credential loading fails, or the listener fails.
     * @note Production mode requires mTLS and client-certificate verification. Invalid or
     *       missing credentials never fall back to an insecure listener.
     */
    bool start();
    
    /**
     * @brief Stop the gRPC server
     */
    void stop();
    
    /**
     * @brief Wait for the server to shutdown (blocks)
     */
    void wait();
    
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace themis::sharding
