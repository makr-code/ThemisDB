/**
 * @file ws_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#ifdef THEMIS_ENABLE_WEBSOCKET

#include "api/ws_handler.h"
#include "api/graphql_audit_logger.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "utils/logger.h"

#include <charconv>
#include <cctype>
#include <optional>
#include <string_view>
#include <utility>

namespace themis {
namespace api {

namespace http = boost::beast::http;

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

WsChangeHandler::WsChangeHandler(std::shared_ptr<AuthMiddleware> auth,
                                 Changefeed* changefeed,
                                 PolicyEngine* policy_engine) :
    auth_(std::move(auth)),
    changefeed_(changefeed),
    policy_engine_(policy_engine) {}

// ---------------------------------------------------------------------------
// Static helpers
// ---------------------------------------------------------------------------

/**
 * @brief Is Change Stream Path.
 * @param[in] path Input parameter.
 * @return True when the operation succeeds.
 * @details Implements isChangeStreamPath without additional internal calls.
 */
bool WsChangeHandler::isChangeStreamPath(std::string_view path) {
    return path == "/v2/changes" || path == "/v2/cdc/stream";
}

/**
 * @brief Url decode.
 * @param[in] encoded Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), std::isxdigit(), std::from_chars().
 */
static std::string url_decode(const std::string& encoded) {
    std::string result = {};
    result.reserve(encoded.size());
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '%' && i + 2 < encoded.size() &&
            std::isxdigit(static_cast<unsigned char>(encoded[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(encoded[i + 2])))
        {
            unsigned int val = 0;
            std::from_chars(&encoded[i + 1], &encoded[i + 3], val, 16);
            result += static_cast<char>(val);
            i += 2;
        } else {
            result += encoded[i];
        }
    }
    return result;
}

// ---------------------------------------------------------------------------
// validate()
// ---------------------------------------------------------------------------

WsChangeHandler::UpgradeDecision
WsChangeHandler::validate(const http::request<http::string_body>& req) const
{
    UpgradeDecision decision;

    // ── 1. Path check ────────────────────────────────────────────────────────
    const std::string target(req.target());
    const auto qmark = target.find('?');
    const std::string path_only  = (qmark == std::string::npos)
                                       ? target
                                       : target.substr(0, qmark);
    const std::string query_str  = (qmark == std::string::npos)
                                       ? std::string{}
                                       : target.substr(qmark + 1);

    if (!isChangeStreamPath(path_only)) {
        decision.reject_status = http::status::not_found;
        decision.reject_reason = "Not Found";
        return decision;
    }

    // ── 2. Scheme-specific provider authentication ───────────────────────────
    const auto auth_hdr = req[http::field::authorization];
    if (auth_hdr.empty()) {
        decision.reject_status = http::status::unauthorized;
        decision.reject_reason = "Unauthorized: missing authorization";
        return decision;
    }
    decision.authorization_header.assign(auth_hdr.data(), auth_hdr.size());
    const auto credential =
        AuthMiddleware::extractAuthorizationCredential(decision.authorization_header);
    if (!credential) {
        decision.reject_status = http::status::unauthorized;
        decision.reject_reason = "Unauthorized: invalid authorization";
        return decision;
    }
    if (!auth_ || !auth_->isEnabled()) {
        decision.reject_status = http::status::service_unavailable;
        decision.reject_reason = "CDC WebSocket authentication is unavailable";
        return decision;
    }

    const auto result = auth_->authorizeCredential(
        credential->scheme, credential->value, "cdc:subscribe");
    if (!result.authorized || result.user_id.empty() || result.tenant_id.empty()) {
        THEMIS_WARN("WsChangeHandler audit: auth rejected for {} – {}",
                    path_only, result.reason);

        themis::graphql::AuditLogBuilder(
            themis::graphql::AuditLogEntry::EventType::AuthorizationFailure)
            .operationName("WsChangeHandler::validate")
            .operationType("WebSocket/CDC")
            .user(result.user_id.empty() ? "<anonymous>" : result.user_id)
            .error("cdc:subscribe authorization rejected: " + result.reason)
            .metadata("endpoint", path_only)
            .metadata("scope_required", "cdc:subscribe")
            .log();

        decision.reject_status = static_cast<http::status>(
            result.authorized ? 403u : result.httpStatus());
        decision.reject_reason = "CDC WebSocket authorization failed";
        return decision;
    }

    decision.user_id   = result.user_id;
    decision.tenant_id = result.tenant_id;

    // ── 3. Extract CDC filter parameters from the query string ───────────────
    // Supported parameters:
    //   from_sequence=<uint64> – start delivering events from this sequence
    //   collection=<string>    – one exact tenant/collection scope
    // A key_prefix is rejected instead of widening collection visibility.

    auto parse_param = [&](const std::string& qs,
                           const std::string& key) -> std::optional<std::string>
    {
        std::optional<std::string> value;
        std::size_t begin = 0;
        while (begin <= qs.size()) {
            const auto end = qs.find('&', begin);
            const std::string_view pair(qs.data() + begin,
                (end == std::string::npos ? qs.size() : end) - begin);
            const auto equals = pair.find('=');
            const std::string_view name = pair.substr(0, equals);
            if (url_decode(std::string(name)) == key) {
                if (value) {
                    return std::nullopt;
                }
                value = url_decode(std::string(
                    equals == std::string_view::npos
                        ? std::string_view{} : pair.substr(equals + 1)));
            }
            if (end == std::string::npos) {
                break;
            }
            begin = end + 1;
        }
        return value;
    };

    auto count_param = [](const std::string& qs, std::string_view key) {
        std::size_t count = 0;
        std::size_t begin = 0;
        while (begin <= qs.size()) {
            const auto end = qs.find('&', begin);
            const std::string_view pair(qs.data() + begin,
                (end == std::string::npos ? qs.size() : end) - begin);
            if (pair.substr(0, pair.find('=')) == key) {
                ++count;
            }
            if (end == std::string::npos) {
                break;
            }
            begin = end + 1;
        }
        return count;
    };
    if (count_param(query_str, "from_sequence") > 1 ||
        count_param(query_str, "collection") > 1 ||
        count_param(query_str, "key_prefix") > 1) {
        decision.reject_status = http::status::bad_request;
        decision.reject_reason = "Duplicate CDC query parameter";
        return decision;
    }

    const auto from_seq_param = parse_param(query_str, "from_sequence");
    if (from_seq_param && !from_seq_param->empty()) {
        uint64_t v = 0;
        const auto [ptr, ec] = std::from_chars(
            from_seq_param->data(),
            from_seq_param->data() + from_seq_param->size(),
            v);
        if (ec == std::errc{} &&
            ptr == from_seq_param->data() + from_seq_param->size()) {
            decision.from_sequence = v;
        } else {
            decision.reject_status = http::status::bad_request;
            decision.reject_reason = "Invalid from_sequence";
            return decision;
        }
    }

    const auto collection_param = parse_param(query_str, "collection");
    const auto key_prefix_param = parse_param(query_str, "key_prefix");
    if (collection_param) {
        decision.collection = *collection_param;
    }
    const bool has_key_prefix = key_prefix_param.has_value();
    if (has_key_prefix) {
        decision.reject_status = http::status::bad_request;
        decision.reject_reason = "key_prefix is not accepted; use one exact collection";
        return decision;
    }

    if (path_only == "/v2/changes" && decision.collection.empty()) {
        decision.reject_status = http::status::bad_request;
        decision.reject_reason = "collection is required";
        return decision;
    }
    if (!decision.collection.empty()) {
        const auto canonical = PolicyEngine::canonicalTenantCollectionResource(
            decision.tenant_id, decision.collection);
        if (!policy_engine_ || !canonical) {
            decision.reject_status = http::status::forbidden;
            decision.reject_reason = "Exact collection authorization is unavailable";
            return decision;
        }
        const auto grant = policy_engine_->authorizeTenantCollection(
            decision.user_id, decision.tenant_id, decision.collection, "read");
        if (!grant.allowed || !grant.grant ||
            grant.grant->resource != *canonical) {
            decision.reject_status = http::status::forbidden;
            decision.reject_reason = "Exact tenant collection access denied";
            return decision;
        }
    }

    decision.should_upgrade = true;
    return decision;
}

} // namespace api
} // namespace themis

#endif // THEMIS_ENABLE_WEBSOCKET
