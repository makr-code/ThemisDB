/**
 * @file vector_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/vector_api_handler.h"
#include <algorithm>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/vector_index.h"
#include "index/secondary_index.h"
#include "index/detail/vector_ownership_schema.h"
#include "index/detail/vector_write_validation.h"
#include "server/policy_engine.h"
#include "server/auth_middleware.h"
#include "security/encryption.h"
#include "security/key_provider.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "utils/hkdf_helper.h"
#include "utils/input_validator.h"

namespace themis {
namespace server {

using json = nlohmann::json;

namespace {

constexpr size_t MAX_VECTOR_SEARCH_BODY_SIZE = 2'000'000;
constexpr size_t MAX_VECTOR_BATCH_BODY_SIZE = 120'000'000;
constexpr size_t MAX_VECTOR_FILTER_BODY_SIZE = 4'000'000;
constexpr size_t MAX_VECTOR_FIELD_NAME_LENGTH = 128;
constexpr size_t MAX_VECTOR_PK_LENGTH = 1024;
constexpr size_t MAX_VECTOR_FILTER_FIELDS = 32;

/**
 * @brief Is Body Within Limit.
 * @param[in] body Input parameter.
 * @param[in] max_len Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: validateStringLength(), std::string().
 */
bool isBodyWithinLimit(std::string_view body, size_t max_len) {
    themis::utils::InputValidator validator;
    return validator.validateStringLength(std::string(body), max_len);
}

/**
 * @brief Is Valid Vector Field Name.
 * @param[in] field_name Name of the field.
 * @return True when the operation succeeds.
 * @details Calls: validateStringLength(), std::string(), validatePathSegment().
 */
bool isValidVectorFieldName(std::string_view field_name) {
    themis::utils::InputValidator validator;
    return validator.validateStringLength(std::string(field_name), MAX_VECTOR_FIELD_NAME_LENGTH) &&
           validator.validatePathSegment(std::string(field_name));
}

/**
 * @brief Is Valid Vector Pk.
 * @param[in] pk Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: validateStringLength(), std::string(), validatePathSegment().
 */
bool isValidVectorPk(std::string_view pk) {
    themis::utils::InputValidator validator;
    return validator.validateStringLength(std::string(pk), MAX_VECTOR_PK_LENGTH) &&
           validator.validatePathSegment(std::string(pk));
}

std::optional<std::vector<VectorIndexManager::AttributeFilterV2>>
parseVectorFilters(const json& body, std::string& error) {
    const auto it = body.find("filter");
    if (it == body.end() || (it->is_object() && it->empty())) {
        return std::vector<VectorIndexManager::AttributeFilterV2>{};
    }
    if (!it->is_object()) {
        error = "Field 'filter' must be an object";
        return std::nullopt;
    }
    if (it->size() > MAX_VECTOR_FILTER_FIELDS) {
        error = "Field 'filter' has too many predicates";
        return std::nullopt;
    }

    std::vector<VectorIndexManager::AttributeFilterV2> filters;
    filters.reserve(it->size());
    for (const auto& [field, value] : it->items()) {
        if (!isValidVectorFieldName(field)) {
            error = "Field 'filter' contains an invalid field name";
            return std::nullopt;
        }
        if (!value.is_string() && !value.is_number() && !value.is_boolean()) {
            error = "Field 'filter' supports only scalar equality values";
            return std::nullopt;
        }
        std::optional<std::string> encoded;
        if (value.is_string()) {
            encoded = BaseEntity::encodeScalarIndexValue(
                Value{value.get<std::string>()});
        } else if (value.is_boolean()) {
            encoded = BaseEntity::encodeScalarIndexValue(
                Value{value.get<bool>()});
        } else if (value.is_number_unsigned()) {
            const auto number = value.get<uint64_t>();
            if (number <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                encoded = BaseEntity::encodeScalarIndexValue(
                    Value{static_cast<int64_t>(number)});
            }
        } else if (value.is_number_integer()) {
            encoded = BaseEntity::encodeScalarIndexValue(
                Value{value.get<int64_t>()});
        } else if (value.is_number_float()) {
            encoded = BaseEntity::encodeScalarIndexValue(
                Value{value.get<double>()});
        }
        if (!encoded || encoded->empty() ||
            encoded->size() > MAX_VECTOR_FIELD_NAME_LENGTH) {
            error = "Field 'filter' contains an invalid scalar value";
            return std::nullopt;
        }
        filters.push_back(
            VectorIndexManager::AttributeFilterV2::Equals(field, *encoded));
    }
    return filters;
}

} // namespace

VectorApiHandler::VectorApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<VectorIndexManager> vector_index,
    std::shared_ptr<::themis::AuthMiddleware> auth,
    std::shared_ptr<FieldEncryption> field_encryption,
    std::shared_ptr<KeyProvider> key_provider,
    std::shared_ptr<SecondaryIndexManager> secondary_index
)
    : storage_(std::move(storage))
    , vector_index_(std::move(vector_index))
    , auth_(std::move(auth))
    , field_encryption_(std::move(field_encryption))
    , key_provider_(std::move(key_provider))
    , secondary_index_(std::move(secondary_index))
{
}

void VectorApiHandler::setScopedVectorWriterContext(
    std::shared_ptr<ScopedVectorWriterRegistry> registry,
    PolicyEngine* policy_engine,
    std::string entity_tenant_id) {
    scoped_vector_writer_registry_ = std::move(registry);
    policy_engine_ = policy_engine;
    entity_tenant_id_ = std::move(entity_tenant_id);
}

/**
 * @brief Search nearest neighbors with optional cursor pagination.
 * @param[in] req Borrowed JSON request with optional scalar equality filters.
 * @return Search results or an HTTP error. Invalid filters return HTTP 400
 * before searching, including on cursor continuation requests.
 * @details Calls: std::string(), target(), find(), substr(), requireAccess(), Tracer::startSpan(), setAttribute(), isBodyWithinLimit().
 */
http::response<http::string_body> VectorApiHandler::handleSearch(
    const http::request<http::string_body>& req
) {
    return handleSearch(req, ::themis::query::RequestContext{});
}

http::response<http::string_body> VectorApiHandler::handleSearch(
    const http::request<http::string_body>& req,
    const ::themis::query::RequestContext& request
) {
    if (auth_) {
        std::string path_only = std::string(req.target());
        auto qpos = path_only.find('?');
        if (qpos != std::string::npos) {
          path_only = path_only.substr(0, qpos);
        }
        if (auto resp = requireAccess(req, "data:read", "vector.search", path_only)) {
          return *resp;
        }
    }
    auto span = Tracer::startSpan("handleVectorSearch");
    span.setAttribute("http.method", "POST");
    span.setAttribute("http.path", "/vector/search");
    
    try {
        if (!isBodyWithinLimit(req.body(), MAX_VECTOR_SEARCH_BODY_SIZE)) {
            span.setStatus(false, "Request body exceeds maximum allowed size");
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }

        // Governance enforcement: block ANN for certain classifications in enforce mode
        auto to_lower = [](std::string s){ for (auto& c : s) c = static_cast<char>(::tolower(static_cast<unsigned char>(c))); return s; };
        std::string classification = {};
        std::string mode = "observe";
        for (const auto& h : req) {
            auto name = h.name_string();
            if (beast::iequals(name, "X-Classification")) {
              classification = to_lower(std::string(h.value()));
            }
            else if (beast::iequals(name, "X-Governance-Mode")) mode = to_lower(std::string(h.value()));
        }
        if (mode == "enforce") {
            if (classification == "geheim" || classification == "streng-geheim") {
                nlohmann::json j = {{"error","policy_denied"},{"message","ANN blocked by classification"}};
                auto res = makeResponse(http::status::forbidden, j.dump(), req);
                return res;
            }
        }

        auto body_json = json::parse(req.body());

        // A caller-supplied identity cannot be verified against the index yet.
        // Reject it rather than implying that a search was model-checked.
        if (body_json.contains("model_id")) {
            span.setStatus(false, "model_identity_not_supported");
            return makeErrorResponse(http::status::bad_request,
                "Field 'model_id' cannot be verified by the vector index", req);
        }

        std::string filter_error;
        const auto filters = parseVectorFilters(body_json, filter_error);
        if (!filters) {
            span.setAttribute("error", "invalid_filter");
            span.setStatus(false, filter_error);
            return makeErrorResponse(http::status::bad_request,
                filter_error, req);
        }
        if (!filters->empty() && !secondary_index_) {
            span.setAttribute("error", "filter_index_unavailable");
            span.setStatus(false, "Vector metadata filtering is not configured");
            return makeErrorResponse(http::status::service_unavailable,
                "Vector metadata filtering is not configured", req);
        }
        
        // Validate required fields
        if (!body_json.contains("vector")) {
            span.setAttribute("error", "missing_vector_field");
            span.setStatus(false, "Missing vector field");
            return makeErrorResponse(http::status::bad_request,
                "Missing required field: vector", req);
        }
        
        // Parse query vector
        std::vector<float> queryVector = {};

        if (body_json["vector"].is_array()) {
            for (const auto& val : body_json["vector"]) {
                if (val.is_number()) {
                    queryVector.push_back(val.get<float>());
                } else {
                    span.setStatus(false, "Invalid vector element");
                    return makeErrorResponse(http::status::bad_request,
                        "Vector elements must be numbers", req);
                }
            }
        } else {
            span.setStatus(false, "Vector must be array");
            return makeErrorResponse(http::status::bad_request,
                "Field 'vector' must be an array", req);
        }
        
        // Parse k (default: 10)
        size_t k = body_json.value("k", 10);
            span.setAttribute("vector.k", static_cast<int64_t>(k));
            span.setAttribute("vector.dimension", static_cast<int64_t>(queryVector.size()));
        
    if (k == 0) {
        span.setAttribute("error", "invalid_k_value");
        span.setStatus(false, "K must be greater than 0");
            return makeErrorResponse(http::status::bad_request,
                "Field 'k' must be greater than 0", req);
        }
        
        // Validate dimension
        int expectedDim = vector_index_->getDimension();
        if (expectedDim > 0  && static_cast<size_t>(queryVector.size()) != expectedDim) {
            span.setStatus(false, "Dimension mismatch");
            return makeErrorResponse(http::status::bad_request,
                "Vector dimension mismatch: expected " + std::to_string(expectedDim) +
                ", got " + std::to_string(queryVector.size()), req);
        }
        
        // Optional cursor-based pagination for vector search
        bool use_cursor = body_json.value("use_cursor", false);
        size_t offset = 0;
        if (use_cursor && body_json.contains("cursor")) {
            try {
                // Einfaches Cursor-Format: numerischer Offset als String
                std::string cur = body_json["cursor"].get<std::string>();
                if (cur.size() > 64) {
                    span.setStatus(false, "Cursor too long");
                    return makeErrorResponse(http::status::bad_request,
                        "Field 'cursor' exceeds maximum allowed length", req);
                }
                offset = static_cast<size_t>(std::stoull(cur));
            } catch (...) {
                THEMIS_WARN("vector_api_handler: unhandled exception caught");
                offset = 0;
            }
        }

        size_t want_k = use_cursor ? (k + offset + 1) : k;

        // Perform k-NN search (ggf. mit erweitertem k für Pagination)
        auto stopped_response = [&]() {
            span.setAttribute("error", "request_deadline_exceeded");
            span.setStatus(false, "Vector search stopped by request deadline");
            return makeErrorResponse(http::status::gateway_timeout,
                "Vector search stopped: request deadline exceeded or cancelled", req);
        };

        auto stop_reason = ::themis::query::StopReason::None;
        std::pair<VectorIndexManager::Status,
                  std::vector<VectorIndexManager::Result>> search;
        if (filters->empty()) {
            search = vector_index_->searchKnn(
                queryVector, want_k, nullptr, request, &stop_reason);
        } else {
            if (request.shouldStop()) {
                return stopped_response();
            }
            search = vector_index_->searchKnnPreFiltered(
                queryVector, want_k, *filters, secondary_index_.get(),
                request, &stop_reason);
        }
        auto [status, results] = std::move(search);

        if (stop_reason != ::themis::query::StopReason::None || request.shouldStop()) {
            return stopped_response();
        }

        if (!status.ok) {
            span.setStatus(false, status.message);
            return makeErrorResponse(filters->empty()
                                         ? http::status::internal_server_error
                                         : http::status::bad_request,
                "Vector search failed: " + status.message, req);
        }
        const auto response_status = status.complete
                                         ? http::status::ok
                                         : http::status::partial_content;
        span.setAttribute("vector.complete", status.complete);
        span.setAttribute("vector.backend", status.backend);
        span.setAttribute("vector.fallback", status.fallback);
        
        if (use_cursor) {
            // Slice [offset, offset+k) und Cursor-Felder setzen
            json items = json::array();
            size_t start = std::min(offset, results.size());
            size_t end = std::min(results.size(), start + k);
            for (size_t i = start; i < end; ++i) {
                if (request.shouldStop()) {
                    return stopped_response();
                }
                items.push_back({{"pk", results[i].pk}, {"distance", results[i].distance}});
            }
            bool has_more = results.size() > end;
            json response = {
                {"items", items},
                {"batch_size", end - start},
                {"has_more", has_more},
                {"complete", status.complete},
                {"backend", status.backend.empty() ? "unspecified" : status.backend},
                {"fallback", status.fallback}
            };
            if (!status.complete && !status.message.empty()) {
                response["incomplete_reason"] = status.message;
            }
            if (has_more) {
              response["next_cursor"] = std::to_string(end);
            }
            if (request.shouldStop()) {
                return stopped_response();
            }
            span.setAttribute("vector.results_count", static_cast<int64_t>(end - start));
            span.setStatus(true);
            auto response_body = response.dump();
            if (request.shouldStop()) {
                return stopped_response();
            }
            return makeResponse(response_status, std::move(response_body), req);
        } else {
            // Legacy Format
            json resultJson = json::array();
            for (const auto& result : results) {
                if (request.shouldStop()) {
                    return stopped_response();
                }
                resultJson.push_back({{"pk", result.pk}, {"distance", result.distance}});
            }
            json response = {
                {"results", resultJson},
                {"k", k},
                {"count", results.size()},
                {"complete", status.complete},
                {"backend", status.backend.empty() ? "unspecified" : status.backend},
                {"fallback", status.fallback}
            };
            if (!status.complete && !status.message.empty()) {
                response["incomplete_reason"] = status.message;
            }
            if (request.shouldStop()) {
                return stopped_response();
            }
            span.setAttribute("vector.results_count", static_cast<int64_t>(results.size()));
            span.setStatus(true);
            auto response_body = response.dump();
            if (request.shouldStop()) {
                return stopped_response();
            }
            return makeResponse(response_status, std::move(response_body), req);
        }

    } catch (const json::exception& e) {
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        span.setStatus(false, e.what());
        THEMIS_ERROR("Vector search error: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Batch Insert.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: std::string(), target(), find(), substr(), requireAccess(), Tracer::startSpan(), setAttribute(), isBodyWithinLimit().
 */
http::response<http::string_body> VectorApiHandler::handleBatchInsert(
    const http::request<http::string_body>& req
) {
    AuthContext operation_auth;
    if (auth_) {
        std::string path_only = std::string(req.target());
        auto qpos = path_only.find('?');
        if (qpos != std::string::npos) {
          path_only = path_only.substr(0, qpos);
        }
        if (auto resp = requireAccess(
                req, "data:write", "vector.write", path_only,
                &operation_auth)) {
          return *resp;
        }
    }
    auto span = Tracer::startSpan("handleVectorBatchInsert");
    span.setAttribute("http.method", "POST");
    span.setAttribute("http.path", "/vector/batch_insert");

    try {
        if (!isBodyWithinLimit(req.body(), MAX_VECTOR_BATCH_BODY_SIZE)) {
            span.setStatus(false, "Request body exceeds maximum allowed size");
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }

        auto body = json::parse(req.body());

        if (body.contains("model_id")) {
            span.setStatus(false, "model_identity_not_supported");
            return makeErrorResponse(http::status::bad_request,
                "Field 'model_id' cannot be verified by the vector index", req);
        }

        if (!body.contains("items") || !body["items"].is_array()) {
            span.setStatus(false, "missing_items");
            return makeErrorResponse(http::status::bad_request, "Missing required field: items (array)", req);
        }

        // Preflight the entire batch before auto-init or cache/storage mutation.
        // A model_id in fields would otherwise be stored as ordinary metadata.
        for (const auto& item : body["items"]) {
            if (item.contains("model_id") ||
                (item.contains("fields") && item["fields"].contains("model_id"))) {
                span.setStatus(false, "model_identity_not_supported");
                return makeErrorResponse(http::status::bad_request,
                    "Field 'model_id' cannot be verified by the vector index", req);
            }
        }

        if (!body.contains("collection") || !body["collection"].is_string()) {
            span.setStatus(false, "missing_collection");
            return makeErrorResponse(http::status::bad_request,
                "Missing required field: collection (string)", req);
        }
        const std::string collection = body["collection"].get<std::string>();
        const std::string logical_index_name =
            body.value("logical_index_name", std::string{});
        if (!PolicyEngine::canonicalTenantCollectionResource(
                operation_auth.tenant_id, collection) ||
            operation_auth.tenant_id.empty() ||
            operation_auth.tenant_id != entity_tenant_id_ ||
            operation_auth.user_id.empty() ||
            operation_auth.credential_revision_handle.empty() ||
            !auth_ || !auth_->isEnabled() ||
            !policy_engine_ || !scoped_vector_writer_registry_) {
            span.setStatus(false, "scoped_vector_writer_unavailable");
            return makeErrorResponse(http::status::service_unavailable,
                "Authorized scoped vector writer context is unavailable", req);
        }

        const auto grant = policy_engine_->authorizeTenantCollection(
            operation_auth.user_id, operation_auth.tenant_id,
            collection, "write");
        if (!grant.allowed || !grant.grant ||
            grant.grant->principal != operation_auth.user_id ||
            grant.grant->tenant_id != operation_auth.tenant_id ||
            grant.grant->collection != collection ||
            grant.grant->action != "write") {
            return makeErrorResponse(http::status::forbidden,
                "Exact tenant/collection write grant denied", req);
        }
        auto policy_fence =
            policy_engine_->acquireTenantCollectionCommitFence(*grant.grant);
        if (!policy_fence) {
            return makeErrorResponse(http::status::conflict,
                "Tenant/collection write grant changed before commit", req);
        }
        auto credential_fence = auth_->acquireCredentialCommitFence({
            {operation_auth.credential_revision_handle,
             operation_auth.user_id, operation_auth.tenant_id, "data:write"}});
        if (!credential_fence) {
            return makeErrorResponse(http::status::forbidden,
                "Authorized credential is no longer valid", req);
        }

        const auto binding = scoped_vector_writer_registry_->lookup(
            operation_auth.tenant_id, collection, logical_index_name);
        if (!binding ||
            binding->tenant_id != operation_auth.tenant_id ||
            binding->tenant_id != entity_tenant_id_ ||
            binding->collection != collection ||
            (!logical_index_name.empty() &&
             binding->logical_index_name != logical_index_name) ||
            !binding->manager) {
            span.setStatus(false, "scoped_vector_namespace_unmapped");
            return makeErrorResponse(http::status::service_unavailable,
                "No configured scoped vector writer for authorized collection", req);
        }
        auto& write_index = *binding->manager;

        std::string vector_field = body.value("vector_field", std::string("embedding"));
        if (!isValidVectorFieldName(vector_field)) {
            span.setStatus(false, "invalid_vector_field");
            return makeErrorResponse(http::status::bad_request,
                "Invalid field: vector_field", req);
        }

        std::string object_name = binding->logical_index_name;
        int configured_dim = write_index.getDimension();
        size_t inserted = 0;
        size_t errors = 0;

        // Optionale Auto-Init falls noch nicht konfiguriert
        if (configured_dim <= 0) {
            span.setStatus(false, "scoped_vector_dimension_unavailable");
            return makeErrorResponse(http::status::service_unavailable,
                "Configured scoped vector dimension is unavailable", req);
        }

        // Load optional encryption schema once (for vector metadata encryption)
        bool vector_enc_enabled = false;
        std::vector<std::string> vector_enc_fields;
        try {
            auto schema_read = storage_->get("config:encryption_schema");
            if (!schema_read) {
                throw std::runtime_error(schema_read.error().message());
            }
            if (schema_read.value()) {
                const auto& schema_bytes = *schema_read.value();
                std::string s(schema_bytes.begin(), schema_bytes.end());
                auto schema_json = json::parse(s);
                if (!schema_json.is_object() ||
                    (schema_json.contains("collections") && !schema_json["collections"].is_object())) {
                    throw std::runtime_error("invalid encryption schema");
                }
                if (schema_json.contains("collections")) {
                    // Collection name: use object_name resolved after possible auto-init (e.g. "vectors" or custom)
                    if (schema_json["collections"].contains(object_name)) {
                        auto coll = schema_json["collections"][object_name];
                        if (!coll.is_object()) throw std::runtime_error("invalid collection encryption schema");
                        if (coll.contains("encryption")) {
                            auto ecfg = coll["encryption"];
                            if (!ecfg.is_object() ||
                                (ecfg.contains("enabled") && !ecfg["enabled"].is_boolean()) ||
                                (ecfg.contains("fields") && !ecfg["fields"].is_array())) {
                                throw std::runtime_error("invalid metadata encryption configuration");
                            }
                            vector_enc_enabled = ecfg.value("enabled", false);
                            if (ecfg.contains("fields")) {
                                for (const auto& f : ecfg["fields"]) {
                                    if (!f.is_string() || f.get_ref<const std::string&>().empty()) {
                                        throw std::runtime_error("invalid encrypted metadata field");
                                    }
                                    if (vector_enc_enabled) vector_enc_fields.push_back(f.get<std::string>());
                                }
                            }
                            if (vector_enc_enabled && vector_enc_fields.empty()) {
                                throw std::runtime_error("enabled metadata encryption requires fields");
                            }
                        }
                        // Backward-compatible schema: { collections: { name: { fields: { fld: { encrypt: true } } } } }
                        if (coll.contains("fields")) {
                            if (!coll["fields"].is_object()) throw std::runtime_error("invalid metadata field schema");
                            for (auto itf = coll["fields"].begin(); itf != coll["fields"].end(); ++itf) {
                                if (!itf.value().is_object() ||
                                    (itf.value().contains("encrypt") && !itf.value()["encrypt"].is_boolean())) {
                                    throw std::runtime_error("invalid metadata field encryption policy");
                                }
                                if (itf.value().value("encrypt", false)) {
                                    if (itf.key().empty()) throw std::runtime_error("invalid encrypted metadata field");
                                    if (std::find(vector_enc_fields.begin(), vector_enc_fields.end(), itf.key()) == vector_enc_fields.end()) {
                                        vector_enc_fields.push_back(itf.key());
                                    }
                                }
                            }
                            vector_enc_enabled = vector_enc_enabled || !vector_enc_fields.empty();
                        }
                    }
                }
            }
        } catch (const std::exception& ex) {
            THEMIS_ERROR("Vector metadata encryption configuration failed: {}", ex.what());
            span.setStatus(false, "metadata_encryption_config_invalid");
            return makeErrorResponse(http::status::internal_server_error,
                                     "Vector metadata encryption configuration is unreadable or invalid", req);
        }
        if (vector_enc_enabled) {
            if (std::find(vector_enc_fields.begin(), vector_enc_fields.end(), vector_field) != vector_enc_fields.end()) {
                span.setStatus(false, "vector_field_metadata_encryption_unsupported");
                return makeErrorResponse(http::status::internal_server_error,
                                         "Vector field cannot use metadata encryption", req);
            }
            if (!vector_enc_fields.empty() && (!field_encryption_ || !key_provider_)) {
                span.setStatus(false, "metadata_encryption_unavailable");
                return makeErrorResponse(http::status::internal_server_error,
                                         "Vector metadata encryption is unavailable", req);
            }
        }

        // Extract auth context for user-based HKDF (salt = user_id) if encryption active
        std::string enc_user_ctx = {};
        if (vector_enc_enabled) {
            enc_user_ctx = operation_auth.user_id;
        }

        std::vector<BaseEntity> entities;
        entities.reserve(body["items"].size());
        for (const auto& it : body["items"]) {
            try {
                if (!it.contains("pk") || !it["pk"].is_string()) { ++errors; continue; }
                if (!it.contains("vector") || !it["vector"].is_array()) { ++errors; continue; }

                std::string pk = it["pk"].get<std::string>();
                if (!isValidVectorPk(pk)) { ++errors; continue; }

                std::vector<float> vec = {};

                vec.reserve(it["vector"].size());
                for (const auto& v : it["vector"]) {
                    if (!v.is_number()) { vec.clear(); break; }
                    vec.push_back(v.get<float>());
                }
                if (vec.empty()  || static_cast<size_t>(vec.size()) != configured_dim) { ++errors; continue; }

                // Build entity
                BaseEntity e(pk);
                themis::index::detail::VectorOwnership ownership;
                ownership.tenant_id = binding->tenant_id;
                ownership.collection = binding->collection;
                ownership.logical_pk = pk;
                const auto encoded_ownership =
                    themis::index::detail::encodeVectorOwnership(ownership);
                if (!encoded_ownership) {
                    ++errors;
                    continue;
                }
                e.setField("vector_ownership", *encoded_ownership);
                e.setField(vector_field, vec);
                if (it.contains("fields") && it["fields"].is_object()) {
                    for (auto fit = it["fields"].begin(); fit != it["fields"].end(); ++fit) {
                        const auto& val = fit.value();
                        const std::string key = fit.key();
                        if (val.is_string()) {
                          e.setField(key, val.get<std::string>());
                        }
                        else if (val.is_number_integer()) e.setField(key, static_cast<int64_t>(val.get<int64_t>()));
                        else if (val.is_number_float()) e.setField(key, val.get<double>());
                        else if (val.is_boolean()) e.setField(key, val.get<bool>());
                    }
                }

                // Vector metadata encryption (schema-driven) - do NOT encrypt actual embedding
                if (vector_enc_enabled && !vector_enc_fields.empty()) {
                    for (const auto& mf : vector_enc_fields) {
                        if (mf == vector_field) continue; // never encrypt embedding itself
                        if (!e.hasField(mf)) {
                          continue;
                        }
                        auto valOpt = e.getField(mf);
                        if (!valOpt.has_value()) {
                          continue;
                        }
                        // Serialize value to string (reuse logic similar to handlePutEntity for primitives)
                        std::string plain_str = {};
                        const auto& v = *valOpt;
                        if (std::holds_alternative<std::string>(v)) {
                          plain_str = std::get<std::string>(v);
                        }
                        else if (std::holds_alternative<int64_t>(v)) plain_str = std::to_string(std::get<int64_t>(v));
                        else if (std::holds_alternative<double>(v)) plain_str = std::to_string(std::get<double>(v));
                        else if (std::holds_alternative<bool>(v)) plain_str = std::get<bool>(v) ? "true" : "false";
                        else {
                            // skip unsupported complex types in metadata for now
                            continue;
                        }
                        try {
                            // Derive field key: HKDF(DEK, user_id, "field:"+mf)
                            auto dek = key_provider_->getKey("dek");
                            std::vector<uint8_t> salt = {};

                            if (!enc_user_ctx.empty()) {
                              salt.assign(enc_user_ctx.begin(), enc_user_ctx.end());
                            }
                            std::string info = std::string("field:") + mf;
                            auto raw_key = utils::HKDFHelper::derive(dek, salt, info, 32);
                            auto blob = field_encryption_->encryptWithKey(plain_str, "vector_meta:" + mf, 1, raw_key);
                            auto j = blob.toJson();
                            e.setField(mf + "_encrypted", j.dump());
                            e.setField(mf + "_enc", true);
                            // remove plaintext
                            e.setField(mf, std::monostate{});
                        } catch (const std::exception& ex) {
                            THEMIS_ERROR("Vector metadata encryption failed for {}: {}", mf, ex.what());
                            throw std::runtime_error("Vector metadata encryption failed");
                        }
                    }
                }

                if (auto validation = detail::validateVectorWrite(e, vector_field, configured_dim); !validation.ok) {
                    ++errors;
                    continue;
                }
                entities.push_back(std::move(e));
            } catch (const json::exception& ex) {
                THEMIS_WARN("Invalid vector batch item: {}", ex.what());
                ++errors;
            }
        }
        auto status = write_index.addBatch(entities, vector_field);
        if (!status.ok) {
            span.setStatus(false, status.message);
            return makeErrorResponse(http::status::internal_server_error, status.message, req);
        }
        inserted = entities.size();

        json response = {
            {"inserted", inserted},
            {"errors", errors},
            {"objectName", write_index.getObjectName()},
            {"dimension", write_index.getDimension()},
            {"tenant", binding->tenant_id},
            {"collection", binding->collection}
        };
        span.setAttribute("batch.inserted", static_cast<int64_t>(inserted));
        span.setAttribute("batch.errors", static_cast<int64_t>(errors));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const json::exception& e) {
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::bad_request, std::string("Invalid JSON: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Delete By Filter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: std::string(), target(), find(), substr(), requireAccess(), Tracer::startSpan(), setAttribute(), body().
 */
http::response<http::string_body> VectorApiHandler::handleDeleteByFilter(
    const http::request<http::string_body>& req
) {
    AuthContext operation_auth;
    if (auth_) {
        std::string path_only = std::string(req.target());
        auto qpos = path_only.find('?');
        if (qpos != std::string::npos) {
          path_only = path_only.substr(0, qpos);
        }
        if (auto resp = requireAccess(
                req, "data:write", "vector.write", path_only,
                &operation_auth)) {
          return *resp;
        }
    }
    auto span = Tracer::startSpan("handleVectorDeleteByFilter");
    span.setAttribute("http.method", "DELETE");
    span.setAttribute("http.path", "/vector/by-filter");

    try {
        if (req.body().empty()) {
            return makeErrorResponse(http::status::bad_request, "Empty body; expected { pks: [...]} or { prefix: '...' }", req);
        }
        if (!isBodyWithinLimit(req.body(), MAX_VECTOR_FILTER_BODY_SIZE)) {
            return makeErrorResponse(http::status::bad_request,
                "Request body exceeds maximum allowed size", req);
        }
        auto body = json::parse(req.body());

        if (!body.contains("collection") || !body["collection"].is_string()) {
            return makeErrorResponse(http::status::bad_request,
                "Missing required field: collection (string)", req);
        }
        const std::string collection = body["collection"].get<std::string>();
        const std::string logical_index_name =
            body.value("logical_index_name", std::string{});
        if (!PolicyEngine::canonicalTenantCollectionResource(
                operation_auth.tenant_id, collection) ||
            operation_auth.tenant_id.empty() ||
            operation_auth.tenant_id != entity_tenant_id_ ||
            operation_auth.user_id.empty() ||
            operation_auth.credential_revision_handle.empty() ||
            !auth_ || !auth_->isEnabled() ||
            !policy_engine_ || !scoped_vector_writer_registry_) {
            return makeErrorResponse(http::status::service_unavailable,
                "Authorized scoped vector writer context is unavailable", req);
        }

        const auto grant = policy_engine_->authorizeTenantCollection(
            operation_auth.user_id, operation_auth.tenant_id,
            collection, "delete");
        if (!grant.allowed || !grant.grant ||
            grant.grant->principal != operation_auth.user_id ||
            grant.grant->tenant_id != operation_auth.tenant_id ||
            grant.grant->collection != collection ||
            grant.grant->action != "delete") {
            return makeErrorResponse(http::status::forbidden,
                "Exact tenant/collection delete grant denied", req);
        }
        auto policy_fence =
            policy_engine_->acquireTenantCollectionCommitFence(*grant.grant);
        if (!policy_fence) {
            return makeErrorResponse(http::status::conflict,
                "Tenant/collection delete grant changed before commit", req);
        }
        auto credential_fence = auth_->acquireCredentialCommitFence({
            {operation_auth.credential_revision_handle,
             operation_auth.user_id, operation_auth.tenant_id, "data:write"}});
        if (!credential_fence) {
            return makeErrorResponse(http::status::forbidden,
                "Authorized credential is no longer valid", req);
        }
        const auto binding = scoped_vector_writer_registry_->lookup(
            operation_auth.tenant_id, collection, logical_index_name);
        if (!binding ||
            binding->tenant_id != operation_auth.tenant_id ||
            binding->tenant_id != entity_tenant_id_ ||
            binding->collection != collection ||
            (!logical_index_name.empty() &&
             binding->logical_index_name != logical_index_name) ||
            !binding->manager) {
            return makeErrorResponse(http::status::service_unavailable,
                "No configured scoped vector writer for authorized collection", req);
        }
        auto& write_index = *binding->manager;

        size_t deleted = 0;
        if (body.contains("pks") && body["pks"].is_array()) {
            std::vector<std::string> pks;
            for (const auto& v : body["pks"]) {
                if (!v.is_string()) {
                  continue;
                }
                const std::string pk = v.get<std::string>();
                if (!isValidVectorPk(pk)) {
                  continue;
                }
                pks.push_back(pk);
            }
            auto st = write_index.removeBatch(pks);
            if (!st.ok) {
                return makeErrorResponse(http::status::internal_server_error,
                    "Vector deletion failed: " + st.message, req);
            }
            deleted = pks.size();
            json resp = {{"deleted", deleted}, {"method", "pks"}};
            span.setAttribute("deleted", static_cast<int64_t>(deleted));
            span.setStatus(true);
            return makeResponse(http::status::ok, resp.dump(), req);
        }

        if (body.contains("prefix") && body["prefix"].is_string()) {
            std::string prefix = body["prefix"].get<std::string>();
            if (!isValidVectorPk(prefix)) {
                return makeErrorResponse(http::status::bad_request,
                    "Invalid field: prefix", req);
            }
            std::vector<std::string> pks;
            for (const auto& pk : write_index.listPrimaryKeys()) {
                if (pk.starts_with(prefix)) {
                    pks.push_back(pk);
                }
            }
            auto st = write_index.removeBatch(pks);
            if (!st.ok) {
                return makeErrorResponse(http::status::internal_server_error,
                    "Prefix deletion failed: " + st.message, req);
            }
            deleted = pks.size();
            json resp = {{"deleted", deleted}, {"method", "prefix"}, {"prefix", prefix}};
            span.setAttribute("deleted", static_cast<int64_t>(deleted));
            span.setStatus(true);
            return makeResponse(http::status::ok, resp.dump(), req);
        }

        return makeErrorResponse(http::status::bad_request, "Provide either 'pks' array or 'prefix' string", req);
    } catch (const json::exception& e) {
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::bad_request, std::string("Invalid JSON: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.setStatus(false, e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Index Save.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), value(), saveIndex(), makeErrorResponse(), makeResponse(), dump(), std::string().
 */
http::response<http::string_body> VectorApiHandler::handleIndexSave(
    const http::request<http::string_body>& req
) {
    try {
        auto body_json = json::parse(req.body());
        
        // Optional: directory parameter, default to "./data/vector_index"
        std::string directory = body_json.value("directory", "./data/vector_index");
        
        auto status = vector_index_->saveIndex(directory);
        
        if (!status.ok) {
            return makeErrorResponse(http::status::internal_server_error,
                "Failed to save index: " + status.message, req);
        }
        
        json response = {
            {"message", "Vector index saved successfully"},
            {"directory", directory}
        };
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Vector index save error: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Index Load.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), contains(), makeErrorResponse(), loadIndex(), makeResponse(), dump(), std::string().
 */
http::response<http::string_body> VectorApiHandler::handleIndexLoad(
    const http::request<http::string_body>& req
) {
    try {
        auto body_json = json::parse(req.body());
        
        // Required: directory parameter
        if (!body_json.contains("directory")) {
            return makeErrorResponse(http::status::bad_request,
                "Missing required field: directory", req);
        }
        
        std::string directory = body_json["directory"];
        
        auto status = vector_index_->loadIndex(directory);
        
        if (!status.ok) {
            return makeErrorResponse(http::status::internal_server_error,
                "Failed to load index: " + status.message, req);
        }
        
        json response = {
            {"message", "Vector index loaded successfully"},
            {"directory", directory}
        };
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Vector index load error: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Index Config Get.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: getMetric(), getObjectName(), getDimension(), getEfSearch(), getM(), getEfConstruction(), isHnswEnabled(), makeResponse().
 */
http::response<http::string_body> VectorApiHandler::handleIndexConfigGet(
    const http::request<http::string_body>& req
) {
    try {
        std::string metricStr = {};
        if (vector_index_->getMetric() == themis::VectorIndexManager::Metric::L2) {
            metricStr = "L2";
        } else if (vector_index_->getMetric() == themis::VectorIndexManager::Metric::DOT) {
            metricStr = "DOT";
        } else {
            metricStr = "COSINE";
        }
        
        json response = {
            {"objectName", vector_index_->getObjectName()},
            {"dimension", vector_index_->getDimension()},
            {"metric", metricStr},
            {"efSearch", vector_index_->getEfSearch()},
            {"M", vector_index_->getM()},
            {"efConstruction", vector_index_->getEfConstruction()},
            {"hnswEnabled", vector_index_->isHnswEnabled()},
            {"searchBackend", vector_index_->getSearchBackendName()},
            {"advancedSearchEnabled", vector_index_->isAdvancedIndexEnabled()},
#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
            {"fallbackPersistenceSupported", !vector_index_->isAdvancedIndexEnabled()}
#else
            {"fallbackPersistenceSupported", false}
#endif
        };
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const std::exception& e) {
        THEMIS_ERROR("Vector config get error: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Index Config Put.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: json::parse(), body(), contains(), makeErrorResponse(), setEfSearch(), makeResponse(), dump(), std::string().
 */
http::response<http::string_body> VectorApiHandler::handleIndexConfigPut(
    const http::request<http::string_body>& req
) {
    try {
        auto body_json = json::parse(req.body());
        
        // Hot-update efSearch
        if (body_json.contains("efSearch")) {
            int efSearch = body_json["efSearch"];
            if (efSearch < 1 || efSearch > 10000) {
                return makeErrorResponse(http::status::bad_request,
                    "efSearch must be between 1 and 10000", req);
            }
            
            auto status = vector_index_->setEfSearch(efSearch);
            if (!status.ok) {
                return makeErrorResponse(http::status::internal_server_error,
                    "Failed to set efSearch: " + status.message, req);
            }
        }
        
        json response = {
            {"message", "Vector index configuration updated"},
            {"updated_fields", body_json}
        };
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request,
            "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Vector config update error: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Index Stats.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: getMetric(), getObjectName(), getDimension(), getVectorCount(), getEfSearch(), getM(), getEfConstruction(), isHnswEnabled().
 */
http::response<http::string_body> VectorApiHandler::handleIndexStats(
    const http::request<http::string_body>& req
) {
    try {
        std::string metricStr = {};
        if (vector_index_->getMetric() == themis::VectorIndexManager::Metric::L2) {
            metricStr = "L2";
        } else if (vector_index_->getMetric() == themis::VectorIndexManager::Metric::DOT) {
            metricStr = "DOT";
        } else {
            metricStr = "COSINE";
        }
        
        json response = {
            {"objectName", vector_index_->getObjectName()},
            {"dimension", vector_index_->getDimension()},
            {"metric", metricStr},
            {"vectorCount", vector_index_->getVectorCount()},
            {"efSearch", vector_index_->getEfSearch()},
            {"M", vector_index_->getM()},
            {"efConstruction", vector_index_->getEfConstruction()},
            {"hnswEnabled", vector_index_->isHnswEnabled()}
        };
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const std::exception& e) {
        THEMIS_ERROR("Vector stats error: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Incremental Reindex.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: std::string(), target(), find(), substr(), requireAccess(), Tracer::startSpan(), setAttribute(), body().
 */
http::response<http::string_body> VectorApiHandler::handleIncrementalReindex(
    const http::request<http::string_body>& req
) {
    if (auth_) {
        std::string path_only = std::string(req.target());
        auto qpos = path_only.find('?');
        if (qpos != std::string::npos) {
          path_only = path_only.substr(0, qpos);
        }
        if (auto resp = requireAccess(req, "index:write", "vector.incremental-reindex", path_only))
            return *resp;
    }
    auto span = Tracer::startSpan("handleVectorIncrementalReindex");
    span.setAttribute("http.method", "POST");
    span.setAttribute("http.path", "/vector/index/incremental-reindex");

    try {
        float rebuild_threshold = 0.20f;
        std::string vector_field = "embedding";

        if (!req.body().empty()) {
            auto body = json::parse(req.body());
            if (body.contains("rebuild_threshold"))
                rebuild_threshold = body["rebuild_threshold"].get<float>();
            if (body.contains("vector_field"))
                vector_field = body["vector_field"].get<std::string>();
        }

        auto [status, stats] = vector_index_->incrementalReindex(rebuild_threshold, vector_field);

        if (!status.ok) {
            THEMIS_ERROR("Incremental reindex failed: {}", status.message);
            span.setStatus(false, status.message);
            return makeErrorResponse(http::status::internal_server_error, status.message, req);
        }

        json response = {
            {"success",                  true},
            {"added",                    stats.added},
            {"removed",                  stats.removed},
            {"updated",                  stats.updated},
            {"unchanged",                stats.unchanged},
            {"total_scanned",            stats.total_scanned},
            {"full_rebuild_triggered",   stats.full_rebuild_triggered},
            {"vector_count",             vector_index_->getVectorCount()}
        };

        THEMIS_INFO("Incremental reindex: added={} removed={} updated={} unchanged={} scanned={}",
                    stats.added, stats.removed, stats.updated, stats.unchanged, stats.total_scanned);
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const json::exception& e) {
        return makeErrorResponse(http::status::bad_request,
                                 "Invalid JSON: " + std::string(e.what()), req);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Incremental reindex exception: {}", e.what());
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> VectorApiHandler::makeErrorResponse(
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
http::response<http::string_body> VectorApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    applyGovernanceHeaders(req, res);
    res.prepare_payload();
    return res;
}

void VectorApiHandler::applyGovernanceHeaders(
    const http::request<http::string_body>& req,
    http::response<http::string_body>& res
) {
    auto to_lower = [](std::string s) {
        for (auto& c : s) {
            c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };

    std::string path_only = std::string(req.target());
    const auto qpos = path_only.find('?');
    if (qpos != std::string::npos) {
        path_only = path_only.substr(0, qpos);
    }

    std::string classification = "";
    std::string mode = "observe";
    bool encrypt_logs = false;
    for (const auto& h : req) {
        const auto name = h.name_string();
        if (beast::iequals(name, "X-Classification")) {
            classification = to_lower(std::string(h.value()));
        } else if (beast::iequals(name, "X-Governance-Mode")) {
            mode = to_lower(std::string(h.value()));
        } else if (beast::iequals(name, "X-Encrypt-Logs")) {
            const std::string v = to_lower(std::string(h.value()));
            encrypt_logs = (v == "true" || v == "1" || v == "yes");
        }
    }

    if (classification.empty()) {
        if (path_only.rfind("/admin", 0) == 0) {
            classification = "vs-nfd";
        } else {
            classification = "offen";
        }
    }

    if (mode != "observe" && mode != "enforce") {
        mode = "observe";
    }

    std::string ann = (vector_index_ ? std::string("allowed") : std::string("disabled"));
    std::string content_enc = "optional";
    std::string export_perm = "allowed";
    std::string cache_perm = "allowed";
    std::string retention_days = "365";
    std::string redaction = "none";

    if (classification == "geheim") {
        ann = "disabled";
        cache_perm = "disabled";
    } else if (classification == "streng-geheim") {
        ann = "disabled";
        content_enc = "required";
        export_perm = "forbidden";
        cache_perm = "disabled";
        redaction = "strict";
        retention_days = "1095";
    } else if (classification == "vs-nfd") {
        content_enc = "required";
        retention_days = "730";
    }

    const std::string policy_summary =
        "classification=" + classification + ";mode=" + mode + ";encrypt_logs=" +
        (encrypt_logs ? "true" : "false") + ";redaction=" + redaction;

    res.set("X-Themis-Policy", policy_summary);
    res.set("X-Themis-ANN", ann);
    res.set("X-Themis-Content-Enc", content_enc);
    res.set("X-Themis-Export", export_perm);
    res.set("X-Themis-Cache", cache_perm);
    res.set("X-Themis-Retention-Days", retention_days);

    if (mode == "observe" && (classification == "geheim" || classification == "streng-geheim" || classification == "vs-nfd")) {
        res.set("X-Themis-Policy-Warn", "observe-mode: policy applied as warning-only");
    }
}

/**
 * @brief Require Access.
 * @param[in] req Input parameter.
 * @param[in] permission Input parameter.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @return Return value.
 */
std::optional<http::response<http::string_body>> VectorApiHandler::requireAccess(
    const http::request<http::string_body>& req,
    const std::string& permission,
    const std::string& /*resource*/,
    const std::string& /*path*/,
    AuthContext* auth_context)
{
    if (!auth_ || !auth_->isEnabled()) {
        return std::nullopt;
    }

    // GAP-001: Enforce scope-based authorization (CWE-862).
    // Extract Bearer token and use auth_->authorize() to check the required
    // permission scope, replacing the previous stub that granted access to any
    // authenticated user without checking their role.
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return makeErrorResponse(http::status::unauthorized, "Authentication required", req);
    }

    auto token = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    if (!token) {
        return makeErrorResponse(http::status::unauthorized, "Invalid authorization header", req);
    }

    auto ar = auth_->authorize(*token, permission);
    if (!ar.authorized) {
        return makeErrorResponse(http::status::forbidden,
                                 "Insufficient permissions for scope: " + permission, req);
    }

    if (auth_context) {
        auth_context->user_id = ar.user_id;
        auth_context->tenant_id = ar.tenant_id;
        auth_context->roles = ar.groups;
        auth_context->credential_revision_handle =
            ar.credential_revision_handle;
    }
    return std::nullopt;
}

AuthContext VectorApiHandler::extractAuthContext(const http::request<http::string_body>& req) const {
    AuthContext ctx;
    
    // Extract from Authorization header
    const auto auth_header = req[http::field::authorization];
    if (!auth_header.empty()) {
        std::string auth_value(auth_header.data(),auth_header.size());
        // Simple extraction - in real impl, parse JWT or other tokens
        // For now, just extract basic info from headers
    }
    
    // Extract from custom headers
    auto user_id_header = req.find("X-User-ID");
    if (user_id_header != req.end()) {
        ctx.user_id = std::string(user_id_header->value());
    }
    
    auto tenant_id_header = req.find("X-Tenant-ID");
    if (tenant_id_header != req.end()) {
        ctx.tenant_id = std::string(tenant_id_header->value());
    }
    
    return ctx;
}

} // namespace server
} // namespace themis

