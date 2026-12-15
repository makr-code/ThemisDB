// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_disclosure_api_handler.h"

#include <nlohmann/json.hpp>

#include <charconv>
#include <system_error>
#include <limits>
#include <optional>
#include <string>

namespace themis::server {

namespace {

http::response<http::string_body> jsonStatus(
    unsigned status,
    std::string_view code,
    std::string_view operation) {
    nlohmann::json body{
        {"error", code},
        {"operation", operation}
    };
    http::response<http::string_body> response;
    response.result(static_cast<http::status>(status));
    response.version(11);
    response.set(http::field::content_type, "application/json");
    response.keep_alive(false);
    response.body() = body.dump();
    response.prepare_payload();
    return response;
}

std::optional<std::string> bearerToken(
    const http::request<http::string_body>& req) {
    const auto authorization = req.find(http::field::authorization);
    if (authorization == req.end()) {
        return std::nullopt;
    }
    const std::string value(authorization->value());
    constexpr std::string_view prefix = "Bearer ";
    if (value.size() <= prefix.size() ||
        value.rfind(prefix, 0) != 0) {
        return std::nullopt;
    }
    return value.substr(prefix.size());
}

std::optional<std::string> urlQueryValue(
    std::string_view target,
    std::string_view key) {
    const auto query_pos = target.find('?');
    if (query_pos == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view query = target.substr(query_pos + 1);
    while (!query.empty()) {
        const auto separator = query.find('&');
        const auto field = query.substr(
            0, separator == std::string_view::npos ? query.size() : separator);
        const auto equals = field.find('=');
        if (equals != std::string_view::npos &&
            field.substr(0, equals) == key) {
            return std::string(field.substr(equals + 1));
        }
        if (separator == std::string_view::npos) {
            break;
        }
        query.remove_prefix(separator + 1);
    }
    return std::nullopt;
}

bool validOpaqueSelector(std::string_view value) noexcept;

std::optional<std::string> urlPathEntityId(
    std::string_view target,
    std::string_view prefix) {
    const auto query_pos = target.find('?');
    const auto path = target.substr(
        0, query_pos == std::string_view::npos ? target.size() : query_pos);
    if (path.rfind(prefix, 0) != 0) {
        return std::nullopt;
    }
    const auto id = path.substr(prefix.size());
    if (!validOpaqueSelector(id)) {
        return std::nullopt;
    }
    return std::string(id);
}

bool nonEmptySelector(const nlohmann::json& body,
                      std::string_view target,
                      std::string_view field,
                      std::string& out) {
    if (body.is_object() && body.contains(std::string(field))) {
        const auto& value = body.at(std::string(field));
        if (!value.is_string()) {
            return false;
        }
        out = value.get<std::string>();
    } else {
        const auto query = urlQueryValue(target, field);
        if (!query) {
            return false;
        }
        out = *query;
    }
    return validOpaqueSelector(out);
}

bool validOpaqueSelector(std::string_view value) noexcept {
    if (value.empty() || value.size() > 1024 ||
        value.find('/') != std::string_view::npos) {
        return false;
    }
    for (const unsigned char ch : value) {
        if (ch == 0 || ch <= 0x20 || ch == 0x7f) {
            return false;
        }
    }
    return true;
}

bool parseUnsignedRevision(std::string_view text,
                           std::uint64_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    for (const char ch : text) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    std::uint64_t value = 0;
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto parsed = std::from_chars(begin, end, value, 10);
    if (parsed.ec != std::errc{} ||
        parsed.ptr != end ||
        value == 0 ||
        value > std::numeric_limits<std::uint64_t>::max()) {
        return false;
    }
    out = value;
    return true;
}

unsigned httpStatus(themis::excerpt::DisclosureLeaseStatus status) noexcept {
    using S = themis::excerpt::DisclosureLeaseStatus;
    switch (status) {
        case S::AuthenticationRequired:
            return 401;
        case S::AuthorizationDenied:
        case S::CrossTenant:
        case S::Revoked:
            return 403;
        default:
            return 503;
    }
}

std::optional<themis::excerpt::DisclosureRevalidationRequest>
parseRequest(
    const http::request<http::string_body>& req,
    const themis::AuthMiddleware& auth,
    std::string_view operation,
    unsigned& auth_status) {
    const auto token = bearerToken(req);
    if (!token) {
        auth_status = 401;
        return std::nullopt;
    }
    const bool is_post = operation == "excerpt.disclosure.materialize";
    const auto decision = auth.authorize(
        *token, is_post ? "data:write" : "data:read");
    if (!decision.authorized) {
        auth_status = decision.httpStatus();
        return std::nullopt;
    }

    nlohmann::json body = nlohmann::json::object();
    if (!req.body().empty()) {
        try {
            body = nlohmann::json::parse(req.body());
        } catch (...) {
            auth_status = 400;
            return std::nullopt;
        }
    }
    if (!req.body().empty() && !body.is_object()) {
        auth_status = 400;
        return std::nullopt;
    }

    themis::excerpt::DisclosureRevalidationRequest out;
    out.identity.principal = decision.user_id;
    out.identity.tenant_id = decision.tenant_id;
    out.identity.credential_revision_handle =
        decision.credential_revision_handle;
    out.entity.tenant_id = decision.tenant_id;

    if (body.is_object() && body.contains("tenant_id")) {
        if (!body["tenant_id"].is_string()) {
            auth_status = 400;
            return std::nullopt;
        }
        if (body["tenant_id"].get<std::string>() != decision.tenant_id) {
            auth_status = 403;
            return std::nullopt;
        }
    }

    if (operation == "excerpt.entity.read") {
        const auto id = urlPathEntityId(req.target(), "/api/v1/excerpts/entities/");
        if (!id) {
            auth_status = 400;
            return std::nullopt;
        }
        out.resource_id = *id;
        out.entity.knowledge_entity_id = *id;
    } else if (operation == "excerpt.draft.read") {
        const auto id = urlPathEntityId(req.target(), "/api/v1/excerpts/drafts/");
        if (!id) {
            auth_status = 400;
            return std::nullopt;
        }
        out.resource_id = *id;
        if (!nonEmptySelector(
                body, req.target(), "knowledge_entity_id",
                out.entity.knowledge_entity_id)) {
            auth_status = 400;
            return std::nullopt;
        }
    } else if (operation == "excerpt.synthesis.read") {
        const auto id = urlPathEntityId(req.target(), "/api/v1/excerpts/synthesis/");
        if (!id) {
            auth_status = 400;
            return std::nullopt;
        }
        out.resource_id = *id;
        if (!nonEmptySelector(
                body, req.target(), "knowledge_entity_id",
                out.entity.knowledge_entity_id)) {
            auth_status = 400;
            return std::nullopt;
        }
    } else {
        if (!body.is_object() ||
            !body.contains("knowledge_entity_id") ||
            !body["knowledge_entity_id"].is_string()) {
            auth_status = 400;
            return std::nullopt;
        }
        out.entity.knowledge_entity_id =
            body["knowledge_entity_id"].get<std::string>();
        if (!validOpaqueSelector(out.entity.knowledge_entity_id)) {
            auth_status = 400;
            return std::nullopt;
        }
        out.resource_id = out.entity.knowledge_entity_id;
    }

    if (!nonEmptySelector(body, req.target(), "binding_id",
                          out.binding_id) ||
        !nonEmptySelector(body, req.target(), "source_revision_id",
                          out.source_revision_id)) {
        auth_status = 400;
        return std::nullopt;
    }
    if (body.is_object() && body.contains("binding_revision")) {
        if (!body["binding_revision"].is_number_unsigned()) {
            auth_status = 400;
            return std::nullopt;
        }
        try {
            out.binding_revision =
                body["binding_revision"].get<std::uint64_t>();
        } catch (...) {
            auth_status = 400;
            return std::nullopt;
        }
    } else {
        const auto revision = urlQueryValue(req.target(), "binding_revision");
        if (!revision) {
            auth_status = 400;
            return std::nullopt;
        }
        if (!parseUnsignedRevision(*revision, out.binding_revision)) {
            auth_status = 400;
            return std::nullopt;
        }
    }
    if (out.binding_revision == 0) {
        auth_status = 400;
        return std::nullopt;
    }
    (void)operation;
    return out;
}

} // namespace

ExcerptDisclosureApiHandler::ExcerptDisclosureApiHandler(
    std::shared_ptr<AuthMiddleware> auth,
    themis::excerpt::DisclosureLeaseManager* leases,
    themis::excerpt::IDisclosureMaterializer* materializer) noexcept
    : auth_(std::move(auth)),
      leases_(leases),
      materializer_(materializer) {}

http::response<http::string_body>
ExcerptDisclosureApiHandler::handle(
    const http::request<http::string_body>& req,
    std::string_view operation) {
    if (!auth_ || !leases_) {
        return jsonStatus(503, "REVALIDATION_UNAVAILABLE", operation);
    }
    unsigned auth_status = 401;
    const auto request = parseRequest(req, *auth_, operation, auth_status);
    if (!request) {
        if (auth_status == 401) {
            return jsonStatus(401, "AUTHENTICATION_REQUIRED", operation);
        }
        if (auth_status == 400) {
            return jsonStatus(400, "INVALID_INPUT", operation);
        }
        if (auth_status == 503) {
            return jsonStatus(503, "AUTHENTICATION_UNAVAILABLE", operation);
        }
        return jsonStatus(403, "AUTHORIZATION_DENIED", operation);
    }

    const auto [acquire_status, lease] = leases_->acquire(*request);
    if (acquire_status != themis::excerpt::DisclosureLeaseStatus::Active) {
        const auto status = httpStatus(acquire_status);
        const char* code = acquire_status ==
            themis::excerpt::DisclosureLeaseStatus::CrossTenant
                ? "CROSS_TENANT"
                : "LEASE_DENIED";
        return jsonStatus(status, code, operation);
    }

    // Materialization is intentionally the final operation boundary. A real
    // response producer may run async work here, but must hold and revalidate
    // this lease before exposing its bytes.
    const auto final_status = leases_->revalidate(lease);
    if (final_status != themis::excerpt::DisclosureLeaseStatus::Active) {
        return jsonStatus(
            httpStatus(final_status),
            final_status == themis::excerpt::DisclosureLeaseStatus::Revoked
                ? "LEASE_REVOKED"
                : "DISCLOSURE_REVALIDATION_FAILED",
            operation);
    }

    if (!materializer_) {
        return jsonStatus(
            503,
            "MATERIALIZATION_UNAVAILABLE",
            operation);
    }
    const auto materialized = materializer_->materialize(*request, operation);
    if (!materialized.available) {
        return jsonStatus(
            503,
            "MATERIALIZATION_UNAVAILABLE",
            operation);
    }

    for (const auto& evidence : materialized.evidence_requests) {
        if (evidence.identity.principal !=
                request->identity.principal ||
            evidence.identity.tenant_id != request->identity.tenant_id ||
            evidence.identity.credential_revision_handle !=
                request->identity.credential_revision_handle ||
            evidence.entity.tenant_id != request->entity.tenant_id ||
            evidence.entity.knowledge_entity_id !=
                request->entity.knowledge_entity_id ||
            evidence.binding_id.empty() ||
            evidence.binding_revision == 0 ||
            evidence.source_revision_id.empty()) {
            return jsonStatus(
                403, "EVIDENCE_REVALIDATION_FAILED", operation);
        }
        const auto evidence_status =
            leases_->revalidateEvidence(evidence);
        if (evidence_status !=
            themis::excerpt::DisclosureLeaseStatus::Active) {
            return jsonStatus(
                httpStatus(evidence_status),
                evidence_status ==
                    themis::excerpt::DisclosureLeaseStatus::Revoked
                    ? "EVIDENCE_REVOKED"
                    : "EVIDENCE_REVALIDATION_FAILED",
                operation);
        }
    }
    const auto completed_status = leases_->revalidate(lease);
    if (completed_status != themis::excerpt::DisclosureLeaseStatus::Active) {
        return jsonStatus(
            httpStatus(completed_status),
            completed_status == themis::excerpt::DisclosureLeaseStatus::Revoked
                ? "LEASE_REVOKED"
                : "DISCLOSURE_REVALIDATION_FAILED",
            operation);
    }

    http::response<http::string_body> response{
        http::status::ok, req.version()};
    response.set(http::field::content_type, materialized.content_type);
    response.keep_alive(req.keep_alive());
    response.body() = materialized.body;
    response.prepare_payload();
    return response;
}

http::response<http::string_body>
ExcerptDisclosureApiHandler::handleEntityGet(
    const http::request<http::string_body>& req) {
    return handle(req, "excerpt.entity.read");
}

http::response<http::string_body>
ExcerptDisclosureApiHandler::handleDraftGet(
    const http::request<http::string_body>& req) {
    return handle(req, "excerpt.draft.read");
}

http::response<http::string_body>
ExcerptDisclosureApiHandler::handleSynthesisGet(
    const http::request<http::string_body>& req) {
    return handle(req, "excerpt.synthesis.read");
}

http::response<http::string_body>
ExcerptDisclosureApiHandler::handleDisclosurePost(
    const http::request<http::string_body>& req) {
    return handle(req, "excerpt.disclosure.materialize");
}

} // namespace themis::server
