#include "server/route_auth_policy.h"
#include "server/auth_middleware.h"
#include "utils/logger.h"

#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <algorithm>
#include <chrono>
#include <iterator>
#include <set>
#include <sstream>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/ostream_sink.h>
#include <string>

namespace {

using themis::AuthMiddleware;
using namespace themis::server;

TEST(RouteAuthorizationRegistry, UniqueExplicitEntriesAndPublicExceptions) {
    std::set<std::string_view> names;
    std::set<std::string_view> public_routes;
    for (const auto& policy : kRouteAuthPolicies) {
        EXPECT_TRUE(names.insert(policy.name).second) << policy.name;
        EXPECT_EQ(findRouteAuthPolicy(policy.name), &policy);
        if (policy.scope.empty()) public_routes.insert(policy.name);
    }
    // Changing the public surface is a reviewed security decision, not a
    // consequence of adding a new route or forgetting a scope.
    const std::set<std::string_view> expected_public{
        "Health", "HealthLive", "HealthReady", "OpenApi", "Version",
        "CapabilitiesGet", "GrpcWebOptions", "SamlLoginGet", "SamlAcsPost",
        "SamlSloPost", "SamlMetadataGet"};
    EXPECT_EQ(public_routes, expected_public);
    EXPECT_EQ(findRouteAuthPolicy("Unregistered"), nullptr);
    EXPECT_EQ(findRouteAuthPolicy("NotFound"), nullptr);
}

TEST(RouteAuthorizationRegistry, MaintenanceBoundaryDoesNotMatchLookalikes) {
    EXPECT_TRUE(isMaintenanceResource("/api/v1/maintenance"));
    EXPECT_TRUE(isMaintenanceResource("/api/v1/maintenance/schedules/a/run"));
    EXPECT_FALSE(isMaintenanceResource("/api/v1/maintenance-other"));
    EXPECT_FALSE(isMaintenanceResource("/api/v1/maintenances/status"));
    EXPECT_FALSE(isMaintenanceResource("/other/api/v1/maintenance"));
}

TEST(RouteAuthorizationRegistry, ExcerptDisclosureScopesAreReadAndWriteSeparate) {
    const auto entity = findRouteAuthPolicy("ExcerptEntityGet");
    const auto draft = findRouteAuthPolicy("ExcerptDraftGet");
    const auto synthesis = findRouteAuthPolicy("ExcerptSynthesisGet");
    const auto disclosure = findRouteAuthPolicy("ExcerptDisclosurePost");
    const auto publication_read = findRouteAuthPolicy("ExcerptPublicationGet");
    const auto publication_write = findRouteAuthPolicy("ExcerptPublicationPost");
    ASSERT_NE(entity, nullptr);
    ASSERT_NE(draft, nullptr);
    ASSERT_NE(synthesis, nullptr);
    ASSERT_NE(disclosure, nullptr);
    ASSERT_NE(publication_read, nullptr);
    ASSERT_NE(publication_write, nullptr);
    EXPECT_EQ(entity->scope, "data:read");
    EXPECT_EQ(draft->scope, "data:read");
    EXPECT_EQ(synthesis->scope, "data:read");
    EXPECT_EQ(disclosure->scope, "data:write");
    EXPECT_EQ(publication_read->scope, "data:read");
    EXPECT_EQ(publication_write->scope, "data:write");
}

TEST(RouteAuthorizationRegistry, ModelArtifactPurgeUsesDedicatedScopeAtIngress) {
    const auto* policy = findRouteAuthPolicy("ModelArtifactPurgePost");
    ASSERT_NE(policy, nullptr);
    EXPECT_EQ(policy->scope, "analytics:artifacts:purge");
}

TEST(RouteAuthorizationRegistry, UpgradePathsAreExactAndFailClosed) {
    for (const auto& policy : kWebSocketAuthPolicies) {
        EXPECT_EQ(websocketAuthPolicy(policy.name), &policy);
        EXPECT_EQ(websocketAuthPolicy(std::string(policy.name) + "/unexpected"), nullptr);
    }
    EXPECT_EQ(websocketAuthPolicy("/unregistered"), nullptr);
    for (const auto& policy : kHttp2StreamAuthPolicies) {
        EXPECT_EQ(http2StreamAuthPolicy(policy.name), &policy);
        EXPECT_EQ(http2StreamAuthPolicy(std::string(policy.name) + "/other"), nullptr);
        EXPECT_EQ(http2StreamAuthPolicy(std::string(policy.name) + "?other=1"), nullptr);
    }
    EXPECT_EQ(http2StreamAuthPolicy("/unregistered"), nullptr);
    EXPECT_EQ(findRouteAuthPolicy("PiiRevealGet")->scope, "pii:reveal");
}

// Exercises the real middleware for every registry row, including SSE routes,
// plugin routers and both plain/TLS WebSocket handshake policies. No handler or
// validator is replaced by a test double.
TEST(RouteAuthorizationMatrix, EveryProtectedRouteRequiresItsExactScope) {
    auto verify = [](const RouteAuthPolicy& policy) {
        SCOPED_TRACE(std::string(policy.name));
        if (policy.scope.empty()) return;
        AuthMiddleware middleware;
        middleware.addToken({"allowed", "operator", "tenant", {std::string(policy.scope)}});
        middleware.addToken({"wrong-scope", "operator", "tenant", {"unrelated:scope"}});
        EXPECT_EQ(middleware.authorize("allowed", policy.scope).httpStatus(), 200u);
        EXPECT_EQ(middleware.authorize("wrong-scope", policy.scope).httpStatus(), 403u);
        EXPECT_EQ(middleware.authorize("invalid", policy.scope).httpStatus(), 401u);
        EXPECT_EQ(middleware.authorize("", policy.scope).httpStatus(), 401u);
        EXPECT_EQ(middleware.getMetrics().auth_validator_unavailable_total.load(), 0u);
    };
    for (const auto& policy : kRouteAuthPolicies) verify(policy);
    for (const auto& policy : kWebSocketAuthPolicies) verify(policy);
    for (const auto& policy : kHttp2StreamAuthPolicies) verify(policy);
    for (const auto& policy : kExtensionAuthPolicies) verify(policy);
}

std::string encodeBase64Url(const std::string& value) {
    std::string encoded(4 * ((value.size() + 2) / 3), '\0');
    const auto length = EVP_EncodeBlock(
        reinterpret_cast<unsigned char*>(encoded.data()),
        reinterpret_cast<const unsigned char*>(value.data()),
        static_cast<int>(value.size()));
    encoded.resize(length);
    std::replace(encoded.begin(), encoded.end(), '+', '-');
    std::replace(encoded.begin(), encoded.end(), '/', '_');
    while (!encoded.empty() && encoded.back() == '=') encoded.pop_back();
    return encoded;
}

TEST(RouteAuthorizationMatrix, ValidatorOutageIs503ButMalformedTokenRemains401) {
    std::ostringstream events;
    const auto logger = themis::utils::Logger::get();
    const auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(events);
    const auto previous_level = logger->level();
    logger->sinks().push_back(sink);
    logger->set_level(spdlog::level::warn);
    struct RestoreLogger {
        std::shared_ptr<spdlog::logger> logger;
        spdlog::sink_ptr sink;
        spdlog::level::level_enum level;
        ~RestoreLogger() {
            auto& sinks = logger->sinks();
            sinks.erase(std::remove(sinks.begin(), sinks.end(), sink), sinks.end());
            logger->set_level(level);
        }
    } restore{logger, sink, previous_level};
    AuthMiddleware middleware;
    AuthMiddleware::JWTConfig config;
    // A real loopback connection refusal, not an injected validator result.
    config.jwks_url = "http://127.0.0.1:1/jwks";
    config.expected_issuer = "matrix-issuer";
    config.expected_audience = "matrix-audience";
    middleware.enableJWT(config);
    const auto expiration = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() + 3600;
    const auto payload = nlohmann::json{
        {"sub", "operator"}, {"iss", config.expected_issuer},
        {"aud", config.expected_audience}, {"exp", expiration}}.dump();
    const auto token = encodeBase64Url(R"({"alg":"RS256","kid":"matrix-key"})") +
        "." + encodeBase64Url(payload) + ".AA";

    for (bool authorize : {false, true}) {
        const auto result = authorize ? middleware.authorize(token, "data:read")
                                      : middleware.validateToken(token);
        EXPECT_FALSE(result.authorized);
        EXPECT_EQ(result.httpStatus(), 503u);
        EXPECT_EQ(result.failure, AuthMiddleware::AuthResult::Failure::ValidatorUnavailable);
        EXPECT_EQ(result.reason, "Token validator unavailable");
    }
    EXPECT_EQ(middleware.getMetrics().auth_validator_unavailable_total.load(), 2u);
    EXPECT_EQ(middleware.getMetrics().authz_invalid_token_total.load(), 0u);
    EXPECT_EQ(middleware.validateToken("not-a-jwt").httpStatus(), 401u);
    EXPECT_EQ(middleware.authorize("not-a-jwt", "data:read").httpStatus(), 401u);
    EXPECT_EQ(middleware.getMetrics().auth_validator_unavailable_total.load(), 2u);
    logger->flush();
    EXPECT_NE(events.str().find("event=auth_validator_unavailable decision=fail_closed"),
              std::string::npos);
    EXPECT_EQ(events.str().find(token), std::string::npos);
    EXPECT_EQ(events.str().find(config.jwks_url), std::string::npos);
}

} // namespace
