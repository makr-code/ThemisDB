/**
 * @file entity_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/entity_api_handler.h"
#include <array>
#include <limits>
#include <stdexcept>
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/spatial_index.h"
#include "transaction/transaction_manager.h"
#include "security/encryption.h"
#include "security/key_provider.h"
#include "security/pki_key_provider.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/group_decryption_guard.h"
#include "cdc/changefeed.h"
#include "sharding/entity_wal_outbox.h"
#include "sharding/wal_transport_detail.h"
#include "sharding/wal_manager.h"
#include "sharding/replication_coordinator.h"
#include "sharding/multi_primary_coordinator.h"
#include "sharding/write_concern.h"

#include "sharding/redundancy_strategy.h"
#include "sharding/consistent_hash.h"
#include "sharding/shard_topology.h"
#include "api/geo_index_hooks.h"
#include "utils/input_validator.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/error_registry.h"
#include "utils/hkdf_helper.h"
#include "updates/updates_diagnostic_emitter.h"
#include <chrono>
#include <sstream>
#include <algorithm>
#include <set>
#include <unordered_map>

namespace themis {
namespace server {

using json = nlohmann::json;
using Tracer = themis::Tracer;

namespace {

constexpr size_t kMaxEntityBatchKeyPartLength = 256;

bool isIndeterminateCommitOutcome(
    TransactionManager::FinalizationOutcome outcome) {
    return outcome == TransactionManager::FinalizationOutcome::Committed ||
        outcome ==
            TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown ||
        outcome ==
            TransactionManager::FinalizationOutcome::RecoveryRecordPending ||
        outcome ==
            TransactionManager::FinalizationOutcome::RecoveryRecordUnknown;
}

struct ParsedWriteConcern {
    std::string token{"ONE"};
    std::optional<sharding::WriteConcern> level{sharding::WriteConcern::ONE};
};

ParsedWriteConcern parseRequestWriteConcern(std::string_view target) {
    ParsedWriteConcern result;
    const auto query_position = target.find('?');
    if (query_position == std::string_view::npos) {
        return result;
    }

    bool found = false;
    auto query = target.substr(query_position + 1);
    while (!query.empty()) {
        const auto separator = query.find('&');
        const auto parameter = query.substr(
            0, separator == std::string_view::npos
                   ? std::string_view::npos
                   : separator);
        const auto equals = parameter.find('=');
        const auto name = parameter.substr(
            0, equals == std::string_view::npos
                   ? std::string_view::npos
                   : equals);
        if (name == "write_concern") {
            if (found) {
                result.token = "<multiple write_concern parameters>";
                result.level.reset();
                return result;
            }
            found = true;
            if (equals == std::string_view::npos) {
                result.token.clear();
                result.level.reset();
                return result;
            }
            result.token =
                std::string(parameter.substr(equals + 1));
            result.level = sharding::tryParseWriteConcern(result.token);
        }
        if (separator == std::string_view::npos) {
            break;
        }
        query.remove_prefix(separator + 1);
    }
    return result;
}

bool preflightEntityWriteConcern(
    bool feature_replication,
    sharding::WriteConcern concern,
    const std::shared_ptr<sharding::WALManager>& wal_manager,
    const std::shared_ptr<sharding::ReplicationCoordinator>&
        replication_coordinator,
    const std::shared_ptr<sharding::EntityWALOutboxRelay>&
        entity_wal_outbox_relay,
    std::string& error) {
    error.clear();
    if (!feature_replication) {
        if (concern == sharding::WriteConcern::ONE) {
            return true;
        }
        error = "entity replication is disabled";
        return false;
    }
    if (!wal_manager || !wal_manager->hasCompleteRecoveryReplay()) {
        error = "WAL manager recovery state is unavailable";
        return false;
    }
    if (!entity_wal_outbox_relay) {
        error = "entity WAL outbox relay is unavailable";
        return false;
    }
    if (concern == sharding::WriteConcern::ONE) {
        return true;
    }
    if (!replication_coordinator) {
        error = "replication coordinator is unavailable";
        return false;
    }
    return replication_coordinator->preflightWriteConcern(concern, error);
}

/**
 * @brief Is Valid Entity Batch Key Part.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), validateStringLength(), validatePathSegment(), validateHeaderValue().
 */
bool isValidEntityBatchKeyPart(const std::string& value) {
    themis::utils::InputValidator validator;
    return !value.empty() &&
           validator.validateStringLength(value, kMaxEntityBatchKeyPartLength) &&
           validator.validatePathSegment(value) &&
           validator.validateHeaderValue(value);
}

bool rollbackEntityMutation(
    TransactionManager& transaction_manager,
    TransactionManager::TransactionId transaction_id,
    const TransactionManager::Status& status)
{
    switch (status.finalization_outcome) {
        case TransactionManager::FinalizationOutcome::NotAttempted:
            {
                const auto outcome =
                    transaction_manager.rollbackTransactionOutcome(transaction_id);
                return outcome == TransactionManager::RollbackOutcome::RolledBack ||
                       outcome == TransactionManager::RollbackOutcome::
                                      RolledBackCompensationPending;
            }
        case TransactionManager::FinalizationOutcome::RolledBack:
        case TransactionManager::FinalizationOutcome::RolledBackCompensationPending:
        case TransactionManager::FinalizationOutcome::CommitFailedRolledBack:
            return true;
        default:
            return false;
    }
}

http::status entityStorageReadStatus(errors::ErrorCode code) noexcept {
    switch (code) {
        case errors::ErrorCode::ERR_STORAGE_TIMEOUT:
            return http::status::gateway_timeout;
        case errors::ErrorCode::ERR_STORAGE_NOT_OPEN:
        case errors::ErrorCode::ERR_STORAGE_CLOSING:
        case errors::ErrorCode::ERR_STORAGE_CANCELLED:
        case errors::ErrorCode::ERR_STORAGE_IO_ERROR:
        case errors::ErrorCode::ERR_STORAGE_BACKEND_ERROR:
        case errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED:
            return http::status::service_unavailable;
        default:
            return http::status::internal_server_error;
    }
}

std::optional<std::string> encryptEntityFields(
    RocksDBWrapper& storage,
    const std::shared_ptr<FieldEncryption>& field_encryption,
    const std::shared_ptr<KeyProvider>& key_provider,
    const EntityApiHandler::AuthContext& auth_context,
    std::string_view table,
    BaseEntity& entity)
{
    try {
        const auto schema_result = storage.get("config:encryption_schema");
        if (!schema_result) {
            return "Failed to read the field-encryption schema";
        }
        const auto& schema_bytes = schema_result.value();
        if (!schema_bytes) {
            return std::nullopt;
        }

        const auto schema = json::parse(
            std::string(schema_bytes->begin(), schema_bytes->end()));
        if (!schema.is_object() || !schema.contains("collections") ||
            !schema["collections"].is_object()) {
            return "Stored field-encryption schema is invalid";
        }

        const auto& collections = schema["collections"];
        const auto collection_it = collections.find(std::string(table));
        if (collection_it == collections.end() ||
            !collection_it->is_object() ||
            !collection_it->contains("encryption")) {
            return std::nullopt;
        }

        const auto& encryption = (*collection_it)["encryption"];
        if (!encryption.is_object()) {
            return "Stored field-encryption configuration is invalid";
        }
        if (!encryption.contains("enabled")) {
            return std::nullopt;
        }
        if (!encryption["enabled"].is_boolean()) {
            return "Stored field-encryption enabled flag is invalid";
        }
        if (!encryption["enabled"].get<bool>()) {
            return std::nullopt;
        }
        if (!field_encryption || !key_provider) {
            return "Field encryption is enabled but its provider is unavailable";
        }
        if (!encryption.contains("fields") || !encryption["fields"].is_array()) {
            return "Stored field-encryption field list is invalid";
        }

        const auto context_type = encryption.value("context_type", "user");
        if (context_type != "user" && context_type != "group") {
            return "Stored field-encryption context type is invalid";
        }

        const auto pki =
            std::dynamic_pointer_cast<themis::security::PKIKeyProvider>(key_provider);
        if (context_type == "group" && (!pki || auth_context.groups.empty())) {
            return "Group field encryption requires a verified group context";
        }

        for (const auto& configured_field : encryption["fields"]) {
            if (!configured_field.is_string()) {
                return "Stored field-encryption field name is invalid";
            }
            const auto field = configured_field.get<std::string>();
            if (field.empty()) {
                return "Stored field-encryption field name is empty";
            }

            const auto value = entity.getField(field);
            if (!value || std::holds_alternative<std::monostate>(*value)) {
                continue;
            }

            std::vector<uint8_t> plaintext;
            if (std::holds_alternative<std::string>(*value)) {
                const auto& text = std::get<std::string>(*value);
                plaintext.assign(text.begin(), text.end());
            } else if (std::holds_alternative<int64_t>(*value)) {
                const auto text = std::to_string(std::get<int64_t>(*value));
                plaintext.assign(text.begin(), text.end());
            } else if (std::holds_alternative<double>(*value)) {
                const auto text = std::to_string(std::get<double>(*value));
                plaintext.assign(text.begin(), text.end());
            } else if (std::holds_alternative<bool>(*value)) {
                const std::string text =
                    std::get<bool>(*value) ? "true" : "false";
                plaintext.assign(text.begin(), text.end());
            } else if (std::holds_alternative<std::vector<float>>(*value)) {
                const auto& vector = std::get<std::vector<float>>(*value);
                const auto text = json(vector).dump();
                plaintext.assign(text.begin(), text.end());
            } else if (std::holds_alternative<std::vector<uint8_t>>(*value)) {
                plaintext = std::get<std::vector<uint8_t>>(*value);
            } else {
                return "Field encryption encountered an unsupported value type";
            }

            std::vector<uint8_t> raw_key;
            std::string key_id;
            if (context_type == "group") {
                const auto& group = auth_context.groups.front();
                const auto group_dek = pki->getGroupDEK(group);
                if (group_dek.empty()) {
                    return "Group field-encryption key is unavailable";
                }
                raw_key = utils::HKDFHelper::derive(
                    group_dek, {}, "field:" + field, 32);
                key_id = "group_field:" + field;
                entity.setField(field + "_group", group);
            } else {
                const auto user_context =
                    auth_context.user_id.empty() ? "anonymous" : auth_context.user_id;
                const auto dek = key_provider->getKey("dek");
                if (dek.empty()) {
                    return "Field-encryption key is unavailable";
                }
                const std::vector<uint8_t> salt(
                    user_context.begin(), user_context.end());
                raw_key = utils::HKDFHelper::derive(
                    dek, salt, "field:" + field, 32);
                key_id = "user_field:" + field;
            }

            const std::string plaintext_text(plaintext.begin(), plaintext.end());
            const auto encrypted =
                field_encryption->encryptWithKey(plaintext_text, key_id, 1, raw_key);
            entity.setField(field + "_encrypted", encrypted.toJson().dump());
            entity.setField(field + "_enc", true);
            entity.setField(field, std::monostate{});
        }

        return std::nullopt;
    } catch (const std::exception& e) {
        THEMIS_WARN("Field encryption failed for table {}: {}", table, e.what());
        return "Field encryption failed";
    }
}

} // namespace

EntityApiHandler::EntityApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<GraphIndexManager> graph_index,
    std::shared_ptr<TransactionManager> tx_manager,
    std::shared_ptr<FieldEncryption> field_encryption,
    std::shared_ptr<KeyProvider> key_provider,
    std::shared_ptr<AuthMiddleware> auth,
    const EntityApiConfig& config,
    index::SpatialIndexManager* spatial_index,
    std::shared_ptr<Changefeed> changefeed,
    std::shared_ptr<sharding::WALManager> wal_manager,
    std::shared_ptr<sharding::ReplicationCoordinator> replication_coordinator,
    std::shared_ptr<sharding::MultiPrimaryCoordinator> multi_primary_coordinator,
    std::shared_ptr<sharding::CollectionRedundancyManager> redundancy_manager,
    std::shared_ptr<sharding::ConsistentHashRing> hash_ring,
    std::shared_ptr<sharding::ShardTopology> shard_topology,
    std::shared_ptr<sharding::EntityWALOutboxRelay> entity_wal_outbox_relay
)
    : storage_(std::move(storage))
    , secondary_index_(std::move(secondary_index))
    , graph_index_(std::move(graph_index))
    , tx_manager_(std::move(tx_manager))
    , field_encryption_(std::move(field_encryption))
    , key_provider_(std::move(key_provider))
    , auth_(std::move(auth))
    , config_(config)
    , spatial_index_(spatial_index)
    , changefeed_(std::move(changefeed))
    , wal_manager_(std::move(wal_manager))
    , replication_coordinator_(std::move(replication_coordinator))
    , multi_primary_coordinator_(std::move(multi_primary_coordinator))
    , redundancy_manager_(std::move(redundancy_manager))
    , hash_ring_(std::move(hash_ring))
    , shard_topology_(std::move(shard_topology))
    , entity_wal_outbox_relay_(std::move(entity_wal_outbox_relay))
{
    if (!entity_wal_outbox_relay_ && storage_ && wal_manager_) {
        entity_wal_outbox_relay_ =
            std::make_shared<sharding::EntityWALOutboxRelay>(
                storage_, wal_manager_);
    }
}

EntityApiHandler::AuthContext EntityApiHandler::extractAuthContext(
    const http::request<http::string_body>& req
) const {
    AuthContext ctx;
    
    // If auth is disabled, return empty context
    if (!auth_ || !auth_->isEnabled()) {
        return ctx;
    }
    
    // Extract Authorization header
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return ctx; // No token -> empty context
    }
    
    // Extract Bearer token
    auto token = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    if (!token) {
        return ctx; // Invalid token format -> empty context
    }
    
    // Validate token and extract user_id + groups
    auto ar = auth_->validateToken(*token);
    if (ar.authorized) {
        ctx.user_id = ar.user_id;
        ctx.tenant_id = ar.tenant_id;
        ctx.groups = ar.groups;
    }
    
    return ctx;
}

/**
 * @brief Require Tenant Access.
 * @param[in] req Input parameter.
 * @param[in] scope Input parameter.
 * @param[out] context Receives the verified identity.
 * @return An HTTP error response when authentication or tenant validation fails.
 */
std::optional<http::response<http::string_body>> EntityApiHandler::requireTenantAccess(
    const http::request<http::string_body>& req,
    const std::string& scope,
    AuthContext& context
) {
    context = {};
    if (!auth_ || !auth_->isEnabled()) {
        if (config_.trusted_single_tenant_mode) {
            return std::nullopt;
        }
        return makeErrorResponse(
            http::status::forbidden,
            "Entity CRUD requires authentication or explicit trusted single-tenant mode",
            req);
    }
    
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return makeErrorResponse(http::status::unauthorized, "Missing Authorization header", req);
    }
    
    auto token_opt = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    if (!token_opt) {
        return makeErrorResponse(http::status::unauthorized, "Invalid Authorization header format", req);
    }
    
    auto authz = auth_->authorize(*token_opt, scope);
    if (!authz.authorized) {
        THEMIS_WARN("[AUDIT] entity authorization result=DENY user={}", authz.user_id);
        return makeErrorResponse(http::status::forbidden, "Required entity data scope is missing", req);
    }

    if (config_.tenant_id.empty() || authz.tenant_id.empty() ||
        authz.tenant_id != config_.tenant_id) {
        THEMIS_WARN("[AUDIT] entity tenant authorization result=DENY user={}", authz.user_id);
        return makeErrorResponse(
            http::status::forbidden,
            "Verified tenant does not match the database tenant",
            req);
    }

    context.user_id = authz.user_id;
    context.tenant_id = authz.tenant_id;
    context.groups = authz.groups;
    return std::nullopt;
}

std::optional<http::response<http::string_body>>
EntityApiHandler::requireCollectionPolicy(
    const http::request<http::string_body>& req,
    const AuthContext& context,
    const std::string& action,
    const std::string& collection
) {
    if (!auth_ || !auth_->isEnabled()) {
        return config_.trusted_single_tenant_mode
            ? std::nullopt
            : std::optional<http::response<http::string_body>>(
                  makeErrorResponse(http::status::forbidden,
                                    "Trusted single-tenant mode is not enabled", req));
    }

    if (!policy_engine_) {
        return makeErrorResponse(
            http::status::forbidden,
            "An explicit collection policy is required",
            req);
    }

    const auto decision = policy_engine_->authorizeWithEmptyPolicyDefault(
        context.user_id,
        action,
        "collection:" + collection,
        std::nullopt,
        std::nullopt,
        false,
        true);
    if (!decision.allowed) {
        THEMIS_WARN("[AUDIT] entity collection policy result=DENY user={} action={}",
                    context.user_id, action);
        return makeErrorResponse(
            http::status::forbidden,
            "Collection policy denied the operation",
            req);
    }

    return std::nullopt;
}

/**
 * @brief Handle Get.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: std::string(), empty(), std::chrono::system_clock::now(), time_since_epoch(), count(), std::to_string(), fetch_add(), isEnabled().
 */
http::response<http::string_body> EntityApiHandler::handleGet(
    const http::request<http::string_body>& req
) {
    // OP-CORRELATION-ID-001: Extract correlation ID from request headers
    std::string correlation_id = std::string(req["X-Correlation-ID"]);
    if (correlation_id.empty()) {
        // Generate new correlation ID if not provided (unique per request)
        static std::atomic<uint64_t> get_counter{0};
        auto ts = std::chrono::system_clock::now().time_since_epoch().count();
        correlation_id = "get-" + std::to_string(ts) + "-" + 
                         std::to_string(get_counter.fetch_add(1, std::memory_order_relaxed));
    }
    
    AuthContext request_auth;
    if (auto resp = requireTenantAccess(req, "data:read", request_auth)) {
        THEMIS_WARN("Entity GET denied (correlation_id={})", correlation_id);
        return *resp;
    }
    
    // OP-TIMEOUT-001: Set deadline for entity retrieval (5 second max)
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    
    auto span = Tracer::startSpan("GET /entities/:key");
    span.setAttribute("correlation_id", correlation_id);
    
    try {
        // OP-TIMEOUT-002: Check deadline before main operation
        if (std::chrono::steady_clock::now() > deadline) {
            THEMIS_WARN("Entity GET timeout (correlation_id={}): deadline exceeded", correlation_id);
            span.setStatus(false, "Timeout");
            return makeErrorResponse(http::status::gateway_timeout, "Entity retrieval timeout", req);
        }
        
        // Extract entity key from path: /entities/{key}
        auto key = extractPathParam(std::string(req.target()), "/entities/");
        if (key.empty()) {
            span.setStatus(false, "Missing entity key");
            return makeErrorResponse(http::status::bad_request, "Missing entity key", req);
        }

        span.setAttribute("entity.key", key);

        // Retrieve entity blob (persisted JSON string)
        // Keys are stored as relational keys (rel:table:pk), not raw table:pk.
        auto pos = key.find(':');
        if (pos == std::string::npos || pos == 0 || pos == key.size() -1) {
            span.setStatus(false, "Invalid key format");
            return makeErrorResponse(http::status::bad_request, "Key must be in format 'table:pk'", req);
        }
        std::string table = key.substr(0, pos);
        std::string pk = key.substr(pos + 1);

        if (auto resp = requireCollectionPolicy(req, request_auth, "read", table)) {
            return *resp;
        }

        if (!storage_) {
            span.setStatus(false, "Entity storage is unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "Entity storage is unavailable", req);
        }

        // OP-LATENCY-001: Measure storage read latency
        auto read_start = std::chrono::steady_clock::now();
        auto blob_read = storage_->get(KeySchema::makeRelationalKey(table, pk));
        auto read_latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - read_start);
        
        if (!blob_read) {
            span.setStatus(false, "Entity read failed");
            const auto& error = blob_read.error();
            THEMIS_ERROR("Entity GET storage read failed (code={}, key={}): {}",
                         static_cast<int>(error.code()), key, error.message());
            return makeErrorResponse(
                entityStorageReadStatus(error.code()),
                "Entity storage read failed", req);
        }
        if (!blob_read.value().has_value()) {
            span.setStatus(false, "Entity not found");
            // OP-AUDIT-002: Log not-found with latency
            THEMIS_INFO("Entity GET not found (correlation_id={}, latency_ms={}, key={})", 
                       correlation_id, read_latency.count(), key);
            return makeErrorResponse(http::status::not_found, "Entity not found", req);
        }
        const auto& blob_vec = blob_read.value().value();
        std::string blob_str(blob_vec.begin(), blob_vec.end());
        span.setAttribute("entity.size_bytes", static_cast<int64_t>(blob_str.size()));

        // Optional decryption via query parameter ?decrypt=true
        bool decrypt = false;
        {
            std::string target = std::string(req.target());
            auto qpos = target.find('?');
            if (qpos != std::string::npos) {
                auto qs = target.substr(qpos + 1);
                std::istringstream iss(qs);
                std::string kv = {};
                while (std::getline(iss, kv, '&')) {
                    auto eq = kv.find('=');
                    std::string k = (eq == std::string::npos) ? kv : kv.substr(0, eq);
                    std::string v = (eq == std::string::npos) ? std::string() : kv.substr(eq + 1);
                    if (k == "decrypt") {
                        std::transform(v.begin(), v.end(), v.begin(), ::tolower);
                        decrypt = (v == "true" || v == "1" || v == "yes");
                    }
                }
            }
        }

        if (!decrypt) {
            span.setStatus(true);
            // OP-LATENCY-002: Include latency metrics in response headers
            json response = {{"key", key}, {"blob", blob_str}};
            THEMIS_DEBUG("Entity GET success (correlation_id={}, latency_ms={}, key={})", 
                        correlation_id, read_latency.count(), key);
            return makeResponse(http::status::ok, response.dump(), req);
        }

        // Decryption only when schema is configured and fields are marked
        json entity_json;
        try { entity_json = json::parse(blob_str); } catch (...) {
            THEMIS_ERROR("GET entity: stored blob is not valid JSON for key: {} (correlation_id={})", 
                        key, correlation_id);
            span.setStatus(false, "Stored blob is not valid JSON");
            return makeErrorResponse(http::status::internal_server_error, "Stored entity JSON parse failed", req);
        }

        // Table already parsed above from table:pk key format

        try {
            auto schema_bytes = storage_->get("config:encryption_schema");
            if (!schema_bytes) {
                const auto& error = schema_bytes.error();
                THEMIS_ERROR(
                    "Entity decryption schema read failed (code={}): {}",
                    static_cast<int>(error.code()), error.message());
                return makeErrorResponse(
                    entityStorageReadStatus(error.code()),
                    "Entity storage read failed", req);
            }
            if (schema_bytes.value()) {
                std::string schema_json(
                    schema_bytes.value()->begin(),
                    schema_bytes.value()->end());
                auto schema = nlohmann::json::parse(schema_json);
                if (schema.contains("collections") && schema["collections"].contains(table)) {
                    auto coll = schema["collections"][table];
                    if (coll.contains("encryption") && coll["encryption"].value("enabled", false)) {
                        std::string context_type = coll["encryption"].value("context_type", "user");
                        std::vector<std::string> fields = {};

                        if (coll["encryption"].contains("fields")) {
                            fields.reserve(coll["encryption"]["fields"].size());  // OPTIMIZATION: Pre-allocate to avoid reallocations
                            for (auto& f : coll["encryption"]["fields"]) {
                              if (f.is_string()) fields.push_back(f.get<std::string>());
                            }
                        }
                        // Extract user_id and groups from JWT for decryption context
                        const auto& auth_ctx = request_auth;
                        std::string user_ctx = auth_ctx.user_id.empty() ? "anonymous" : auth_ctx.user_id;
                        auto pki = std::dynamic_pointer_cast<themis::security::PKIKeyProvider>(key_provider_);
                        std::unordered_map<std::string, std::string> field_groups;
                        if (context_type == "group") {
                            if (!pki) {
                                return makeErrorResponse(
                                    http::status::service_unavailable,
                                    "Group field decryption is unavailable",
                                    req);
                            }
                            for (const auto& f : fields) {
                                if (!entity_json.contains(f + "_enc") ||
                                    !entity_json[f + "_enc"].is_boolean() ||
                                    !entity_json[f + "_enc"].get<bool>()) {
                                    continue;
                                }
                                const auto preflight =
                                    detail::preflightGroupDecryption(
                                        coll["encryption"], f, entity_json,
                                        auth_ctx.groups);
                                if (preflight.failure ==
                                    detail::GroupDecryptionPreflightFailure::NotFound) {
                                    return makeErrorResponse(
                                        http::status::not_found,
                                        "Group field context is unavailable",
                                        req);
                                }
                                if (preflight.failure ==
                                    detail::GroupDecryptionPreflightFailure::Forbidden) {
                                    return makeErrorResponse(
                                        http::status::forbidden,
                                        "Verified group access is required",
                                        req);
                                }
                                field_groups.emplace(f, preflight.group);
                            }
                        }

                        std::unordered_map<std::string, std::vector<uint8_t>> group_deks;
                        for (const auto& [field, group] : field_groups) {
                            (void)field;
                            if (group_deks.contains(group)) {
                                continue;
                            }
                            try {
                                auto existing_gdek = pki->getExistingGroupDEK(group);
                                if (!existing_gdek) {
                                    return makeErrorResponse(
                                        http::status::not_found,
                                        "Group field-encryption key was not found",
                                        req);
                                }
                                group_deks.emplace(group, std::move(*existing_gdek));
                            } catch (const std::exception& e) {
                                THEMIS_WARN("Group DEK lookup failed: {}", e.what());
                                return makeErrorResponse(
                                    http::status::service_unavailable,
                                    "Group field-encryption key is unavailable",
                                    req);
                            }
                        }

                        for (const auto& f : fields) {
                            if (!entity_json.contains(f + "_enc") || !entity_json.contains(f + "_encrypted")) {
                              continue;
                            }
                            bool encFlag = false;
                            try { encFlag = entity_json[f + "_enc"].get<bool>(); } catch (...) {
                                THEMIS_WARN("Enc flag cast failed for field {}: defaulting to false", f);
                                encFlag = false;
                            }
                            if (!encFlag) {
                              continue;
                            }
                            try {
                                auto enc_meta_str = entity_json[f + "_encrypted"].get<std::string>();
                                auto enc_meta = nlohmann::json::parse(enc_meta_str);
                                auto blob = themis::EncryptedBlob::fromJson(enc_meta);
                                std::vector<uint8_t> raw_key = {};

                                if (context_type == "group") {
                                    const auto group_it = field_groups.find(f);
                                    const auto dek_it = group_it == field_groups.end()
                                        ? group_deks.end()
                                        : group_deks.find(group_it->second);
                                    if (dek_it == group_deks.end()) {
                                        throw std::runtime_error(
                                            "Group field context was not preflighted");
                                    }
                                    std::vector<uint8_t> salt;
                                    const std::string info = "field:" + f;
                                    raw_key = themis::utils::HKDFHelper::derive(
                                        dek_it->second, salt, info, 32);
                                } else {
                                    // User/Anonymous context
                                    auto dek = key_provider_->getKey("dek");
                                    std::vector<uint8_t> salt(user_ctx.begin(), user_ctx.end());
                                    std::string info = "field:" + f;
                                    raw_key = themis::utils::HKDFHelper::derive(dek, salt, info, 32);
                                }
                                auto plain_bytes = field_encryption_->decryptWithKey(blob, raw_key);
                                
                                // Deserialization based on data format
                                // Try JSON deserialization for structured types
                                std::string plain_str(plain_bytes.begin(), plain_bytes.end());
                                
                                // Heuristic: If it looks like JSON, parse it
                                if (!plain_str.empty() && (plain_str[0] == '[' || plain_str[0] == '{')) {
                                    try {
                                        auto parsed = nlohmann::json::parse(plain_str);
                                        entity_json[f] = parsed; // Take JSON structure
                                    } catch (...) {
                                        THEMIS_DEBUG("Decrypted value for field {} is not valid JSON, treating as string", f);
                                        entity_json[f] = plain_str;
                                    }
                                } else {
                                    // Return primitive types as string
                                    entity_json[f] = plain_str;
                                }
                            } catch (const std::exception& e) {
                                THEMIS_WARN("Field {} decryption failed: {}", f, e.what());
                            }
                        }
                    }
                }
            }
        } catch (const std::exception& e) {
            THEMIS_WARN("Decrypt schema processing error: {}", e.what());
        }

        span.setStatus(true);
        json response = {{"key", key}, {"decrypted", true}, {"entity", entity_json}};
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const std::exception& e) {
        THEMIS_ERROR("GET entity error: {}", e.what());
        span.setStatus(false, "Entity retrieval failed");
        return makeErrorResponse(
            http::status::internal_server_error,
            "Entity retrieval failed", req);
    }
}

/**
 * @brief Handle Post.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: requireTenantAccess(), requireCollectionPolicy(), Tracer::startSpan(), json::parse().
 */
http::response<http::string_body> EntityApiHandler::handlePost(
    const http::request<http::string_body>& req
) {
    try {
        const auto body_json = json::parse(req.body());
        if (!body_json.contains("key") || !body_json["key"].is_string() ||
            body_json["key"].get<std::string>().empty()) {
            return makeErrorResponse(
                http::status::bad_request,
                "POST /entities requires a non-empty string 'key'",
                req);
        }

        const std::string key = body_json["key"].get<std::string>();
        auto put_request = req;
        put_request.method(http::verb::put);
        std::string target = "/entities/" + key;
        const std::string original_target(req.target());
        const auto query_position = original_target.find('?');
        if (query_position != std::string::npos) {
            target.append(original_target, query_position, std::string::npos);
        }
        put_request.target(target);
        return handlePut(put_request);
    } catch (const json::exception& e) {
        return makeErrorResponse(
            http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()),
            req);
    }
}

/**
 * @brief Handle Put.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: requireTenantAccess(), requireCollectionPolicy(), Tracer::startSpan(), json::parse().
 */
http::response<http::string_body> EntityApiHandler::handlePut(
    const http::request<http::string_body>& req
) {
    AuthContext request_auth;
    if (auto resp = requireTenantAccess(req, "data:write", request_auth)) {
        return *resp;
    }
    auto span = Tracer::startSpan("PUT /entities/:key");
    bool primary_committed = false;
    const auto makeIndeterminateResponse = [&, this](
        http::status status,
        const std::string& concern,
        const std::string& detail) {
        json response = {
            {"success", false},
            {"error", true},
            {"status_code", static_cast<int>(status)},
            {"write_concern", concern},
            {"primary_committed", true},
            {"outcome", "locally_committed_indeterminate"},
            {"retry_safe", false},
            {"message", "Entity primary write is committed, but the requested "
                        "durability acknowledgement was not satisfied: " + detail}
        };
        return makeResponse(status, response.dump(), req);
    };
    
    try {
        const auto concern = parseRequestWriteConcern(req.target());
        if (!concern.level) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid write_concern: " + concern.token, req);
        }
        // Parse request body
        auto body_json = json::parse(req.body());
        
        const std::string path_key =
            extractPathParam(std::string(req.target()), "/entities/");
        if (path_key.empty()) {
            span.setStatus(false, "Missing entity key");
            return makeErrorResponse(http::status::bad_request, "Missing entity key", req);
        }

        std::string key = path_key;
        if (body_json.contains("key")) {
            if (!body_json["key"].is_string() ||
                body_json["key"].get<std::string>() != path_key) {
                span.setStatus(false, "Body key does not match path key");
                return makeErrorResponse(
                    http::status::bad_request,
                    "Body key must match the entity key in the URL", req);
            }
        }

        span.setAttribute("entity.key", key);

        if (!body_json.contains("blob")) {
            span.setStatus(false, "Missing blob field");
            return makeErrorResponse(http::status::bad_request, "Missing 'blob' field", req);
        }

        // Split key into table:pk
        auto pos = key.find(':');
        if (pos == std::string::npos || pos == 0 || pos == key.size() -1) {
            span.setStatus(false, "Invalid key format");
            return makeErrorResponse(http::status::bad_request, "Key must be in format 'table:pk'", req);
        }
        std::string table = key.substr(0, pos);
        std::string pk = key.substr(pos+1);

        std::string preflight_error;
        if (!preflightEntityWriteConcern(
                config_.feature_replication,
                *concern.level,
                wal_manager_,
                replication_coordinator_,
                entity_wal_outbox_relay_,
                preflight_error)) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Write concern " + concern.token +
                    " is unavailable before the entity mutation: " +
                    preflight_error,
                req);
        }
        if (config_.feature_replication && spatial_index_ &&
            spatial_index_->hasSpatialIndex(table)) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Geo side effects are unsupported for canonical entity WAL "
                "replication; refuse the mutation before commit",
                req);
        }

        if (auto resp = requireCollectionPolicy(req, request_auth, "write", table)) {
            return *resp;
        }

        if (config_.feature_raid &&
            (!redundancy_manager_ || !hash_ring_ || !shard_topology_)) {
            span.setStatus(false, "RAID dependencies unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "Requested RAID durability cannot be met because its dependencies "
                "are unavailable",
                req);
        }

        span.setAttribute("entity.table", table);
        span.setAttribute("entity.pk", pk);

        // Build BaseEntity from blob (assume JSON payload string)
        std::string blob_str = body_json["blob"].get<std::string>();
        span.setAttribute("entity.size_bytes", static_cast<int64_t>(blob_str.size()));
        
        BaseEntity entity = BaseEntity::fromJson(pk, blob_str);

        if (!storage_) {
            span.setStatus(false, "Entity storage is unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "Entity storage is unavailable",
                req);
        }
        if (const auto encryption_error = encryptEntityFields(
                *storage_, field_encryption_, key_provider_, request_auth,
                table, entity)) {
            span.setStatus(false, *encryption_error);
            return makeErrorResponse(
                http::status::internal_server_error,
                *encryption_error,
                req);
        }
        const auto stored_entity_json = entity.toJson();
        sharding::WALCapacityReservation wal_capacity_reservation;
        if (config_.feature_replication && wal_manager_) {
            themis::sharding::WALEntry candidate;
            candidate.lsn = sharding::LSN(
                std::numeric_limits<uint64_t>::max() - 1,
                std::numeric_limits<uint64_t>::max() - 1);
            candidate.type = themis::sharding::WALEntryType::INSERT;
            candidate.transaction_id =
                "entity-wal-outbox/v1/" +
                std::string(20, '9');
            candidate.data = {
                {"representation", "entity-v1"},
                {"collection", table},
                {"primary_key", pk},
                {"entity_version",
                 std::numeric_limits<uint64_t>::max()},
                {"entity", nlohmann::json::parse(stored_entity_json)},
                {"batch_id",
                 std::to_string(std::numeric_limits<uint64_t>::max())},
                {"batch_index", 0u},
                {"batch_size", 1u},
            };
            size_t candidate_bytes = 0;
            std::string capacity_error;
            if (!themis::sharding::detail::transportEntrySize(
                    candidate, candidate_bytes, capacity_error) ||
                !wal_manager_->reserveAppendCapacity(
                    1,
                    candidate.serialize().size(),
                    wal_capacity_reservation,
                    capacity_error) ||
                (replication_coordinator_ &&
                 !replication_coordinator_->preflightLogicalBatch(
                     1, candidate_bytes, capacity_error))) {
                return makeErrorResponse(
                    http::status::payload_too_large,
                    "Entity mutation cannot be carried as one logical WAL "
                    "transaction: " +
                        capacity_error,
                    req);
            }
        }

        // Capture before snapshot for CDC enrichment (read prior to the write)
        std::optional<std::string> cdc_before_snapshot = {};

        if (changefeed_ && config_.feature_cdc) {
            auto old_bytes = storage_->get(KeySchema::makeRelationalKey(table, pk));
            if (!old_bytes) {
                return makeErrorResponse(
                    http::status::service_unavailable,
                    old_bytes.error().message(), req);
            }
            if (old_bytes.value().has_value()) {
                cdc_before_snapshot = std::string(
                    old_bytes.value()->begin(), old_bytes.value()->end());
            }
        }

        if (!tx_manager_) {
            span.setStatus(false, "Transactional entity writer is unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "Transactional entity writer is unavailable",
                req);
        }

        const auto transaction_id = tx_manager_->beginTransaction();
        const auto transaction = tx_manager_->getTransaction(transaction_id);
        if (!transaction) {
            const auto rollback =
                tx_manager_->rollbackTransactionOutcome(transaction_id);
            span.setStatus(false, "Failed to create entity write transaction");
            return makeErrorResponse(
                rollback == TransactionManager::RollbackOutcome::RolledBack
                    ? http::status::internal_server_error
                    : http::status::service_unavailable,
                "Failed to create entity write transaction",
                req);
        }

        std::optional<std::string> geo_before_snapshot;
        if (spatial_index_ && config_.feature_geo) {
            auto preimage = transaction->readEntityJson(table, pk);
            if (!preimage) {
                return makeErrorResponse(
                    http::status::service_unavailable,
                    preimage.error().message(), req);
            }
            geo_before_snapshot = std::move(preimage.value());
        }

        auto st = transaction->putEntity(table, entity);
        if (!st.ok) {
            const bool rollback_confirmed =
                rollbackEntityMutation(*tx_manager_, transaction_id, st);
            if (!rollback_confirmed) {
                span.setStatus(false, "Entity write rollback was not confirmed");
                return makeErrorResponse(
                    http::status::service_unavailable,
                    "Entity write failed and transaction cleanup is not confirmed: " +
                        st.message,
                    req);
            }
            // Check for unique constraint violation
            if (st.message.find("Unique constraint violation") != std::string::npos) {
                span.setStatus(false, "Unique constraint violation");
                return makeErrorResponse(http::status::conflict,
                    st.message, req);
            }
            span.setStatus(false, st.message);
            return makeErrorResponse(http::status::internal_server_error,
                "Index/Storage update failed: " + st.message, req);
        }

        std::optional<uint64_t> wal_outbox_operation_id;
        if (config_.feature_replication) {
            const auto wal_payload = nlohmann::json{
                {"representation", "entity-v1"},
                {"collection", table},
                {"primary_key", pk},
                {"entity", nlohmann::json::parse(stored_entity_json)},
                {"batch_id", std::to_string(transaction->getId())},
                {"batch_index", 0u},
                {"batch_size", 1u},
            };
            uint64_t staged_operation_id = 0;
            const auto outbox_status =
                transaction->stageEntityWALOutbox(
                    "INSERT", wal_payload.dump(), staged_operation_id);
            if (!outbox_status.ok) {
                const bool rollback_confirmed =
                    rollbackEntityMutation(
                        *tx_manager_, transaction_id, outbox_status);
                span.setStatus(false, outbox_status.message);
                return makeErrorResponse(
                    rollback_confirmed
                        ? http::status::internal_server_error
                        : http::status::service_unavailable,
                    rollback_confirmed
                        ? "Transactional entity WAL outbox staging failed: " +
                              outbox_status.message
                        : "Entity WAL outbox staging failed and transaction "
                          "cleanup is not confirmed: " +
                              outbox_status.message,
                    req);
            }
            wal_outbox_operation_id = staged_operation_id;
            if (wal_capacity_reservation.valid()) {
                const std::array<uint64_t, 1> reserved_operation_ids{
                    staged_operation_id};
                std::string reservation_error;
                if (!wal_capacity_reservation.bindOperationIds(
                        reserved_operation_ids, reservation_error)) {
                    const auto rollback =
                        tx_manager_->rollbackTransactionOutcome(
                            transaction_id);
                    return makeErrorResponse(
                        rollback ==
                                TransactionManager::RollbackOutcome::RolledBack
                            ? http::status::service_unavailable
                            : http::status::internal_server_error,
                        "Entity WAL capacity reservation could not be bound: " +
                            reservation_error,
                        req);
                }
            }
        }
        
        const auto commit_status = tx_manager_->commitTransaction(transaction_id);
        if (!commit_status.ok) {
            span.setStatus(false, commit_status.message);
            if (isIndeterminateCommitOutcome(
                    commit_status.finalization_outcome)) {
                primary_committed = true;
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern.token,
                    commit_status.message);
            }
            const auto response_status =
                commit_status.message.find("MVCC conflict") != std::string::npos
                    ? http::status::conflict
                    : http::status::internal_server_error;
            return makeErrorResponse(
                response_status,
                "Transactional entity write failed: " + commit_status.message,
                req);
        }
        primary_committed = true;

        std::optional<sharding::LSN> published_wal_lsn;
        if (wal_outbox_operation_id) {
            if (!entity_wal_outbox_relay_) {
                const auto error =
                    "Entity WAL outbox is pending because the WAL relay is "
                    "not configured; the primary write is committed";
                span.setStatus(false, error);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern.token,
                    error);
            }
            try {
                const auto publication =
                    entity_wal_outbox_relay_->publishThrough(
                        *wal_outbox_operation_id,
                        &wal_capacity_reservation);
                if (!publication.tail_lsn) {
                    throw std::runtime_error(
                        "entity WAL outbox did not return the committed tail");
                }
                published_wal_lsn = publication.tail_lsn;
                if (multi_primary_coordinator_) {
                    for (const auto& lsn : publication.published_lsns) {
                        multi_primary_coordinator_->recordWrite(lsn);
                    }
                }
            } catch (const std::exception& error) {
                const auto message =
                    "Entity WAL outbox publication failed after the primary "
                    "write committed: " +
                    std::string(error.what());
                entity_wal_outbox_relay_->notify();
                THEMIS_WARN("{}", message);
                span.setStatus(false, message);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern.token,
                    message);
            }
        }

        // Geo MVP: Update spatial index if enabled (best-effort, non-transactional)
        if (spatial_index_ && config_.feature_geo) {
            try {
                if (geo_before_snapshot) {
                    const std::vector<uint8_t> old_blob(
                        geo_before_snapshot->begin(), geo_before_snapshot->end());
                    api::GeoIndexHooks::onEntityDelete(
                        *storage_, spatial_index_, table, pk, old_blob);
                }
                const std::vector<uint8_t> blob_bytes(
                    stored_entity_json.begin(), stored_entity_json.end());
                api::GeoIndexHooks::onEntityPut(*storage_, spatial_index_, table, pk, blob_bytes);
            } catch (const std::exception& e) {
                // Log but don't fail the request - geo index is best-effort
                THEMIS_WARN("Geo index hook failed for {}:{}: {}", table, pk, e.what());
            }
        }

        // Record CDC event if changefeed enabled
        if (changefeed_ && config_.feature_cdc) {
            try {
                Changefeed::ChangeEvent event;
                event.type = Changefeed::ChangeEventType::EVENT_PUT;
                event.key = key;
                event.value = stored_entity_json;
                event.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()
                ).count();
                event.metadata = {{"table", table}, {"pk", pk}};
                event.before_snapshot = cdc_before_snapshot;
                event.after_snapshot = stored_entity_json;
                changefeed_->recordEvent(event);
            } catch (const std::exception& e) {
                // Log but don't fail the request
                THEMIS_WARN("CDC event recording failed: {}", e.what());
            }
        }

        // RAID redundancy: Apply redundancy strategy if enabled
        // This ensures RAID modes (MIRROR, STRIPE, PARITY, etc.) are applied at runtime
        bool raid_applied = false;
        if (config_.feature_raid) {
            const auto configured_redundancy = redundancy_manager_->getConfig(table);
            const auto raid_concern =
                sharding::toString(configured_redundancy.write_concern);
            const auto fail_raid_concern = [&, this](
                const std::string& reason) {
                const auto error =
                    "Configured RAID write did not satisfy " + raid_concern +
                    ": " + reason;
                span.setAttribute("raid.success", false);
                span.setAttribute("raid.error_message", reason);
                span.setStatus(false, error);
                return makeIndeterminateResponse(
                    http::status::service_unavailable, raid_concern, error);
            };
            try {
                // Get redundancy strategy for this collection (table)
                auto strategy = redundancy_manager_->getStrategy(table);
                if (strategy) {
                    THEMIS_DEBUG("Applying RAID redundancy for {}:{} using mode {}", 
                                table, pk, static_cast<int>(strategy->getConfig().mode));
                    
                    // Replica payload uses the post-encryption BaseEntity form
                    // already committed through the primary index path.
                    const auto serialized_entity = entity.toJson();
                    const std::vector<uint8_t> data_bytes(
                        serialized_entity.begin(), serialized_entity.end());

                    // Local acknowledgements are valid only after the primary
                    // SecondaryIndexManager::put above has succeeded.
                    auto write_handler = [this, table, pk](
                        const std::string& shard_id,
                        const std::string& /*doc_id*/,
                        const std::vector<uint8_t>& /*data*/) -> bool {
                        try {
                            const auto shard = shard_topology_->getShard(shard_id);
                            if (!shard || !shard->is_healthy) {
                                THEMIS_WARN("RAID target shard {} is missing or unhealthy", shard_id);
                                return false;
                            }

                            if (!config_.local_shard_id.empty() &&
                                shard_id == config_.local_shard_id) {
                                return true;
                            }
                            THEMIS_WARN(
                                "RAID direct write to remote shard {} for {}:{} "
                                "is unavailable; source-aware WAL replication "
                                "must use ApplyWalBatch",
                                shard_id, table, pk);
                            return false;
                        } catch (const std::exception& e) {
                            THEMIS_WARN(
                                "RAID write to shard {} for {}:{} failed: {}",
                                shard_id, table, pk, e.what());
                            return false;
                        }
                    };
                    
                    // Apply redundancy strategy
                    auto write_result = strategy->write(
                        key,           // document_id
                        data_bytes,    // data
                        table,         // collection
                        *hash_ring_,   // ring
                        *shard_topology_, // topology
                        write_handler  // handler
                    );
                    
                    if (!write_result.success) {
                        THEMIS_WARN("RAID write failed for {}: {}", key, write_result.error_message);
                        span.setAttribute("raid.success", false);
                        span.setAttribute("raid.error_message", write_result.error_message);
                        return fail_raid_concern(write_result.error_message);
                    } else {
                        raid_applied = true;  // Only set to true when actually successful
                        span.setAttribute("raid.success", true);
                        span.setAttribute("raid.mode", static_cast<int64_t>(strategy->getConfig().mode));
                        span.setAttribute("raid.shards_written", static_cast<int64_t>(write_result.written_shards.size()));
                        span.setAttribute("raid.latency_ms", static_cast<int64_t>(write_result.latency.count()));
                        THEMIS_DEBUG("RAID write successful for {}: {} shards written in {}ms", 
                                   key,write_result.written_shards.size(), write_result.latency.count());
                    }
                } else {
                    return fail_raid_concern("redundancy strategy is unavailable");
                }
            } catch (const std::exception& e) {
                THEMIS_WARN("RAID redundancy processing error: {}", e.what());
                return fail_raid_concern(
                    std::string("RAID processing failed: ") + e.what());
            }
        }

        span.setStatus(true);
        span.setAttribute("entity.cdc_recorded", changefeed_ && config_.feature_cdc);
        span.setAttribute("entity.raid_applied", raid_applied);

        // Write concern enforcement (RAID replication)
        // Parse write concern from query params (default: ONE)
        std::string concern_str = "ONE";
        auto target_str = std::string(req.target());
        auto qpos = target_str.find('?');
        if (qpos != std::string::npos) {
            auto query = target_str.substr(qpos + 1);
            auto params = query; // simple parse: write_concern=MAJORITY
            auto wc_pos = params.find("write_concern=");
            if (wc_pos != std::string::npos) {
                auto wc_start = wc_pos + 14; // len("write_concern=")
                auto wc_end = params.find('&', wc_start);
                concern_str = params.substr(wc_start, wc_end == std::string::npos ? std::string::npos : wc_end - wc_start);
            }
        }

        sharding::WriteConcernConfig wc_config;
        wc_config.level = *concern.level;
        wc_config.timeout = std::chrono::milliseconds(5000); // 5s default

        // A stronger concern must not silently downgrade when replication is
        // not configured. The primary transaction is already committed here;
        // report the indeterminate client outcome as service unavailable.
        if (wc_config.level != sharding::WriteConcern::ONE &&
            (!config_.feature_replication || !replication_coordinator_)) {
            const auto error =
                "Write concern " + concern_str +
                " is unavailable; the primary write may already be committed";
            THEMIS_WARN("{}", error);
            span.setStatus(false, error);
            return makeIndeterminateResponse(
                http::status::service_unavailable, concern_str, error);
        }

        if (wc_config.level != sharding::WriteConcern::ONE) {
            if (!published_wal_lsn) {
                const auto error =
                    "Entity WAL outbox publication is unavailable after the "
                    "primary write committed";
                THEMIS_WARN("{}", error);
                span.setStatus(false, error);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern_str,
                    error);
            }

            auto write_result =
                replication_coordinator_->waitForReplication(
                    *published_wal_lsn, wc_config);
            if (!write_result.success) {
                const auto error =
                    "Write concern not met: " + write_result.error_message +
                    "; the primary write is already committed";
                THEMIS_WARN("Write concern {} failed for {}: {}", concern_str, key, write_result.error_message);
                span.setStatus(false, write_result.error_message);
                const auto timeout =
                    write_result.error_message.find("timeout") != std::string::npos;
                return makeIndeterminateResponse(
                    timeout ? http::status::gateway_timeout
                            : http::status::service_unavailable,
                    concern_str,
                    write_result.error_message);
            }
            span.setAttribute("write_concern.level", concern_str);
            span.setAttribute("write_concern.acks", static_cast<int64_t>(write_result.replicas_acknowledged));
            span.setAttribute("write_concern.latency_ms", static_cast<int64_t>(write_result.latency.count()));
        }

        json response = {
            {"success", true},
            {"key", key},
            {"blob_size",blob_str.size()}
        };
        return makeResponse(http::status::created, response.dump(), req);

    } catch (const json::exception& e) {
        THEMIS_ERROR("PUT entity JSON error: {}", e.what());
        span.setStatus(false, e.what());
        if (primary_committed) {
            return makeIndeterminateResponse(
                http::status::internal_server_error,
                "unknown",
                "Post-commit durability processing failed");
        }
        return makeErrorResponse(http::status::bad_request, 
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        THEMIS_ERROR("PUT entity error: {}", e.what());
        span.setStatus(false, e.what());
        if (primary_committed) {
            return makeIndeterminateResponse(
                http::status::internal_server_error,
                "unknown",
                "Post-commit durability processing failed");
        }
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Delete.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: requireTenantAccess(), requireCollectionPolicy(), Tracer::startSpan(), extractPathParam().
 */
http::response<http::string_body> EntityApiHandler::handleDelete(
    const http::request<http::string_body>& req
) {
    AuthContext request_auth;
    if (auto resp = requireTenantAccess(req, "data:write", request_auth)) {
        return *resp;
    }
    auto span = Tracer::startSpan("DELETE /entities/:key");
    bool primary_committed = false;
    const auto makeIndeterminateResponse = [&, this](
        http::status status,
        const std::string& concern,
        const std::string& detail) {
        json response = {
            {"success", false},
            {"error", true},
            {"status_code", static_cast<int>(status)},
            {"write_concern", concern},
            {"primary_committed", true},
            {"outcome", "locally_committed_indeterminate"},
            {"retry_safe", false},
            {"message", "Entity primary write is committed, but the requested "
                        "durability acknowledgement was not satisfied: " + detail}
        };
        return makeResponse(status, response.dump(), req);
    };
    
    try {
        const auto concern = parseRequestWriteConcern(req.target());
        if (!concern.level) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid write_concern: " + concern.token, req);
        }
        auto key = extractPathParam(std::string(req.target()), "/entities/");
        if (key.empty()) {
            span.setStatus(false, "Missing entity key");
            return makeErrorResponse(http::status::bad_request, "Missing entity key", req);
        }

        span.setAttribute("entity.key", key);

        // Split key into table:pk
        auto pos = key.find(':');
        if (pos == std::string::npos || pos == 0 || pos == key.size() -1) {
            span.setStatus(false, "Invalid key format");
            return makeErrorResponse(http::status::bad_request, "Key must be in format 'table:pk'", req);
        }
        std::string table = key.substr(0, pos);
        std::string pk = key.substr(pos+1);

        std::string preflight_error;
        if (!preflightEntityWriteConcern(
                config_.feature_replication,
                *concern.level,
                wal_manager_,
                replication_coordinator_,
                entity_wal_outbox_relay_,
                preflight_error)) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Write concern " + concern.token +
                    " is unavailable before the entity delete: " +
                    preflight_error,
                req);
        }
        if (config_.feature_replication && spatial_index_ &&
            spatial_index_->hasSpatialIndex(table)) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Geo side effects are unsupported for canonical entity WAL "
                "replication; refuse the mutation before commit",
                req);
        }

        if (auto resp = requireCollectionPolicy(req, request_auth, "delete", table)) {
            return *resp;
        }

        span.setAttribute("entity.table", table);
        span.setAttribute("entity.pk", pk);

        sharding::WALCapacityReservation wal_capacity_reservation;
        if (config_.feature_replication && wal_manager_) {
            themis::sharding::WALEntry candidate;
            candidate.lsn = sharding::LSN(
                std::numeric_limits<uint64_t>::max() - 1,
                std::numeric_limits<uint64_t>::max() - 1);
            candidate.type = themis::sharding::WALEntryType::DELETE;
            candidate.transaction_id =
                "entity-wal-outbox/v1/" + std::string(20, '9');
            candidate.data = {
                {"representation", "entity-v1"},
                {"collection", table},
                {"primary_key", pk},
                {"entity_version", std::numeric_limits<uint64_t>::max()},
                {"batch_id",
                 std::to_string(std::numeric_limits<uint64_t>::max())},
                {"batch_index", 0u},
                {"batch_size", 1u},
            };
            std::string capacity_error;
            if (!wal_manager_->reserveAppendCapacity(
                    1,
                    candidate.serialize().size(),
                    wal_capacity_reservation,
                    capacity_error)) {
                return makeErrorResponse(
                    http::status::payload_too_large,
                    "Entity delete cannot be admitted to the canonical WAL: " +
                        capacity_error,
                    req);
            }
        }
        
        // Capture before snapshot for CDC enrichment (read prior to the delete)
        std::optional<std::string> cdc_before_snapshot = {};

        if (changefeed_ && config_.feature_cdc) {
            auto old_bytes = storage_->get(KeySchema::makeRelationalKey(table, pk));
            if (!old_bytes) {
                return makeErrorResponse(
                    http::status::service_unavailable,
                    old_bytes.error().message(), req);
            }
            if (old_bytes.value().has_value()) {
                cdc_before_snapshot = std::string(
                    old_bytes.value()->begin(), old_bytes.value()->end());
            }
        }

        if (!tx_manager_) {
            span.setStatus(false, "Transactional entity writer is unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "Transactional entity writer is unavailable",
                req);
        }

        const auto transaction_id = tx_manager_->beginTransaction();
        const auto transaction = tx_manager_->getTransaction(transaction_id);
        if (!transaction) {
            const auto rollback =
                tx_manager_->rollbackTransactionOutcome(transaction_id);
            span.setStatus(false, "Failed to create entity delete transaction");
            return makeErrorResponse(
                rollback == TransactionManager::RollbackOutcome::RolledBack
                    ? http::status::internal_server_error
                    : http::status::service_unavailable,
                "Failed to create entity delete transaction",
                req);
        }

        std::optional<std::string> geo_before_snapshot;
        if (spatial_index_ && config_.feature_geo) {
            auto preimage = transaction->readEntityJson(table, pk);
            if (!preimage) {
                return makeErrorResponse(
                    http::status::service_unavailable,
                    preimage.error().message(), req);
            }
            geo_before_snapshot = std::move(preimage.value());
        }

        auto st = transaction->eraseEntity(table, pk);
        if (!st.ok) {
            const bool rollback_confirmed =
                rollbackEntityMutation(*tx_manager_, transaction_id, st);
            if (!rollback_confirmed) {
                span.setStatus(false, "Entity delete rollback was not confirmed");
                return makeErrorResponse(
                    http::status::service_unavailable,
                    "Entity delete failed and transaction cleanup is not confirmed: " +
                        st.message,
                    req);
            }
            span.setStatus(false, st.message);
            return makeErrorResponse(http::status::internal_server_error,
                "Index/Storage delete failed: " + st.message, req);
        }

        std::optional<uint64_t> wal_outbox_operation_id;
        if (config_.feature_replication) {
            const auto wal_payload = nlohmann::json{
                {"representation", "entity-v1"},
                {"collection", table},
                {"primary_key", pk},
                {"batch_id", std::to_string(transaction->getId())},
                {"batch_index", 0u},
                {"batch_size", 1u},
            };
            uint64_t staged_operation_id = 0;
            const auto outbox_status =
                transaction->stageEntityWALOutbox(
                    "DELETE", wal_payload.dump(), staged_operation_id);
            if (!outbox_status.ok) {
                const bool rollback_confirmed =
                    rollbackEntityMutation(
                        *tx_manager_, transaction_id, outbox_status);
                span.setStatus(false, outbox_status.message);
                return makeErrorResponse(
                    rollback_confirmed
                        ? http::status::internal_server_error
                        : http::status::service_unavailable,
                    rollback_confirmed
                        ? "Transactional entity WAL outbox staging failed: " +
                              outbox_status.message
                        : "Entity WAL outbox staging failed and transaction "
                          "cleanup is not confirmed: " +
                              outbox_status.message,
                    req);
            }
            wal_outbox_operation_id = staged_operation_id;
            if (wal_capacity_reservation.valid()) {
                const std::array<uint64_t, 1> reserved_operation_ids{
                    staged_operation_id};
                std::string reservation_error;
                if (!wal_capacity_reservation.bindOperationIds(
                        reserved_operation_ids, reservation_error)) {
                    const auto rollback =
                        tx_manager_->rollbackTransactionOutcome(
                            transaction_id);
                    return makeErrorResponse(
                        rollback ==
                                TransactionManager::RollbackOutcome::RolledBack
                            ? http::status::service_unavailable
                            : http::status::internal_server_error,
                        "Entity delete WAL capacity reservation could not be bound: " +
                            reservation_error,
                        req);
                }
            }
        }

        const auto commit_status = tx_manager_->commitTransaction(transaction_id);
        if (!commit_status.ok) {
            span.setStatus(false, commit_status.message);
            if (isIndeterminateCommitOutcome(
                    commit_status.finalization_outcome)) {
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern.token,
                    commit_status.message);
            }
            const auto response_status =
                commit_status.message.find("MVCC conflict") != std::string::npos
                    ? http::status::conflict
                    : http::status::internal_server_error;
            return makeErrorResponse(
                response_status,
                "Transactional entity delete failed: " + commit_status.message,
                req);
        }
        primary_committed = true;

        std::optional<sharding::LSN> published_wal_lsn;
        if (wal_outbox_operation_id) {
            if (!entity_wal_outbox_relay_) {
                const auto error =
                    "Entity WAL outbox is pending because the WAL relay is "
                    "not configured; the primary delete is committed";
                span.setStatus(false, error);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern.token,
                    error);
            }
            try {
                const auto publication =
                    entity_wal_outbox_relay_->publishThrough(
                        *wal_outbox_operation_id,
                        &wal_capacity_reservation);
                if (!publication.tail_lsn) {
                    throw std::runtime_error(
                        "entity WAL outbox did not return the committed tail");
                }
                published_wal_lsn = publication.tail_lsn;
                if (multi_primary_coordinator_) {
                    for (const auto& lsn : publication.published_lsns) {
                        multi_primary_coordinator_->recordWrite(lsn);
                    }
                }
            } catch (const std::exception& error) {
                const auto message =
                    "Entity WAL outbox publication failed after the primary "
                    "delete committed: " +
                    std::string(error.what());
                entity_wal_outbox_relay_->notify();
                THEMIS_WARN("{}", message);
                span.setStatus(false, message);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern.token,
                    message);
            }
        }

        if (spatial_index_ && config_.feature_geo && geo_before_snapshot) {
            try {
                const std::vector<uint8_t> old_blob(
                    geo_before_snapshot->begin(), geo_before_snapshot->end());
                api::GeoIndexHooks::onEntityDelete(
                    *storage_, spatial_index_, table, pk, old_blob);
            } catch (const std::exception& e) {
                THEMIS_WARN("Geo index delete hook failed for {}:{}: {}",
                            table, pk, e.what());
            }
        }

        // Record CDC event if changefeed enabled
        if (changefeed_ && config_.feature_cdc) {
            try {
                Changefeed::ChangeEvent event;
                event.type = Changefeed::ChangeEventType::EVENT_DELETE;
                event.key = key;
                event.value = std::nullopt; // No value for DELETE
                event.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()
                ).count();
                event.metadata = {{"table", table}, {"pk", pk}};
                event.before_snapshot = cdc_before_snapshot;
                changefeed_->recordEvent(event);
            } catch (const std::exception& e) {
                THEMIS_WARN("CDC event recording failed: {}", e.what());
            }
        }

        // Stronger concerns staged the identity-only DELETE with the local
        // transaction and the relay already published it before this wait.
        std::string concern_str = "ONE";
        const auto target_str = std::string(req.target());
        const auto qpos = target_str.find('?');
        if (qpos != std::string::npos) {
            const auto query = target_str.substr(qpos + 1);
            const auto wc_pos = query.find("write_concern=");
            if (wc_pos != std::string::npos) {
                const auto wc_start = wc_pos + 14;
                const auto wc_end = query.find('&', wc_start);
                concern_str = query.substr(
                    wc_start,
                    wc_end == std::string::npos
                        ? std::string::npos
                        : wc_end - wc_start);
            }
        }

        sharding::WriteConcernConfig wc_config;
        wc_config.level = *concern.level;
        wc_config.timeout = std::chrono::milliseconds(5000);

        if (wc_config.level != sharding::WriteConcern::ONE &&
            (!config_.feature_replication || !replication_coordinator_)) {
            const auto error =
                "Write concern " + concern_str +
                " is unavailable; the primary delete is already committed";
            THEMIS_WARN("{}", error);
            span.setStatus(false, error);
            return makeIndeterminateResponse(
                http::status::service_unavailable,
                concern_str,
                error);
        }

        if (wc_config.level != sharding::WriteConcern::ONE) {
            if (!published_wal_lsn) {
                const auto error =
                    "Entity WAL outbox publication is unavailable after the "
                    "primary delete committed";
                THEMIS_WARN("{}", error);
                span.setStatus(false, error);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern_str,
                    error);
            }

            const auto write_result =
                replication_coordinator_->waitForReplication(
                    *published_wal_lsn, wc_config);
            if (!write_result.success) {
                const auto error =
                    "Write concern not met: " + write_result.error_message +
                    "; the primary delete is already committed";
                THEMIS_WARN("Write concern {} failed for {}: {}",
                            concern_str, key, write_result.error_message);
                span.setStatus(false, error);
                const auto timeout =
                    write_result.error_message.find("timeout") !=
                    std::string::npos;
                return makeIndeterminateResponse(
                    timeout
                        ? http::status::gateway_timeout
                        : http::status::service_unavailable,
                    concern_str,
                    write_result.error_message);
            }
            span.setAttribute("write_concern.level", concern_str);
            span.setAttribute(
                "write_concern.acks",
                static_cast<int64_t>(write_result.replicas_acknowledged));
            span.setAttribute(
                "write_concern.latency_ms",
                static_cast<int64_t>(write_result.latency.count()));
        }

        span.setStatus(true);
        span.setAttribute("entity.cdc_recorded", changefeed_ && config_.feature_cdc);

        json response = {
            {"success", true},
            {"key", key}
        };
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const std::exception& e) {
        THEMIS_ERROR("DELETE entity error: {}", e.what());
        span.setStatus(false, e.what());
        if (primary_committed) {
            return makeIndeterminateResponse(
                http::status::internal_server_error,
                "unknown",
                e.what());
        }
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Batch.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: requireTenantAccess(), requireCollectionPolicy(), Tracer::startSpan(), json::parse(), body(), contains(), is_array(), setStatus().
 */
http::response<http::string_body> EntityApiHandler::handleBatch(
    const http::request<http::string_body>& req
) {
    AuthContext request_auth;
    if (auto resp = requireTenantAccess(req, "data:write", request_auth)) {
        return *resp;
    }
    auto span = Tracer::startSpan("POST /entities/batch");
    bool primary_committed = false;
    const auto makeIndeterminateResponse = [&, this](
        http::status status,
        const std::string& concern,
        const std::string& detail) {
        json response = {
            {"success", false},
            {"error", true},
            {"status_code", static_cast<int>(status)},
            {"write_concern", concern},
            {"primary_committed", true},
            {"outcome", "locally_committed_indeterminate"},
            {"retry_safe", false},
            {"message", "Entity primary batch is committed, but the requested "
                        "durability acknowledgement was not satisfied: " + detail}
        };
        return makeResponse(status, response.dump(), req);
    };
    
    try {
        const auto concern = parseRequestWriteConcern(req.target());
        if (!concern.level) {
            return makeErrorResponse(
                http::status::bad_request,
                "Invalid write_concern: " + concern.token, req);
        }
        // Parse request
        auto body_json = json::parse(req.body());
        
        if (!body_json.contains("operations") || !body_json["operations"].is_array()) {
            span.setStatus(false, "Missing or invalid operations array");
            return makeErrorResponse(http::status::bad_request, 
                "Request must contain 'operations' array", req);
        }
        
        auto& operations = body_json["operations"];
        int64_t total = operations.size();
        
        if (total == 0) {
            span.setStatus(false, "Empty operations array");
            return makeErrorResponse(http::status::bad_request, 
                "Operations array cannot be empty", req);
        }

        std::string preflight_error;
        if (!preflightEntityWriteConcern(
                config_.feature_replication,
                *concern.level,
                wal_manager_,
                replication_coordinator_,
                entity_wal_outbox_relay_,
                preflight_error)) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Write concern " + concern.token +
                    " is unavailable before the entity batch: " +
                    preflight_error,
                req);
        }
        
        // Limit batch size to prevent memory exhaustion
        const int64_t MAX_BATCH_SIZE = 10000;
        if (total > MAX_BATCH_SIZE) {
            span.setStatus(false, "Batch too large");
            return makeErrorResponse(http::status::bad_request, 
                "Batch size exceeds maximum of " + std::to_string(MAX_BATCH_SIZE), req);
        }
        
        span.setAttribute("batch.total_ops", total);
        
        // Collect errors during validation/processing
        std::vector<json> errors;
        errors.reserve(total);  // OPTIMIZATION: Pre-allocate to avoid reallocations during validation
        int64_t succeeded = 0;
        
        // Phase 1: Validate all operations before committing anything
        // This ensures we can provide partial success feedback
        struct ValidatedOp {
            std::string op_type; // "put" or "delete"
            std::string table = {};
            std::string pk = {};
            std::string key; // table:pk
            std::string blob; // Only for PUT
            int64_t index;
            std::optional<std::string> before_snapshot; // captured before write for CDC
            std::optional<BaseEntity> entity;
            std::optional<uint64_t> wal_operation_id;
        };
        std::vector<ValidatedOp> validated_ops;
        validated_ops.reserve(total);
        
        for (int64_t i = 0; i < total; ++i) {
            try {
                const auto& op = operations[i];
                
                if (!op.contains("op") || !op["op"].is_string()) {
                    errors.push_back({
                        {"index", i},
                        {"error", "Missing or invalid 'op' field"}
                    });
                    continue;
                }
                
                if (!op.contains("key") || !op["key"].is_string()) {
                    errors.push_back({
                        {"index", i},
                        {"error", "Missing or invalid 'key' field"}
                    });
                    continue;
                }
                
                std::string op_type = op["op"].get<std::string>();
                std::string key = op["key"].get<std::string>();
                
                // Validate operation type
                if (op_type != "put" && op_type != "delete") {
                    errors.push_back({
                        {"index", i},
                        {"key", key},
                        {"error", "Invalid operation type: " + op_type}
                    });
                    continue;
                }
                
                // Parse key format (table:pk)
                auto pos = key.find(':');
                if (pos == std::string::npos || pos == 0 || pos == key.size() -1) {
                    errors.push_back({
                        {"index", i},
                        {"key", key},
                        {"error", "Key must be in format 'table:pk'"}
                    });
                    continue;
                }
                
                std::string table = key.substr(0, pos);
                std::string pk = key.substr(pos+1);

                if (!isValidEntityBatchKeyPart(table) || !isValidEntityBatchKeyPart(pk)) {
                    errors.push_back({
                        {"index", i},
                        {"key", key},
                        {"error", "Key contains invalid table or pk characters"}
                    });
                    continue;
                }
                if (config_.feature_replication && spatial_index_ &&
                    spatial_index_->hasSpatialIndex(table)) {
                    errors.push_back({
                        {"index", i},
                        {"key", key},
                        {"error",
                         "Geo side effects are unsupported for canonical "
                         "entity WAL replication"}
                    });
                    continue;
                }
                
                ValidatedOp vop;
                vop.op_type = op_type;
                vop.table = table;
                vop.pk = pk;
                vop.key = key;
                vop.index = i;
                
                // For PUT operations, require blob field
                if (op_type == "put") {
                    if (!op.contains("blob") || !op["blob"].is_string()) {
                        errors.push_back({
                            {"index", i},
                            {"key", key},
                            {"error", "PUT operation requires 'blob' field"}
                        });
                        continue;
                    }
                    vop.blob = op["blob"].get<std::string>();
                }
                
                validated_ops.push_back(std::move(vop));
                
            } catch (const json::exception& e) {
                errors.push_back({
                    {"index", i},
                    {"error", std::string("JSON error: ") + e.what()}
                });
            } catch (const std::exception& e) {
                errors.push_back({
                    {"index", i},
                    {"error", e.what()}
                });
            }
        }
        
        std::set<std::pair<std::string, std::string>> required_policies;
        for (const auto& operation : validated_ops) {
            const std::string action =
                operation.op_type == "put" ? "write" : "delete";
            if (required_policies.emplace(action, operation.table).second) {
                if (auto resp = requireCollectionPolicy(
                        req, request_auth, action, operation.table)) {
                    return *resp;
                }
            }
        }

        if (!storage_) {
            span.setStatus(false, "Entity storage is unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "Entity storage is unavailable",
                req);
        }

        // Parse and encrypt each PUT before opening the transaction so malformed
        // or unencryptable items remain isolated validation failures.
        std::vector<ValidatedOp> executable_ops;
        executable_ops.reserve(validated_ops.size());
        for (auto& operation : validated_ops) {
            if (operation.op_type == "put") {
                try {
                    auto entity = BaseEntity::fromJson(operation.pk, operation.blob);
                    if (const auto encryption_error = encryptEntityFields(
                            *storage_, field_encryption_, key_provider_,
                            request_auth, operation.table, entity)) {
                        errors.push_back({
                            {"index", operation.index},
                            {"key", operation.key},
                            {"error", *encryption_error}
                        });
                        continue;
                    }
                    operation.entity = std::move(entity);
                } catch (const std::exception& e) {
                    errors.push_back({
                        {"index", operation.index},
                        {"key", operation.key},
                        {"error", e.what()}
                    });
                    continue;
                }
            }
            executable_ops.push_back(std::move(operation));
        }

        const auto makeAbortedBatchResponse = [&](http::status status,
                                                   const std::string& message,
                                                   std::optional<int64_t> failed_index) {
            auto aborted_errors = errors;
            for (const auto& operation : executable_ops) {
                aborted_errors.push_back({
                    {"index", operation.index},
                    {"key", operation.key},
                    {"error", failed_index && operation.index != *failed_index
                        ? "Batch aborted because another operation failed"
                        : message}
                });
            }
            json response = {
                {"success", false},
                {"total", total},
                {"succeeded", 0},
                {"failed", total},
                {"errors", aborted_errors}
            };
            span.setStatus(false, message);
            span.setAttribute("batch.succeeded", int64_t{0});
            span.setAttribute("batch.failed", total);
            return makeResponse(status, response.dump(), req);
        };

        sharding::WALCapacityReservation wal_capacity_reservation;
        if (config_.feature_replication &&
            wal_manager_ &&
            !executable_ops.empty()) {
            size_t serialized_batch_bytes = 0;
            size_t serialized_wal_batch_bytes = 0;
            for (size_t batch_index = 0;
                 batch_index < executable_ops.size();
                 ++batch_index) {
                const auto& operation = executable_ops[batch_index];
                themis::sharding::WALEntry candidate;
                candidate.lsn = sharding::LSN(
                    std::numeric_limits<uint64_t>::max() - 1,
                    std::numeric_limits<uint64_t>::max() - 1);
                candidate.type =
                    operation.op_type == "put"
                        ? themis::sharding::WALEntryType::INSERT
                        : themis::sharding::WALEntryType::DELETE;
                candidate.transaction_id =
                    "entity-wal-outbox/v1/" +
                    std::string(20, '9');
                candidate.data = {
                    {"representation", "entity-v1"},
                    {"collection", operation.table},
                    {"primary_key", operation.pk},
                    {"entity_version",
                     std::numeric_limits<uint64_t>::max()},
                    {"batch_id",
                     std::to_string(
                         std::numeric_limits<uint64_t>::max())},
                    {"batch_index", batch_index},
                    {"batch_size", executable_ops.size()},
                };
                if (operation.op_type == "put") {
                    candidate.data["entity"] =
                        nlohmann::json::parse(
                            operation.entity->toJson());
                }
                size_t candidate_bytes = 0;
                std::string sizing_error;
                if (!themis::sharding::detail::transportEntrySize(
                        candidate, candidate_bytes, sizing_error) ||
                    candidate_bytes >
                        std::numeric_limits<size_t>::max() -
                            serialized_batch_bytes) {
                    return makeAbortedBatchResponse(
                        http::status::payload_too_large,
                        "Unable to admit entity batch transport size: " +
                            sizing_error,
                        std::nullopt);
                }
                serialized_batch_bytes += candidate_bytes;
                const auto wal_candidate_bytes =
                    candidate.serialize().size();
                if (wal_candidate_bytes >
                    std::numeric_limits<size_t>::max() -
                        serialized_wal_batch_bytes) {
                    return makeAbortedBatchResponse(
                        http::status::payload_too_large,
                        "Entity batch WAL size overflow",
                        std::nullopt);
                }
                serialized_wal_batch_bytes += wal_candidate_bytes;
            }
            std::string capacity_error;
            if (!wal_manager_->reserveAppendCapacity(
                    executable_ops.size(),
                    serialized_wal_batch_bytes,
                    wal_capacity_reservation,
                    capacity_error) ||
            (replication_coordinator_ &&
             !replication_coordinator_->preflightLogicalBatch(
                 executable_ops.size(),
                 serialized_batch_bytes,
                 capacity_error))) {
                return makeAbortedBatchResponse(
                    http::status::payload_too_large,
                    "Entity batch cannot be carried as one logical WAL "
                    "transaction: " +
                        capacity_error,
                    std::nullopt);
            }
        }

        std::optional<sharding::LSN> published_wal_lsn;
        if (executable_ops.empty()) {
            succeeded = 0;
        } else {
            if (!tx_manager_) {
                return makeAbortedBatchResponse(
                    http::status::service_unavailable,
                    "Transactional entity writer is unavailable",
                    std::nullopt);
            }

            const auto transaction_id = tx_manager_->beginTransaction();
            const auto transaction = tx_manager_->getTransaction(transaction_id);
            if (!transaction) {
                const auto rollback =
                    tx_manager_->rollbackTransactionOutcome(transaction_id);
                if (rollback != TransactionManager::RollbackOutcome::RolledBack) {
                    return makeErrorResponse(
                        http::status::service_unavailable,
                        "Batch transaction creation failed and cleanup is not confirmed",
                        req);
                }
                return makeAbortedBatchResponse(
                    http::status::internal_server_error,
                    "Failed to create batch write transaction",
                    std::nullopt);
            }

            const std::string replication_batch_id =
                std::to_string(transaction->getId());
            for (size_t batch_index = 0;
                 batch_index < executable_ops.size();
                 ++batch_index) {
                auto& operation = executable_ops[batch_index];
                if ((changefeed_ && config_.feature_cdc) ||
                    (spatial_index_ && config_.feature_geo)) {
                    auto preimage = transaction->readEntityJson(
                        operation.table, operation.pk);
                    if (!preimage) {
                        return makeErrorResponse(
                            http::status::service_unavailable,
                            preimage.error().message(), req);
                    }
                    operation.before_snapshot = std::move(preimage.value());
                }

                const auto status = operation.op_type == "put"
                    ? transaction->putEntity(operation.table, *operation.entity)
                    : transaction->eraseEntity(operation.table, operation.pk);
                if (!status.ok) {
                    if (!rollbackEntityMutation(*tx_manager_, transaction_id, status)) {
                        span.setStatus(false, "Batch transaction cleanup is not confirmed");
                        return makeErrorResponse(
                            http::status::service_unavailable,
                            "Batch write failed and transaction outcome is indeterminate: " +
                                status.message,
                            req);
                    }
                    const auto response_status =
                        status.message.find("Unique constraint violation") != std::string::npos ||
                        status.message.find("MVCC conflict") != std::string::npos
                            ? http::status::conflict
                            : http::status::internal_server_error;
                    return makeAbortedBatchResponse(
                        response_status, status.message, operation.index);
                }

                if (config_.feature_replication) {
                    nlohmann::json wal_payload = {
                        {"representation", "entity-v1"},
                        {"collection", operation.table},
                        {"primary_key", operation.pk},
                        {"batch_id", replication_batch_id},
                        {"batch_index", batch_index},
                        {"batch_size", executable_ops.size()},
                    };
                    if (operation.op_type == "put") {
                        wal_payload["entity"] =
                            nlohmann::json::parse(operation.entity->toJson());
                    }
                    uint64_t staged_operation_id = 0;
                    const auto outbox_status =
                        transaction->stageEntityWALOutbox(
                            operation.op_type == "put"
                                ? "INSERT"
                                : "DELETE",
                            wal_payload.dump(),
                            staged_operation_id);
                    if (!outbox_status.ok) {
                        if (!rollbackEntityMutation(
                                *tx_manager_, transaction_id,
                                outbox_status)) {
                            span.setStatus(
                                false,
                                "Batch outbox staging cleanup is not confirmed");
                            return makeErrorResponse(
                                http::status::service_unavailable,
                                "Batch WAL outbox staging failed and "
                                "transaction cleanup is not confirmed: " +
                                    outbox_status.message,
                                req);
                        }
                        return makeAbortedBatchResponse(
                            http::status::internal_server_error,
                            outbox_status.message,
                            operation.index);
                    }
                    operation.wal_operation_id = staged_operation_id;
                }
            }

            if (wal_capacity_reservation.valid()) {
                std::vector<uint64_t> reserved_operation_ids;
                reserved_operation_ids.reserve(executable_ops.size());
                for (const auto& operation : executable_ops) {
                    if (!operation.wal_operation_id) {
                        const auto rollback =
                            tx_manager_->rollbackTransactionOutcome(
                                transaction_id);
                        return makeErrorResponse(
                            rollback ==
                                    TransactionManager::RollbackOutcome::
                                        RolledBack
                                ? http::status::internal_server_error
                                : http::status::service_unavailable,
                            "Batch WAL reservation cannot bind a missing operation ID",
                            req);
                    }
                    reserved_operation_ids.push_back(
                        *operation.wal_operation_id);
                }
                std::string reservation_error;
                if (!wal_capacity_reservation.bindOperationIds(
                        reserved_operation_ids, reservation_error)) {
                    const auto rollback =
                        tx_manager_->rollbackTransactionOutcome(
                            transaction_id);
                    return makeErrorResponse(
                        rollback ==
                                TransactionManager::RollbackOutcome::RolledBack
                            ? http::status::service_unavailable
                            : http::status::internal_server_error,
                        "Batch WAL capacity reservation could not be bound: " +
                            reservation_error,
                        req);
                }
            }

            const auto commit_status = tx_manager_->commitTransaction(transaction_id);
            if (!commit_status.ok) {
                if (isIndeterminateCommitOutcome(
                        commit_status.finalization_outcome)) {
                    return makeIndeterminateResponse(
                        http::status::service_unavailable,
                        concern.token,
                        commit_status.message);
                }
                if (!rollbackEntityMutation(
                        *tx_manager_, transaction_id, commit_status)) {
                    span.setStatus(false, "Batch commit outcome is indeterminate");
                    return makeIndeterminateResponse(
                        http::status::service_unavailable,
                        concern.token,
                        "Batch commit cleanup could not be confirmed: " +
                            commit_status.message);
                }
                const auto response_status =
                    commit_status.message.find("MVCC conflict") != std::string::npos
                        ? http::status::conflict
                        : http::status::internal_server_error;
                return makeAbortedBatchResponse(
                    response_status,
                    "Batch transaction failed: " + commit_status.message,
                    std::nullopt);
            }

            succeeded = static_cast<int64_t>(executable_ops.size());
            primary_committed = true;

            if (config_.feature_replication) {
                if (executable_ops.back().wal_operation_id == std::nullopt) {
                    return makeIndeterminateResponse(
                        http::status::service_unavailable,
                        concern.token,
                        "Primary batch committed without its final WAL "
                        "outbox operation ID");
                }
                if (!entity_wal_outbox_relay_) {
                    return makeIndeterminateResponse(
                        http::status::service_unavailable,
                        concern.token,
                        "Entity WAL outbox is pending because the WAL relay "
                        "is not configured; the primary batch is committed");
                }
                try {
                    const auto publication =
                        entity_wal_outbox_relay_->publishThrough(
                            *executable_ops.back().wal_operation_id,
                            &wal_capacity_reservation);
                    if (!publication.tail_lsn) {
                        throw std::runtime_error(
                            "entity WAL outbox did not return the batch tail");
                    }
                    published_wal_lsn = publication.tail_lsn;
                    if (multi_primary_coordinator_) {
                        for (const auto& lsn :
                             publication.published_lsns) {
                            multi_primary_coordinator_->recordWrite(lsn);
                        }
                    }
                } catch (const std::exception& error) {
                    const auto message =
                        "Entity WAL outbox publication failed after the "
                        "primary batch committed: " +
                        std::string(error.what());
                    entity_wal_outbox_relay_->notify();
                    THEMIS_WARN("{}", message);
                    span.setStatus(false, message);
                    return makeIndeterminateResponse(
                        http::status::service_unavailable,
                        concern.token,
                        message);
                }
            }
        }

        // Geo and CDC side effects happen only after the primary transaction commits.
        if (changefeed_ && config_.feature_cdc) {
            auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()
            ).count();
            
            for (const auto& operation : executable_ops) {
                try {
                    Changefeed::ChangeEvent event;
                    event.type = (operation.op_type == "put") ?
                        Changefeed::ChangeEventType::EVENT_PUT : 
                        Changefeed::ChangeEventType::EVENT_DELETE;
                    event.key = operation.key;
                    if (operation.op_type == "put") {
                        const auto stored_json = operation.entity->toJson();
                        event.value = stored_json;
                        event.after_snapshot = stored_json;
                    } else {
                        event.value = std::nullopt;
                    }
                    event.before_snapshot = operation.before_snapshot;
                    event.timestamp_ms = now_ms;
                    event.metadata = {
                        {"table", operation.table},
                        {"pk", operation.pk},
                        {"batch", true}
                    };
                    changefeed_->recordEvent(event);
                } catch (const std::exception& e) {
                    // Log but don't fail the request
                    THEMIS_WARN(
                        "CDC event recording failed for {}: {}", operation.key, e.what());
                }
            }
        }

        if (spatial_index_ && config_.feature_geo) {
            for (const auto& operation : executable_ops) {
                try {
                    if (operation.op_type == "put") {
                        if (operation.before_snapshot) {
                            const std::vector<uint8_t> old_blob(
                                operation.before_snapshot->begin(),
                                operation.before_snapshot->end());
                            api::GeoIndexHooks::onEntityDelete(
                                *storage_, spatial_index_, operation.table,
                                operation.pk, old_blob);
                        }
                        const auto stored_entity_json = operation.entity->toJson();
                        const std::vector<uint8_t> blob_bytes(
                            stored_entity_json.begin(), stored_entity_json.end());
                        api::GeoIndexHooks::onEntityPut(
                            *storage_, spatial_index_, operation.table,
                            operation.pk, blob_bytes);
                    } else if (operation.before_snapshot) {
                        const std::vector<uint8_t> old_blob(
                            operation.before_snapshot->begin(),
                            operation.before_snapshot->end());
                        api::GeoIndexHooks::onEntityDelete(
                            *storage_, spatial_index_, operation.table,
                            operation.pk, old_blob);
                    }
                } catch (const std::exception& e) {
                    THEMIS_WARN(
                        "Geo index hook failed for {}:{}: {}",
                        operation.table, operation.pk, e.what());
                }
            }
        }

        if (!executable_ops.empty()) {
            std::string concern_str = "ONE";
            const auto target_str = std::string(req.target());
            const auto qpos = target_str.find('?');
            if (qpos != std::string::npos) {
                const auto query = target_str.substr(qpos + 1);
                const auto wc_pos = query.find("write_concern=");
                if (wc_pos != std::string::npos) {
                    const auto wc_start = wc_pos + 14;
                    const auto wc_end = query.find('&', wc_start);
                    concern_str = query.substr(
                        wc_start,
                        wc_end == std::string::npos
                            ? std::string::npos
                            : wc_end - wc_start);
                }
            }

            sharding::WriteConcernConfig wc_config;
            wc_config.level = *concern.level;
            wc_config.timeout = std::chrono::milliseconds(5000);

            if (wc_config.level != sharding::WriteConcern::ONE &&
                (!config_.feature_replication ||
                 !replication_coordinator_)) {
                const auto error =
                    "Write concern " + concern_str +
                    " is unavailable; the primary batch may already be committed";
                THEMIS_WARN("{}", error);
                span.setStatus(false, error);
                return makeIndeterminateResponse(
                    http::status::service_unavailable,
                    concern_str,
                    error);
            }

            if (wc_config.level != sharding::WriteConcern::ONE) {
                if (!published_wal_lsn) {
                    const auto error =
                        "Entity WAL outbox publication is unavailable after "
                        "the primary batch committed";
                    THEMIS_WARN("{}", error);
                    span.setStatus(false, error);
                    return makeIndeterminateResponse(
                        http::status::service_unavailable,
                        concern_str,
                        error);
                }

                // The receiver applies WAL batches in sequence and only
                // acknowledges a successful whole-batch tail. Register one
                // pending concern at that final LSN: an exact-or-newer tail
                // ACK covers every preceding operation in this ordered batch.
                const auto write_result =
                    replication_coordinator_->waitForReplication(
                        *published_wal_lsn, wc_config);
                if (!write_result.success) {
                    const auto error =
                        "Write concern not met: " + write_result.error_message +
                        "; the primary batch is already committed";
                    THEMIS_WARN(
                        "Batch write concern {} failed at {}: {}",
                        concern_str, published_wal_lsn->toString(),
                        write_result.error_message);
                    span.setStatus(false, error);
                    const auto timeout =
                        write_result.error_message.find("timeout") !=
                        std::string::npos;
                    return makeIndeterminateResponse(
                        timeout
                            ? http::status::gateway_timeout
                            : http::status::service_unavailable,
                        concern_str,
                        write_result.error_message);
                }
                span.setAttribute("write_concern.level", concern_str);
                span.setAttribute(
                    "write_concern.acks",
                    static_cast<int64_t>(
                        write_result.replicas_acknowledged));
                span.setAttribute(
                    "write_concern.latency_ms",
                    static_cast<int64_t>(write_result.latency.count()));
            }
        }

        int64_t failed = errors.size();
        
        span.setStatus(true);
        span.setAttribute("batch.succeeded", succeeded);
        span.setAttribute("batch.failed", failed);
        span.setAttribute("batch.cdc_recorded", changefeed_ && config_.feature_cdc);
        
        json response = {
            {"success", true},
            {"total", total},
            {"succeeded", succeeded},
            {"failed", failed}
        };
        
        if (!errors.empty()) {
            response["errors"] = errors;
        }
        
        return makeResponse(http::status::ok, response.dump(), req);
        
    } catch (const json::exception& e) {
        THEMIS_ERROR("Batch entities JSON error: {}", e.what());
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::bad_request, 
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Batch entities error: {}", e.what());
        span.setStatus(false, e.what());
        if (primary_committed) {
            return makeIndeterminateResponse(
                http::status::internal_server_error,
                "unknown",
                e.what());
        }
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Extract Path Param.
 * @param[in] target Input parameter.
 * @param[in] prefix Input parameter.
 * @return Return value.
 * @details Calls: rfind(), substr(), length(), find().
 */
std::string EntityApiHandler::extractPathParam(const std::string& target, const std::string& prefix) {
    if (!(target.rfind(prefix, 0) == 0)) {
        return "";
    }
    auto param = target.substr(prefix.length());
    // Remove query string if present
    auto query_pos = param.find('?');
    if (query_pos != std::string::npos) {
        param = param.substr(0, query_pos);
    }
    return param;
}

/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> EntityApiHandler::makeErrorResponse(
    http::status status, const std::string& message, const http::request<http::string_body>& req
) {
    nlohmann::json error_body = {
        {"error", true},
        {"message", message},
        {"status_code", static_cast<int>(status)}
    };
    return makeResponse(status, error_body.dump(), req);
}

/**
 * @brief Make Response.
 * @param[in] status Input parameter.
 * @param[in] body Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: version(), set(), keep_alive(), body(), prepare_payload().
 */
http::response<http::string_body> EntityApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    res.prepare_payload();
    return res;
}

/**
 * @brief --------------------------------------------------------------------------- POST /v2/documents – bulk insert from newline-delimited JSON (NDJSON) ---------------------------------------------------------------------------
 * @param[in] req Input parameter.
 * @return Return value.
 */

http::response<http::string_body> EntityApiHandler::handleBulkNdjson(
    const http::request<http::string_body>& req)
{
    AuthContext request_auth;
    if (auto resp = requireTenantAccess(req, "data:write", request_auth)) {
        return *resp;
    }
    auto span = Tracer::startSpan("POST /v2/documents");

    static constexpr size_t kMaxDocuments = 10000;
    static constexpr std::string_view kDocumentsCollection = "documents";

    const auto concern = parseRequestWriteConcern(req.target());
    if (!concern.level) {
        return makeErrorResponse(
            http::status::bad_request,
            "Invalid write_concern: " + concern.token,
            req);
    }

    // Validate Content-Type
    const auto ct_it = req.find(http::field::content_type);
    if (ct_it == req.end() ||
        ct_it->value().find("application/x-ndjson") == std::string_view::npos) {
        span.setStatus(false, "Unsupported Media Type");
        return makeErrorResponse(http::status::unsupported_media_type,
            "Content-Type must be application/x-ndjson", req);
    }

    const std::string& body = req.body();
    if (body.empty()) {
        span.setStatus(false, "Empty body");
        return makeErrorResponse(http::status::bad_request, "Request body is empty", req);
    }

    // Parse NDJSON: each non-empty line is one JSON document.
    std::vector<json> documents;
    documents.reserve(256);
    std::vector<json> errors;
    errors.reserve(256);  // OPTIMIZATION: Pre-allocate to avoid reallocations

    /**
     * @brief Stream.
     * @param[in] body Input parameter.
     * @return Return value.
     */
    std::istringstream stream(body);
    std::string line = {};
    size_t line_number = 0;

    while (std::getline(stream, line)) {
        ++line_number;
        // Skip blank lines
        if (line.empty() || line == "\r") {
          continue;
        }
        // Remove trailing CR if present
        if (!line.empty() && line.back() == '\r') {
          line.pop_back();
        }

        if (documents.size() >= kMaxDocuments) {
            span.setStatus(false, "Too many documents");
            return makeErrorResponse(http::status::bad_request,
                "Request exceeds maximum of " + std::to_string(kMaxDocuments) + " documents",
                req);
        }

        try {
            documents.push_back(json::parse(line));
        } catch (const json::exception& ex) {
            errors.push_back({
                {"line",    static_cast<int64_t>(line_number)},
                {"error",   std::string("JSON parse error: ") + ex.what()}
            });
        }
    }

    if (documents.empty() && errors.empty()) {
        return makeErrorResponse(http::status::bad_request,
            "Request body contains no documents", req);
    }

    span.setAttribute("bulk.total_docs",   static_cast<int64_t>(documents.size()));
    span.setAttribute("bulk.parse_errors", static_cast<int64_t>(errors.size()));

    const auto total_documents = static_cast<int64_t>(documents.size() + errors.size());
    json operations = json::array();
    operations.get_ref<json::array_t&>().reserve(documents.size());
    size_t document_index = 0;
    for (const auto& doc : documents) {
        const auto current_document_index = document_index++;
        // Generate a stable primary key when the document does not provide one.
        std::string key = {};
        if (doc.contains("_key") && doc["_key"].is_string()) {
            key = doc["_key"].get<std::string>();
        } else if (doc.contains("key") && doc["key"].is_string()) {
            key = doc["key"].get<std::string>();
        } else {
            // Use the parsed-document position so a failed write cannot reuse a key.
            key = "doc_" + std::to_string(current_document_index);
        }

        operations.push_back({
            {"op", "put"},
            {"key", std::string(kDocumentsCollection) + ":" + key},
            {"blob", doc.dump()}
        });
    }

    int64_t inserted = 0;
    if (!operations.empty()) {
        auto batch_request = req;
        batch_request.method(http::verb::post);
        std::string batch_target = "/entities/batch";
        const std::string original_target(req.target());
        const auto query_position = original_target.find('?');
        if (query_position != std::string::npos) {
            batch_target.append(original_target, query_position, std::string::npos);
        }
        batch_request.target(batch_target);
        batch_request.set(
            http::field::content_type, "application/json");
        batch_request.body() = json{{"operations", operations}}.dump();
        batch_request.prepare_payload();

        const auto batch_response = handleBatch(batch_request);
        if (batch_response.result() != http::status::ok) {
            return batch_response;
        }

        try {
            const auto batch_result = json::parse(batch_response.body());
            inserted = batch_result.at("succeeded").get<int64_t>();
            if (batch_result.contains("errors")) {
                for (auto error : batch_result.at("errors")) {
                    if (error.contains("key") && error["key"].is_string()) {
                        auto error_key = error["key"].get<std::string>();
                        const std::string prefix =
                            std::string(kDocumentsCollection) + ":";
                        if (error_key.rfind(prefix, 0) == 0) {
                            error["key"] = error_key.substr(prefix.size());
                        }
                    }
                    errors.push_back(std::move(error));
                }
            }
        } catch (const std::exception& ex) {
            span.setStatus(false, "batch_result_decode_failed");
            return makeErrorResponse(
                http::status::internal_server_error,
                "Canonical document batch returned an invalid response: " +
                    std::string(ex.what()),
                req);
        }
    }

    span.setAttribute("bulk.inserted", inserted);
    span.setStatus(errors.empty(), errors.empty()
        ? "bulk_ndjson_complete"
        : "bulk_ndjson_partial");

    const http::status status =
        errors.empty() ? http::status::ok : http::status::multi_status;

    json result = {
        {"inserted",    inserted},
        {"total",       total_documents},
        {"error_count", static_cast<int64_t>(errors.size())}
    };
    if (!errors.empty()) {
        result["errors"] = errors;
    }

    return makeResponse(status, result.dump(), req);
}

} // namespace server
} // namespace themis

