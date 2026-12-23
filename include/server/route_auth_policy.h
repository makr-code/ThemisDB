#pragma once

#include <string_view>

namespace themis::server {

/**
 * @brief An explicit ingress authorization boundary.
 * @details Empty scope denotes public bootstrap/probe traffic. Nonempty scopes
 * are enforced before dispatch; resource/tenant and conditional checks in the
 * owning handler remain mandatory. Entries are immutable and safe to share.
 */
struct RouteAuthPolicy {
    std::string_view name;
    std::string_view scope;
};

inline constexpr RouteAuthPolicy kRouteAuthPolicies[] = {
#define THEMIS_ROUTE_POLICY(name, scope) {#name, scope},
#include "server/route_auth_policy.inc"
#undef THEMIS_ROUTE_POLICY
};

inline constexpr RouteAuthPolicy kWebSocketAuthPolicies[] = {
    {"/v1/ws", "data:read"}, {"/v2/ws", "data:read"},
    {"/v2/changes", "cdc:subscribe"}, {"/v2/cdc/stream", "cdc:subscribe"},
    {"/mcp/ws", "admin"}
};

// Native HTTP/2 push subscriptions bypass routeRequest. GET only, exact paths.
inline constexpr RouteAuthPolicy kHttp2StreamAuthPolicies[] = {
    {"/cdc/subscribe", "cdc:read"}, {"/api/v1/cdc/subscribe", "cdc:read"}
};

inline constexpr RouteAuthPolicy kExtensionAuthPolicies[] = {
    {"/ethics/", "ethics"}, {"/api/ethics/", "ethics"},
    {"/ai/plugins/", "ai"}, {"/api/ai/plugins/", "ai"},
    {"/scraper/", "scraper"}, {"/api/scraper/", "scraper"},
    {"/user/storage/encrypted/", "user_storage"},
    {"/api/user/storage/encrypted/", "user_storage"},
    {"/admin/chaos/", "admin"}, {"/api/v1/llm/", "llm"}
};

/**
 * @brief Look up a registered policy by dispatcher identifier.
 * @param name Exact, case-sensitive enum identifier.
 * @return Borrowed immutable policy, or nullptr for an unknown identifier.
 */
[[nodiscard]] constexpr const RouteAuthPolicy* findRouteAuthPolicy(std::string_view name) noexcept {
    for (const auto& policy : kRouteAuthPolicies) {
        if (policy.name == name) return &policy;
    }
    return nullptr;
}

/**
 * @brief Test whether a resource belongs to the maintenance policy boundary.
 * @param resource Canonical path without a query string.
 * @return True only for the maintenance root or its descendants, not lookalikes.
 */
[[nodiscard]] constexpr bool isMaintenanceResource(std::string_view resource) noexcept {
    constexpr std::string_view root = "/api/v1/maintenance";
    return resource == root ||
        (resource.size() > root.size() && resource.substr(0, root.size()) == root &&
         resource[root.size()] == '/');
}

/**
 * @brief Registered WebSocket handshake boundaries (plain and TLS).
 * @param path Canonical upgrade path without a query string.
 * @return Immutable policy or nullptr for an unregistered upgrade path.
 */
[[nodiscard]] inline const RouteAuthPolicy* websocketAuthPolicy(std::string_view path) noexcept {
    for (const auto& policy : kWebSocketAuthPolicies) {
        if (path == policy.name) return &policy;
    }
    return nullptr;
}

/**
 * @brief Find an exact native HTTP/2 CDC subscription policy.
 * @param path Request target; query strings and descendants are not aliases.
 * @return Borrowed immutable policy, or nullptr for an unregistered target.
 */
[[nodiscard]] constexpr const RouteAuthPolicy* http2StreamAuthPolicy(std::string_view path) noexcept {
    for (const auto& policy : kHttp2StreamAuthPolicies) {
        if (path == policy.name) return &policy;
    }
    return nullptr;
}

} // namespace themis::server
