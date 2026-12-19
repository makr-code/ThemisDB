/**
 * @file vector_api_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once
#include "server/auth_middleware.h"
#include "server/scoped_vector_writer_registry.h"
#include "query/request_context.h"

#include <memory>
#include <string>
#include <boost/beast/http.hpp>
#include <nlohmann/json.hpp>

namespace themis {

// Forward declarations
class RocksDBWrapper;
class SecondaryIndexManager;
class VectorIndexManager;
class FieldEncryption;
class KeyProvider;
class AuthMiddleware;
class PolicyEngine;

namespace server {

namespace beast = boost::beast;
namespace http = beast::http;

struct AuthContext {
    std::string user_id;
    std::string tenant_id;
    std::vector<std::string> roles;
    std::map<std::string, std::string> attributes;
    std::string credential_revision_handle;
};

class VectorApiHandler {
public:
    VectorApiHandler(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<VectorIndexManager> vector_index,
        std::shared_ptr<::themis::AuthMiddleware> auth,
        std::shared_ptr<FieldEncryption> field_encryption = nullptr,
        std::shared_ptr<KeyProvider> key_provider = nullptr,
        std::shared_ptr<SecondaryIndexManager> secondary_index = nullptr
    );

    /**
     * @brief Configure exact scoped-writer and policy authority.
     * @param registry Process-owned exact writer registry. The host keeps this
     *        owner alive through all admitted requests.
     * @param policy_engine Borrowed policy authority that outlives the handler.
     * @param entity_tenant_id Server-configured tenant; client headers do not
     *        participate in this identity decision.
     * @note Missing or invalid context makes every writer route fail closed.
     *       Concurrent calls are safe while the registry and policy owner remain
     *       alive; configuration is intended to happen before server start.
     */
    void setScopedVectorWriterContext(
        std::shared_ptr<ScopedVectorWriterRegistry> registry,
        PolicyEngine* policy_engine,
        std::string entity_tenant_id);

    /**
     * @brief Search nearest neighbors, optionally using cursor pagination.
     * @param[in] req Borrowed HTTP request with a JSON numeric array `vector`
     * matching the index dimension and optional positive `k` (default 10).
     * Optional `filter` is a flat object of indexed scalar field/equality pairs.
     * All predicates are combined with AND and evaluated as a secondary-index
     * prefilter before ANN. `use_cursor` enables pagination with an offset
     * `cursor`.
     * @return HTTP 200 with `results`, `k`, and `count`, or cursor-mode `items`,
     * `batch_size`, `has_more`, and optional `next_cursor`. Every successful
     * body identifies `complete`, `backend`, and `fallback`; incomplete ANN or
     * top-k selection returns HTTP 206 with `incomplete_reason`. HTTP 400 for invalid
     * input, including a supplied `model_id` or null, scalar, array, or
     * invalid `filter` shapes/values, or unavailable filter indexes;
     * authorization/policy errors and index failures retain their error responses.
     * @note Omitting `filter` or supplying `{}` performs the same unfiltered
     * search, including on subsequent cursor pages. Nonempty filters require
     * the configured vector manager to be constructed with a
     * `SecondaryIndexManager`; caller filters are query restrictions and are not
     * authorization. Without `model_id`, model identity is not checked either.
     */
    http::response<http::string_body> handleSearch(const http::request<http::string_body>& req);

    /**
     * @brief Search nearest neighbors under a cooperative request deadline/cancellation context.
     * @param[in] req Borrowed HTTP request; same contract as the single-argument overload.
     * @param[in] request Server-derived absolute deadline and optional cancellation state.
     * It is never derived from request headers or body. A context without a deadline
     * (timeout 0) is unbounded. Not retained after return.
     * @return Same responses as the single-argument overload, except HTTP 504 with an
     * error body and no results when @p request stops before or during the search, or
     * while results are sliced/serialized. Partial output is discarded.
     * @note The context is polled by VectorIndexManager::searchKnn (cache/storage scans
     * poll; synchronous ANN backend calls are checkpoint-only) and between result
     * serialization steps. Client-disconnect cancellation is NOT observed: dispatch is
     * synchronous, so a disconnect cannot be seen concurrently by this handler.
     * Validation, authorization and policy checks precede the search and keep their statuses.
     */
    http::response<http::string_body> handleSearch(
        const http::request<http::string_body>& req,
        const ::themis::query::RequestContext& request);

    /**
     * @brief Insert vectors into an authorized configured scoped manager.
     * @param[in] req Borrowed request requiring `collection`; optional
     * `logical_index_name` must exactly match that configured binding.
     * `model_id` is unsupported at request, item and item `fields` levels.
     * @return HTTP 400 when `model_id` is present; HTTP 500 on metadata
     * encryption or manager batch failure. Individual invalid items are
     * counted as errors; accepted items are committed together.
     * @note Encryption schema/read/key failures occur before the batch write.
     * A post-commit publication failure may still leave the writes durable and
     * invalidates the manager. Unknown or mismatched scopes fail closed and no
     * global manager fallback is attempted. Other managers and raw writers are
     * not fenced.
     */
    http::response<http::string_body> handleBatchInsert(const http::request<http::string_body>& req);

    /**
     * @brief Handle Delete By Filter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleDeleteByFilter(const http::request<http::string_body>& req);

    /**
     * @brief Handle Index Save.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleIndexSave(const http::request<http::string_body>& req);

    /**
     * @brief Handle Index Load.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleIndexLoad(const http::request<http::string_body>& req);

    /**
     * @brief Handle Index Config Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleIndexConfigGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Index Config Put.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleIndexConfigPut(const http::request<http::string_body>& req);

    /**
     * @brief Handle Index Stats.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleIndexStats(const http::request<http::string_body>& req);

    /**
     * @brief Handle Incremental Reindex.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleIncrementalReindex(const http::request<http::string_body>& req);

private:
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<VectorIndexManager> vector_index_;
    std::shared_ptr<::themis::AuthMiddleware> auth_;
    std::shared_ptr<FieldEncryption> field_encryption_;
    std::shared_ptr<KeyProvider> key_provider_;
    std::shared_ptr<SecondaryIndexManager> secondary_index_;
    std::shared_ptr<ScopedVectorWriterRegistry> scoped_vector_writer_registry_;
    PolicyEngine* policy_engine_{nullptr};
    std::string entity_tenant_id_;

    // Helper methods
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

    /**
     * @brief Apply Governance Headers.
     * @param[in] req Input parameter.
     * @param[in,out] res Input/output parameter.
     */
    void applyGovernanceHeaders(
        const http::request<http::string_body>& req,
        http::response<http::string_body>& res);
    
    /**
     * @brief Require Access.
     * @param[in] req Input parameter.
     * @param[in] permission Input parameter.
     * @param[in] resource Input parameter.
     * @param[in] path Input parameter.
     * @return Return value.
     */
    std::optional<http::response<http::string_body>> requireAccess(
        const http::request<http::string_body>& req,
        const std::string& permission,
        const std::string& resource,
        const std::string& path,
        AuthContext* auth_context = nullptr);
    
    /**
     * @brief Extract Auth Context.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    AuthContext extractAuthContext(const http::request<http::string_body>& req) const;
};

} // namespace server
} // namespace themis
