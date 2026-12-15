// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/disclosure_lease.h"
#include "server/auth_middleware.h"

#include <boost/beast/http.hpp>
#include <memory>

namespace beast = boost::beast;
namespace http = beast::http;

namespace themis::server {

/**
 * @brief HTTP handler for four Excerpt disclosure operations.
 * @note Every operation performs central revalidation before materialization,
 *       holds a revocation-safe lease across response completion, and performs
 *       a final revalidation. Missing providers fail closed with HTTP 503.
 */
class ExcerptDisclosureApiHandler {
public:
    ExcerptDisclosureApiHandler(
        std::shared_ptr<AuthMiddleware> auth,
        themis::excerpt::DisclosureLeaseManager* leases,
        themis::excerpt::IDisclosureMaterializer* materializer = nullptr) noexcept;

    /// @brief Read and revalidate an Excerpt entity before disclosure.
    /// @param req HTTP request containing authenticated bearer credential and
    ///        entity/binding/source selectors.
    /// @return 200 only after central revalidation; 400 for invalid selectors
    ///         or revisions, 401/403/503 for authentication/authorization or
    ///         unavailable revalidation.
    http::response<http::string_body> handleEntityGet(
        const http::request<http::string_body>& req);
    /// @brief Read and revalidate an Excerpt draft before materialization.
    /// @param req HTTP request with trusted authentication and selectors.
    /// @return 200 or a redacted 401/403/503 failure.
    http::response<http::string_body> handleDraftGet(
        const http::request<http::string_body>& req);
    /// @brief Read and revalidate an Excerpt synthesis before materialization.
    /// @param req HTTP request with trusted authentication and selectors.
    /// @return 200 or a redacted 401/403/503 failure.
    http::response<http::string_body> handleSynthesisGet(
        const http::request<http::string_body>& req);
    /// @brief Materialize disclosed Excerpt bytes under a held final lease.
    /// @param req HTTP POST with trusted authentication and selectors.
    /// @return 200 only after acquisition and final revalidation; 401/403/503
    ///         otherwise and never exposes source content on failure.
    http::response<http::string_body> handleDisclosurePost(
        const http::request<http::string_body>& req);

private:
    http::response<http::string_body> handle(
        const http::request<http::string_body>& req,
        std::string_view operation);

    std::shared_ptr<AuthMiddleware> auth_;
    themis::excerpt::DisclosureLeaseManager* leases_;
    themis::excerpt::IDisclosureMaterializer* materializer_;
};

} // namespace themis::server
