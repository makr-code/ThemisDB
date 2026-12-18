// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"
#include "server/excerpt_entity_repository.h"

#include <boost/beast/http.hpp>
#include <memory>

namespace themis {

class TransactionManager;

namespace server {

/**
 * @brief Trusted in-process adapter for the bounded Excerpt entity repository.
 * @note Repository fences end before the returned response is transmitted.
 *       Callers must not expose it over a network without independent,
 *       revocation-safe disclosure authorization. HttpServer currently
 *       rejects these routes before invoking this adapter.
 */
class ExcerptEntityApiHandler {
public:
    ExcerptEntityApiHandler(
        std::shared_ptr<TransactionManager> transactions,
        std::shared_ptr<AuthMiddleware> auth,
        PolicyEngine* policies,
        TenantManager* tenants);

    /**
     * @brief Authenticate and execute an Excerpt entity operation.
     * @param req Request with bearer identity, tenant and operation data.
     * @return Operation response, or an explicit authentication, authorization,
     *         validation, availability or repository error.
     * @note The response is not authorized for asynchronous network disclosure.
     */
    [[nodiscard]] boost::beast::http::response<boost::beast::http::string_body>
    handle(const boost::beast::http::request<boost::beast::http::string_body>& req);

private:
    std::shared_ptr<AuthMiddleware> auth_;
    std::shared_ptr<TenantEntityOperationService> operations_;
    std::unique_ptr<TrustedExcerptEntityRepository> repository_;
};

} // namespace server
} // namespace themis
