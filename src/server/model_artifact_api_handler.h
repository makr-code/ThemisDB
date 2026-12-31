/**
 * @file model_artifact_api_handler.h
 * @brief Internal HTTP adapter for tenant-scoped Analytics artifacts and run metadata.
 */
#pragma once

#include "analytics/model_artifact_store.h"
#include "server/auth_middleware.h"
#include "utils/audit_logger.h"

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
     * @param purge_min_retention_ms Server-owned minimum tombstone retention for physical
     *        purge; must be positive and cannot be overridden by a request body.
     * @param audit_logger Optional audit sink; lifecycle decisions are logged when present.
     * @param verify_dataset_snapshots When true, training-run creation requires a
     *        non-empty tenant-bound collection to be captured from one RocksDB snapshot;
     *        verification failures reject the request.
     * @throws std::invalid_argument if the storage is unavailable or a limit is not positive.
     * @note This adapter derives tenant scope only from an authorized token result. The
     *       lifecycle store admits only trained AutoML and fitted forecast snapshots;
     *       publication does not automatically activate the in-memory serving registry.
     *       Physical purge requires the separate `analytics:artifacts:purge` scope.
     */
    ModelArtifactApiHandler(
        std::shared_ptr<themis::RocksDBWrapper> storage,
        std::shared_ptr<::themis::AuthMiddleware> auth,
        uint64_t max_payload_bytes,
        std::size_t max_page_size,
        int64_t purge_min_retention_ms,
        std::shared_ptr<::themis::utils::AuditLogger> audit_logger = nullptr,
        bool verify_dataset_snapshots = false);

    /**
     * @brief Handles authenticated artifact, alias, or training-run list requests.
     * @param req HTTP request; item identifiers use URL-unreserved ASCII segments and PUT
     *        bodies must use application/octet-stream.
     * @return JSON metadata/list response, verified binary payload, or an explicit HTTP error.
     * @note Payload transfer is buffered by Beast and bounded by max_payload_bytes. A list
     *       cursor is opaque and must be reused only with the same authenticated tenant.
     *       Training-run revision references are explicitly marked with the active
     *       server snapshot-verification policy.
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
        std::string& actor_id,
        http::response<http::string_body>& error) const;

    [[nodiscard]] bool auditLifecycleEvent(
        ::themis::utils::SecurityEventType event_type,
        const std::string& actor_id,
        const std::string& resource,
        const nlohmann::json& details) const;

    std::shared_ptr<::themis::AuthMiddleware> auth_;
    std::shared_ptr<::themis::utils::AuditLogger> audit_logger_;
    themisdb::analytics::ModelArtifactStore store_;
    uint64_t max_payload_bytes_;
    std::size_t max_page_size_;
    int64_t purge_min_retention_ms_;
    bool verify_dataset_snapshots_;
};

} // namespace themis::server
