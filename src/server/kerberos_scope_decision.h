#pragma once

#include "server/auth_middleware.h"

#include <algorithm>

namespace themis::detail {

// Only call after successful Kerberos authentication. This is a scope decision,
// not authentication or tenant resolution.
[[nodiscard]] inline AuthMiddleware::AuthResult authorizeKerberosPrincipal(
    const std::string& principal,
    const std::vector<std::string>& roles,
    const std::vector<std::string>& scopes,
    std::string_view required_scope,
    const std::unordered_map<std::string, std::vector<std::string>>& role_scope_map)
{
    if (!required_scope.empty()) {
        bool granted =
            std::find(scopes.begin(), scopes.end(), required_scope) != scopes.end();
        for (const auto& role : roles) {
            const auto mapping = role_scope_map.find(role);
            if (mapping != role_scope_map.end() &&
                std::find(mapping->second.begin(), mapping->second.end(), required_scope) != mapping->second.end()) {
                granted = true;
                break;
            }
        }
        if (!granted) {
            return AuthMiddleware::AuthResult::Denied("Kerberos principal missing required scope");
        }
    }

    return AuthMiddleware::AuthResult::OK(principal, "", roles);
}

[[nodiscard]] inline AuthMiddleware::AuthResult authorizeKerberosPrincipal(
    const std::string& principal,
    const std::vector<std::string>& roles,
    std::string_view required_scope,
    const std::unordered_map<std::string, std::vector<std::string>>& role_scope_map)
{
    return authorizeKerberosPrincipal(
        principal, roles, {}, required_scope, role_scope_map);
}

} // namespace themis::detail
