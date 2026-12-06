/**
 * @file model_artifact_api_handler.h
 * @brief Internal HTTP adapter for tenant-scoped Analytics artifacts and run metadata.
 */
#pragma once

#include "analytics/model_artifact_store.h"
#include "server/auth_middleware.h"

#include <boost/beast/http.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace themis::server {

namespace http = boost::beast::http;

class ModelArtifactApiHandler final {
public:
    /**
     * @brief Creates a bounded adapter over the Analytics artifact store.
     * @param storage Shared owner of an already-open RocksDB wrapper.
     * @param auth Authentication middleware; requests fail closed if it is absent or disabled.
     * @param max_payload_bytes Maximum request and response payload size; must be positive.
     * @param max_page_size Maximum number of artifact or training-run summaries returned by
     *        one list request; must be positive.
     * @throws std::invalid_argument if the storage is unavailable or a limit is zero.
     * @note This adapter derives tenant scope only from an authorized token result. It does
     *       not validate model serialization formats or make stored bytes serveable.
     */
    ModelArtifactApiHandler(
        std::shared_ptr<themis::RocksDBWrapper> storage,
        std::shared_ptr<::themis::AuthMiddleware> auth,
        uint64_t max_payload_bytes,
        std::size_t max_page_size);

    /**
     * @brief Handles authenticated artifact, alias, or training-run list requests.
     * @param req HTTP request; item identifiers use URL-unreserved ASCII segments and PUT
     *        bodies must use application/octet-stream.
     * @return JSON metadata/list response, verified binary payload, or an explicit HTTP error.
     * @note Payload transfer is buffered by Beast and bounded by max_payload_bytes. A list
     *       cursor is opaque and must be reused only with the same authenticated tenant.
     *       Training-run revision references are explicitly reported as unverified.
     */
    [[nodiscard]] http::response<http::string_body> handle(
        const http::request<http::string_body>& req);

private:
    [[nodiscard]] http::response<http::string_body> makeResponse(
        http::status status,
        const std::string& body,
        const http::request<http::string_body>& req) const;

    [[nodiscard]] http::response<http::string_body> makeErrorResponse(
        http::status status,
        const std::string& message,
        const http::request<http::string_body>& req) const;

    [[nodiscard]] bool resolveTenant(
        const http::request<http::string_body>& req,
        std::string_view required_scope,
        std::string& tenant_id,
        http::response<http::string_body>& error) const;

    std::shared_ptr<::themis::AuthMiddleware> auth_;
    themisdb::analytics::ModelArtifactStore store_;
    uint64_t max_payload_bytes_;
    std::size_t max_page_size_;
};

} // namespace themis::server
