#include <gtest/gtest.h>

#include "index/detail/vector_ownership_schema.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/http_server.h"
#include "server/scoped_vector_writer_registry.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>

namespace {

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using json = nlohmann::json;

class CountingRegistry final
    : public themis::server::ScopedVectorWriterRegistry {
public:
    [[nodiscard]] std::optional<themis::server::ScopedVectorWriterBinding> lookup(
        std::string_view tenant,
        std::string_view collection,
        std::string_view logical_index) const override {
        ++lookups;
        return ScopedVectorWriterRegistry::lookup(
            tenant, collection, logical_index);
    }

    mutable std::atomic_size_t lookups{0};
};

class ScopedVectorWriterHttpTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = std::filesystem::temp_directory_path() /
            ("themis_scoped_writer_http_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()));
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = db_path_.string();
        storage_ = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(storage_->open());

        secondary_ =
            std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        index_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        transactions_ = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_, *graph_, *index_);
        const auto status = index_->initScoped(
            themis::VectorNamespaceIdentity{"tenant-a", "docs"},
            "docs-vectors", 3,
            themis::VectorIndexManager::Metric::COSINE, 16, 200, 64);
        ASSERT_TRUE(status.ok) << status.message;

        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = static_cast<std::uint16_t>(
            25000 + std::chrono::steady_clock::now()
                        .time_since_epoch().count() % 10000);
        config.entity_tenant_id = "tenant-a";
        server_ = std::make_unique<themis::server::HttpServer>(
            config, storage_, secondary_, graph_, index_, transactions_);

        auto auth = server_->getAuthMiddleware();
        ASSERT_NE(auth, nullptr);
        auth->addToken({
            "writer-token", "writer", "tenant-a",
            {"data:write"}});
        auth->addToken({
            "other-tenant-token", "writer", "tenant-b",
            {"data:write"}});

        themis::PolicyEngine::Policy route_policy;
        route_policy.id = "scoped-vector-route";
        route_policy.subjects.insert("writer");
        route_policy.actions.insert("vector.write");
        route_policy.resources = {
            "/vector/batch_insert", "/vector/by-filter"};
        route_policy.effect_allow = true;
        policy_ = server_->getPolicyEngine();
        ASSERT_NE(policy_, nullptr);
        policy_->setPolicies({route_policy});
        addWriteGrant();
        addDeleteGrant();

        registry_ = std::make_shared<CountingRegistry>();
        ASSERT_TRUE(registry_->registerWriter({
            "tenant-a", "docs", "docs-vectors", index_}));
        server_->setScopedVectorWriterRegistry(registry_);
        server_->start();
        port_ = config.port;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
            server_.reset();
        }
        if (registry_) {
            registry_->clear();
            registry_.reset();
        }
        index_.reset();
        transactions_.reset();
        graph_.reset();
        secondary_.reset();
        storage_->close();
        storage_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    void addWriteGrant() {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                "tenant-a", "docs");
        ASSERT_TRUE(resource);
        themis::PolicyEngine::Policy grant;
        grant.id = "scoped-vector-write-grant";
        grant.subjects.insert("writer");
        grant.actions.insert("write");
        grant.resources.push_back(*resource);
        grant.effect_allow = true;
        policy_->addPolicy(grant);
    }

    void addDeleteGrant() {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                "tenant-a", "docs");
        ASSERT_TRUE(resource);
        themis::PolicyEngine::Policy grant;
        grant.id = "scoped-vector-delete-grant";
        grant.subjects.insert("writer");
        grant.actions.insert("delete");
        grant.resources.push_back(*resource);
        grant.effect_allow = true;
        policy_->addPolicy(grant);
    }

    http::response<http::string_body> post(
        json body,
        std::string_view token = "writer-token") {
        return request(http::verb::post, "/vector/batch_insert",
                       std::move(body), token);
    }

    http::response<http::string_body> request(
        http::verb verb,
        std::string_view path,
        json body,
        std::string_view token) {
        net::io_context context;
        tcp::resolver resolver(context);
        beast::tcp_stream stream(context);
        stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));

        http::request<http::string_body> request{verb, path, 11};
        request.set(http::field::host, "127.0.0.1");
        request.set(http::field::authorization,
                    "Bearer " + std::string(token));
        request.set(http::field::content_type, "application/json");
        request.body() = body.dump();
        request.prepare_payload();
        http::write(stream, request);

        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        beast::error_code error;
        stream.socket().shutdown(tcp::socket::shutdown_both, error);
        return response;
    }

    std::filesystem::path db_path_;
    std::uint16_t port_ = 0;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> index_;
    std::shared_ptr<themis::TransactionManager> transactions_;
    std::shared_ptr<CountingRegistry> registry_;
    std::unique_ptr<themis::server::HttpServer> server_;
    themis::PolicyEngine* policy_ = nullptr;
};

TEST_F(ScopedVectorWriterHttpTest, ExactAuthorizedScopeWritesConfiguredManager) {
    const auto response = post({
        {"collection", "docs"},
        {"logical_index_name", "docs-vectors"},
        {"vector_field", "embedding"},
        {"items", json::array({
            {{"pk", "doc-1"}, {"vector", {1.0, 0.0, 0.0}}}
        })}
    });

    EXPECT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(registry_->lookups.load(), 1u);
    EXPECT_TRUE(index_->getVectorByPk("doc-1").has_value());
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("tenant"), "tenant-a");
    EXPECT_EQ(body.at("collection"), "docs");
}

TEST_F(ScopedVectorWriterHttpTest, PolicyDenialPrecedesRegistryLookup) {
    ASSERT_TRUE(policy_->removePolicy("scoped-vector-write-grant"));
    registry_->lookups.store(0);

    const auto response = post({
        {"collection", "docs"},
        {"items", json::array({
            {{"pk", "denied"}, {"vector", {1.0, 0.0, 0.0}}}
        })}
    });

    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
    EXPECT_EQ(registry_->lookups.load(), 0u);
    EXPECT_FALSE(index_->getVectorByPk("denied").has_value());
}

TEST_F(ScopedVectorWriterHttpTest, MissingOrMismatchedScopeFailsClosed) {
    registry_->lookups.store(0);
    const auto missing = post({
        {"items", json::array({
            {{"pk", "missing"}, {"vector", {1.0, 0.0, 0.0}}}
        })}
    });
    EXPECT_EQ(missing.result(), http::status::bad_request);
    EXPECT_EQ(registry_->lookups.load(), 0u);

    const auto wrong_tenant = post({
        {"collection", "docs"},
        {"items", json::array({
            {{"pk", "wrong-tenant"}, {"vector", {1.0, 0.0, 0.0}}}
        })}
    }, "other-tenant-token");
    EXPECT_EQ(wrong_tenant.result(), http::status::service_unavailable);
    EXPECT_EQ(registry_->lookups.load(), 0u);
}

TEST_F(ScopedVectorWriterHttpTest, AuthorizedUnknownCollectionHasNoFallback) {
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            "tenant-a", "other");
    ASSERT_TRUE(resource);
    themis::PolicyEngine::Policy grant;
    grant.id = "other-write-grant";
    grant.subjects.insert("writer");
    grant.actions.insert("write");
    grant.resources.push_back(*resource);
    grant.effect_allow = true;
    policy_->addPolicy(grant);
    registry_->lookups.store(0);

    const auto response = post({
        {"collection", "other"},
        {"items", json::array({
            {{"pk", "fallback"}, {"vector", {1.0, 0.0, 0.0}}}
        })}
    });

    EXPECT_EQ(response.result(), http::status::service_unavailable)
        << response.body();
    EXPECT_EQ(registry_->lookups.load(), 1u);
    EXPECT_FALSE(index_->getVectorByPk("fallback").has_value());
}

TEST_F(ScopedVectorWriterHttpTest, DeleteUsesOnlyTheAuthorizedScopedWriter) {
    const auto inserted = post({
        {"collection", "docs"},
        {"items", json::array({
            {{"pk", "prefix-one"}, {"vector", {1.0, 0.0, 0.0}}}
        })}
    });
    ASSERT_EQ(inserted.result(), http::status::ok) << inserted.body();

    const auto deleted = request(
        http::verb::delete_, "/vector/by-filter",
        {{"collection", "docs"}, {"prefix", "prefix-"}},
        "writer-token");
    EXPECT_EQ(deleted.result(), http::status::ok) << deleted.body();
    EXPECT_EQ(json::parse(deleted.body()).at("deleted"), 1);
    EXPECT_FALSE(index_->getVectorByPk("prefix-one").has_value());
}

} // namespace
