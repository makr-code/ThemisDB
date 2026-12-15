// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_publication_api_handler.h"

#include <nlohmann/json.hpp>

namespace themis::server {
namespace {

http::response<http::string_body> error(
    unsigned status,
    std::string_view code) {
    http::response<http::string_body> response;
    response.result(static_cast<http::status>(status));
    response.version(11);
    response.set(http::field::content_type, "application/json");
    response.body() =
        nlohmann::json{{"error", code}}.dump();
    response.prepare_payload();
    return response;
}

std::optional<std::pair<std::string, AuthMiddleware::AuthResult>> authorize(
    const http::request<http::string_body>& req,
    const AuthMiddleware& auth,
    std::string_view scope) {
    const auto header = req.find(http::field::authorization);
    if (header == req.end()) {
        return std::nullopt;
    }
    constexpr std::string_view prefix = "Bearer ";
    const std::string value(header->value());
    if (value.size() <= prefix.size() || value.rfind(prefix, 0) != 0) {
        return std::nullopt;
    }
    const auto token = value.substr(prefix.size());
    auto result = auth.authorize(token, scope);
    if (!result.authorized) {
        return std::nullopt;
    }
    return std::make_pair(std::move(token), std::move(result));
}

std::optional<PublicationArtifactKind> parseKind(
    std::string_view value) {
    if (value == "excerpt") {
        return PublicationArtifactKind::Excerpt;
    }
    if (value == "synthesis") {
        return PublicationArtifactKind::Synthesis;
    }
    return std::nullopt;
}

} // namespace

ExcerptPublicationApiHandler::ExcerptPublicationApiHandler(
    std::shared_ptr<AuthMiddleware> auth,
    ExcerptPublicationStore* store) noexcept
    : auth_(std::move(auth)), store_(store) {}

http::response<http::string_body> ExcerptPublicationApiHandler::handleGet(
    const http::request<http::string_body>& req) {
    if (!auth_ || !store_) {
        return error(503, "PUBLICATION_UNAVAILABLE");
    }
    const auto auth = authorize(req, *auth_, "data:read");
    if (!auth) {
        return error(401, "AUTHENTICATION_REQUIRED");
    }
    const std::string target(req.target());
    const auto separator = target.find('?');
    const std::string path =
        separator == std::string::npos ? target : target.substr(0, separator);
    const std::string_view prefix = "/api/v1/excerpts/publications/";
    if (path.rfind(prefix, 0) != 0) {
        return error(400, "INVALID_INPUT");
    }
    const auto rest = std::string_view(path).substr(prefix.size());
    const auto slash = rest.find('/');
    if (slash == std::string_view::npos) {
        return error(400, "INVALID_INPUT");
    }
    const auto kind = parseKind(rest.substr(0, slash));
    const std::string artifact_id(rest.substr(slash + 1));
    if (!kind || artifact_id.empty()) {
        return error(400, "INVALID_INPUT");
    }
    const auto query = separator == std::string::npos
        ? std::string{}
        : target.substr(separator + 1);
    constexpr std::string_view entity_prefix = "knowledge_entity_id=";
    const auto pos = query.find(entity_prefix);
    if (pos == std::string_view::npos) {
        return error(400, "INVALID_INPUT");
    }
    const auto entity_start = pos + entity_prefix.size();
    const auto entity_end = query.find('&', entity_start);
    const std::string entity_id =
        query.substr(entity_start, entity_end == std::string::npos
            ? std::string::npos : entity_end - entity_start);
    const excerpt::DisclosureIdentity identity{
        auth->second.user_id, auth->second.tenant_id,
        auth->second.credential_revision_handle};
    const auto result = store_->readLatest(
        identity,
        {auth->second.tenant_id, entity_id},
        *kind,
        artifact_id);
    if (!result.ok() || !result.entity_json) {
        return error(404, "PUBLICATION_NOT_FOUND");
    }
    http::response<http::string_body> response{http::status::ok, 11};
    response.set(http::field::content_type, "application/json");
    response.body() = *result.entity_json;
    response.prepare_payload();
    return response;
}

http::response<http::string_body> ExcerptPublicationApiHandler::handlePost(
    const http::request<http::string_body>& req) {
    if (!auth_ || !store_) {
        return error(503, "PUBLICATION_UNAVAILABLE");
    }
    const auto reviewer = authorize(req, *auth_, "data:write");
    if (!reviewer) {
        return error(403, "AUTHORIZATION_DENIED");
    }
    nlohmann::json body;
    try {
        body = nlohmann::json::parse(req.body());
    } catch (...) {
        return error(400, "INVALID_INPUT");
    }
    if (!body.is_object() ||
        !body.contains("approver_token") ||
        !body.at("approver_token").is_string() ||
        body.at("approver_token").get_ref<const std::string&>().empty() ||
        !body.contains("entity_id") ||
        !body.at("entity_id").is_string() ||
        body.at("entity_id").get_ref<const std::string&>().empty() ||
        !body.contains("artifact_id") ||
        !body.at("artifact_id").is_string() ||
        body.at("artifact_id").get_ref<const std::string&>().empty() ||
        !body.contains("artifact_revision") ||
        !body.at("artifact_revision").is_number_unsigned() ||
        body.at("artifact_revision").get<std::uint64_t>() == 0 ||
        !body.contains("kind") || !body.at("kind").is_string() ||
        body.at("kind").get_ref<const std::string&>().empty()) {
        return error(400, "INVALID_INPUT");
    }
    if (body.contains("rights_record_ref") ||
        body.contains("rights_record_refs")) {
        return error(400, "CALLER_RIGHTS_FORBIDDEN");
    }
    const auto approver = auth_->authorize(
        body.at("approver_token").get<std::string>(),
        "ai.approvals.write");
    if (!approver.authorized) {
        return error(403, "APPROVER_DENIED");
    }
    const auto kind = parseKind(body.at("kind").get<std::string>());
    if (!kind) {
        return error(400, "INVALID_INPUT");
    }
    const TenantEntityOperationService::Identity reviewer_identity{
        reviewer->second.user_id,
        reviewer->second.tenant_id,
        reviewer->second.credential_revision_handle};
    const TenantEntityOperationService::Identity approver_identity{
        approver.user_id, approver.tenant_id,
        approver.credential_revision_handle};
    const excerpt::KnowledgeEntityReference entity{
        reviewer_identity.tenant_id,
        body.at("entity_id").get<std::string>()};
    const auto result =
        *kind == PublicationArtifactKind::Excerpt
            ? store_->publishExcerpt(
                reviewer_identity, approver_identity, entity,
                body.at("artifact_id").get<std::string>(),
                body.at("artifact_revision").get<std::uint64_t>())
            : store_->publishSynthesis(
                reviewer_identity, approver_identity, entity,
                body.at("artifact_id").get<std::string>(),
                body.at("artifact_revision").get<std::uint64_t>());
    if (!result.ok()) {
        return error(
            result.failure ==
                TenantEntityOperationService::Failure::AuthorizationDenied
                ? 403 : 503,
            "PUBLICATION_DENIED");
    }
    http::response<http::string_body> response{http::status::created, 11};
    response.set(http::field::content_type, "application/json");
    response.body() = nlohmann::json{{"published", true}}.dump();
    response.prepare_payload();
    return response;
}

} // namespace themis::server
