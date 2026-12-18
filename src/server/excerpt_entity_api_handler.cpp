// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "server/excerpt_entity_api_handler.h"

#include "excerpt/knowledge_entity.h"

#include <nlohmann/json.hpp>

#include <exception>
#include <initializer_list>
#include <unordered_set>
#include <vector>

namespace themis::server {

namespace {

namespace http = boost::beast::http;
using Request = http::request<http::string_body>;
using Response = http::response<http::string_body>;
using Json = nlohmann::json;

class InvalidRequestJson final : public std::exception {};

std::optional<Json> parseRequestJson(std::string_view input) {
    std::vector<std::unordered_set<std::string>> keys;
    const auto callback = [&keys](int depth, Json::parse_event_t event, Json& value) {
        if (depth > 32) {
            throw InvalidRequestJson{};
        }
        if (event == Json::parse_event_t::object_start) {
            keys.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            if (!keys.back().insert(value.get<std::string>()).second) {
                throw InvalidRequestJson{};
            }
        } else if (event == Json::parse_event_t::object_end) {
            keys.pop_back();
        }
        return true;
    };
    try {
        return Json::parse(input.begin(), input.end(), callback);
    } catch (const Json::exception&) {
        return std::nullopt;
    } catch (const InvalidRequestJson&) {
        return std::nullopt;
    }
}

Response makeResponse(
    http::status status,
    std::string_view body,
    const Request& req) {
    Response response{status, req.version()};
    response.set(http::field::content_type, "application/json");
    response.keep_alive(req.keep_alive());
    response.body() = body;
    response.prepare_payload();
    return response;
}

std::optional<std::string> headerValue(
    const Request& req,
    http::field field) {
    const auto value = req[field];
    if (value.empty()) {
        return std::nullopt;
    }
    return std::string(value);
}

std::optional<std::string> tenantFromRequest(const Request& req) {
    const auto value = req["X-Tenant-ID"];
    if (value.empty()) {
        return std::nullopt;
    }
    const std::string tenant(value);
    if (tenant.empty()) {
        return std::nullopt;
    }
    return tenant;
}

std::optional<std::string> entityIdFromTarget(std::string_view target) {
    constexpr std::string_view prefix = "/api/v1/excerpt/entities/";
    if (target.rfind(prefix, 0) != 0) {
        return std::nullopt;
    }
    const auto encoded_id = target.substr(prefix.size());
    if (encoded_id.empty() || encoded_id.size() > 3 * 256) {
        return std::nullopt;
    }

    const auto hexValue = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };

    std::string id;
    id.reserve(encoded_id.size());
    for (std::size_t i = 0; i < encoded_id.size(); ++i) {
        unsigned char decoded = static_cast<unsigned char>(encoded_id[i]);
        if (decoded == '%') {
            if (i + 2 >= encoded_id.size()) {
                return std::nullopt;
            }
            const auto high = hexValue(encoded_id[i + 1]);
            const auto low = hexValue(encoded_id[i + 2]);
            if (high < 0 || low < 0) {
                return std::nullopt;
            }
            decoded = static_cast<unsigned char>((high << 4) | low);
            i += 2;
        }
        if (decoded <= 0x20 || decoded == 0x7f ||
            decoded == '/' || decoded == '\\') {
            return std::nullopt;
        }
        id.push_back(static_cast<char>(decoded));
        if (id.size() > 256) {
            return std::nullopt;
        }
    }

    try {
        (void)Json(id).dump();
    } catch (const std::exception&) {
        return std::nullopt;
    }
    return id;
}

bool hasOnlyFields(
    const Json& value,
    std::initializer_list<std::string_view> allowed_fields) {
    if (!value.is_object()) {
        return false;
    }
    for (auto item = value.begin(); item != value.end(); ++item) {
        bool allowed = false;
        for (const auto field : allowed_fields) {
            if (item.key() == field) {
                allowed = true;
                break;
            }
        }
        if (!allowed) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> idempotencyKeyFromRequest(
    const Request& req,
    const Json& body) {
    std::optional<std::string> header_key;
    const auto header = req["Idempotency-Key"];
    if (!header.empty()) {
        header_key = std::string(header);
    }

    std::optional<std::string> body_key;
    if (body.is_object() && body.contains("idempotency_key")) {
        if (!body.at("idempotency_key").is_string()) {
            return std::nullopt;
        }
        body_key = body.at("idempotency_key").get<std::string>();
    }
    if (header_key && body_key && *header_key != *body_key) {
        return std::nullopt;
    }
    return header_key ? header_key : body_key;
}

http::status outcomeStatus(
    TrustedExcerptEntityRepository::Outcome outcome,
    bool create_or_replace) {
    using Outcome = TrustedExcerptEntityRepository::Outcome;
    switch (outcome) {
        case Outcome::Success:
        case Outcome::Replay:
            return http::status::ok;
        case Outcome::NotFound:
            return http::status::not_found;
        case Outcome::Conflict:
            return http::status::conflict;
        case Outcome::InvalidOrCorrupt:
            return http::status::bad_request;
        case Outcome::Unauthorized:
            return http::status::forbidden;
        case Outcome::DefiniteNoCommit:
            return http::status::service_unavailable;
        case Outcome::OutcomeUnknown:
            return http::status::gateway_timeout;
    }
    return http::status::internal_server_error;
}

Response errorResponse(
    TrustedExcerptEntityRepository::Outcome outcome,
    const Request& req) {
    using Outcome = TrustedExcerptEntityRepository::Outcome;
    const char* code = "excerpt_operation_failed";
    switch (outcome) {
        case Outcome::NotFound: code = "excerpt_entity_not_found"; break;
        case Outcome::Conflict: code = "excerpt_conflict"; break;
        case Outcome::InvalidOrCorrupt: code = "invalid_excerpt_request"; break;
        case Outcome::Unauthorized: code = "excerpt_forbidden"; break;
        case Outcome::DefiniteNoCommit: code = "excerpt_no_commit"; break;
        case Outcome::OutcomeUnknown: code = "excerpt_outcome_unknown"; break;
        default: break;
    }
    nlohmann::json body = {
        {"error", code},
        {"message", "Excerpt operation failed"}
    };
    return makeResponse(outcomeStatus(outcome, false), body.dump(), req);
}

std::optional<TenantEntityOperationService::Identity> authenticatedIdentity(
    const Request& req,
    AuthMiddleware& auth,
    std::string_view scope) {
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return std::nullopt;
    }
    const auto token = AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(), auth_header.size()));
    if (!token) {
        return std::nullopt;
    }
    const auto result = auth.authorize(*token, scope);
    if (!result.authorized ||
        result.user_id.empty() ||
        result.tenant_id.empty() ||
        result.credential_revision_handle.empty()) {
        return std::nullopt;
    }
    const auto tenant = tenantFromRequest(req);
    if (tenant && *tenant != result.tenant_id) {
        return std::nullopt;
    }
    return TenantEntityOperationService::Identity{
        result.user_id,
        result.tenant_id,
        result.credential_revision_handle};
}

} // namespace

ExcerptEntityApiHandler::ExcerptEntityApiHandler(
    std::shared_ptr<TransactionManager> transactions,
    std::shared_ptr<AuthMiddleware> auth,
    PolicyEngine* policies,
    TenantManager* tenants)
    : auth_(auth),
      operations_(std::make_shared<TenantEntityOperationService>(
          std::move(transactions), std::move(auth), policies, tenants)),
      repository_(std::make_unique<TrustedExcerptEntityRepository>(*operations_)) {}

Response ExcerptEntityApiHandler::handle(const Request& req) {
    if (!operations_ || !repository_) {
        return makeResponse(
            http::status::service_unavailable,
            R"({"error":"excerpt_unavailable","message":"Excerpt ingress unavailable"})",
            req);
    }

    if (req.count(http::field::authorization) > 1 ||
        req.count("X-Tenant-ID") > 1 ||
        req.count("Idempotency-Key") > 1) {
        return makeResponse(
            http::status::bad_request,
            R"({"error":"invalid_excerpt_request","message":"Ambiguous request headers"})",
            req);
    }

    const std::string_view target(req.target().data(), req.target().size());
    if (target.find('?') != std::string_view::npos ||
        target.find('#') != std::string_view::npos) {
        return makeResponse(
            http::status::bad_request,
            R"({"error":"invalid_excerpt_request","message":"Query parameters and fragments are not supported"})",
            req);
    }

    const bool collection_create =
        target == "/api/v1/excerpt/entities" &&
        req.method() == http::verb::post;
    const bool collection_resolve =
        target == "/api/v1/excerpt/entities/resolve" &&
        req.method() == http::verb::post;
    const bool item_read =
        target.rfind("/api/v1/excerpt/entities/", 0) == 0 &&
        req.method() == http::verb::get;
    const bool item_replace =
        target.rfind("/api/v1/excerpt/entities/", 0) == 0 &&
        req.method() == http::verb::put;
    if (!collection_create && !collection_resolve &&
        !item_read && !item_replace) {
        return makeResponse(
            http::status::not_found,
            R"({"error":"excerpt_route_not_found","message":"Excerpt route not found"})",
            req);
    }

    const std::string scope =
        item_read || collection_resolve ? "data:read" : "data:write";
    auto operations = operations_;
    // Identity is created against the shared middleware.
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        return makeResponse(
            http::status::unauthorized,
            R"({"error":"missing_authorization","message":"Missing Authorization header"})",
            req);
    }
    auto token = AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(), auth_header.size()));
    if (!token) {
        return makeResponse(
            http::status::unauthorized,
            R"({"error":"invalid_authorization","message":"Invalid bearer credential"})",
            req);
    }
    if (!auth_ || !auth_->isEnabled()) {
        return makeResponse(
            http::status::unauthorized,
            R"({"error":"excerpt_unauthorized","message":"Excerpt authentication is required"})",
            req);
    }
    const auto auth_result = auth_->authorize(*token, scope);
    if (!auth_result.authorized) {
        const auto status =
            static_cast<http::status>(auth_result.httpStatus());
        const char* code = "excerpt_forbidden";
        const char* message = "Excerpt access denied";
        if (status == http::status::unauthorized) {
            code = "excerpt_unauthorized";
            message = "Excerpt authentication failed";
        } else if (status == http::status::service_unavailable) {
            code = "excerpt_auth_unavailable";
            message = "Excerpt authentication is unavailable";
        }
        return makeResponse(
            status,
            nlohmann::json{{"error", code}, {"message", message}}.dump(),
            req);
    }
    if (auth_result.user_id.empty() ||
        auth_result.tenant_id.empty() ||
        auth_result.credential_revision_handle.empty()) {
        return makeResponse(
            http::status::forbidden,
            R"({"error":"excerpt_forbidden","message":"Excerpt identity is incomplete"})",
            req);
    }
    const auto tenant = tenantFromRequest(req);
    if (tenant && *tenant != auth_result.tenant_id) {
        return makeResponse(
            http::status::forbidden,
            R"({"error":"excerpt_forbidden","message":"Excerpt tenant mismatch"})",
            req);
    }
    const TenantEntityOperationService::Identity identity{
        auth_result.user_id,
        auth_result.tenant_id,
        auth_result.credential_revision_handle};

    nlohmann::json body;
    if (!req.body().empty()) {
        auto parsed = parseRequestJson(req.body());
        if (!parsed) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"Malformed or ambiguous JSON"})",
                req);
        }
        body = std::move(*parsed);
    }

    if (item_read) {
        if (!req.body().empty()) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"Read requests must not contain a body"})",
                req);
        }
        const auto entity_id = entityIdFromTarget(target);
        if (!entity_id) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"Invalid entity ID"})",
                req);
        }
        const themis::excerpt::KnowledgeEntityReference reference{
            identity.tenant_id, *entity_id};
        const auto result = repository_->read(identity, reference);
        if (!result.ok() &&
            result.outcome != TrustedExcerptEntityRepository::Outcome::Success) {
            return errorResponse(result.outcome, req);
        }
        if (!result.has_document) {
            return errorResponse(result.outcome, req);
        }
        const auto encoded =
            themis::excerpt::encodeKnowledgeEntity(result.document);
        if (!encoded) {
            return makeResponse(
                http::status::internal_server_error,
                R"({"error":"excerpt_integrity","message":"Stored entity cannot be encoded"})",
                req);
        }
        return makeResponse(http::status::ok, *encoded, req);
    }

    const auto idempotency = idempotencyKeyFromRequest(req, body);

    if (collection_create) {
        if (!hasOnlyFields(body, {"document", "idempotency_key"}) ||
            !body.contains("document") ||
            !idempotency) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"document and idempotency key are required"})",
                req);
        }
        const auto document =
            themis::excerpt::decodeKnowledgeEntity(
                body.at("document").dump());
        if (!document) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"Invalid knowledge entity document"})",
                req);
        }
        const auto result =
            repository_->create(identity, *document, *idempotency);
        if (result.outcome == TrustedExcerptEntityRepository::Outcome::Success ||
            result.outcome == TrustedExcerptEntityRepository::Outcome::Replay) {
            nlohmann::json created = {
                {"entity_id", document->base.knowledge_entity_id},
                {"revision", document->base.revision},
                {"replayed",
                 result.outcome == TrustedExcerptEntityRepository::Outcome::Replay},
                {"profile_revision", [&]() {
                    if (const auto* domain =
                            std::get_if<themis::excerpt::DomainEntityProfile>(
                                &document->profile)) {
                        return domain->profile_revision;
                    }
                    return std::get<themis::excerpt::PersonalEntityProfile>(
                               document->profile).profile_revision;
                }()}
            };
            return makeResponse(
                result.outcome == TrustedExcerptEntityRepository::Outcome::Success
                    ? http::status::created
                    : http::status::ok,
                created.dump(), req);
        }
        return errorResponse(result.outcome, req);
    }

    if (item_replace) {
        const auto entity_id = entityIdFromTarget(target);
        if (!entity_id || !body.is_object() ||
            !hasOnlyFields(
                body,
                {"document", "expected_base_revision",
                 "expected_profile_revision", "idempotency_key"}) ||
            !body.contains("document") ||
            !body.contains("expected_base_revision") ||
            !body.contains("expected_profile_revision") ||
            !idempotency) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"replacement fields are incomplete"})",
                req);
        }
        if (!body.at("expected_base_revision").is_number_unsigned() ||
            !body.at("expected_profile_revision").is_number_unsigned()) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"expected revisions must be unsigned integers"})",
                req);
        }
        const auto document =
            themis::excerpt::decodeKnowledgeEntity(
                body.at("document").dump());
        if (!document) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"Invalid knowledge entity document"})",
                req);
        }
        const themis::excerpt::KnowledgeEntityReference reference{
            identity.tenant_id, *entity_id};
        const auto result = repository_->replace(
            identity,
            reference,
            body.at("expected_base_revision").get<std::uint64_t>(),
            body.at("expected_profile_revision").get<std::uint64_t>(),
            *document,
            *idempotency);
        if (result.outcome == TrustedExcerptEntityRepository::Outcome::Success ||
            result.outcome == TrustedExcerptEntityRepository::Outcome::Replay) {
            nlohmann::json replaced = {
                {"entity_id", *entity_id},
                {"revision", document->base.revision},
                {"replaced", true},
                {"replayed",
                 result.outcome == TrustedExcerptEntityRepository::Outcome::Replay}
            };
            return makeResponse(http::status::ok, replaced.dump(), req);
        }
        return errorResponse(result.outcome, req);
    }

    if (collection_resolve) {
        if (!hasOnlyFields(
                body, {"operation", "entity_id", "idempotency_key"}) ||
            !body.contains("operation") ||
            !body.contains("entity_id") ||
            !body.at("operation").is_string() ||
            !body.at("entity_id").is_string() ||
            !idempotency) {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"operation, entity_id and idempotency key are required"})",
                req);
        }
        const auto operation_text =
            body.at("operation").get<std::string>();
        TrustedExcerptEntityRepository::Operation operation;
        if (operation_text == "create") {
            operation = TrustedExcerptEntityRepository::Operation::Create;
        } else if (operation_text == "replace") {
            operation = TrustedExcerptEntityRepository::Operation::Replace;
        } else {
            return makeResponse(
                http::status::bad_request,
                R"({"error":"invalid_excerpt_request","message":"Unsupported operation"})",
                req);
        }
        const themis::excerpt::KnowledgeEntityReference reference{
            identity.tenant_id,
            body.at("entity_id").get<std::string>()};
        const auto result =
            repository_->resolve(identity, reference, operation, *idempotency);
        if (result.outcome == TrustedExcerptEntityRepository::Outcome::Replay ||
            result.outcome == TrustedExcerptEntityRepository::Outcome::Conflict ||
            result.outcome == TrustedExcerptEntityRepository::Outcome::DefiniteNoCommit ||
            result.outcome == TrustedExcerptEntityRepository::Outcome::OutcomeUnknown) {
            nlohmann::json resolved = {
                {"outcome",
                 result.outcome ==
                         TrustedExcerptEntityRepository::Outcome::Replay
                     ? "replay"
                     : result.outcome ==
                               TrustedExcerptEntityRepository::Outcome::Conflict
                         ? "conflict"
                         : result.outcome ==
                                   TrustedExcerptEntityRepository::Outcome::DefiniteNoCommit
                             ? "no_commit"
                             : "unknown"}
            };
            return makeResponse(outcomeStatus(result.outcome, false),
                                resolved.dump(), req);
        }
        return errorResponse(result.outcome, req);
    }

    return makeResponse(
        http::status::not_found,
        R"({"error":"excerpt_route_not_found","message":"Excerpt route not found"})",
        req);
}

} // namespace themis::server
