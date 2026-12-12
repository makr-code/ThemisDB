/**
 * @file shard_rpc_client.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 82/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <memory>
#include <stdexcept>
#include <functional>
#include <utility>
#include <cstdint>
#include <span>
#include <vector>
#include <nlohmann/json.hpp>
#include "sharding/epoch_fencing.h"
#include "sharding/consensus_module.h"
#include "sharding/raft_log.h"

#ifdef THEMIS_ENABLE_GRPC
#include <grpcpp/grpcpp.h>
#endif

namespace themis::sharding {

// Forward declarations
class PrometheusMetrics;
class MTLSConnectionPoolManager;
struct ShardTransferManifest;

} // namespace themis::sharding

namespace themisdb::sharding {
class OperationalMetrics;
}

namespace themis::sharding {

/**
 * @brief Complete tensor-fragment bytes and the digest asserted by the shard.
 * @note The transport validates stream framing and metadata. Consumers must
 *       verify `sha256` against their trusted manifest before accepting bytes.
 */
struct TensorFragmentPayload {
    std::vector<uint8_t> bytes;
    std::string sha256;
};

/**
 * @brief Verified stream framing metadata for a tensor fragment.
 * @note The digest is asserted by the shard; the caller must verify streamed
 *       bytes against trusted metadata before accepting them.
 */
struct TensorFragmentStreamMetadata {
    uint64_t size_bytes = 0;
    std::string sha256;
};

/** @brief Consumes one borrowed, ordered byte chunk from a fragment stream. */
using TensorFragmentSink =
    std::function<void(std::span<const char> borrowed_chunk)>;

/**
 * @brief Synchronously emits ordered tensor fragment bytes into a sink.
 * @param sink Required callback; each borrowed frame is valid only during the call.
 * @note Emit exactly the declared size without retaining or concurrently
 *       invoking the sink.
 */
using TensorFragmentStreamProducer =
    std::function<void(const TensorFragmentSink& sink)>;

/**
 * @brief A metadata-bound source that streams one complete tensor artifact.
 * @note The producer must emit ordered bytes synchronously and must not retain
 *       the sink; the caller checks size and digest before accepting the stream.
 */
struct TensorFragmentStreamSource {
    /** @brief Exact number of bytes the producer emits. */
    uint64_t size_bytes = 0;
    /** @brief Lowercase SHA-256 asserted by the authenticated storage owner. */
    std::string sha256;
    /** @brief Synchronous ordered byte source matching the metadata above. */
    TensorFragmentStreamProducer stream;
};

/**
 * @brief One tenant-scoped tensor artifact available from a shard catalog.
 * @note The publication timestamp is local storage evidence, not proof of an
 *       exact source-backend revision or producer authenticity.
 */
struct TensorArtifactCatalogEntry {
    std::string artifact_id;
    std::string tenant_id;
    uint64_t published_at_unix_ms = 0;
};

/**
 * @brief One bounded, deterministic page of tensor artifact catalog results.
 * @note `next_after_artifact_id` is an exclusive cursor and is empty at end.
 */
struct TensorArtifactCatalogPage {
    std::vector<TensorArtifactCatalogEntry> entries;
    std::string next_after_artifact_id;
};

inline constexpr uint32_t kMaxTensorArtifactCatalogPageSize = 100;
inline constexpr uint64_t kMaxTensorArtifactCatalogAgeMs =
    365ULL * 24ULL * 60ULL * 60ULL * 1000ULL;

/**
 * @brief Result of an authenticated Raft snapshot-install stream.
 * @note `installed` is true only after the follower reports its exact snapshot
 *       boundary; the follower's configured installer owns application restore.
 */
struct RaftSnapshotInstallResult {
    uint64_t term = 0;
    uint64_t snapshot_index = 0;
    uint64_t snapshot_term = 0;
    bool installed = false;
};

/**
 * @brief Verified durable manifest projection read from one logical shard.
 * @note `canonical_projection` is the canonical JSON projection at the
 *       returned durable cursor; the transport digest protects these bytes but
 *       does not independently establish Raft membership or authorize blob reads.
 */
struct LoRAManifestState {
    std::string shard_id;             ///< Logical Raft group whose projection was read.
    uint64_t cursor_index = 0;         ///< Durable applied index at the read boundary.
    uint64_t cursor_term = 0;          ///< Durable Raft term at the read boundary.
    std::string canonical_projection; ///< Canonical UTF-8 JSON bytes of the projection.
    std::string projection_sha256;     ///< Lowercase SHA-256 of canonical_projection.
};

/**
 * @brief Verified owner-publish apply result.
 * @note The result proves only local owner commit/apply. Consumer reconciliation
 *       and blob activation remain separate operations.
 */
struct LoRAManifestPublishResult {
    std::string shard_id;
    std::string request_id;
    bool applied = false;
    uint64_t raft_index = 0;
    uint64_t raft_term = 0;
    std::string canonical_projection;
    std::string projection_sha256;
    std::string error;
};

/**
 * @brief Exception thrown for non-retryable RPC errors.
 *
 * Thrown when a gRPC status code is classified as non-retryable
 * (e.g., INVALID_ARGUMENT, ALREADY_EXISTS, PERMISSION_DENIED).
 * The retry loop will rethrow this immediately without further attempts.
 */
class NonRetryableRpcError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/**
 * @brief Retry policy for cross-shard RPC calls.
 *
 * Classifies gRPC status codes into retryable and non-retryable categories
 * and integrates with the CircuitBreaker to prevent retry storms.
 *
 * Retryable status codes:
 *   UNAVAILABLE, DEADLINE_EXCEEDED, RESOURCE_EXHAUSTED, ABORTED, INTERNAL
 *
 * Non-retryable status codes (raise NonRetryableRpcError immediately):
 *   INVALID_ARGUMENT, NOT_FOUND, ALREADY_EXISTS, PERMISSION_DENIED,
 *   UNAUTHENTICATED, FAILED_PRECONDITION, OUT_OF_RANGE, UNIMPLEMENTED
 */
struct ShardRpcRetryPolicy {
    int max_attempts         = 3;     ///< Maximum total attempts (1 + retries).
    int initial_backoff_ms   = 100;   ///< Initial delay before first retry.
    int max_backoff_ms       = 5000;  ///< Upper cap for exponential back-off.
    bool use_circuit_breaker = true;  ///< Gate retries through the circuit breaker.
};

/**
 * @brief RPC Client for shard-to-shard communication
 * 
 * v1.3.0: Basic RPC implementation for distributed transactions
 * Supports 2PC (Two-Phase Commit) protocol messages
 * 
 * v1.3.4: Added gRPC support for multi-node cluster deployments
 * - Real gRPC connections for horizontal scaling
 * - Automatic retry with exponential backoff
 * - Connection keepalive and pooling
 * - Healthcheck endpoint
 * - Error categorization (retryable vs non-retryable)
 */
class ShardRPCClient {
public:
    /** @brief Runtime configuration for shard RPC transport, retries and TLS. */
    struct Config {
        std::string endpoint;           // Shard endpoint (e.g., "shard1:50051" for gRPC)
        std::string shard_id;           // Local shard identifier used for metric labels
        int timeout_ms = 5000;          // RPC timeout in milliseconds
        int max_retries = 3;            // Maximum retry attempts
        int retry_delay_ms = 100;       // Initial delay between retries (exponential backoff)
        
        // mTLS is mandatory in production. The insecure override is honored only outside production.
        bool enable_mtls = true;
        bool allow_insecure = false;
        std::string tls_cert_path;      // Path to client certificate (PEM format)
        std::string tls_key_path;       // Path to client private key (PEM format)
        std::string tls_ca_cert_path;   // Path to CA certificate for server verification (PEM format)
        bool tls_verify_server = true;  // Verify server certificate against CA
        std::string local_node_id;      ///< Raft member ID that must match each vote/leader request.
        std::string expected_peer_node_id;  ///< Raft member ID required in each RPC response.
        std::string expected_peer_identity_property;  ///< Must be `x509_subject_alternative_name` for Raft TLS.
        std::string expected_peer_identity_value;     ///< DNS SAN used for TLS server-name verification.

        // Connection pool (optional, shared across ShardRPCClient instances)
        MTLSConnectionPoolManager* connection_pool = nullptr; // Non-owning; nullptr disables pooling
        int max_pool_connections = 50;  // Per-endpoint pool size; propagated via GossipConfigManager

        // Circuit Breaker Configuration
        bool enable_circuit_breaker = true;          // Enable circuit breaker protection
        int circuit_breaker_failure_threshold = 5;   // Failures before opening circuit
        int circuit_breaker_recovery_ms = 5000;      // Milliseconds before half-open probe (default 5 s)

        // Metrics (optional, non-owning pointers; nullptr disables the respective metric sink)
        themisdb::sharding::OperationalMetrics* operational_metrics = nullptr;
        PrometheusMetrics*  prometheus_metrics  = nullptr;

        /// Local hard cap for tensor fragment responses; values above 1 GiB are rejected.
        uint64_t max_tensor_fragment_bytes = 64ULL * 1024ULL * 1024ULL;
        /// Local hard cap for one Raft snapshot stream.
        uint64_t max_raft_snapshot_bytes = 512ULL * 1024ULL * 1024ULL;
    };
    
    /**
     * @brief Constructs an RPC client using the provided transport/runtime configuration.
     * @param config Endpoint, retry, and TLS settings; production requires mTLS and server verification.
     * @throws std::runtime_error if production transport requirements are not met or secure
     *         credential loading fails without a non-production insecure override.
     */
    explicit ShardRPCClient(const Config& config);
    /** @brief Destroy client and release internal connection/circuit-breaker state. */
    ~ShardRPCClient();
    
    // Disable copy, allow move
    ShardRPCClient(const ShardRPCClient&) = delete;
    ShardRPCClient& operator=(const ShardRPCClient&) = delete;
    ShardRPCClient(ShardRPCClient&&) noexcept = default;
    ShardRPCClient& operator=(ShardRPCClient&&) noexcept = default;
    
    /**
     * @brief Send PREPARE request (2PC Phase 1)
     * @param txn_id Transaction ID
     * @param operations Operations to prepare
     * @param fencing_token Current credential scoped to this target shard
     * @return true if shard votes to commit
     */
    bool prepare(
        const std::string& txn_id,
        const nlohmann::json& operations,
        const EpochToken& fencing_token
    );

    /**
     * @brief Reject an unfenced PREPARE request.
     * @param txn_id Transaction ID
     * @param operations Operations that would have been prepared
     * @return Always false because no fencing credential was supplied
     */
    bool prepare(const std::string& txn_id, const nlohmann::json& operations);
    
    /**
     * @brief Send legacy COMMIT without coordinator identity.
     * @param txn_id Transaction ID.
     * @param commit_timestamp Commit timestamp for MVCC.
     * @return true only for local/test handlers; authenticated servers reject the
     *         empty coordinator identity. Use the identity-bound overload.
     */
    bool commit(
        const std::string& txn_id,
        int64_t commit_timestamp
    );

    /**
     * @brief Send COMMIT bound to the coordinator identity authenticated by mTLS.
     * @param txn_id Non-empty transaction ID.
     * @param commit_timestamp Commit timestamp in nanoseconds.
     * @param coordinator_shard_id Coordinator identity; must match the client's
     *        authenticated certificate binding and the identity recorded at PREPARE.
     * @return True only when the participant acknowledges the decision.
     */
    bool commit(
        const std::string& txn_id,
        int64_t commit_timestamp,
        const std::string& coordinator_shard_id
    );
    
    /**
     * @brief Send legacy ABORT without coordinator identity.
     * @param txn_id Transaction ID.
     * @return true only for local/test handlers; authenticated servers reject the
     *         empty coordinator identity. Use the identity-bound overload.
     */
    bool abort(const std::string& txn_id);

    /**
     * @brief Send ABORT bound to the coordinator identity authenticated by mTLS.
     * @param txn_id Non-empty transaction ID.
     * @param coordinator_shard_id Coordinator identity; must match the client's
     *        authenticated certificate binding and the identity recorded at PREPARE.
     * @return True only when the participant acknowledges the decision.
     */
    bool abort(
        const std::string& txn_id,
        const std::string& coordinator_shard_id
    );
    
    /**
     * @brief Send COMPENSATE request (SAGA compensation)
     * @param txn_id Transaction ID
     * @param operation Compensation operation JSON payload
     * @return true if compensation executed successfully
     */
    bool compensate(
        const std::string& txn_id,
        const nlohmann::json& operation
    );
    
    /**
     * @brief Execute snapshot read at specific timestamp
     * @param snapshot_ts Snapshot timestamp for consistent read
     * @param query Query to execute
     * @return Query results
     */
    nlohmann::json snapshotRead(
        int64_t snapshot_ts,
        const nlohmann::json& query
    );
    
    /**
     * @brief Replicate (write) a single entity to this shard.
     *
     * Uses the gRPC ReplicateData RPC in multi-node deployments and a
     * lightweight in-process acknowledgement for loopback/test endpoints.
     *
     * @param collection  Collection / namespace name
     * @param uuid        Entity UUID
     * @param data        Entity payload (JSON object)
     * @param timestamp_ns Write timestamp (nanoseconds since epoch); 0 = now
     * @return true if the entity was accepted by the remote shard
     */
    bool writeEntity(
        const std::string& collection,
        const std::string& uuid,
        const nlohmann::json& data,
        uint64_t timestamp_ns = 0
    );
    
    /**
     * @brief Check if shard is available
     */
    bool ping();

    /**
     * @brief Send an authenticated Raft vote request to one configured member.
     * @param raft_group_id Logical group routed to the remote state machine.
     * @param expected_peer_node_id Expected remote Raft member; must match this
     *        client's explicit TLS identity binding.
     * @param request Vote request; candidate_id must match local_node_id.
     * @return Remote vote response after the RPC, peer certificate identity,
     *         and non-stale response term are verified. A higher term is returned
     *         unchanged so Raft can durably step down.
     * @throws std::runtime_error for missing gRPC, unverified TLS, identity
     *         mismatch, timeout, or RPC failure.
     * @note The unary call is not retried and uses a positive deadline capped at
     *       five seconds; a higher response term is preserved for Raft step-down.
     */
    [[nodiscard]] themisdb::sharding::VoteResponse requestRaftVote(
        const std::string& raft_group_id,
        const std::string& expected_peer_node_id,
        const themisdb::sharding::VoteRequest& request);

    /**
     * @brief Send authenticated Raft AppendEntries to one configured member.
     * @param raft_group_id Logical group routed to the remote state machine.
     * @param expected_peer_node_id Expected remote Raft member; must match this
     *        client's explicit TLS identity binding.
     * @param request AppendEntries request; leader_id must match local_node_id,
     *        with at most 256 entries, 1 MiB per command, and 3 MiB aggregate
     *        command payload.
     * @return Follower response. `success` is meaningful only after transport,
     *         peer identity, response term, and complete matched prefix are
     *         validated. A higher term is returned unchanged so Raft can durably
     *         step down.
     * @throws std::runtime_error for missing gRPC, unverified TLS, identity
     *         mismatch, timeout, or RPC failure.
     * @note The unary call is not retried and uses a positive deadline capped at
     *       five seconds; a higher response term is preserved for Raft step-down.
     */
    [[nodiscard]] themisdb::sharding::AppendEntriesResponse appendRaftEntries(
        const std::string& raft_group_id,
        const std::string& expected_peer_node_id,
        const themisdb::sharding::AppendEntriesRequest& request);

    /**
     * @brief Stream a validated local snapshot to one authenticated Raft peer.
     * @param raft_group_id Logical Raft group to install into.
     * @param expected_peer_node_id Configured follower identity bound to TLS.
     * @param snapshot_manager Source snapshot manager containing the boundary.
     * @param leader_term Current sender term authenticated by the Raft handler.
     * @param snapshot_index Committed snapshot boundary to transfer.
     * @param snapshot_term Term of the sender's installed snapshot boundary;
     *        must be positive and no greater than @p leader_term.
     * @param timeout_ms Positive deadline, capped at five minutes.
     * @return Follower term and installed boundary; `installed` is false when
     *         the receiver rejects the transfer.
     * @throws std::runtime_error for invalid configuration, a source boundary
     *         term mismatch, missing/corrupt chunks, identity mismatch, timeout,
     *         or RPC failure.
     * @note The source boundary term is checked before opening the stream.
     *       The caller must pass the term belonging to @p snapshot_index.
     *       Streaming is not retried. The receiver only acknowledges after its
     *       configured application installer and Raft-boundary check succeed.
     */
    [[nodiscard]] RaftSnapshotInstallResult installRaftSnapshot(
        const std::string& raft_group_id,
        const std::string& expected_peer_node_id,
        const themisdb::sharding::RaftSnapshotManager& snapshot_manager,
        uint64_t leader_term,
        uint64_t snapshot_index,
        uint64_t snapshot_term,
        uint32_t timeout_ms);

    /**
     * @brief Fetch one bounded tensor fragment from an explicitly bound shard.
     * @param expected_peer_node_id Configured remote node; must match this
     *        client's peer binding and verified TLS SAN configuration.
     * @param shard_id Shard identifier expected in every response frame.
     * @param artifact_id Immutable artifact identifier, not a storage path.
     * @param max_bytes Maximum response size; must be positive and no greater
     *        than `Config::max_tensor_fragment_bytes`.
     * @param timeout_ms Positive deadline in milliseconds, capped at 30 seconds.
     * @param correlation_id Optional request correlation identifier.
     * @return Complete payload and the shard-asserted lowercase SHA-256 digest.
     * @throws std::runtime_error for unverified transport, identity or framing
     *         mismatch, oversized/truncated responses, timeout, or RPC failure.
     * @note The call is not retried. The caller must compare the digest with a
     *       trusted manifest and verify the bytes before accepting the fragment.
     */
    [[nodiscard]] TensorFragmentPayload fetchTensorFragment(
        const std::string& expected_peer_node_id,
        const std::string& shard_id,
        const std::string& artifact_id,
        uint64_t max_bytes,
        uint32_t timeout_ms,
        const std::string& correlation_id);

    /**
     * @brief Stream a bounded tensor fragment to a caller-owned sink.
     * @param expected_peer_node_id Configured remote node bound to verified TLS.
     * @param shard_id Exact shard expected in every response frame.
     * @param artifact_id Immutable artifact identifier, not a path.
     * @param max_bytes Positive response ceiling within the client configuration.
     * @param timeout_ms Positive deadline in milliseconds, capped at 30 seconds.
     * @param correlation_id Correlation identifier echoed by every frame.
     * @param sink Required callback for each borrowed frame payload.
     * @return Total streamed size and the shard-asserted SHA-256 digest.
     * @throws std::invalid_argument for invalid request parameters or an empty
     *         sink.
     * @throws std::runtime_error for unverified transport, invalid framing,
     *         timeout, RPC failure or sink failure.
     * @note Frames are delivered in sequence and are valid only during the
     *       callback. The caller must validate the final digest against trusted
     *       metadata and persist bytes before accepting the fragment.
     */
    [[nodiscard]] TensorFragmentStreamMetadata fetchTensorFragmentToSink(
        const std::string& expected_peer_node_id,
        const std::string& shard_id,
        const std::string& artifact_id,
        uint64_t max_bytes,
        uint32_t timeout_ms,
        const std::string& correlation_id,
        const TensorFragmentSink& sink);

    /**
     * @brief List fresh, non-revoked artifacts authorized for the mTLS identity.
     * @param expected_peer_node_id Expected authenticated remote node.
     * @param shard_id Exact shard served by that peer.
     * @param tenant_id Expected tenant; every returned entry must match it.
     * @param max_age_ms Consumer freshness window in [1, 365 days].
     * @param page_size Number of catalog records to scan, in [1, 100].
     * @param after_artifact_id Exclusive page cursor; empty starts enumeration.
     * @param timeout_ms Positive RPC timeout, bounded by the fragment transport policy.
     * @param correlation_id Optional identifier echoed by the server, at most 256 bytes.
     * @return Deterministically ordered fresh entries and an exclusive continuation cursor.
     * @throws std::invalid_argument for empty identities, invalid limits, or oversized cursors.
     * @throws std::runtime_error for authentication, transport, framing, tenant, or freshness errors.
     * @note Server-side authorization derives principal and tenant from the verified certificate;
     *       consumer-supplied tenant is used only to reject a mismatched response.
     */
    [[nodiscard]] TensorArtifactCatalogPage listTensorArtifacts(
        const std::string& expected_peer_node_id,
        const std::string& shard_id,
        const std::string& tenant_id,
        uint64_t max_age_ms,
        uint32_t page_size,
        const std::string& after_artifact_id,
        uint32_t timeout_ms,
        const std::string& correlation_id = {});

    /**
     * @brief Read an authenticated shard's current durable LoRA manifest projection.
     * @param expected_peer_node_id Configured remote node; must match this
     *        client's peer binding and verified TLS SAN configuration.
     * @param shard_id Logical Raft group whose projection is requested; it
     *        must be non-empty and match the response projection identity.
     * @param timeout_ms Positive deadline in milliseconds, capped at five seconds.
     * @return Canonical projection bytes, exact durable cursor and verified SHA-256.
     * @throws std::runtime_error for unverified transport, invalid request or
     *         response shape/digest, timeout, or RPC failure.
     * @note The RPC is not retried. A returned digest detects transport or
     *       response corruption; callers still evaluate the projection's
     *       version, lifecycle, receipts and voter snapshot. This metadata read
     *       does not authorize or perform blob transfer.
     */
    [[nodiscard]] LoRAManifestState getLoRAManifestState(
        const std::string& expected_peer_node_id,
        const std::string& shard_id,
        uint32_t timeout_ms);

    /**
     * @brief Publish a strict LoRA manifest command to the authenticated owner
     *        shard leader and await local commit/apply evidence.
     * @param expected_peer_node_id Configured owner node for this transport.
     * @param shard_id Logical owner Raft group.
     * @param payload Canonical strict manifest publish payload.
     * @param timeout_ms Positive deadline, capped at five seconds.
     * @return Verified owner commit/apply result.
     * @throws std::runtime_error for transport, authorization, payload, response
     *         shape/digest or RPC failures.
     * @note This operation does not transfer blob bytes or activate consumer
     *       replicas. A successful result is publish-idempotency evidence only
     *       after the owner projection is locally applied.
     */
    [[nodiscard]] LoRAManifestPublishResult publishLoRAManifest(
        const std::string& expected_peer_node_id,
        const std::string& shard_id,
        const nlohmann::json& payload,
        uint32_t timeout_ms);

    /**
     * @brief Stage and verify an immutable logical range export over mTLS.
     * @param manifest Exact, externally authorized transfer assignment and export digest.
     * @param read_chunk Supplies payload and lowercase SHA-256 for a requested zero-based
     *        chunk index; called synchronously, starting at the receiver's durable checkpoint.
     * @param on_admitted Optional synchronous notification after durable PREPARE.
     * @return True only after the receiver explicitly confirms verification of persisted
     *         contents. This does not change shard ownership.
     * @throws std::runtime_error on transport/status failure; a lost response may follow
     *         durable progress. Retry with the identical immutable export to resume.
     * @note Each RPC uses the configured positive deadline, capped at five minutes.
     *       The callbacks must themselves be bounded and must not block on this client.
     */
    [[nodiscard]] bool transferShard(
        const ShardTransferManifest& manifest,
        const std::function<std::pair<std::string, std::string>(uint64_t)>& read_chunk,
        const std::function<void()>& on_admitted = {});

    /**
     * @brief Request terminal cancellation of a staged transfer over verified mTLS.
     * @param migration_id Identifier from the original durable assignment.
     * @return True only when the target acknowledges durable abort.
     * @throws std::runtime_error on RPC failure; a lost response is not proof of abort.
     */
    [[nodiscard]] bool abortShardTransfer(const std::string& migration_id);

    /**
     * @brief A single directed wait-for edge returned by collectWaitForEdges().
     *
     * waiting_transaction_id is blocked by blocking_transaction_id on this shard.
     */
    struct WaitForEdge {
        std::string waiting_transaction_id;
        std::string blocking_transaction_id;
    };

    /**
     * @brief Pull all active local wait-for edges from the remote shard.
     *
     * Used by the coordinator's deadlock-detection thread to build a
     * cluster-wide wait-for graph that supplements edges explicitly reported
     * via CrossShardTransactionCoordinator::reportDistributedWait().
     *
     * @return List of wait-for edges currently active on the remote shard.
     *         Returns an empty list on RPC failure (fail-open: callers should
     *         not abort transactions solely on the basis of a missing response).
     */
    std::vector<WaitForEdge> collectWaitForEdges();

    /**
     * @brief Inject a custom response handler for the in-process simulation path.
     *
     * When set, @p handler is called by sendRequestInProcess() instead of the
     * built-in hardcoded responses.  This enables test and integration code to:
     *   - simulate NACK/abort responses ("vote": "abort")
     *   - inject network-timeout exceptions
     *   - exercise partial-failure and circuit-breaker code paths
     *
     * The handler receives the RPC method name (e.g. "prepare", "commit") and
     * the full @p params JSON and must return a well-formed response JSON.
     * Pass @c nullptr to restore the built-in hardcoded fallback behaviour.
     *
     * The in-process transport is compiled for test-mode builds only; production
     * and ordinary development builds require a real gRPC endpoint.
     *
     * Thread safety: the handler is stored under the impl mutex; it is safe to
     * call this method from any thread before or during RPC use.
     *
     * @param handler  Callable matching @c nlohmann::json(std::string, nlohmann::json),
     *                 or @c nullptr to clear.
     */
    using InProcessResponseHandler =
        std::function<nlohmann::json(std::string /*method*/,
                                     nlohmann::json /*params*/)>;

    void setInProcessResponseHandler(InProcessResponseHandler handler);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    
    /**
     * @brief Send RPC request with retry logic
     * Routes to either gRPC or in-process implementation
     */
    nlohmann::json sendRequest(
        const std::string& method,
        const nlohmann::json& params
    );
    
    /**
     * @brief Send request using in-process simulation (for single-node)
     */
    nlohmann::json sendRequestInProcess(
        const std::string& method,
        const nlohmann::json& params
    );
    
#ifdef THEMIS_ENABLE_GRPC
    /**
     * @brief Send request using gRPC (for multi-node)
     */
    nlohmann::json sendRequestGrpc(
        const std::string& method,
        const nlohmann::json& params
    );
    
    /**
     * @brief Handle gRPC prepare transaction request
     */
    nlohmann::json handlePrepareGrpc(
        grpc::ClientContext& context,
        const nlohmann::json& params
    );
    
    /**
     * @brief Handle gRPC commit transaction request
     */
    nlohmann::json handleCommitGrpc(
        grpc::ClientContext& context,
        const nlohmann::json& params
    );
    
    /**
     * @brief Handle gRPC abort transaction request
     */
    nlohmann::json handleAbortGrpc(
        grpc::ClientContext& context,
        const nlohmann::json& params
    );
    
    /**
     * @brief Handle gRPC snapshot read request
     */
    nlohmann::json handleSnapshotReadGrpc(
        grpc::ClientContext& context,
        const nlohmann::json& params
    );
    
    /**
     * @brief Handle gRPC write-entity request (ReplicateData RPC)
     */
    nlohmann::json handleWriteEntityGrpc(
        grpc::ClientContext& context,
        const nlohmann::json& params
    );
    
    /**
     * @brief Handle gRPC healthcheck request
     */
    nlohmann::json handleHealthCheckGrpc(
        grpc::ClientContext& context
    );

    nlohmann::json handleCollectWaitForEdgesGrpc(
        grpc::ClientContext& context
    );
    
    /**
     * @brief Determine if a gRPC error is retryable
     */
    bool isRetryableError(grpc::StatusCode code);
#endif
};

} // namespace themis::sharding
