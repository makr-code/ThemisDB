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
 * @brief HTTP ingress for the bounded Excerpt entity base/profile repository.
 * @note This handler authenticates bearer/tenant context and delegates mutation,
 *       read and idempotency resolution to TrustedExcerptEntityRepository.
 *       It is not evidence ingestion, source admission or a legacy Wiki route.
 */
class ExcerptEntityApiHandler {
public:
    ExcerptEntityApiHandler(
        std::shared_ptr<TransactionManager> transactions,
        std::shared_ptr<AuthMiddleware> auth,
        PolicyEngine* policies,
        TenantManager* tenants);

    [[nodiscard]] boost::beast::http::response<boost::beast::http::string_body>
    handle(const boost::beast::http::request<boost::beast::http::string_body>& req);

private:
    std::shared_ptr<AuthMiddleware> auth_;
    std::shared_ptr<TenantEntityOperationService> operations_;
    std::unique_ptr<TrustedExcerptEntityRepository> repository_;
};

} // namespace server
} // namespace themis
