#include <gtest/gtest.h>

#include "plugins/rpc_plugin_interface.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/rpc_service_impl.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

using themis::AuthMiddleware;
using themis::PolicyEngine;
using themis::plugins::rpc::RPCErrorCode;
using themis::plugins::rpc::RPCRequestContext;
using themis::server::rpc::ThemisRPCService;
using json = nlohmann::json;

constexpr const char* kTenant = "tenant-a";
constexpr const char* kPrincipal = "rpc-reader";
constexpr const char* kToken = "rpc-metadata-token";

std::shared_ptr<AuthMiddleware> makeAuth(
    std::string tenant = kTenant,
    std::initializer_list<std::string> scopes = {"rpc:read"}) {
    auto auth = std::make_shared<AuthMiddleware>();
    AuthMiddleware::TokenConfig token;
    token.token = kToken;
    token.user_id = kPrincipal;
    token.tenant_id = std::move(tenant);
    token.scopes = scopes;
    auth->addToken(token);
    return auth;
}

RPCRequestContext authenticatedContext() {
    RPCRequestContext context;
    context.metadata["authorization"] = std::string{"Bearer "} + kToken;
    return context;
}

void expectError(const json& response, RPCErrorCode code) {
    ASSERT_TRUE(response.contains("error")) << response.dump();
    EXPECT_EQ(response["error"]["code"].get<int>(),
              static_cast<int>(code));
}

void grantCollection(
    PolicyEngine& policies,
    std::string_view tenant,
    std::string_view collection,
    std::string resource_override = {}) {
    auto resource = resource_override.empty()
        ? PolicyEngine::canonicalTenantCollectionResource(tenant, collection)
        : std::optional<std::string>{std::move(resource_override)};
    ASSERT_TRUE(resource);
    PolicyEngine::Policy policy;
    policy.id = "rpc-metadata-read";
    policy.subjects = {kPrincipal};
    policy.actions = {"read"};
    policy.resources = {*resource};
    policies.setPolicies({std::move(policy)});
}

TEST(RPCMetadataAuthorizationTest, MissingCollectionIsTypedBeforeAnyScan) {
    ThemisRPCService service(nullptr);
    const auto response =
        service.dispatch("get_collection_metadata", json::object(), {});
    expectError(response, RPCErrorCode::INVALID_PARAMETERS);
}

TEST(RPCMetadataAuthorizationTest, AbsentAuthenticationProviderIsUnavailable) {
    PolicyEngine policies;
    ThemisRPCService service(
        nullptr, nullptr, nullptr, nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}}, {});
    expectError(response, RPCErrorCode::SERVICE_UNAVAILABLE);
}

TEST(RPCMetadataAuthorizationTest, DisabledAuthenticationProviderIsUnavailable) {
    PolicyEngine policies;
    auto auth = std::make_shared<AuthMiddleware>();
    ThemisRPCService service(
        nullptr, nullptr, auth, nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}}, {});
    expectError(response, RPCErrorCode::SERVICE_UNAVAILABLE);
}

TEST(RPCMetadataAuthorizationTest, MissingCredentialIsAuthenticationFailure) {
    PolicyEngine policies;
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}}, {});
    expectError(response, RPCErrorCode::AUTHENTICATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, InvalidCredentialIsAuthenticationFailure) {
    PolicyEngine policies;
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, &policies, kTenant);
    RPCRequestContext context;
    context.metadata["authorization"] = "Bearer invalid";
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}}, context);
    expectError(response, RPCErrorCode::AUTHENTICATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, MissingRpcReadScopeIsAuthorizationFailure) {
    PolicyEngine policies;
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(kTenant, {}), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::AUTHORIZATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, MissingPolicyProviderIsUnavailable) {
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, nullptr, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::SERVICE_UNAVAILABLE);
}

TEST(RPCMetadataAuthorizationTest, DeniedCollectionFailsWithoutScanningProvider) {
    PolicyEngine policies;
    grantCollection(policies, kTenant, "other");
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, &policies, kTenant);

    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());

    expectError(response, RPCErrorCode::AUTHORIZATION_FAILED);
    // The metadata provider is null. Reaching it would return SERVICE_UNAVAILABLE,
    // so this assertion proves denial happened before provider scan.
}

TEST(RPCMetadataAuthorizationTest, WildcardGrantDoesNotReplaceExactGrant) {
    PolicyEngine policies;
    grantCollection(policies, kTenant, "orders", "*");
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::AUTHORIZATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, CrossTenantCredentialIsDeniedBeforeScan) {
    PolicyEngine policies;
    grantCollection(policies, kTenant, "orders");
    ThemisRPCService service(
        nullptr, nullptr, makeAuth("tenant-b"), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::AUTHORIZATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, MissingVerifiedTenantIsDeniedBeforeScan) {
    PolicyEngine policies;
    grantCollection(policies, kTenant, "orders");
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(""), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::AUTHORIZATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, RequestedTenantMismatchIsDenied) {
    PolicyEngine policies;
    grantCollection(policies, kTenant, "orders");
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata",
        {{"collection", "orders"}, {"tenant_id", "tenant-b"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::AUTHORIZATION_FAILED);
}

TEST(RPCMetadataAuthorizationTest, AuthorizedReadReportsUnavailableDataProvider) {
    PolicyEngine policies;
    grantCollection(policies, kTenant, "orders");
    ThemisRPCService service(
        nullptr, nullptr, makeAuth(), nullptr, &policies, kTenant);
    const auto response = service.dispatch(
        "get_collection_metadata", {{"collection", "orders"}},
        authenticatedContext());
    expectError(response, RPCErrorCode::SERVICE_UNAVAILABLE);
}

}  // namespace
