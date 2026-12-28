#include <gtest/gtest.h>

#ifdef THEMIS_ENABLE_WEBSOCKET

#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>
#include <nlohmann/json.hpp>

#include "cdc/changefeed.h"
#include "cdc/cdc_ws_handler.h"
#include "cdc/consumer_group.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/http_server.h"
#include "server/policy_engine.h"
#include "server/websocket_session.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <chrono>
#include <atomic>
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>

namespace themis::server {
struct ServerAuthorizationTestAccess {
    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.local_endpoint().port();
    }

    static cdc::ConsumerGroupManager& consumerGroupManager(HttpServer& server) {
        if (!server.consumer_group_manager_) {
            throw std::runtime_error("consumer group manager is unavailable");
        }
        return *server.consumer_group_manager_;
    }
};
} // namespace themis::server

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;
using json = nlohmann::json;

class CdcWebSocketNetworkTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        db_path_ = std::filesystem::temp_directory_path() /
            ("themis-cdc-ws-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence.fetch_add(1)));
        std::filesystem::create_directories(db_path_);

        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = db_path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*db_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*db_);
        tx_ = std::make_shared<themis::TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);

        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.num_threads = 2;
        config.enable_websocket = true;
        config.feature_cdc = true;
        config.websocket_cdc_poll_interval_ms = 5;
        config.entity_tenant_id = "tenant-a";
        config.graceful_shutdown_timeout_ms = 250;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, db_, secondary_, graph_, vector_, tx_);

        auth_ = server_->getAuthMiddleware();
        ASSERT_NE(auth_, nullptr);
        addToken("cdc-a-token", "principal-a", "tenant-a",
                 {"cdc:subscribe", "data:read"});
        addToken("cdc-b-token", "principal-b", "tenant-b",
                 {"cdc:subscribe", "data:read"});
        addToken("insufficient-token", "principal-insufficient", "tenant-a",
                 {"data:read"});

        auto* policies = server_->getPolicyEngine();
        ASSERT_NE(policies, nullptr);
        const auto resource = themis::PolicyEngine::canonicalTenantCollectionResource(
            "tenant-a", "orders");
        ASSERT_TRUE(resource.has_value());
        themis::PolicyEngine::Policy policy;
        policy.id = "cdc-orders-tenant-a";
        policy.subjects = {"principal-a"};
        policy.actions = {"read"};
        policy.resources = {*resource};
        policy.effect_allow = true;
        policies->addPolicy(policy);

        const auto foreign_resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                "tenant-b", "orders");
        ASSERT_TRUE(foreign_resource.has_value());
        themis::PolicyEngine::Policy foreign_policy;
        foreign_policy.id = "cdc-orders-tenant-b";
        foreign_policy.subjects = {"principal-b"};
        foreign_policy.actions = {"read"};
        foreign_policy.resources = {*foreign_resource};
        foreign_policy.effect_allow = true;
        policies->addPolicy(foreign_policy);

        feed_ = std::make_unique<themis::Changefeed>(db_->getRawDB(), nullptr);
        server_->start();
        port_ = themis::server::ServerAuthorizationTestAccess::boundPort(*server_);
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
            server_.reset();
        }
        feed_.reset();
        tx_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            db_->close();
            db_.reset();
        }
        std::error_code ignored;
        std::filesystem::remove_all(db_path_, ignored);
    }

    void addToken(const std::string& token, const std::string& user,
                  const std::string& tenant,
                  std::initializer_list<std::string> scopes) {
        themis::AuthMiddleware::TokenConfig config;
        config.token = token;
        config.user_id = user;
        config.tenant_id = tenant;
        config.scopes.insert(scopes.begin(), scopes.end());
        auth_->addToken(std::move(config));
    }

    http::response<http::string_body> rawUpgrade(
        const std::string& target, const std::string& token = {}) {
        asio::io_context io;
        beast::tcp_stream stream(io);
        tcp::resolver resolver(io);
        stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
        http::request<http::string_body> request{http::verb::get, target, 11};
        request.set(http::field::host, "127.0.0.1");
        request.set(http::field::upgrade, "websocket");
        request.set(http::field::connection, "Upgrade");
        request.set(http::field::sec_websocket_key, "dGhlIHNhbXBsZSBub25jZQ==");
        request.set(http::field::sec_websocket_version, "13");
        if (!token.empty()) {
            request.set(http::field::authorization, "Bearer " + token);
        }
        http::write(stream, request);
        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        return response;
    }

    using Ws = websocket::stream<beast::tcp_stream>;
    std::unique_ptr<Ws> connect(const std::string& target, const std::string& token) {
        auto io = std::make_shared<asio::io_context>();
        auto stream = std::make_unique<Ws>(*io);
        tcp::resolver resolver(*io);
        beast::get_lowest_layer(*stream).connect(
            resolver.resolve("127.0.0.1", std::to_string(port_)));
        stream->set_option(websocket::stream_base::decorator(
            [token](websocket::request_type& request) {
                request.set(http::field::authorization, "Bearer " + token);
            }));
        stream->handshake("127.0.0.1", target);
        beast::get_lowest_layer(*stream).expires_after(std::chrono::seconds(2));
        clients_.push_back(io);
        return stream;
    }

    json readJson(Ws& stream) {
        beast::flat_buffer buffer;
        stream.read(buffer);
        return json::parse(beast::buffers_to_string(buffer.data()));
    }

    void record(const std::string& key) {
        themis::Changefeed::ChangeEvent event;
        event.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
        event.key = key;
        event.value = R"({"value":"event"})";
        ASSERT_GT(feed_->recordEvent(event).sequence, 0u);
    }

    bool waitForSessionCount(std::size_t expected) {
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline) {
            if (server_->getWebSocketManager()->getActiveSessionCount() == expected) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> tx_;
    std::unique_ptr<themis::Changefeed> feed_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    std::unique_ptr<themis::server::HttpServer> server_;
    uint16_t port_ = 0;
    std::vector<std::shared_ptr<asio::io_context>> clients_;
};

TEST_F(CdcWebSocketNetworkTest, MissingAndInsufficientUpgradeAreRejected) {
    record("orders:before-denial");
    EXPECT_EQ(rawUpgrade("/v2/cdc/stream").result(),
              http::status::unauthorized);
    EXPECT_EQ(rawUpgrade("/v2/cdc/stream", "insufficient-token").result(),
              http::status::forbidden);
    EXPECT_TRUE(waitForSessionCount(0));
}

TEST_F(CdcWebSocketNetworkTest, DedicatedCrossTenantCollectionIsRejected) {
    record("orders:tenant-a-secret");
    EXPECT_EQ(rawUpgrade(
                  "/v2/changes?collection=orders", "cdc-b-token").result(),
              http::status::forbidden);
    EXPECT_TRUE(waitForSessionCount(0));
}

TEST_F(CdcWebSocketNetworkTest,
       NamedStreamRejectsForeignTenantEvenWithValidCollectionPolicy) {
    record("orders:tenant-a-secret");
    EXPECT_EQ(rawUpgrade("/v2/cdc/stream", "cdc-b-token").result(),
              http::status::forbidden);
    EXPECT_TRUE(waitForSessionCount(0));
}

TEST_F(CdcWebSocketNetworkTest,
       TenantScopedGroupAckSurvivesDisconnectAndReconnect) {
    const auto append = [](std::string& target, const std::string& value) {
        target += std::to_string(value.size());
        target.push_back(':');
        target += value;
    };
    const auto scopedGroup =
        [&append](const std::string& tenant, const std::string& principal) {
            const auto scope =
                themis::cdc::CdcWebSocketHandler::makeIdentityScope(
                    tenant, principal);
            std::string result = "cdc-ws-group:v1:";
            append(result, scope);
            append(result, "orders");
            append(result, "shared-group");
            return result;
        };
    const auto scopedConsumer =
        [&append](const std::string& tenant, const std::string& principal) {
            const auto scope =
                themis::cdc::CdcWebSocketHandler::makeIdentityScope(
                    tenant, principal);
            std::string result = "cdc-ws-consumer:v1:";
            append(result, scope);
            append(result, "worker-0");
            return result;
        };

    auto& groups = themis::server::ServerAuthorizationTestAccess::
        consumerGroupManager(*server_);
    const std::string tenant_a_group =
        scopedGroup("tenant-a", "principal-a");
    const std::string tenant_b_group =
        scopedGroup("tenant-b", "principal-b");
    for (const auto& group_id : {tenant_a_group, tenant_b_group}) {
        themis::cdc::ConsumerGroupConfig config;
        config.group_id = group_id;
        config.consumer_count = 1;
        groups.createGroup(config);
    }

    const std::string tenant_a_consumer =
        scopedConsumer("tenant-a", "principal-a");
    const std::string tenant_b_consumer =
        scopedConsumer("tenant-b", "principal-b");

    auto stream = connect("/v2/cdc/stream", "cdc-a-token");
    EXPECT_EQ(readJson(*stream).value("type", ""), "welcome");
    stream->write(asio::buffer(json{
        {"action", "subscribe"},
        {"group_id", "shared-group"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    }.dump()));
    EXPECT_EQ(readJson(*stream).value("action", ""), "subscribed");

    record("orders:before-reconnect");
    const auto first = readJson(*stream);
    const auto first_sequence = first.at("sequence").get<uint64_t>();
    EXPECT_EQ(first.value("key", ""), "orders:before-reconnect");
    stream->write(asio::buffer(json{
        {"action", "ack"},
        {"group_id", "shared-group"},
        {"consumer_id", "worker-0"},
        {"sequence", first_sequence}
    }.dump()));

    stream->close(websocket::close_code::normal);
    ASSERT_TRUE(waitForSessionCount(0));
    EXPECT_EQ(groups.getCommittedOffset(
                  tenant_a_group, tenant_a_consumer),
              first_sequence);
    EXPECT_EQ(groups.getCommittedOffset(
                  tenant_b_group, tenant_b_consumer),
              0u);

    auto reconnected = connect("/v2/cdc/stream", "cdc-a-token");
    EXPECT_EQ(readJson(*reconnected).value("type", ""), "welcome");
    reconnected->write(asio::buffer(json{
        {"action", "subscribe"},
        {"group_id", "shared-group"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    }.dump()));
    EXPECT_EQ(readJson(*reconnected).value("action", ""), "subscribed");

    uint64_t previous_sequence = first_sequence;
    for (int cycle = 0; cycle < 8; ++cycle) {
        const auto key =
            "orders:after-reconnect-" + std::to_string(cycle);
        record(key);
        const auto resumed = readJson(*reconnected);
        const auto sequence = resumed.at("sequence").get<uint64_t>();
        EXPECT_EQ(resumed.value("key", ""), key);
        EXPECT_GT(sequence, previous_sequence);
        reconnected->write(asio::buffer(json{
            {"action", "ack"},
            {"group_id", "shared-group"},
            {"consumer_id", "worker-0"},
            {"sequence", sequence}
        }.dump()));
        previous_sequence = sequence;

        reconnected->close(websocket::close_code::normal);
        ASSERT_TRUE(waitForSessionCount(0));
        EXPECT_EQ(groups.getCommittedOffset(
                      tenant_a_group, tenant_a_consumer),
                  sequence);
        EXPECT_EQ(groups.getCommittedOffset(
                      tenant_b_group, tenant_b_consumer),
                  0u);
        if (cycle + 1 < 8) {
            reconnected = connect("/v2/cdc/stream", "cdc-a-token");
            EXPECT_EQ(readJson(*reconnected).value("type", ""), "welcome");
            reconnected->write(asio::buffer(json{
                {"action", "subscribe"},
                {"group_id", "shared-group"},
                {"consumer_id", "worker-0"},
                {"collection", "orders"}
            }.dump()));
            EXPECT_EQ(
                readJson(*reconnected).value("action", ""),
                "subscribed");
        }
    }
}

TEST_F(CdcWebSocketNetworkTest, GenericFrameWithoutScopeIsRejectedWithZeroEvents) {
    auto stream = connect("/v2/ws", "insufficient-token");
    EXPECT_EQ(readJson(*stream).value("type", ""), "welcome");
    stream->write(asio::buffer(json{
        {"type", "subscribe"}, {"channel", "cdc"}, {"collection", "orders"}
    }.dump()));
    record("orders:must-not-deliver");
    EXPECT_THROW(readJson(*stream), beast::system_error);
    EXPECT_TRUE(waitForSessionCount(0));
}

TEST_F(CdcWebSocketNetworkTest, RevocationClosesSessionAndPreventsFurtherDelivery) {
    auto stream = connect("/v2/cdc/stream", "cdc-a-token");
    EXPECT_EQ(readJson(*stream).value("type", ""), "welcome");
    stream->write(asio::buffer(json{
        {"action", "subscribe"}, {"id", "orders"}, {"collection", "orders"}
    }.dump()));
    EXPECT_EQ(readJson(*stream).value("action", ""), "subscribed");

    record("orders:first");
    const auto first = readJson(*stream);
    EXPECT_EQ(first.value("key", ""), "orders:first");

    auth_->removeToken("cdc-a-token");
    record("orders:revoked");
    EXPECT_THROW(readJson(*stream), beast::system_error);
    EXPECT_TRUE(waitForSessionCount(0));
}

TEST_F(CdcWebSocketNetworkTest, PolicyRevocationPreventsFurtherDelivery) {
    auto stream = connect("/v2/cdc/stream", "cdc-a-token");
    EXPECT_EQ(readJson(*stream).value("type", ""), "welcome");
    stream->write(asio::buffer(json{
        {"action", "subscribe"}, {"id", "orders-policy"}, {"collection", "orders"}
    }.dump()));
    EXPECT_EQ(readJson(*stream).value("action", ""), "subscribed");

    record("orders:before-policy-revocation");
    EXPECT_EQ(readJson(*stream).value("key", ""),
              "orders:before-policy-revocation");

    ASSERT_TRUE(server_->getPolicyEngine()->removePolicy("cdc-orders-tenant-a"));
    record("orders:after-policy-revocation");
    EXPECT_THROW(readJson(*stream), beast::system_error);
    EXPECT_TRUE(waitForSessionCount(0));
}

} // namespace

#endif
