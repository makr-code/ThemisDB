/**
 * @file content_api_handler.h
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

#include <memory>
#include <optional>
#include <string>
#include <boost/beast/http.hpp>

namespace beast = boost::beast;
namespace http = beast::http;
#include <nlohmann/json.hpp>

namespace themis {

// Forward declarations
class RocksDBWrapper;
class SecondaryIndexManager;
class VectorIndexManager;
class PolicyEngine;

namespace content {
class ContentManager;
class ContentProcessor;
}

namespace server {

/**
 * @brief Sole-tenant authorization configuration for content read selection.
 */
struct ContentApiConfig {
    /** @brief The sole tenant that may access this dedicated database. */
    std::string tenant_id;
    /**
     * @brief Explicitly permit unauthenticated reads in a trusted local single-tenant deployment.
     * @note No caller-selected identity is accepted in this mode.
     */
    bool trusted_single_tenant_mode = false;
};

class ContentApiHandler {
public:
    /**
     * @brief Constructs the content handler and its full-text authorization boundary.
     * @param storage Borrowed-shared storage owner used by content operations.
     * @param content_manager Optional content manager.
     * @param content_processor Optional content processor.
     * @param auth Optional authentication middleware; disabled or absent auth is
     *        denied unless trusted single-tenant mode is explicitly configured.
     * @param secondary_index Optional secondary-index provider.
     * @param vector_index Optional vector-index provider.
     * @param config Sole-tenant policy for table-selecting full-text reads.
     * @param policy_engine Borrowed exact collection-policy provider; it must
     *        outlive this handler. Null fails authenticated requests closed.
     */
    ContentApiHandler(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<content::ContentManager> content_manager,
        std::shared_ptr<content::ContentProcessor> content_processor,
        std::shared_ptr<themis::AuthMiddleware> auth,
        std::shared_ptr<SecondaryIndexManager> secondary_index,
        std::shared_ptr<VectorIndexManager> vector_index,
        ContentApiConfig config = {},
        PolicyEngine* policy_engine = nullptr
    );

    /**
     * @brief Handle Import.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleImport(const http::request<http::string_body>& req);

    /**
     * @brief Handle Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Get Blob.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleGetBlob(const http::request<http::string_body>& req);

    /**
     * @brief Handle Get Chunks.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleGetChunks(const http::request<http::string_body>& req);

    /**
     * @brief Performs unbounded graph-expanded vector search for legacy callers.
     * @param[in] req HTTP request containing query, top-k, expansion, and filter fields.
     * @return JSON results, a validation/backend error response, or a successful empty result.
     */
    http::response<http::string_body> handleHybridSearch(const http::request<http::string_body>& req);

    /**
     * @brief Performs graph-expanded vector search with cooperative deadline/cancellation.
     * @param[in] req HTTP request containing query, top-k, expansion, and filter fields.
     * @param[in] request Absolute deadline and cancellation state propagated to retrieval.
     * @return JSON results on success; HTTP 504 without partial results when stopped.
     * @note Embedding, graph neighbor/Dijkstra reads, whitelist scans, and sorting are
     *       checkpoint-only; no work continues after this synchronous handler returns.
     */
    http::response<http::string_body> handleHybridSearch(
        const http::request<http::string_body>& req,
        const ::themis::query::RequestContext& request);

    /**
     * @brief Performs an unbounded text/vector fusion search for legacy callers.
     * @param[in] req HTTP request containing table and text/vector query fields.
     * @return Fused JSON results or a validation/backend error response.
     */
    http::response<http::string_body> handleFusionSearch(const http::request<http::string_body>& req);

    /**
     * @brief Performs text/vector fusion search under a cooperative request stop context.
     * @param[in] req HTTP request containing table and text/vector query fields.
     * @param[in] request Deadline/cancellation source propagated to BM25 and KNN stages.
     * @return Fused results on success; HTTP 504 without partial output when stopped.
     * @note Synchronous storage reads, ANN calls, and sorting are checkpoint-only.
     */
    http::response<http::string_body> handleFusionSearch(
        const http::request<http::string_body>& req,
        const ::themis::query::RequestContext& request);

    /**
     * @brief Performs an unbounded BM25 full-text search for legacy callers.
     * @param[in] req HTTP request containing table, column, query, and optional limit.
     * @return JSON results, a validation/index error, or a backend error response.
     */
    http::response<http::string_body> handleFulltextSearch(const http::request<http::string_body>& req);

    /**
     * @brief Performs BM25 full-text search with a cooperative request stop context.
     * @param[in] req HTTP request containing table, column, query, and optional limit.
     * @param[in] request Deadline/cancellation source propagated through index retrieval.
     * @return JSON results on success; HTTP 504 with no partial results when stopped.
     * @note Synchronous storage reads and result sorting are checkpoint-only; no
     *       work continues after this synchronous handler returns.
     */
    http::response<http::string_body> handleFulltextSearch(
        const http::request<http::string_body>& req,
        const ::themis::query::RequestContext& request);

    /**
     * @brief Handle Config Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleConfigGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Config Put.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleConfigPut(const http::request<http::string_body>& req);

    /**
     * @brief Handle Content Filter Schema Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleContentFilterSchemaGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Content Filter Schema Put.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleContentFilterSchemaPut(const http::request<http::string_body>& req);

    /**
     * @brief Handle Edge Weight Config Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleEdgeWeightConfigGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Edge Weight Config Put.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleEdgeWeightConfigPut(const http::request<http::string_body>& req);

    /**
     * @brief Handle Encryption Schema Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleEncryptionSchemaGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Encryption Schema Put.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleEncryptionSchemaPut(const http::request<http::string_body>& req);

private:
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<content::ContentManager> content_manager_;
    std::shared_ptr<content::ContentProcessor> content_processor_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    std::shared_ptr<SecondaryIndexManager> secondary_index_;
    std::shared_ptr<VectorIndexManager> vector_index_;
    ContentApiConfig config_;
    PolicyEngine* policy_engine_ = nullptr;

    /**
     * @brief Authorize full-text table selection before index metadata or data access.
     * @param req HTTP request containing a provider-verified credential, when enabled.
     * @param collection Server-validated logical collection selected by the request.
     * @return Empty on success; otherwise an HTTP denial response.
     * @note Auth-disabled operation requires explicit trusted single-tenant mode and
     *       never derives identity from headers or request JSON. Authenticated
     *       operation additionally requires a nonempty matching configured tenant
     *       and an exact `collection:<table>`/`read` PolicyEngine grant.
     */
    std::optional<http::response<http::string_body>> requireFulltextReadAccess(
        const http::request<http::string_body>& req,
        const std::string& collection);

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
};

} // namespace server
} // namespace themis
