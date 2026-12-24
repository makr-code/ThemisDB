#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast/http.hpp>
#include <chrono>
#include <filesystem>
#include <future>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <thread>

#include "server/http_server.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"

namespace themis::server {
struct ServerAuthorizationTestAccess {
    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.local_endpoint().port();
    }
    static std::shared_ptr<Changefeed> changefeed(HttpServer& server) {
        return server.changefeed_;
    }
};
}

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = asio::ip::tcp;
using json = nlohmann::json;

class CdcHttpAuthorizationNetworkTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = std::filesystem::temp_directory_path() /
            ("themis-cdc-http-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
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
        config.feature_cdc = true;
        config.entity_tenant_id = "tenant-a";
        config.graceful_shutdown_timeout_ms = 250;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, db_, secondary_, graph_, vector_, tx_);

        auth_ = server_->getAuthMiddleware();
        addToken("reader-a", "principal-a", "tenant-a",
                 {"cdc:read"});
        addToken("reader-b", "principal-b", "tenant-a", {"cdc:read"});
        addToken("reader-other", "principal-other", "tenant-b",
                 {"cdc:read"});
        addToken("writer-a", "writer-a", "tenant-a", {"data:write"});

        auto* policies = server_->getPolicyEngine();
        ASSERT_NE(policies, nullptr);
        addPolicy(*policies, "principal-a", "orders", {"read"});
        addPolicy(*policies, "principal-b", "orders", {"read"});
        themis::PolicyEngine::Policy writer_policy;
        writer_policy.id = "writer-a-orders";
        writer_policy.subjects = {"writer-a"};
        writer_policy.actions = {"write"};
        writer_policy.resources = {"collection:orders"};
        writer_policy.effect_allow = true;
        policies->addPolicy(writer_policy);

        server_->start();
        port_ = themis::server::ServerAuthorizationTestAccess::boundPort(
            *server_);
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
            server_.reset();
        }
        tx_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            db_->close();
        }
        std::error_code ignored;
        std::filesystem::remove_all(db_path_, ignored);
    }

    void addToken(
        const std::string& token, const std::string& principal,
        const std::string& tenant,
        std::initializer_list<std::string> scopes) {
        themis::AuthMiddleware::TokenConfig config;
        config.token = token;
        config.user_id = principal;
        config.tenant_id = tenant;
        config.scopes.insert(scopes.begin(), scopes.end());
        auth_->addToken(std::move(config));
    }

    static void addPolicy(
        themis::PolicyEngine& engine, const std::string& principal,
        const std::string& collection,
        std::initializer_list<std::string> actions) {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                "tenant-a", collection);
        ASSERT_TRUE(resource.has_value());
        themis::PolicyEngine::Policy policy;
        policy.id = principal + "-" + collection;
        policy.subjects = {principal};
        policy.actions.insert(actions.begin(), actions.end());
        policy.resources = {*resource};
        policy.effect_allow = true;
        engine.addPolicy(policy);
    }

    http::response<http::string_body> request(
        http::verb verb, const std::string& target,
        const std::string& token,
        const json& body = {}) {
        asio::io_context io;
        beast::tcp_stream stream(io);
        tcp::resolver resolver(io);
        stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
        http::request<http::string_body> req{verb, target, 11};
        req.set(http::field::host, "127.0.0.1");
        if (!token.empty()) {
            req.set(http::field::authorization, "Bearer " + token);
        }
        if (verb == http::verb::post) {
            req.set(http::field::content_type, "application/json");
            req.body() = body.dump();
            req.prepare_payload();
        }
        http::write(stream, req);
        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        beast::error_code ignored;
        stream.socket().shutdown(tcp::socket::shutdown_both, ignored);
        return response;
    }

    std::vector<themis::Changefeed::ChangeEvent> waitForEvents(
        const std::string& key, size_t count) {
        const auto feed =
            themis::server::ServerAuthorizationTestAccess::changefeed(*server_);
        EXPECT_NE(feed, nullptr);
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(3);
        for (;;) {
            themis::Changefeed::ListOptions options;
            options.limit = std::numeric_limits<size_t>::max();
            options.key_prefix = key;
            const auto events = feed->listEvents(options);
            if (events.size() >= count) {
                return events;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return events;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    uint64_t publish(const std::string& key, int value = 1) {
        const auto response = request(
            http::verb::post, "/entities", "writer-a",
            {{"key", key},
             {"blob", json{{"value", value}}.dump()}});
        EXPECT_EQ(response.result(), http::status::created);
        const auto events = waitForEvents(key, 1);
        EXPECT_FALSE(events.empty());
        return json::parse(response.body()).value("sequence", 0);
    }

    static uint64_t latestSequence(
        const http::response<http::string_body>& response) {
        uint64_t latest = 0;
        std::istringstream lines(response.body());
        std::string line;
        while (std::getline(lines, line)) {
            if (line.rfind("id: ", 0) == 0) {
                latest = std::stoull(line.substr(4));
            }
        }
        return latest;
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> tx_;
    std::unique_ptr<themis::server::HttpServer> server_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    uint16_t port_ = 0;
};

TEST_F(CdcHttpAuthorizationNetworkTest,
       CollectionReadRequiresExactTenantPrincipalAndPolicy) {
    publish("orders:1");

    EXPECT_EQ(request(
        http::verb::get, "/changefeed?collection=orders", "reader-a")
        .result(), http::status::ok);
    EXPECT_EQ(request(
        http::verb::get, "/changefeed?collection=orders", "reader-other")
        .result(), http::status::forbidden);
    EXPECT_EQ(request(
        http::verb::get, "/changefeed?collection=orders", "")
        .result(), http::status::unauthorized);
    EXPECT_EQ(request(
        http::verb::get, "/changefeed", "reader-a")
        .result(), http::status::bad_request);
    EXPECT_EQ(request(
        http::verb::get, "/changefeed?key_prefix=orders", "reader-a")
        .result(), http::status::bad_request);

    ASSERT_TRUE(
        server_->getPolicyEngine()->removePolicy("principal-a-orders"));
    EXPECT_EQ(request(
        http::verb::get, "/changefeed?collection=orders", "reader-a")
        .result(), http::status::forbidden);
    addPolicy(
        *server_->getPolicyEngine(), "principal-a", "orders", {"read"});

    auth_->removeToken("reader-a");
    EXPECT_EQ(request(
        http::verb::get, "/changefeed?collection=orders", "reader-a")
        .result(), http::status::unauthorized);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       TransactionalOutboxIsTheOnlyHttpPublicationPath) {
    publish("orders:canonical", 1);
    auto events = waitForEvents("orders:canonical", 1);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.front().type,
              themis::Changefeed::ChangeEventType::EVENT_PUT);
    EXPECT_EQ(events.front().metadata.value("collection", ""), "orders");
    EXPECT_EQ(events.front().metadata.value("pk", ""), "canonical");
    EXPECT_EQ(events.front().metadata.value("tenant_id", ""), "tenant-a");
    EXPECT_EQ(events.front().metadata.value("principal_id", ""), "writer-a");
    EXPECT_EQ(events.front().metadata.value("cdc_operation", ""), "INSERT");
    EXPECT_FALSE(events.front().before_snapshot.has_value());
    ASSERT_TRUE(events.front().after_snapshot.has_value());
    EXPECT_EQ(json::parse(*events.front().after_snapshot)["value"], 1);
    EXPECT_TRUE(
        events.front().metadata.value("cdc_event_id", "").size() > 0u);
    EXPECT_TRUE(
        events.front().metadata.contains("_cdc_outbox_envelope_id"));

    publish("orders:canonical", 2);
    events = waitForEvents("orders:canonical", 2);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events.back().metadata.value("cdc_operation", ""), "UPDATE");
    ASSERT_TRUE(events.back().before_snapshot.has_value());
    ASSERT_TRUE(events.back().after_snapshot.has_value());
    EXPECT_EQ(json::parse(*events.back().before_snapshot)["value"], 1);
    EXPECT_EQ(json::parse(*events.back().after_snapshot)["value"], 2);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    EXPECT_EQ(waitForEvents("orders:canonical", 2).size(), 2u);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       ConsumerAckCannotCrossPrincipalScopeAndRejectsUndeliveredSequence) {
    publish("orders:ack");
    auto read = request(
        http::verb::get,
        "/changefeed/stream?collection=orders&keep_alive=false&consumer_id=shared",
        "reader-a");
    ASSERT_EQ(read.result(), http::status::ok);
    const auto sequence = latestSequence(read);
    ASSERT_GT(sequence, 0u);

    const auto foreign_ack = request(
        http::verb::post, "/changefeed/stream/ack", "reader-b",
        {{"collection", "orders"}, {"consumer_id", "shared"},
         {"up_to_sequence", sequence}});
    EXPECT_EQ(foreign_ack.result(), http::status::conflict);

    const auto own_ack = request(
        http::verb::post, "/changefeed/stream/ack", "reader-a",
        {{"collection", "orders"}, {"consumer_id", "shared"},
         {"up_to_sequence", sequence}});
    EXPECT_EQ(own_ack.result(), http::status::ok);

    const auto future_ack = request(
        http::verb::post, "/changefeed/stream/ack", "reader-a",
        {{"collection", "orders"}, {"consumer_id", "shared"},
         {"up_to_sequence", sequence + 1000}});
    EXPECT_EQ(future_ack.result(), http::status::conflict);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       ReplayParametersAreStrictlyValidatedAndBounded) {
    publish("orders:bounds-1");
    publish("orders:bounds-2");

    for (const auto& target : {
             "/changefeed?collection=orders&from_seq=-1",
             "/changefeed?collection=orders&from_seq=18446744073709551616",
             "/changefeed?collection=orders&limit=0",
             "/changefeed?collection=orders&limit=1001",
             "/changefeed?collection=orders&limit=18446744073709551616",
             "/changefeed?collection=orders&long_poll_ms=5001",
             "/changefeed?collection=orders&event_types=",
             "/changefeed?collection=orders&event_types=PUT,UNKNOWN",
             "/changefeed/stream?collection=orders&limit=1001",
             "/changefeed/stream?collection=orders&event_types=UNKNOWN"}) {
        EXPECT_EQ(
            request(http::verb::get, target, "reader-a").result(),
            http::status::bad_request)
            << target;
    }

    const auto valid = request(
        http::verb::get, "/changefeed?collection=orders&limit=1",
        "reader-a");
    ASSERT_EQ(valid.result(), http::status::ok);
    EXPECT_EQ(json::parse(valid.body())["events"].size(), 1u);

    asio::io_context io;
    beast::tcp_stream stream(io);
    tcp::resolver resolver(io);
    stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    http::request<http::string_body> invalid_resume{
        http::verb::get,
        "/changefeed/stream?collection=orders&keep_alive=false", 11};
    invalid_resume.set(http::field::host, "127.0.0.1");
    invalid_resume.set(http::field::authorization, "Bearer reader-a");
    invalid_resume.set("Last-Event-ID", "not-a-number");
    http::write(stream, invalid_resume);
    beast::flat_buffer buffer;
    http::response<http::string_body> response;
    http::read(stream, buffer, response);
    EXPECT_EQ(response.result(), http::status::bad_request);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       SerializedResponsesRejectByteLimitOverflow) {
    auto feed =
        themis::server::ServerAuthorizationTestAccess::changefeed(*server_);
    ASSERT_NE(feed, nullptr);
    themis::Changefeed::ChangeEvent event;
    event.key = "orders:oversized";
    event.value = std::string((8 * 1024 * 1024) + 1, 'x');
    event.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
    feed->recordEvent(std::move(event));

    EXPECT_EQ(
        request(
            http::verb::get, "/changefeed?collection=orders&limit=1",
            "reader-a")
            .result(),
        http::status::payload_too_large);
    EXPECT_EQ(
        request(
            http::verb::get,
            "/changefeed/stream?collection=orders&keep_alive=false&limit=1",
            "reader-a")
            .result(),
        http::status::payload_too_large);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       CorruptReplayReturnsServiceUnavailableWithoutPartialSuccess) {
    publish("orders:valid-before-corruption");
    const auto feed =
        themis::server::ServerAuthorizationTestAccess::changefeed(*server_);
    ASSERT_NE(feed, nullptr);

    themis::Changefeed::ChangeEvent event;
    event.key = "orders:corrupt";
    event.value = "{}";
    event.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
    const auto stored = feed->recordEvent(std::move(event));
    char key[128];
    std::snprintf(
        key, sizeof(key), "changefeed:%020llu",
        static_cast<unsigned long long>(stored.sequence));
    ASSERT_TRUE(
        db_->getRawDB()->Put(rocksdb::WriteOptions{}, key, "{not-json").ok());

    const auto response = request(
        http::verb::get, "/changefeed?collection=orders", "reader-a");
    EXPECT_EQ(response.result(), http::status::service_unavailable);
    EXPECT_EQ(response.body().find("orders:valid-before-corruption"),
              std::string::npos);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       LiveStreamStopsBeforeEventAfterCredentialRevocation) {
    auto stream = std::async(std::launch::async, [this] {
        return request(
            http::verb::get,
            "/changefeed/stream?collection=orders&keep_alive=true&max_seconds=5",
            "reader-a");
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    auth_->removeToken("reader-a");
    publish("orders:after-revocation");

    const auto started = std::chrono::steady_clock::now();
    auto response = stream.get();
    EXPECT_LT(
        std::chrono::steady_clock::now() - started,
        std::chrono::seconds(2));
    EXPECT_EQ(response.body().find("orders:after-revocation"),
              std::string::npos);
}

TEST_F(CdcHttpAuthorizationNetworkTest,
       LiveStreamDeliversAuthorizedCollectionEvent) {
    auto stream = std::async(std::launch::async, [this] {
        return request(
            http::verb::get,
            "/changefeed/stream?collection=orders&keep_alive=true&max_seconds=3",
            "reader-a");
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    publish("orders:live");
    auto response = stream.get();

    EXPECT_NE(response.body().find("orders:live"), std::string::npos);
}

}  // namespace
