#include "server/http_server.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"
#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace themis::server {
struct ServerAuthorizationTestAccess {
    static auto ingress(HttpServer& server,
                        const http::request<http::string_body>& request,
                        bool upgrade = false) {
        return server.requireRegisteredAccess(request, upgrade);
    }
    static auto maintenance(HttpServer& server,
                            const http::request<http::string_body>& request,
                            std::string_view resource = {}) {
        return server.requireAccess(request, "maintenance:read",
                                    "maintenance.status", resource);
    }
    static auto& auth(HttpServer& server) { return *server.auth_; }
    static auto http2(HttpServer& server,
                      const http::request<http::string_body>& request) {
        return server.requireHttp2StreamAccess(request);
    }
    static auto& policies(HttpServer& server) { return server.policy_engine_; }
    static auto route(HttpServer& server,
                      const http::request<http::string_body>& request) {
        return server.routeRequest(request);
    }
};
} // namespace themis::server

namespace {
namespace http = boost::beast::http;
using Access = themis::server::ServerAuthorizationTestAccess;

class RouteAuthorizationIngress : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis_auth_ingress_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path = path_.string();
        storage_config.memtable_size_mb = 16;
        storage_config.block_cache_size_mb = 16;
        storage_ = std::make_shared<themis::RocksDBWrapper>(storage_config);
        ASSERT_TRUE(storage_->open());
        secondary_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        transactions_ = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_, *graph_, *vector_);
        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, storage_, secondary_, graph_, vector_, transactions_);
        auto& auth = Access::auth(*server_);
        auth.clearTokens();
        auth.addToken({"reader", "reader", "", {"data:read", "cdc:read", "maintenance:read"}});
        auth.addToken({"admin", "admin", "", {"admin", "maintenance:read"}});
        auth.addToken({"wrong", "operator", "", {"unrelated:scope"}});
        Access::policies(*server_)->setPolicies({});
    }

    void TearDown() override {
        server_.reset();
        transactions_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (storage_) storage_->close();
        storage_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    static http::request<http::string_body> request(
        std::string_view path, std::string_view token = {}) {
        http::request<http::string_body> req{http::verb::get, std::string(path), 11};
        if (!token.empty())
            req.set(http::field::authorization, "Bearer " + std::string(token));
        return req;
    }

    static std::string base64Url(const std::string& value) {
        std::string encoded(4 * ((value.size() + 2) / 3), '\0');
        const auto size = EVP_EncodeBlock(
            reinterpret_cast<unsigned char*>(encoded.data()),
            reinterpret_cast<const unsigned char*>(value.data()),
            static_cast<int>(value.size()));
        encoded.resize(size);
        std::replace(encoded.begin(), encoded.end(), '+', '-');
        std::replace(encoded.begin(), encoded.end(), '/', '_');
        while (!encoded.empty() && encoded.back() == '=') encoded.pop_back();
        return encoded;
    }

    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> transactions_;
    std::unique_ptr<themis::server::HttpServer> server_;
};

TEST_F(RouteAuthorizationIngress, UnknownHttpAndUpgradePoliciesFailClosedEvenForAdmin) {
    for (bool upgrade : {false, true}) {
        for (const auto* token : {"", "reader", "admin"}) {
            const auto response = Access::ingress(
                *server_, request("/v2/unregistered-policy", token), upgrade);
            ASSERT_TRUE(response);
            EXPECT_EQ(response->result(), http::status::forbidden);
        }

    }
    Access::auth(*server_).clearTokens();
    const auto response = Access::ingress(*server_, request("/v2/unregistered-policy"));
    ASSERT_TRUE(response);
    EXPECT_EQ(response->result(), http::status::forbidden);
}

TEST_F(RouteAuthorizationIngress, WildcardBindWithoutAuthenticationFailsClosed) {
#ifdef _WIN32
    _putenv_s("THEMIS_ALLOW_UNAUTHENTICATED", "false");
#else
    setenv("THEMIS_ALLOW_UNAUTHENTICATED", "false", 1);
#endif

    themis::server::HttpServer::Config config;
    config.host = "0.0.0.0";
    config.port = 0;

    EXPECT_THROW(
        (void)std::make_unique<themis::server::HttpServer>(
            config, storage_, secondary_, graph_, vector_, transactions_),
        std::runtime_error);
}

TEST_F(RouteAuthorizationIngress, RestSseGraphqlAndUpgradeIngressUseTheGate) {
    for (const auto* path : {"/v2/query/stream", "/v2/changes", "/graphql/schema"}) {
        SCOPED_TRACE(path);
        const bool upgrade = std::string_view(path) == "/v2/changes";
        auto missing = Access::ingress(*server_, request(path), upgrade);
        ASSERT_TRUE(missing);
        EXPECT_EQ(missing->result(), http::status::unauthorized);
        auto invalid = Access::ingress(*server_, request(path, "invalid"), upgrade);
        ASSERT_TRUE(invalid);
        EXPECT_EQ(invalid->result(), http::status::unauthorized);
        auto wrong = Access::ingress(*server_, request(path, "wrong"), upgrade);
        ASSERT_TRUE(wrong);
        EXPECT_EQ(wrong->result(), http::status::forbidden);
    }
    EXPECT_FALSE(Access::ingress(*server_, request("/v2/query/stream", "reader")));
    EXPECT_FALSE(Access::ingress(*server_, request("/v2/changes", "reader"), true));
    EXPECT_FALSE(Access::ingress(*server_, request("/health")));
}

TEST_F(RouteAuthorizationIngress, JwtOutagePropagates503ThroughIngressNot401) {
    themis::AuthMiddleware::JWTConfig config;
    config.jwks_url = "http://127.0.0.1:1/jwks";
    config.expected_issuer = "matrix-issuer";
    config.expected_audience = "matrix-audience";
    Access::auth(*server_).enableJWT(config);
    // Well-formed claims expiring in 2100; validation must fetch real signing
    // keys before it can classify the signature. The loopback endpoint refuses.
    const auto token = base64Url(R"({"alg":"RS256","kid":"matrix-key"})") + "." +
        base64Url(nlohmann::json{{"sub", "operator"}, {"iss", config.expected_issuer},
                                {"aud", config.expected_audience}, {"exp", 4102444800LL}}.dump()) +
        ".AA";
    const auto unavailable = Access::ingress(
        *server_, request("/v2/query/stream", token));
    ASSERT_TRUE(unavailable);
    EXPECT_EQ(unavailable->result(), http::status::service_unavailable);
    EXPECT_EQ(Access::auth(*server_).getMetrics().auth_validator_unavailable_total.load(), 1u);
    const auto invalid = Access::ingress(
        *server_, request("/v2/query/stream", "not-a-jwt"));
    ASSERT_TRUE(invalid);
    EXPECT_EQ(invalid->result(), http::status::unauthorized);
    EXPECT_EQ(Access::auth(*server_).getMetrics().auth_validator_unavailable_total.load(), 1u);
}

TEST_F(RouteAuthorizationIngress, NativeHttp2SubscriptionsRequireRegisteredScope) {
    for (const auto* path : {"/cdc/subscribe", "/api/v1/cdc/subscribe"}) {
        SCOPED_TRACE(path);
        for (const auto* token : {"", "invalid", "wrong"}) {
            auto denied = Access::http2(*server_, request(path, token));
            ASSERT_TRUE(denied);
            EXPECT_EQ(denied->result(), std::string_view(token) == "wrong"
                ? http::status::forbidden : http::status::unauthorized);
        }
        EXPECT_FALSE(Access::http2(*server_, request(path, "reader")));
        auto post = request(path, "reader");
        post.method(http::verb::post);
        ASSERT_TRUE(Access::http2(*server_, post));
    }
    ASSERT_TRUE(Access::http2(*server_, request("/cdc/subscribe/other", "reader")));
    ASSERT_TRUE(Access::http2(*server_, request("/cdc/subscribe?other=1", "reader")));
}

TEST_F(RouteAuthorizationIngress, ForeignTenantIsDeniedAcrossIngressTransports) {
    Access::auth(*server_).addToken(
        {"tenant-reader", "reader", "tenant-a", {"data:read", "cdc:read", "schema:read"}});
    for (const auto* path : {"/v2/query/stream", "/graphql", "/graphql/schema",
                             "/v2/changes", "/cdc/subscribe", "/api/v1/cdc/subscribe"}) {
        SCOPED_TRACE(path);
        auto req = request(path, "tenant-reader");
        if (std::string_view(path) == "/graphql") req.method(http::verb::post);
        auto gate = [&](const auto& input) {
            if (std::string_view(path).find("/subscribe") != std::string_view::npos)
                return Access::http2(*server_, input);
            return Access::ingress(*server_, input, std::string_view(path) == "/v2/changes");
        };
        EXPECT_FALSE(gate(req)); // Missing header remains supported.
        req.set("X-Tenant-ID", "tenant-a");
        EXPECT_FALSE(gate(req));
        req.set("X-Tenant-ID", "tenant-b");
        const auto foreign = gate(req);
        ASSERT_TRUE(foreign);
        EXPECT_EQ(foreign->result(), http::status::forbidden);
    }
}

TEST_F(RouteAuthorizationIngress, PiiRevealAcceptsRevealScopeWithoutReadScope) {
    Access::auth(*server_).addToken({"reveal", "operator", "", {"pii:reveal"}});
    EXPECT_FALSE(Access::ingress(*server_, request("/pii/reveal/test-uuid", "reveal")));
    const auto denied = Access::ingress(*server_, request("/pii/reveal/test-uuid", "reader"));
    ASSERT_TRUE(denied);
    EXPECT_EQ(denied->result(), http::status::forbidden);
}

TEST_F(RouteAuthorizationIngress, MaintenanceRequiresOwnedExplicitPolicyIncludingForAdmin) {
    const auto req = request("/api/v1/maintenance/status?detail=1", "admin");
    // Neither the admin identity nor an empty policy set owns maintenance.
    auto empty = Access::maintenance(*server_, req);
    ASSERT_TRUE(empty);
    EXPECT_EQ(empty->result(), http::status::forbidden);
    auto aliased = Access::maintenance(*server_, req, "/not-maintenance");
    ASSERT_TRUE(aliased);
    EXPECT_EQ(aliased->result(), http::status::forbidden);

    themis::PolicyEngine::Policy policy;
    policy.id = "maintenance-owner";
    policy.subjects = {"admin"};
    policy.actions = {"maintenance.status"};
    policy.resources = {"/api/v1/maintenance/status"};
    Access::policies(*server_)->setPolicies({policy});
    EXPECT_FALSE(Access::maintenance(*server_, req));
    policy.resources = {"/api/v1/maintenance/schedules/"};
    Access::policies(*server_)->setPolicies({policy});
    auto wrong_resource = Access::maintenance(
        *server_, req, "/api/v1/maintenance/schedules/");
    ASSERT_TRUE(wrong_resource);
    EXPECT_EQ(wrong_resource->result(), http::status::forbidden);
    policy.resources = {"/api/v1/maintenance/"};
    Access::policies(*server_)->setPolicies({policy});
    const auto other_user = Access::maintenance(
        *server_, request("/api/v1/maintenance/status", "reader"));
    ASSERT_TRUE(other_user);
    EXPECT_EQ(other_user->result(), http::status::forbidden);

    policy.effect_allow = false;
    Access::policies(*server_)->setPolicies({policy});
    auto denied = Access::maintenance(*server_, req);
    ASSERT_TRUE(denied);
    EXPECT_EQ(denied->result(), http::status::forbidden);

    // Missing engine must also fail closed; restore it before owned handlers
    // are destroyed, because those handlers borrow the server's engine.
    auto engine = std::move(Access::policies(*server_));
    auto unavailable = Access::maintenance(*server_, req);
    Access::policies(*server_) = std::move(engine);
    ASSERT_TRUE(unavailable);
    EXPECT_EQ(unavailable->result(), http::status::forbidden);
}

TEST_F(RouteAuthorizationIngress, AgentSkillsHaveNoNetworkRoute) {
    const auto list = Access::route(
        *server_, request("/api/v1/agent/skills"));
    EXPECT_NE(list.result(), http::status::ok);

    http::request<http::string_body> post{
        http::verb::post, "/api/v1/agent/skills", 11};
    post.set(http::field::authorization, "Bearer test-token");
    post.set(http::field::content_type, "application/json");
    post.body() =
        R"({"name":"test","revision_sha256":"missing","prompt":"test"})";
    post.prepare_payload();
    const auto run = Access::route(*server_, post);
    EXPECT_NE(run.result(), http::status::ok);
}

} // namespace
