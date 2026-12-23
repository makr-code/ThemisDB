/**
 * @file entity_api_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once
#include "server/auth_middleware.h"

#include <memory>
#include <string>
#include <vector>
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <boost/beast/http.hpp>

namespace beast = boost::beast;
namespace http = beast::http;
#include <nlohmann/json.hpp>

namespace themis {

// Forward declarations
class RocksDBWrapper;
class SecondaryIndexManager;
class GraphIndexManager;
class TransactionManager;
class FieldEncryption;
class Changefeed;

namespace index {
class SpatialIndexManager;
}

class KeyProvider;
class PolicyEngine;

namespace sharding {
class WALManager;
class EntityWALOutboxRelay;
class ReplicationCoordinator;
class MultiPrimaryCoordinator;
struct WriteConcernConfig;
class CollectionRedundancyManager;
class ConsistentHashRing;
class ShardTopology;
}

namespace utils {
class Tracer;
}

namespace server {

class HttpServer;

// Configuration for entity operations
struct EntityApiConfig {
    bool feature_cdc = false;  // Enable change data capture
    bool feature_geo = false;  // Enable geo/spatial index
    bool feature_replication = false;  // Enable replication/write concern
    bool feature_raid = false;  // Enable RAID-style redundancy via RedundancyStrategy
    /** @brief Maximum replica acknowledgement wait for entity write concerns. */
    std::chrono::milliseconds write_concern_timeout{5000};

    /** @brief This node's shard ID; empty disables local-target acknowledgement. */
    std::string local_shard_id;
    /** @brief Client certificate used for inter-shard mTLS. */
    std::string shard_rpc_tls_cert_path;
    /** @brief Client private key used for inter-shard mTLS. */
    std::string shard_rpc_tls_key_path;
    /** @brief CA bundle used to verify inter-shard gRPC servers. */
    std::string shard_rpc_tls_ca_cert_path;
    /**
     * @brief Explicit development-only insecure override for inter-shard gRPC.
     * Production mode rejects this setting in ShardRPCClient.
     */
    bool shard_rpc_allow_insecure = false;
    /** @brief The sole tenant allowed to access this dedicated database. */
    std::string tenant_id;
    /**
     * @brief Explicitly permits unauthenticated CRUD for a trusted single-tenant deployment.
     * @note This is intended only for an isolated local developer database; it provides no
     *       tenant or collection isolation.
     */
    bool trusted_single_tenant_mode = false;
};

class EntityApiHandler {
public:
    struct AuthContext {
        std::string user_id;
        /** @brief Tenant identifier returned by verified authentication. */
        std::string tenant_id;
        std::vector<std::string> groups;
    };

    EntityApiHandler(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<SecondaryIndexManager> secondary_index,
        std::shared_ptr<GraphIndexManager> graph_index,
        std::shared_ptr<TransactionManager> tx_manager,
        std::shared_ptr<FieldEncryption> field_encryption,
        std::shared_ptr<KeyProvider> key_provider,
        std::shared_ptr<themis::AuthMiddleware> auth,
        const EntityApiConfig& config = EntityApiConfig{},
        index::SpatialIndexManager* spatial_index = nullptr,
        std::shared_ptr<Changefeed> changefeed = nullptr,
        std::shared_ptr<sharding::WALManager> wal_manager = nullptr,
        std::shared_ptr<sharding::ReplicationCoordinator> replication_coordinator = nullptr,
        std::shared_ptr<sharding::MultiPrimaryCoordinator> multi_primary_coordinator = nullptr,
        std::shared_ptr<sharding::CollectionRedundancyManager> redundancy_manager = nullptr,
        std::shared_ptr<sharding::ConsistentHashRing> hash_ring = nullptr,
        std::shared_ptr<sharding::ShardTopology> shard_topology = nullptr,
        std::shared_ptr<sharding::EntityWALOutboxRelay> entity_wal_outbox_relay = nullptr
    );

    /**
     * @brief Read an entity while preserving checked storage failure semantics.
     * @param[in] req Input request.
     * @return HTTP 200 for a confirmed value, 404 only for a confirmed absent
     *         key, 503 for unavailable storage, 504 for a typed storage
     *         timeout, or 500 for another checked storage failure.
     * @note Backend status text is logged server-side and is not returned to
     *       the client.
     */
    http::response<http::string_body> handleGet(const http::request<http::string_body>& req);

    /**
     * @brief Creates an entity using the canonical entity write path.
     * @param req POST request with a string `key` in `table:primary-key` form and a JSON blob.
     * @return HTTP 201 on success, HTTP 400 for invalid input, or an authorization/storage error.
     * @note The request is routed through the same tenant, collection, encryption, index, and
     *       replication checks as a keyed entity write.
     */
    http::response<http::string_body> handlePost(const http::request<http::string_body>& req);

    /**
     * @brief Validates and upserts one entity, then applies configured MIRROR redundancy.
     * @param req PUT request whose URL contains the `table:primary-key` entity
     *        key and whose JSON body contains the blob. An optional body `key`
     *        must exactly match the URL key; mismatch or a non-string key returns
     *        HTTP 400 before any entity mutation.
     * @return HTTP 201 after the primary write and every configured durability
     *         acknowledgement succeed. Unsupported concerns and unavailable
     *         dependencies are rejected before mutation. A post-commit timeout,
     *         quorum/ack or RAID failure returns a non-success response marked
     *         `locally_committed_indeterminate`; retry safety is not claimed.
     * @note CDC after-images, geo-hook input, logical WAL values and replica
     *       writes use the post-encryption BaseEntity representation. A field
     *       protected by the collection schema is unavailable to derived
     *       indexes such as spatial indexing. Replication-enabled writes,
     *       including ONE, stage an internal outbox record in the same RocksDB
     *       transaction and synchronously publish and mark it before returning.
     *       Only stronger-than-ONE concerns additionally wait for remote
     *       acknowledgements. With replication disabled, ONE remains local-only.
     */
    http::response<http::string_body> handlePut(const http::request<http::string_body>& req);

    /**
     * @brief Deletes an entity locally, then enforces a requested stronger concern.
     * @param req DELETE request whose URL contains the `table:primary-key`
     *        entity key. The optional `write_concern` query parameter matches PUT.
     * @return HTTP 200 after local commit and, when replication is enabled,
     *         synchronous WAL outbox publication. HTTP 503 reports unavailable
     *         publication or a requested remote acknowledgement failure.
     * @note Replication-enabled deletes stage an identity-only `entity-v1`
     *       DELETE outbox record with collection and primary key in the entity
     *       transaction. The committed outbox is synchronously relayed and
     *       marked before concern acknowledgement; ONE skips only the remote
     *       wait. With replication disabled, ONE remains local-only.
     */
    http::response<http::string_body> handleDelete(const http::request<http::string_body>& req);

    /**
     * @brief Applies a bounded entity batch through one canonical transaction.
     * @param req POST request with `operations` entries containing `put` or
     *        `delete`, a `table:primary-key` key, and a JSON blob for PUT.
     * @return HTTP 200 when preparation succeeds, with per-operation validation
     *         failures reported in the response. A transaction failure aborts
     *         all executable operations and returns 409 or 500; HTTP 503 means
     *         transaction cleanup/outcome could not be confirmed or a requested
     *         stronger write concern could not be fulfilled after commit.
     * @note Malformed or unencryptable operations are excluded before the
     *       transaction; valid operations may still commit. Executable writes
     *       update entity records, secondary indexes and OCC markers together.
     *       CDC and geo hooks are best-effort post-commit effects; geo hooks
     *       receive the post-encryption entity representation. Protected
     *       geometry fields are therefore not spatially indexed.
     *       Replication-enabled batches, including ONE, stage one ordered
     *       `entity-v1` INSERT/DELETE outbox record per executable operation in
     *       the same RocksDB transaction and relay and mark those records in
     *       operation order after commit. Stronger concerns then wait only at
     *       the final tail LSN; ONE returns after synchronous local publication.
     *       A 503 does not roll back the locally committed batch; pending records
     *       are drained at the next handler publication or server startup.
     *       Validation-only batches neither stage, append nor wait.
     */
    http::response<http::string_body> handleBatch(const http::request<http::string_body>& req);

    /**
     * @brief Imports NDJSON documents through the canonical entity batch path.
     * @param req NDJSON POST request. `_key` or `key` selects the primary key;
     *        absent keys receive `doc_<position>`.
     * @return HTTP 200 for a complete import, HTTP 207 for line or per-item
     *         validation failures, or the canonical batch authorization,
     *         availability, transaction or replication failure status.
     * @note Documents are stored in collection `documents` under the selected
     *       primary key and therefore receive the same tenant policy,
     *       transaction, index, encryption, OCC and replication-outbox behavior
     *       as canonical entity batches.
     */
    http::response<http::string_body> handleBulkNdjson(const http::request<http::string_body>& req);

private:
    friend class HttpServer;

    void setPolicyEngine(PolicyEngine* policy_engine) noexcept {
        policy_engine_ = policy_engine;
    }

    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<SecondaryIndexManager> secondary_index_;
    std::shared_ptr<GraphIndexManager> graph_index_;
    std::shared_ptr<TransactionManager> tx_manager_;
    std::shared_ptr<FieldEncryption> field_encryption_;
    std::shared_ptr<KeyProvider> key_provider_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    
    // Configuration
    EntityApiConfig config_;
    
    // Optional features
    index::SpatialIndexManager* spatial_index_;  // Not owned
    std::shared_ptr<Changefeed> changefeed_;
    std::shared_ptr<sharding::WALManager> wal_manager_;
    std::shared_ptr<sharding::ReplicationCoordinator> replication_coordinator_;
    std::shared_ptr<sharding::MultiPrimaryCoordinator> multi_primary_coordinator_;
    
    // RAID redundancy (optional)
    std::shared_ptr<sharding::CollectionRedundancyManager> redundancy_manager_;
    std::shared_ptr<sharding::ConsistentHashRing> hash_ring_;
    std::shared_ptr<sharding::ShardTopology> shard_topology_;
    /** @brief Durable primary-DB-to-logical-WAL publication authority. */
    std::shared_ptr<sharding::EntityWALOutboxRelay> entity_wal_outbox_relay_;

    // Helper methods
    /**
     * @brief Extract Path Param.
     * @param[in] target Input parameter.
     * @param[in] prefix Input parameter.
     * @return Return value.
     */
    std::string extractPathParam(const std::string& target, const std::string& prefix);
    /**
     * @brief Make Error Response.
     * @param[in] status Input parameter.
     * @param[in] message Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> makeErrorResponse(
        http::status status, const std::string& message, const http::request<http::string_body>& req);
    /**
     * @brief Make Response.
     * @param[in] status Input parameter.
     * @param[in] body Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> makeResponse(
        http::status status, const std::string& body, const http::request<http::string_body>& req);
    
    // Authorization helpers
    /**
     * @brief Extract Auth Context.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    AuthContext extractAuthContext(const http::request<http::string_body>& req) const;
    /**
     * @brief Validates the request scope and the database's configured single-tenant identity.
     * @param[in] req Input parameter.
     * @param[in] scope Input parameter.
     * @param[out] context Receives the verified identity when authentication is enabled.
     * @return An HTTP error response when authentication or tenant validation fails.
     */
    [[nodiscard]] std::optional<http::response<http::string_body>> requireTenantAccess(
        const http::request<http::string_body>& req,
        const std::string& scope,
        AuthContext& context
    );
    /**
     * @brief Requires an explicit exact collection policy for an authenticated request.
     * @param[in] req Original request used to construct an HTTP error response.
     * @param[in] context Verified identity from requireTenantAccess().
     * @param[in] action One of `read`, `write`, or `delete`.
     * @param[in] collection Logical entity collection name from the canonical key.
     * @return An HTTP 403 response if the policy engine or an exact grant is unavailable.
     */
    [[nodiscard]] std::optional<http::response<http::string_body>> requireCollectionPolicy(
        const http::request<http::string_body>& req,
        const AuthContext& context,
        const std::string& action,
        const std::string& collection
    );

    PolicyEngine* policy_engine_ = nullptr;  // Borrowed from HttpServer.
};

} // namespace server
} // namespace themis
