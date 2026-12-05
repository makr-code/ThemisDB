/**
 * @file query_api_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once
#include "server/auth_middleware.h"
#include "query/request_context.h"
#include "security/query_masking_policy.h"

#include <memory>
#include <mutex>
#include <string>
#include <optional>
#include <atomic>
#include <boost/beast/http.hpp>
#include <nlohmann/json.hpp>

namespace themis {

// Forward declarations
class RocksDBWrapper;
class SecondaryIndexManager;
class GraphIndexManager;
class LLMInteractionStore;
class SemanticCache;
class FieldEncryption;
class KeyProvider;
class AuthMiddleware;
class StatisticsCollector;

namespace metadata {
class IndexRecommender;
} // namespace metadata

namespace prompt_engineering {
class PromptManager;
}

namespace security {
class PKIKeyProvider;
}

class PolicyEngine;

// Config flags forwarded from HttpServer; use booleans to avoid circular include

namespace server {

namespace beast = boost::beast;
namespace http = beast::http;

class QueryApiHandler {
public:
    /**
     * @brief Construct a query handler with an immutable server-side scan cap.
     * @param full_scan_entry_limit Maximum entries per standard non-full-text
     *        single-FOR fallback scan, or 0 for unlimited. Request contexts can
     *        only tighten this limit. Other query paths are not bounded.
     * @param tenant_id Sole tenant owning the database for authenticated queries.
     * @param trusted_single_tenant_mode Explicit development-only mode that permits
     *        unauthenticated direct-handler construction. It provides no isolation.
     * @param policy_engine Optional exact collection policy engine. When
     *        authentication is enabled, collection policy is required.
     * @note The limit is fixed for the handler lifetime and safe for concurrent reads.
     */
    QueryApiHandler(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<SecondaryIndexManager> secondary_index,
        std::shared_ptr<GraphIndexManager> graph_index,
        std::shared_ptr<FieldEncryption> field_encryption,
        std::shared_ptr<KeyProvider> key_provider,
        std::shared_ptr<SemanticCache> semantic_cache,
        std::shared_ptr<LLMInteractionStore> llm_store,
        std::shared_ptr<themis::prompt_engineering::PromptManager> prompt_manager,
        std::shared_ptr<::themis::AuthMiddleware> auth,
        bool feature_llm_query_enhancement,
        bool feature_llm_store,
        size_t full_scan_entry_limit = 0,
        size_t max_rows = 0,
        size_t max_memory_bytes = 0,
        std::string tenant_id = {},
        bool trusted_single_tenant_mode = true,
        themis::PolicyEngine* policy_engine = nullptr
    );

    /// @brief Handle a structured query using the legacy unbounded execution path.
    /// @param req The validated HTTP query request.
    /// @return HTTP response; validation and query errors retain their existing statuses.
    http::response<http::string_body> handleQuery(const http::request<http::string_body>& req);

    /**
     * @brief Handle a structured query with server-owned deadline and cancellation.
     * @param req The validated HTTP query request; an optional body `timeout_ms`
     *        may impose a stricter per-query bound but cannot extend `request`.
     * @param request Server-derived deadline and cancellation context. Borrowed probe
     *        state must remain valid until this synchronous call returns.
     * @return HTTP 504 when the server deadline/cancellation is observed, HTTP 408
     *         when the stricter body timeout expires first, or the normal query response.
     * @note Full-scan fallback execution polls cooperatively and discards partial
     *       results. Other indexed backend operations are checked at their boundaries
     *       and may overrun until the synchronous operation returns.
     */
    http::response<http::string_body> handleQuery(
        const http::request<http::string_body>& req,
        const ::themis::query::RequestContext& request
    );

    /**
     * @brief Handle Query Aql.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleQueryAql(const http::request<http::string_body>& req);

    /**
     * @brief Execute AQL with the server-derived request deadline and cancellation.
     * @param req HTTP request; any body timeout remains an additional, stricter limit.
     * @param request Server-owned deadline/cancellation context; caller input cannot
     *        extend it, and borrowed cancellation state must remain valid until return.
     *        Its optional full-scan entry limit applies only to the standard
     *        non-full-text single-FOR fallback scan, not the whole request.
     * @return HTTP response; observed request stops return 504 with partial results
     *         discarded, while the existing body timeout continues to return 408.
     * @note Execution is cooperative. In-flight synchronous stages and client
     *       disconnects during synchronous dispatch cannot be interrupted.
     */
    http::response<http::string_body> handleQueryAql(
        const http::request<http::string_body>& req,
        const ::themis::query::RequestContext& request
    );

    /**
     * @brief Handle Query Enhanced.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleQueryEnhanced(const http::request<http::string_body>& req);

    /**
     * @brief Handle Query Stream Sse.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleQueryStreamSse(const http::request<http::string_body>& req);

    void setStatisticsCollector(StatisticsCollector* sc) noexcept {
        stats_collector_.store(sc, std::memory_order_release);
    }

    void setIndexRecommender(metadata::IndexRecommender* rec) noexcept {
        index_recommender_.store(rec, std::memory_order_release);
    }

    void setQueryMaskingPolicy(
        std::shared_ptr<security::QueryMaskingPolicy> policy) noexcept {
        std::atomic_store_explicit(&masking_policy_, std::move(policy), std::memory_order_release);
    }

private:
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<SecondaryIndexManager> secondary_index_;
    std::shared_ptr<GraphIndexManager> graph_index_;
    std::shared_ptr<FieldEncryption> field_encryption_;
    std::shared_ptr<KeyProvider> key_provider_;
    std::shared_ptr<SemanticCache> semantic_cache_;
    std::shared_ptr<LLMInteractionStore> llm_store_;
    std::shared_ptr<themis::prompt_engineering::PromptManager> prompt_manager_;
    std::shared_ptr<::themis::AuthMiddleware> auth_;
    std::string tenant_id_;
    bool trusted_single_tenant_mode_{true};
    themis::PolicyEngine* policy_engine_{nullptr};
    bool feature_llm_query_enhancement_{false};
    bool feature_llm_store_{false};
    const size_t full_scan_entry_limit_;
    const size_t max_rows_;
    const size_t max_memory_bytes_;
    std::atomic<metadata::IndexRecommender*> index_recommender_{nullptr};    ///< Optional; non-owning
    std::atomic<StatisticsCollector*> stats_collector_{nullptr};   ///< Optional; non-owning
    std::shared_ptr<security::QueryMaskingPolicy> masking_policy_;  ///< Optional PII masking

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
    
    // Authorization helper
    /**
     * @brief Require Access.
     * @param[in] req Input parameter.
     * @param[in] permission Input parameter.
     * @param[in] resource_type Input parameter.
     * @param[in] resource_id Identifier of the resource.
     * @return Return value.
     */
    std::optional<http::response<http::string_body>> requireAccess(
        const http::request<http::string_body>& req,
        const std::string& permission,
        const std::string& resource_type,
        const std::string& resource_id);

    // Auth context extraction
    struct AuthContext {
        std::string user_id;
        std::string tenant_id;
        std::vector<std::string> groups;
    };

    /**
     * @brief Require a verified database tenant and exact collection policy.
     * @param req HTTP request whose Authorization header supplies the identity.
     * @param action Read/query action to authorize.
     * @param collection Collection/table name resolved by the query parser.
     * @param context Receives the verified user, tenant and groups.
     * @return HTTP denial before query execution, or no value when permitted.
     * @note Authentication-disabled direct-handler construction is allowed only
     *       through the constructor's explicit trusted-single-tenant mode.
     */
    std::optional<http::response<http::string_body>> requireTenantAndCollectionAccess(
        const http::request<http::string_body>& req,
        std::string_view action,
        const std::string& collection,
        AuthContext& context);
    /**
     * @brief Extract Auth Context.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    AuthContext extractAuthContext(const http::request<http::string_body>& req);

    /**
     * @brief Apply Masking.
     * @param[in] entities Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    nlohmann::json applyMasking(
        const nlohmann::json& entities,
        const http::request<http::string_body>& req);
};

} // namespace server
} // namespace themis
