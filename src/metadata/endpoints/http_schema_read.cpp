/**
 * @file http_schema_read.cpp
 * @brief Metadata-owned HTTP adapter for the canonical schema read.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_read_endpoints.h"

#include "metadata/schema_read_operation.h"
#include "server/auth_middleware.h"
#include "server/http_server.h"

#include <optional>
#include <stdexcept>
#include <utility>

namespace themis::metadata {
namespace {

using Response = api::HttpStringResponse;
using Request = api::HttpStringRequest;

Response errorResponse(
    const Request& request, boost::beast::http::status status,
    std::string message) {
    Response response{status, request.version()};
    response.set(boost::beast::http::field::server, "ThemisDB");
    response.set(boost::beast::http::field::content_type, "application/json");
    response.keep_alive(request.keep_alive());
    response.body() = nlohmann::json{
        {"status", "error"}, {"message", std::move(message)}}.dump();
    response.prepare_payload();
    return response;
}

Response mapOutcome(const Request& request, const SchemaReadOutcome& outcome) {
    if (outcome.succeeded()) {
        Response response{
            boost::beast::http::status::ok, request.version()};
        response.set(boost::beast::http::field::server, "ThemisDB");
        response.set(boost::beast::http::field::content_type, "application/json");
        response.keep_alive(request.keep_alive());
        response.body() = outcome.result->value.dump(2);
        response.prepare_payload();
        return response;
    }

    const auto& error = *outcome.error;
    using boost::beast::http::status;
    switch (error.code) {
        case SchemaReadErrorCode::invalid_request:
            return errorResponse(request, status::bad_request, error.message);
        case SchemaReadErrorCode::unauthorized:
        case SchemaReadErrorCode::cancelled:
            return errorResponse(request, status::unauthorized, error.message);
        case SchemaReadErrorCode::forbidden:
            return errorResponse(request, status::forbidden, error.message);
        case SchemaReadErrorCode::not_found:
            return errorResponse(request, status::not_found, error.message);
        case SchemaReadErrorCode::unavailable:
            return errorResponse(request, status::service_unavailable, error.message);
        case SchemaReadErrorCode::deadline_exceeded:
            return errorResponse(request, status::request_timeout, error.message);
        case SchemaReadErrorCode::backend_failure:
            return errorResponse(
                request, status::internal_server_error,
                "Failed to retrieve schema");
    }
    return errorResponse(
        request, status::internal_server_error, "Failed to retrieve schema");
}

} // namespace

void registerSchemaReadHttpEndpoint(
    server::HttpServer& server,
    std::shared_ptr<SchemaReadOperation> operation,
    std::shared_ptr<AuthMiddleware> auth,
    std::string database_tenant_id) {
    if (!auth) {
        throw std::invalid_argument(
            "Schema read HTTP registration requires an auth provider");
    }

    server.registerHttpEndpoint({
        "metadata",
        "schema.read.full",
        "v1",
        boost::beast::http::verb::get,
        "/api/v1/schema",
        "schema:read",
        "*",
        [operation, auth, database_tenant_id =
             std::move(database_tenant_id)](const Request& request) -> Response {
            if (!auth->isEnabled()) {
                return errorResponse(
                    request, boost::beast::http::status::unauthorized,
                    "Metadata authorization requires enabled authentication");
            }
            const auto authorization = request.find(
                boost::beast::http::field::authorization);
            if (authorization == request.end()) {
                return errorResponse(
                    request, boost::beast::http::status::unauthorized,
                    "Missing Authorization header");
            }
            const auto token = AuthMiddleware::extractBearerToken(
                std::string_view(
                    authorization->value().data(),
                    authorization->value().size()));
            if (!token) {
                return errorResponse(
                    request, boost::beast::http::status::unauthorized,
                    "Invalid Authorization header");
            }

            const auto identity = auth->validateToken(*token);
            if (!identity.authorized || identity.user_id.empty() ||
                identity.tenant_id.empty()) {
                return errorResponse(
                    request, boost::beast::http::status::unauthorized,
                    "Invalid or incomplete authenticated identity");
            }
            if (!database_tenant_id.empty() &&
                identity.tenant_id != database_tenant_id) {
                return errorResponse(
                    request, boost::beast::http::status::forbidden,
                    "Authenticated tenant does not own this database");
            }

            const AuthMiddleware::CredentialFenceRequirement credential{
                identity.credential_revision_handle,
                identity.user_id,
                identity.tenant_id,
                "schema:read"};
            if (!auth->acquireCredentialCommitFence({credential})) {
                return errorResponse(
                    request, boost::beast::http::status::unauthorized,
                    "Credential is no longer current");
            }

            const auto trace = request.find("traceparent");
            if (!operation) {
                return errorResponse(
                    request, boost::beast::http::status::service_unavailable,
                    "Schema read provider is unavailable");
            }
            const SchemaReadOutcome outcome = operation->read({
                {
                    identity.user_id,
                    identity.tenant_id,
                    identity.credential_revision_handle,
                    trace == request.end()
                        ? std::string{}
                        : std::string(trace->value()),
                    std::nullopt,
                    std::stop_token{}
                },
                SchemaReadTarget::full_database,
                {},
                "*"
            });
            if (!auth->acquireCredentialCommitFence({credential})) {
                return errorResponse(
                    request, boost::beast::http::status::unauthorized,
                    "Credential is no longer current");
            }
            return mapOutcome(request, outcome);
        }
    });
}

} // namespace themis::metadata
