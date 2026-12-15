// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "server/excerpt_publication_store.h"
#include "server/auth_middleware.h"

#include <boost/beast/http.hpp>
#include <memory>

namespace themis::server {

namespace http = boost::beast::http;

/**
 * @brief Host HTTP adapter for reviewed Excerpt publication records.
 * @note No default producer/store is created. The handler performs bearer
 *       authorization and delegates atomic review/publication decisions to
 *       ExcerptPublicationStore.
 */
class ExcerptPublicationApiHandler {
public:
    ExcerptPublicationApiHandler(
        std::shared_ptr<AuthMiddleware> auth,
        ExcerptPublicationStore* store) noexcept;

    [[nodiscard]] http::response<http::string_body> handleGet(
        const http::request<http::string_body>& req);

    [[nodiscard]] http::response<http::string_body> handlePost(
        const http::request<http::string_body>& req);

private:
    std::shared_ptr<AuthMiddleware> auth_;
    ExcerptPublicationStore* store_;
};

} // namespace themis::server
