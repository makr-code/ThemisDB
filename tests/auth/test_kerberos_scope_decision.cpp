#include "server/kerberos_scope_decision.h"

#include <gtest/gtest.h>

namespace {

using themis::detail::authorizeKerberosPrincipal;
using Mapping = std::unordered_map<std::string, std::vector<std::string>>;
const std::string principal = "alice@EXAMPLE.COM";

TEST(KerberosScopeDecision, NoMappingsDenyUnrelatedScopeAndNoRoles) {
    const auto wrong_role = authorizeKerberosPrincipal(principal, {"readonly"}, "data:write", {});
    EXPECT_FALSE(wrong_role.authorized);
    EXPECT_EQ(wrong_role.reason, "Kerberos principal missing required scope");
    EXPECT_TRUE(wrong_role.user_id.empty());
    EXPECT_TRUE(wrong_role.groups.empty());
    EXPECT_FALSE(authorizeKerberosPrincipal(principal, {}, "data:write", {}).authorized);
}

TEST(KerberosScopeDecision, ExactDirectScopeGrantsWithOrWithoutMappings) {
    const std::vector<std::string> roles{"readonly", "auditor"};
    for (const Mapping& mapping : {Mapping{}, Mapping{{"readonly", {"data:read"}}}}) {
        const auto result = authorizeKerberosPrincipal(
            principal, roles, {"data:write"}, "data:write", mapping);
        EXPECT_TRUE(result.authorized);
        EXPECT_EQ(result.user_id, principal);
        EXPECT_TRUE(result.tenant_id.empty());
        EXPECT_EQ(result.groups, roles);
        EXPECT_TRUE(result.reason.empty());
    }
}

TEST(KerberosScopeDecision, RoleNameIsNotAnImplicitScope) {
    const auto result = authorizeKerberosPrincipal(
        principal, {"data:write"}, "data:write", {});
    EXPECT_FALSE(result.authorized);
}

TEST(KerberosScopeDecision, MappedRoleGrantsScopeAndPreservesAllRoles) {
    const std::vector<std::string> roles{"other", "editor"};
    const Mapping mapping{{"editor", {"data:read", "data:write"}}};
    const auto result = authorizeKerberosPrincipal(principal, roles, "data:write", mapping);
    EXPECT_TRUE(result.authorized);
    EXPECT_EQ(result.user_id, principal);
    EXPECT_TRUE(result.tenant_id.empty());
    EXPECT_EQ(result.groups, roles);
}

TEST(KerberosScopeDecision, WrongScopeOrUnheldRoleIsDenied) {
    const Mapping mapping{{"editor", {"data:read"}}, {"admin", {"data:write"}}};
    EXPECT_FALSE(authorizeKerberosPrincipal(principal, {"editor"}, "data:write", mapping).authorized);
    EXPECT_FALSE(authorizeKerberosPrincipal(principal, {"editor"}, "data:rea", mapping).authorized);
    EXPECT_FALSE(authorizeKerberosPrincipal(principal, {}, "data:read", mapping).authorized);
}

TEST(KerberosScopeDecision, EmptyRequiredScopePreservesIdentityAndRoles) {
    const std::vector<std::string> roles{"readonly", "auditor"};
    for (const Mapping& mapping : {Mapping{}, Mapping{{"other", {"data:read"}}}}) {
        const auto result = authorizeKerberosPrincipal(principal, roles, "", mapping);
        EXPECT_TRUE(result.authorized);
        EXPECT_EQ(result.user_id, principal);
        EXPECT_TRUE(result.tenant_id.empty());
        EXPECT_EQ(result.groups, roles);
    }
    EXPECT_TRUE(authorizeKerberosPrincipal(principal, {}, "", {}).authorized);
}

} // namespace
