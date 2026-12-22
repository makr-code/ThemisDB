/**
 * @file test_content_fulltext_authorization.cpp
 * @brief Direct and real-HTTP authorization coverage for full-text table selection.
 */

#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <nlohmann/json.hpp>

#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "server/content_api_handler.h"
#include "server/http_server.h"
#include "server/policy_engine.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <utility>

namespace themis::server {
struct ServerAuthorizationTestAccess {
    static auto& auth(HttpServer& server) {
        return *server.auth_;
    }
    static auto& policies(HttpServer& server) {
        return *server.policy_engine_;
    }
    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.is_open()
            ? server.acceptor_.local_endpoint().port()
            : 0;
    }
};
} // namespace themis::server

namespace {

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using json = nlohmann::json;

constexpr const char* kPrincipal = "fulltext-reader";
constexpr const char* kToken = "fulltext-reader-token";
constexpr const char* kConfiguredTenant = "tenant-a";

class FulltextAuthorizationFixture {
public:
    FulltextAuthorizationFixture(
        bool enable_auth,
        bool provide_policy,
        bool trusted_single_tenant_mode = false,
        std::string token_tenant = kConfiguredTenant)
        : path_(std::filesystem::temp_directory_path() /
                ("themis_fulltext_authorization_" +
                 std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count()))) {
        themis::RocksDBWrapper::Config storage_config;
        storage_config.db_path = path_.string();
        storage_ = std::make_shared<themis::RocksDBWrapper>(storage_config);
        EXPECT_TRUE(storage_->open());
        index_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);

        if (enable_auth) {
            auth_ = std::make_shared<themis::AuthMiddleware>();
            themis::AuthMiddleware::TokenConfig token;
            token.token = kToken;
            token.user_id = kPrincipal;
            token.tenant_id = std::move(token_tenant);
            token.scopes = {"data:read"};
            auth_->addToken(token);
        }
        if (provide_policy) {
            themis::PolicyEngine::Policy policy;
            policy.id = "fulltext-reader-articles";
            policy.subjects = {kPrincipal};
            policy.actions = {"read"};
            policy.resources = {"collection:articles"};
            policy.effect_allow = true;
            policies_.setPolicies({std::move(policy)});
        }

        themis::server::ContentApiConfig content_config;
        content_config.tenant_id = kConfiguredTenant;
        content_config.trusted_single_tenant_mode =
            trusted_single_tenant_mode;
        handler_ = std::make_unique<themis::server::ContentApiHandler>(
            storage_, nullptr, nullptr, auth_, index_, nullptr,
            content_config, provide_policy ? &policies_ : nullptr);
    }

    ~FulltextAuthorizationFixture() {
        handler_.reset();
        index_.reset();
        if (storage_) {
            storage_->close();
        }
        storage_.reset();
        std::filesystem::remove_all(path_);
    }

    void seed() {
        ASSERT_TRUE(index_->createFulltextIndex("articles", "content").ok);
        ASSERT_TRUE(index_->createFulltextIndex("secret", "content").ok);
        for (const auto& pk : {"article-2", "article-1"}) {
            themis::BaseEntity entity(pk);
            entity.setField("content", "tenantselectionneedle");
            ASSERT_TRUE(index_->put("articles", entity).ok);
        }
        themis::BaseEntity secret("secret-1");
        secret.setField("content", "tenantselectionneedle");
        ASSERT_TRUE(index_->put("secret", secret).ok);
    }

    void closeStorage() {
        ASSERT_TRUE(storage_->close());
    }

    themis::server::ContentApiHandler& handler() {
        return *handler_;
    }

private:
    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    std::shared_ptr<themis::SecondaryIndexManager> index_;
    themis::PolicyEngine policies_;
    std::unique_ptr<themis::server::ContentApiHandler> handler_;
};

http::request<http::string_body> makeRequest(
    std::string token = kToken,
    std::string table = "articles",
    bool caller_selected_tenant = false) {
    http::request<http::string_body> request{
        http::verb::post, "/search/fulltext", 11};
    request.set(http::field::host, "127.0.0.1");
    request.set(http::field::content_type, "application/json");
    if (!token.empty()) {
        request.set(
            http::field::authorization,
            std::string("Bearer ") + token);
    }
    if (caller_selected_tenant) {
        request.set("X-Tenant-ID", kConfiguredTenant);
    }
    json body{
        {"table", std::move(table)},
        {"column", "content"},
        {"query", "tenantselectionneedle"}};
    if (caller_selected_tenant) {
        body["tenant_id"] = kConfiguredTenant;
    }
    request.body() = body.dump();
    request.prepare_payload();
    return request;
}

http::response<http::string_body> postOverHttp(
    themis::server::ContentApiHandler& handler,
    http::request<http::string_body> request) {
    net::io_context context;
    tcp::acceptor acceptor(
        context,
        tcp::endpoint(net::ip::make_address("127.0.0.1"), 0));
    const auto port = acceptor.local_endpoint().port();
    http::response<http::string_body> response;
    std::thread serving([&] {
        tcp::socket socket(context);
        acceptor.accept(socket);
        beast::flat_buffer input;
        http::request<http::string_body> server_request;
        http::read(socket, input, server_request);
        response = handler.handleFulltextSearch(server_request);
        http::write(socket, response);
        beast::error_code ignored;
        socket.shutdown(tcp::socket::shutdown_both, ignored);
    });

    tcp::socket client(context);
    client.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), port));
    http::write(client, request);
    beast::flat_buffer output;
    http::response<http::string_body> client_response;
    http::read(client, output, client_response);
    serving.join();
    return client_response;
}

std::set<std::string> returnedKeys(
    const http::response<http::string_body>& response) {
    const auto body = json::parse(response.body());
    std::set<std::string> keys;
    for (const auto& result : body.at("results")) {
        keys.insert(result.at("pk").get<std::string>());
    }
    return keys;
}

void expectAllowedArticleKeys(
    const http::response<http::string_body>& response) {
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(
        returnedKeys(response),
        (std::set<std::string>{"article-1", "article-2"}));
    EXPECT_EQ(response.body().find("secret-1"), std::string::npos);
}

TEST(ContentFulltextAuthorizationTest, DirectAllowedTenantReturnsOnlySelectedTableKeys) {
    FulltextAuthorizationFixture fixture(true, true);
    fixture.seed();
    expectAllowedArticleKeys(
        fixture.handler().handleFulltextSearch(makeRequest()));
}

TEST(ContentFulltextAuthorizationTest,
     DirectDeniedTenantIgnoresCallerIdentityWithoutIndexAccess) {
    FulltextAuthorizationFixture fixture(
        true, true, false, "tenant-b");
    fixture.closeStorage();

    const auto response = fixture.handler().handleFulltextSearch(
        makeRequest(kToken, "articles", true));
    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST(ContentFulltextAuthorizationTest, DirectMissingAuthDeniesWithoutIndexAccess) {
    FulltextAuthorizationFixture fixture(true, true);
    fixture.closeStorage();

    const auto response = fixture.handler().handleFulltextSearch(
        makeRequest(""));
    EXPECT_EQ(response.result(), http::status::unauthorized);
}

TEST(ContentFulltextAuthorizationTest,
     DirectMissingPolicyProviderDeniesWithoutIndexAccess) {
    FulltextAuthorizationFixture fixture(true, false);
    fixture.closeStorage();

    const auto response =
        fixture.handler().handleFulltextSearch(makeRequest());
    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST(ContentFulltextAuthorizationTest, DirectCollectionPolicyIsExact) {
    FulltextAuthorizationFixture fixture(true, true);
    fixture.closeStorage();

    const auto response = fixture.handler().handleFulltextSearch(
        makeRequest(kToken, "secret"));
    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST(ContentFulltextAuthorizationTest,
     DirectDisabledAuthRequiresExplicitSingleTenantMode) {
    {
        FulltextAuthorizationFixture denied(false, false);
        denied.closeStorage();
        EXPECT_EQ(
            denied.handler().handleFulltextSearch(makeRequest("")).result(),
            http::status::forbidden);
    }
    {
        FulltextAuthorizationFixture allowed(false, false, true);
        allowed.seed();
        expectAllowedArticleKeys(
            allowed.handler().handleFulltextSearch(makeRequest("")));
    }
}

TEST(ContentFulltextAuthorizationTest,
     RealHttpAllowedTenantReturnsOnlySelectedTableKeys) {
    FulltextAuthorizationFixture fixture(true, true);
    fixture.seed();
    expectAllowedArticleKeys(postOverHttp(fixture.handler(), makeRequest()));
}

TEST(ContentFulltextAuthorizationTest,
     RealHttpDeniedTenantIgnoresCallerIdentityWithoutIndexAccess) {
    FulltextAuthorizationFixture fixture(
        true, true, false, "tenant-b");
    fixture.closeStorage();

    const auto response = postOverHttp(
        fixture.handler(), makeRequest(kToken, "articles", true));
    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST(ContentFulltextAuthorizationTest, RealHttpMissingAuthDeniesWithoutIndexAccess) {
    FulltextAuthorizationFixture fixture(true, true);
    fixture.closeStorage();

    const auto response = postOverHttp(
        fixture.handler(), makeRequest(""));
    EXPECT_EQ(response.result(), http::status::unauthorized);
}

TEST(ContentFulltextAuthorizationTest,
     RealHttpMissingPolicyProviderDeniesWithoutIndexAccess) {
    FulltextAuthorizationFixture fixture(true, false);
    fixture.closeStorage();

    const auto response =
        postOverHttp(fixture.handler(), makeRequest());
    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST(ContentFulltextAuthorizationTest,
     RealHttpDisabledAuthRequiresExplicitSingleTenantMode) {
    {
        FulltextAuthorizationFixture denied(false, false);
        denied.closeStorage();
        EXPECT_EQ(
            postOverHttp(denied.handler(), makeRequest("")).result(),
            http::status::forbidden);
    }
    {
        FulltextAuthorizationFixture allowed(false, false, true);
        allowed.seed();
        expectAllowedArticleKeys(
            postOverHttp(allowed.handler(), makeRequest("")));
    }
}

TEST(ContentFulltextAuthorizationTest,
     ProductionHttpServerWiresVerifiedCollectionPolicy) {
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_fulltext_host_" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    themis::RocksDBWrapper::Config storage_config;
    storage_config.db_path = path.string();
    auto storage = std::make_shared<themis::RocksDBWrapper>(storage_config);
    ASSERT_TRUE(storage->open());
    auto secondary =
        std::make_shared<themis::SecondaryIndexManager>(*storage);
    auto graph = std::make_shared<themis::GraphIndexManager>(*storage);
    auto vector = std::make_shared<themis::VectorIndexManager>(*storage);
    auto transactions = std::make_shared<themis::TransactionManager>(
        *storage, *secondary, *graph, *vector);

    ASSERT_TRUE(secondary->createFulltextIndex("articles", "content").ok);
    themis::BaseEntity article("article-host");
    article.setField("content", "productionwiringneedle");
    ASSERT_TRUE(secondary->put("articles", article).ok);

    themis::server::HttpServer::Config server_config;
    server_config.host = "127.0.0.1";
    server_config.port = 0;
    server_config.num_threads = 2;
    server_config.health_error_service_enabled = false;
    server_config.entity_tenant_id = kConfiguredTenant;
    auto server = std::make_unique<themis::server::HttpServer>(
        server_config, storage, secondary, graph, vector, transactions);
    auto& auth = themis::server::ServerAuthorizationTestAccess::auth(*server);
    auth.clearTokens();
    auth.addToken({kToken, kPrincipal, kConfiguredTenant, {"data:read"}});
    auto& policies =
        themis::server::ServerAuthorizationTestAccess::policies(*server);
    themis::PolicyEngine::Policy allow;
    allow.id = "production-fulltext-articles";
    allow.subjects = {kPrincipal};
    allow.actions = {"read"};
    allow.resources = {"collection:articles"};
    policies.setPolicies({allow});

    server->start();
    const auto port =
        themis::server::ServerAuthorizationTestAccess::boundPort(*server);
    ASSERT_NE(port, 0u);
    auto request = makeRequest(kToken, "articles");
    request.body() =
        json{{"table", "articles"},
             {"column", "content"},
             {"query", "productionwiringneedle"}}.dump();
    request.prepare_payload();

    net::io_context context;
    beast::tcp_stream stream(context);
    stream.expires_after(std::chrono::seconds(10));
    stream.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), port));
    http::write(stream, request);
    beast::flat_buffer output;
    http::response<http::string_body> response;
    http::read(stream, output, response);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(
        returnedKeys(response),
        (std::set<std::string>{"article-host"}));

    policies.setPolicies({});
    net::io_context denied_context;
    beast::tcp_stream denied_stream(denied_context);
    denied_stream.expires_after(std::chrono::seconds(10));
    denied_stream.connect(
        tcp::endpoint(net::ip::make_address("127.0.0.1"), port));
    auto denied_request = request;
    http::write(denied_stream, denied_request);
    beast::flat_buffer denied_output;
    http::response<http::string_body> denied_response;
    http::read(denied_stream, denied_output, denied_response);
    EXPECT_EQ(denied_response.result(), http::status::forbidden)
        << denied_response.body();

    server->stop();
    transactions.reset();
    vector.reset();
    graph.reset();
    secondary.reset();
    storage->close();
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
}

}  // namespace
