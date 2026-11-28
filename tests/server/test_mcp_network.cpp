#include <gtest/gtest.h>
#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "mcp_test_access.h"
#include "server/http_server.h"
#include "server/mcp_server.h"
#include "server/mcp_subscription_stream.h"
#include "server/policy_engine.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

namespace themis::server {
struct McpHttpTestAccess {
    static void setAuth(HttpServer& server) {
        server.auth_ = std::make_shared<themis::AuthMiddleware>();
        themis::AuthMiddleware::TokenConfig token;
        token.token = "mcp-network-admin-token";
        token.user_id = "mcp-admin";
        token.scopes = {"admin"};
        server.auth_->addToken(std::move(token));
        themis::AuthMiddleware::TokenConfig reader;
        reader.token = "mcp-network-reader-token";
        reader.user_id = "mcp-reader";
        reader.scopes = {"read"};
        server.auth_->addToken(std::move(reader));
        themis::AuthMiddleware::TokenConfig tenant;
        tenant.token = "mcp-network-tenant-token";
        tenant.user_id = "mcp-tenant-admin";
        tenant.tenant_id = "tenant-a";
        tenant.scopes = {"admin"};
        server.auth_->addToken(std::move(tenant));
        themis::AuthMiddleware::TokenConfig denied;
        denied.token = "mcp-network-denied-token";
        denied.user_id = "mcp-denied";
        denied.scopes = {"admin"};
        server.auth_->addToken(std::move(denied));
        if (!server.policy_engine_) {
            server.policy_engine_ = std::make_unique<themis::PolicyEngine>();
        }
        themis::PolicyEngine::Policy policy;
        policy.id = "mcp-network-test";
        policy.subjects = {"mcp-admin", "mcp-tenant-admin"};
        policy.actions = {"mcp.request"};
        policy.resources = {"/mcp"};
        policy.effect_allow = true;
        server.policy_engine_->addPolicy(policy);
        server.cors_allowed_origins_.push_back("https://mcp-client.example");
    }

    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.local_endpoint().port();
    }

    static void clearAuth(HttpServer& server) {
        server.auth_.reset();
    }

    static auto routeWithoutPeerContext(
        HttpServer& server, const boost::beast::http::request<boost::beast::http::string_body>& request) {
        return server.routeRequest(request, {});
    }

    static auto routeWithVerifiedPeer(
        HttpServer& server,
        const boost::beast::http::request<boost::beast::http::string_body>& request) {
        return server.routeRequest(request, {}, true);
    }

    static void setAuditLogger(
        HttpServer& server, std::shared_ptr<themis::utils::AuditLogger> audit_logger) {
        server.audit_logger_ = std::move(audit_logger);
    }

    static void revokeAdmin(HttpServer& server) {
        server.auth_->removeToken("mcp-network-admin-token");
    }

    static void setAddressPolicy(HttpServer& server, bool allow) {
        setAddressPolicyPrefix(server, allow, "127.0.0.1");
    }

    static void setAddressPolicyPrefix(HttpServer& server, bool allow,
                                       std::string_view prefix) {
        server.policy_engine_->removePolicy("mcp-network-test");
        themis::PolicyEngine::Policy policy;
        policy.id = "mcp-network-test";
        policy.subjects = {"mcp-admin"};
        policy.actions = {"mcp.request"};
        policy.resources = {"/mcp"};
        policy.allowed_ip_prefixes = {std::string(prefix)};
        policy.effect_allow = allow;
        server.policy_engine_->addPolicy(policy);
    }

    static void registerPrompt(HttpServer& server) {
        server.mcp_server_->registerPrompt(
            "network-test-prompt", "Prompt schema conversion test",
            {{"type", "object"},
             {"properties", {{"topic", {{"type", "string"}, {"description", "A topic"}}}}},
             {"required", {"topic"}}},
            [](const std::string&, const nlohmann::json&) { return nlohmann::json::array(); });
    }

    static void registerTool(HttpServer& server) {
        server.mcp_server_->registerTool(
            "network-test-tool", "Subscription test",
            {{"type", "object"}},
            [](const nlohmann::json&) { return nlohmann::json::object(); });
    }

    static void setApprovalGuard(HttpServer& server) {
        themis::security::AiOperationGuard::Config config;
        config.approval_threshold = themis::security::OperationClass::DESTRUCTIVE;
        config.auto_snapshot = false;
        McpServerTestAccess::setGuard(*server.mcp_server_, config);
    }

    static void registerApprovalTool(HttpServer& server) {
        auto mcp = server.mcp_server_;
        mcp->registerTool(
            "delete_entity", "Network approval attribution test",
            {{"type", "object"}},
            [mcp](const nlohmann::json& args) {
                if (const auto decision = McpServerTestAccess::guard(
                        *mcp, "delete_entity", args)) {
                    return *decision;
                }
                return nlohmann::json{{"status", "executed"}};
            });
    }

    static nlohmann::json pendingApprovals(HttpServer& server) {
        return McpServerTestAccess::pending(*server.mcp_server_);
    }

    static nlohmann::json dispatch(HttpServer& server, const nlohmann::json& request) {
        return server.mcp_server_->handleProtocolRequest(request);
    }
};
}

namespace {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;
using json = nlohmann::json;

class CapturingAuditLogger final : public themis::utils::AuditLogger {
public:
    void logEvent(const json& event) override {
        std::lock_guard lock(mutex);
        events.push_back(event);
    }

    std::mutex mutex;
    std::vector<json> events;
};

constexpr std::string_view kProtocolVersion = "2026-07-28";
constexpr std::string_view kOrigin = "https://mcp-client.example";

template <typename Request>
void addForgedPeerHeaders(Request& request, std::string_view forwarded_for = "192.0.2.9") {
    request.set("X-Forwarded-For", forwarded_for);
    request.insert("X-Forwarded-For", "192.0.2.10");
    request.set("X-Real-IP", "192.0.2.9");
    request.insert("X-Real-IP", "192.0.2.10");
    request.set("X-Themis-Peer-Addr", "192.0.2.9");
    request.insert("X-Themis-Peer-Addr", "192.0.2.10");
}

json discoverRequest(std::string id) {
    return {
        {"jsonrpc", "2.0"},
        {"id", std::move(id)},
        {"method", "server/discover"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientInfo", {
                    {"name", "ThemisDB-network-test"},
                    {"version", "1.0"}
                }},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}
            }}
        }}
    };
}

TEST(McpProtocolDispatchTest, NotificationsNeverReturnProtocolErrors) {
    asio::io_context io;
    themis::server::McpServer server(io);
    bool called = false;
    server.registerTool("test", "test", json::object(),
                        [&called](const json&) { called = true; return json::object(); });

    const json meta = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    for (const auto& params : {
             json::object(),
             json::array(),
             json{{"_meta", nullptr}},
             json{{"_meta", {{"io.modelcontextprotocol/protocolVersion", "unsupported"},
                             {"io.modelcontextprotocol/clientCapabilities", json::object()}}}},
             json{{"_meta", meta}, {"name", "test"}, {"arguments", json::object()}}}) {
        EXPECT_TRUE(server.handleProtocolRequest({
            {"jsonrpc", "2.0"}, {"method", "tools/call"}, {"params", params}
        }).is_null()) << params.dump();
    }
    EXPECT_FALSE(called);

    const auto request_error = server.handleProtocolRequest({
        {"jsonrpc", "2.0"}, {"id", "request"}, {"method", "ping"}
    });
    EXPECT_EQ(request_error["id"], "request");
    EXPECT_EQ(request_error["error"]["code"], -32600);
    const auto invalid_message = server.handleProtocolRequest({
        {"jsonrpc", "1.0"}, {"method", "ping"}
    });
    ASSERT_TRUE(invalid_message.contains("id"));
    EXPECT_TRUE(invalid_message["id"].is_null());
    EXPECT_EQ(invalid_message["error"]["code"], -32600);
    const auto invalid_params = server.handleProtocolRequest({
        {"jsonrpc", "2.0"}, {"method", "ping"}, {"params", 3}
    });
    ASSERT_TRUE(invalid_params.contains("id"));
    EXPECT_TRUE(invalid_params["id"].is_null());
    EXPECT_EQ(invalid_params["error"]["code"], -32600);
}

template <typename Stream>
void readSubscriptionData(asio::io_context& io, Stream& stream, beast::flat_buffer& buffer,
                          http::response_parser<http::string_body>& parser, bool header) {
    beast::get_lowest_layer(stream).expires_after(std::chrono::seconds(20));
    beast::error_code result = asio::error::would_block;
    auto handler = [&result](beast::error_code error, std::size_t) { result = error; };
    if (header) {
        http::async_read_header(stream, buffer, parser, handler);
    } else {
        http::async_read_some(stream, buffer, parser, handler);
    }
    io.restart();
    io.run();
    if (result) {
        throw beast::system_error(result);
    }
}

template <typename Stream>
json nextSubscriptionEvent(asio::io_context& io, Stream& stream, beast::flat_buffer& buffer,
                           http::response_parser<http::string_body>& parser,
                           std::size_t& offset) {
    while (true) {
        const auto& body = parser.get().body();
        const auto end = body.find("\r\n\r\n", offset);
        if (end != std::string::npos) {
            if (body.compare(offset, 6, "data: ") != 0) {
                throw std::runtime_error("invalid SSE event");
            }
            auto result = json::parse(body.substr(offset + 6, end - offset - 6));
            offset = end + 4;
            return result;
        }
        if (parser.is_done()) {
            throw std::runtime_error("subscription ended before next event");
        }
        readSubscriptionData(io, stream, buffer, parser, false);
    }
}

class SubscriptionClient {
public:
    SubscriptionClient(uint16_t port, const json& body, std::string forwarded_for = {})
        : stream_(io_) {
        tcp::resolver resolver(io_);
        stream_.connect(resolver.resolve("127.0.0.1", std::to_string(port)));
        http::request<http::string_body> request{http::verb::post, "/mcp", 11};
        request.set(http::field::host, "127.0.0.1");
        request.set(http::field::authorization, "Bearer mcp-network-admin-token");
        request.set(http::field::origin, std::string(kOrigin));
        if (!forwarded_for.empty()) {
            addForgedPeerHeaders(request, forwarded_for);
        }
        request.set(http::field::content_type, "application/json");
        request.set(http::field::accept, "application/json, text/event-stream");
        request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
        request.set("Mcp-Method", "subscriptions/listen");
        request.body() = body.dump();
        request.prepare_payload();
        http::write(stream_, request);
        readSubscriptionData(io_, stream_, buffer_, parser_, true);
        if (parser_.get().result() != http::status::ok ||
            parser_.get()[http::field::content_type] != "text/event-stream; charset=utf-8") {
            http::read(stream_, buffer_, parser_);
            throw std::runtime_error("subscription did not return an SSE stream: " +
                                     std::to_string(parser_.get().result_int()) + " " +
                                     parser_.get().body());
        }
    }

    json next() {
        return nextSubscriptionEvent(io_, stream_, buffer_, parser_, offset_);
    }

    void disconnect() {
        beast::error_code error;
        stream_.socket().shutdown(tcp::socket::shutdown_both, error);
        stream_.socket().close(error);
    }

private:
    asio::io_context io_;
    beast::tcp_stream stream_;
    beast::flat_buffer buffer_;
    http::response_parser<http::string_body> parser_;
    std::size_t offset_ = 0;
};

void createTestCertificate(const std::filesystem::path& cert_path,
                           const std::filesystem::path& key_path) {
    using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using Certificate = std::unique_ptr<X509, decltype(&X509_free)>;
    using Extension = std::unique_ptr<X509_EXTENSION, decltype(&X509_EXTENSION_free)>;
    using Bio = std::unique_ptr<BIO, decltype(&BIO_free)>;
    Key key(EVP_RSA_gen(2048), EVP_PKEY_free);
    Certificate cert(X509_new(), X509_free);
    if (!key || !cert ||
        !X509_set_version(cert.get(), 2) ||
        !ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1) ||
        !X509_gmtime_adj(X509_getm_notBefore(cert.get()), 0) ||
        !X509_gmtime_adj(X509_getm_notAfter(cert.get()), 3600) ||
        !X509_set_pubkey(cert.get(), key.get())) {
        throw std::runtime_error("failed to create test certificate");
    }
    X509_NAME* name = X509_get_subject_name(cert.get());
    if (!name || !X509_NAME_add_entry_by_txt(
            name, "CN", MBSTRING_ASC,
            reinterpret_cast<const unsigned char*>("localhost"), -1, -1, 0) ||
        !X509_set_issuer_name(cert.get(), name)) {
        throw std::runtime_error("failed to create test certificate subject");
    }
    Extension san(X509V3_EXT_nconf_nid(nullptr, nullptr, NID_subject_alt_name,
                                      "DNS:localhost"), X509_EXTENSION_free);
    if (!san || !X509_add_ext(cert.get(), san.get(), -1) ||
        !X509_sign(cert.get(), key.get(), EVP_sha256())) {
        throw std::runtime_error("failed to sign test certificate");
    }
    Bio cert_file(BIO_new_file(cert_path.string().c_str(), "wb"), BIO_free);
    Bio key_file(BIO_new_file(key_path.string().c_str(), "wb"), BIO_free);
    if (!cert_file || !key_file || !PEM_write_bio_X509(cert_file.get(), cert.get()) ||
        !PEM_write_bio_PrivateKey(key_file.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr)) {
        throw std::runtime_error("failed to write test certificate");
    }
}

class McpNetworkTest : public ::testing::Test {
protected:
    virtual bool useTls() const { return false; }

    void SetUp() override {
        db_path_ = std::filesystem::temp_directory_path() /
            ("themis_mcp_network_" + std::to_string(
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
        config.enable_mcp = true;
        config.enable_websocket = true;
        if (useTls()) {
            const auto cert = db_path_ / "mcp-test-cert.pem";
            const auto key = db_path_ / "mcp-test-key.pem";
            createTestCertificate(cert, key);
            config.enable_tls = true;
            config.tls_cert_path = cert.string();
            config.tls_key_path = key.string();
            config.tls_min_version = "TLSv1.2";
        }
        config.health_error_service_enabled = false;
        config.graceful_shutdown_timeout_ms = 250;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, db_, secondary_, graph_, vector_, tx_);
        themis::server::McpHttpTestAccess::setAuth(*server_);
        themis::server::McpHttpTestAccess::setAuditLogger(
            *server_, std::make_shared<CapturingAuditLogger>());
        server_->start();
        port_ = themis::server::McpHttpTestAccess::boundPort(*server_);
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
            server_.reset();
        }
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    http::response<http::string_body> postMcp(
        const json& body, std::string protocol_header = std::string(kProtocolVersion),
        std::string origin = std::string(kOrigin),
        std::string authorization = "Bearer mcp-network-admin-token",
        std::string target = "/mcp",
        std::string accept = "application/json, text/event-stream",
        std::string additional_accept = {},
        std::string forwarded_for = {}) const {
        asio::io_context io;
        tcp::resolver resolver(io);
        beast::tcp_stream stream(io);
        stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));

        http::request<http::string_body> request{http::verb::post, target, 11};
        request.set(http::field::host, "127.0.0.1");
        if (!authorization.empty()) {
            request.set(http::field::authorization, authorization);
        }
        request.set(http::field::origin, origin);
        if (!forwarded_for.empty()) {
            addForgedPeerHeaders(request, forwarded_for);
        }
        request.set(http::field::content_type, "application/json");
        request.set(http::field::accept, accept);
        if (!additional_accept.empty()) {
            request.insert(http::field::accept, additional_accept);
        }
        request.set("MCP-Protocol-Version", std::move(protocol_header));
        request.set("Mcp-Method", body.value("method", ""));
        request.body() = body.dump();
        request.prepare_payload();
        const auto exchange = [&](auto& transport) {
            http::write(transport, request);
            beast::flat_buffer buffer;
            http::response<http::string_body> response;
            http::read(transport, buffer, response);
            beast::error_code error;
            auto& socket = beast::get_lowest_layer(transport).socket();
            socket.shutdown(tcp::socket::shutdown_both, error);
            socket.close(error);
            return response;
        };
        if (useTls()) {
            asio::ssl::context ssl(asio::ssl::context::tls_client);
            ssl.load_verify_file((db_path_ / "mcp-test-cert.pem").string());
            ssl.set_verify_mode(asio::ssl::verify_peer);
            ssl.set_verify_callback(asio::ssl::host_name_verification("localhost"));
            beast::ssl_stream<beast::tcp_stream> tls(std::move(stream), ssl);
            tls.handshake(asio::ssl::stream_base::client);
            return exchange(tls);
        }
        return exchange(stream);
    }

    std::vector<std::unique_ptr<SubscriptionClient>> openSubscriptionClients(
        int count, const std::string& id_prefix, int startup_batch_size = 8) const {
        if (count < 0 || startup_batch_size < 1) {
            throw std::invalid_argument("subscription count and startup batch size must be valid");
        }
        std::vector<std::unique_ptr<SubscriptionClient>> clients;
        clients.reserve(static_cast<std::size_t>(count));
        for (int batch_start = 0; batch_start < count; batch_start += startup_batch_size) {
            std::vector<std::future<std::unique_ptr<SubscriptionClient>>> pending;
            const auto batch_end = std::min(batch_start + startup_batch_size, count);
            pending.reserve(static_cast<std::size_t>(batch_end - batch_start));
            for (int i = batch_start; i < batch_end; ++i) {
                auto request = discoverRequest(id_prefix + std::to_string(i));
                request["method"] = "subscriptions/listen";
                request["params"]["notifications"] = json::object();
                const auto expected_id = request["id"];
                pending.push_back(std::async(
                    std::launch::async,
                    [port = port_, request = std::move(request), expected_id] {
                        auto client = std::make_unique<SubscriptionClient>(port, request);
                        const auto acknowledgment = client->next();
                        if (acknowledgment.value("method", std::string{}) !=
                                "notifications/subscriptions/acknowledged" ||
                            acknowledgment["params"]["_meta"]
                                           ["io.modelcontextprotocol/subscriptionId"] != expected_id) {
                            throw std::runtime_error(
                                "MCP subscription acknowledgment did not match request");
                        }
                        return client;
                    }));
            }
            for (std::size_t i = 0; i < pending.size(); ++i) {
                try {
                    clients.push_back(pending[i].get());
                } catch (const std::exception& error) {
                    throw std::runtime_error(
                        "MCP subscription startup failed at index " +
                        std::to_string(batch_start + static_cast<int>(i)) + ": " + error.what());
                }
            }
        }
        return clients;
    }

    void runSdkProbe(bool tls) {
        if (tls) {
            std::cout << "MCP_SDK_CERT=" << (db_path_ / "mcp-test-cert.pem").string() << std::endl;
        }
        std::cout << "MCP_SDK_PORT=" << port_ << std::endl;
        std::string command;
        while (std::getline(std::cin, command)) {
            if (command == "prompt") {
                themis::server::McpHttpTestAccess::registerPrompt(*server_);
            } else if (command == "stop") {
                return;
            } else {
                FAIL() << "Unknown SDK probe command";
            }
        }
        FAIL() << "SDK probe input closed before stop";
    }

    std::filesystem::path db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> tx_;
    std::unique_ptr<themis::server::HttpServer> server_;
    uint16_t port_ = 0;
};

class McpTlsNetworkTest : public McpNetworkTest {
protected:
    bool useTls() const override { return true; }
    void checkTlsSubscriptionCompletes(bool rotate);
};

TEST_F(McpNetworkTest, DISABLED_SdkProbe) {
    runSdkProbe(false);
}

TEST_F(McpTlsNetworkTest, DISABLED_SdkProbeTls) {
    runSdkProbe(true);
}

TEST(McpSubscriptionLifecycleTest, ShutdownBeforeStartWritesValidResponse) {
    asio::io_context io;
    tcp::acceptor acceptor(io, {asio::ip::address_v4::loopback(), 0});
    tcp::socket client(io);
    client.connect(acceptor.local_endpoint());
    tcp::socket socket(io);
    acceptor.accept(socket);

    auto manager = std::make_shared<themis::server::detail::McpSubscriptionManager>(
        [](const auto&) { return true; });
    const auto slot = manager->reserve();
    ASSERT_NE(slot, 0);
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    auto stream = std::make_shared<themis::server::detail::McpSubscriptionStream<tcp::socket>>(
        std::move(socket), manager, slot, "early-shutdown", json::object(),
        [] { return std::array<std::uint64_t, 3>{}; }, request, false);
    ASSERT_TRUE(manager->attach(slot, stream));

    stream->shutdown();
    io.poll();
    stream->start();
    stream->start();
    io.restart();
    io.run();

    beast::flat_buffer buffer;
    http::response<http::string_body> response;
    beast::error_code error;
    http::read(client, buffer, response, error);
    ASSERT_FALSE(error) << error.message();
    EXPECT_EQ(response.result(), http::status::ok);
    const auto& body = response.body();
    const auto acknowledgment = body.find("notifications/subscriptions/acknowledged");
    const auto completion = body.find("\"resultType\":\"complete\"");
    ASSERT_NE(acknowledgment, std::string::npos);
    ASSERT_NE(completion, std::string::npos);
    EXPECT_LT(acknowledgment, completion);
}

TEST(McpSubscriptionLifecycleTest, StartAfterShutdownDeadlineDoesNotWrite) {
    asio::io_context io;
    tcp::acceptor acceptor(io, {asio::ip::address_v4::loopback(), 0});
    tcp::socket client(io);
    client.connect(acceptor.local_endpoint());
    tcp::socket socket(io);
    acceptor.accept(socket);

    auto manager = std::make_shared<themis::server::detail::McpSubscriptionManager>(
        [](const auto&) { return true; });
    const auto slot = manager->reserve();
    ASSERT_NE(slot, 0);
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    auto stream = std::make_shared<themis::server::detail::McpSubscriptionStream<tcp::socket>>(
        std::move(socket), manager, slot, "late-start", json::object(),
        [] { return std::array<std::uint64_t, 3>{}; }, request, false);
    ASSERT_TRUE(manager->attach(slot, stream));

    stream->shutdown();
    io.run();
    stream->start();
    io.restart();
    io.run();

    std::array<char, 1> data{};
    beast::error_code error;
    const auto count = client.read_some(asio::buffer(data), error);
    EXPECT_EQ(count, 0);
    EXPECT_EQ(error, asio::error::eof);
    EXPECT_TRUE(manager->shutdown());
}

TEST_F(McpNetworkTest, SubscriptionsFilterNotificationsAndCompleteOnShutdown) {
    auto prompt_request = discoverRequest("prompt-subscription");
    prompt_request["method"] = "subscriptions/listen";
    prompt_request["params"]["notifications"] = {
        {"promptsListChanged", true}, {"toolsListChanged", false},
        {"resourceSubscriptions", json::array({"file:///unsupported"})}
    };
    auto tool_request = discoverRequest("tool-subscription");
    tool_request["method"] = "subscriptions/listen";
    tool_request["params"]["notifications"] = {{"toolsListChanged", true}};
    SubscriptionClient prompts(port_, prompt_request);
    SubscriptionClient tools(port_, tool_request);

    const auto prompt_ack = prompts.next();
    const auto tool_ack = tools.next();
    EXPECT_EQ(prompt_ack["method"], "notifications/subscriptions/acknowledged");
    EXPECT_EQ(prompt_ack["params"]["_meta"]["io.modelcontextprotocol/subscriptionId"],
              "prompt-subscription");
    EXPECT_EQ(prompt_ack["params"]["notifications"], json({{"promptsListChanged", true}}));
    EXPECT_EQ(tool_ack["method"], "notifications/subscriptions/acknowledged");
    EXPECT_EQ(tool_ack["params"]["notifications"], json({{"toolsListChanged", true}}));

    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_EQ(prompts.next()["method"], "notifications/prompts/list_changed");
    themis::server::McpHttpTestAccess::registerTool(*server_);
    const auto tool_event = tools.next();
    EXPECT_EQ(tool_event["method"], "notifications/tools/list_changed");
    EXPECT_EQ(tool_event["params"]["_meta"]["io.modelcontextprotocol/subscriptionId"],
              "tool-subscription");
    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_EQ(prompts.next()["method"], "notifications/prompts/list_changed");

    server_->stop();
    const auto prompt_complete = prompts.next();
    const auto tool_complete = tools.next();
    EXPECT_EQ(prompt_complete["id"], "prompt-subscription");
    EXPECT_EQ(prompt_complete["result"]["resultType"], "complete");
    EXPECT_EQ(prompt_complete["result"]["_meta"]["io.modelcontextprotocol/subscriptionId"],
              "prompt-subscription");
    EXPECT_EQ(tool_complete["id"], "tool-subscription");
    EXPECT_EQ(tool_complete["result"]["resultType"], "complete");
}

TEST_F(McpNetworkTest, SubscriptionsRejectInvalidFiltersAndRespectSecurityGates) {
    auto request = discoverRequest("subscription");
    request["method"] = "subscriptions/listen";
    request["params"]["notifications"] = {{"toolsListChanged", "yes"}};
    EXPECT_EQ(postMcp(request).result(), http::status::bad_request);
    request["params"]["notifications"] = {{"resourceSubscriptions", json::array({42})}};
    EXPECT_EQ(postMcp(request).result(), http::status::bad_request);
    request["params"]["notifications"] = json::object();
    request.erase("id");
    EXPECT_EQ(postMcp(request).result(), http::status::bad_request);
    request["id"] = "subscription";
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), "https://untrusted.example").result(),
              http::status::forbidden);
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin), "").result(),
              http::status::unauthorized);
}

TEST_F(McpNetworkTest, SubscriptionStopsBeforeEventAfterTokenRevocation) {
    auto request = discoverRequest("revoked-subscription");
    request["method"] = "subscriptions/listen";
    request["params"]["notifications"] = {{"promptsListChanged", true}};
    SubscriptionClient client(port_, request, "192.0.2.9");
    EXPECT_EQ(client.next()["method"], "notifications/subscriptions/acknowledged");

    const auto revoked_at = std::chrono::steady_clock::now();
    themis::server::McpHttpTestAccess::revokeAdmin(*server_);
    EXPECT_THROW(client.next(), beast::system_error);
    EXPECT_LT(std::chrono::steady_clock::now() - revoked_at, std::chrono::seconds(10));
}

TEST_F(McpNetworkTest, SubscriptionRechecksPolicyUsingOriginalClientAddress) {
    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, true);
    auto request = discoverRequest("policy-subscription");
    request["method"] = "subscriptions/listen";
    request["params"]["notifications"] = {{"promptsListChanged", true}};
    SubscriptionClient client(port_, request, "192.0.2.9");
    EXPECT_EQ(client.next()["method"], "notifications/subscriptions/acknowledged");
    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_EQ(client.next()["method"], "notifications/prompts/list_changed");

    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, false);
    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_THROW(client.next(), beast::system_error);
}

TEST_F(McpNetworkTest, SubscriptionIgnoresForgedForwardedAddress) {
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "127.0.0.1");
    auto request = discoverRequest("forged-subscription");
    request["method"] = "subscriptions/listen";
    request["params"]["notifications"] = {{"promptsListChanged", true}};

    SubscriptionClient forged(port_, request, "192.0.2.9");
    EXPECT_EQ(forged.next()["method"], "notifications/subscriptions/acknowledged");
    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_EQ(forged.next()["method"], "notifications/prompts/list_changed");

    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "192.0.2.");
    EXPECT_THROW(
        (void)SubscriptionClient(port_, request, "192.0.2.9"),
        std::runtime_error);
}

TEST_F(McpNetworkTest, StreamableHttpUsesAuthenticatedLoopbackAddress) {
    const auto request = discoverRequest("loopback-http");
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "127.0.0.1");
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                       "Bearer mcp-network-admin-token", "/mcp",
                       "application/json, text/event-stream", {}, "192.0.2.9").result(),
              http::status::ok);

    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "192.0.2.");
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                       "Bearer mcp-network-admin-token", "/mcp",
                       "application/json, text/event-stream", {}, "192.0.2.9").result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, DirectRequestsCannotForgePeerContext) {
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "localhost");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "server/discover");
    request.body() = discoverRequest("direct-peer").dump();
    request.prepare_payload();
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(*server_, request).result(),
              http::status::service_unavailable);
    addForgedPeerHeaders(request);
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(*server_, request).result(),
              http::status::service_unavailable);
}

TEST_F(McpNetworkTest, McpAuthorizationEmitsOneDecisionAuditEvent) {
    auto audit_logger = std::make_shared<CapturingAuditLogger>();
    themis::server::McpHttpTestAccess::setAuditLogger(*server_, audit_logger);

    auto body = discoverRequest("single-audit-decision");
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "127.0.0.1");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    request.set(http::field::origin, std::string(kOrigin));
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "server/discover");
    request.set("X-Themis-Peer-Addr", "127.0.0.1");
    request.body() = body.dump();
    request.prepare_payload();

    const auto response =
        themis::server::McpHttpTestAccess::routeWithVerifiedPeer(*server_, request);
    EXPECT_EQ(response.result(), http::status::ok);
    ASSERT_EQ(audit_logger->events.size(), 1);
    EXPECT_EQ(audit_logger->events.front()["event_type"], "LOGIN_SUCCESS");
    EXPECT_EQ(audit_logger->events.front()["details"]["decision"], "allowed");
}

TEST_F(McpTlsNetworkTest, StreamableHttpsUsesAuthenticatedLoopbackAddress) {
    const auto request = discoverRequest("loopback-https");
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "127.0.0.1");
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                       "Bearer mcp-network-admin-token", "/mcp",
                       "application/json, text/event-stream", {}, "192.0.2.9").result(),
              http::status::ok);
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "192.0.2.");
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                       "Bearer mcp-network-admin-token", "/mcp",
                       "application/json, text/event-stream", {}, "192.0.2.9").result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, SubscriptionCapacityIsReleasedOnDisconnect) {
    constexpr int kCapacity = 64;
    auto clients = openSubscriptionClients(kCapacity, "capacity-");
    auto excess_request = discoverRequest("capacity-excess");
    excess_request["method"] = "subscriptions/listen";
    excess_request["params"]["notifications"] = json::object();
    EXPECT_EQ(postMcp(excess_request).result(), http::status::service_unavailable);
    clients.front()->disconnect();
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    excess_request["id"] = kCapacity;
    auto replacement = std::make_unique<SubscriptionClient>(port_, excess_request);
    try {
        EXPECT_EQ(replacement->next()["params"]["_meta"]["io.modelcontextprotocol/subscriptionId"],
                  kCapacity);
    } catch (const std::exception& error) {
        FAIL() << "replacement subscription failed after capacity release: " << error.what();
    }
    clients.push_back(std::move(replacement));

    const auto revoked_at = std::chrono::steady_clock::now();
    themis::server::McpHttpTestAccess::revokeAdmin(*server_);
    EXPECT_THROW(clients[1]->next(), beast::system_error);
    EXPECT_LT(std::chrono::steady_clock::now() - revoked_at, std::chrono::seconds(10));
    for (auto& client : clients) {
        client->disconnect();
    }
}

TEST_F(McpNetworkTest, SimultaneousAdmissionSupportsFullSubscriptionCapacity) {
    constexpr int kCapacity = 64;
    auto clients = openSubscriptionClients(kCapacity, "simultaneous-capacity-", kCapacity);
    auto excess_request = discoverRequest("simultaneous-capacity-excess");
    excess_request["method"] = "subscriptions/listen";
    excess_request["params"]["notifications"] = json::object();
    EXPECT_EQ(postMcp(excess_request).result(), http::status::service_unavailable);
    for (auto& client : clients) {
        client->disconnect();
    }
}

TEST_F(McpNetworkTest, ShutdownCompletesAtSubscriptionCapacity) {
    constexpr int kCapacity = 64;
    constexpr auto kShutdownBound = std::chrono::seconds(5);
    auto clients = openSubscriptionClients(kCapacity, "shutdown-capacity-");

    const auto shutdown_started = std::chrono::steady_clock::now();
    server_->stop();
    EXPECT_LT(std::chrono::steady_clock::now() - shutdown_started, kShutdownBound);
    for (int i = 0; i < kCapacity; ++i) {
        try {
            const auto completion = clients[static_cast<std::size_t>(i)]->next();
            const auto expected_id = "shutdown-capacity-" + std::to_string(i);
            EXPECT_EQ(completion["id"], expected_id);
            EXPECT_EQ(completion["result"]["resultType"], "complete");
            EXPECT_EQ(completion["result"]["_meta"]["io.modelcontextprotocol/subscriptionId"],
                      expected_id);
        } catch (const std::exception& error) {
            FAIL() << "shutdown completion failed for stream " << i << ": " << error.what();
        }
    }
}

void McpTlsNetworkTest::checkTlsSubscriptionCompletes(bool rotate) {
    asio::io_context io;
    asio::ssl::context ssl(asio::ssl::context::tls_client);
    ssl.set_verify_mode(asio::ssl::verify_none);
    beast::ssl_stream<beast::tcp_stream> stream(io, ssl);
    tcp::resolver resolver(io);
    beast::get_lowest_layer(stream).connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(asio::ssl::stream_base::client);
    auto body = discoverRequest("tls-subscription");
    body["method"] = "subscriptions/listen";
    body["params"]["notifications"] = {{"promptsListChanged", true}};
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "localhost");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    request.set(http::field::origin, std::string(kOrigin));
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "subscriptions/listen");
    request.body() = body.dump();
    request.prepare_payload();
    http::write(stream, request);
    beast::flat_buffer buffer;
    http::response_parser<http::string_body> parser;
    readSubscriptionData(io, stream, buffer, parser, true);
    ASSERT_EQ(parser.get().result(), http::status::ok);
    EXPECT_FALSE(parser.get()[http::field::strict_transport_security].empty());
    std::size_t offset = 0;
    EXPECT_EQ(nextSubscriptionEvent(io, stream, buffer, parser, offset)["method"],
              "notifications/subscriptions/acknowledged");

    if (rotate) {
        const auto old_cert = db_path_ / "mcp-test-cert.pem";
        const auto new_cert = db_path_ / "replacement-cert.pem";
        const auto new_key = db_path_ / "replacement-key.pem";
        asio::ssl::context old_trust(asio::ssl::context::tls_client);
        old_trust.load_verify_file(old_cert.string());
        old_trust.set_verify_mode(asio::ssl::verify_peer);
        old_trust.set_verify_callback(asio::ssl::host_name_verification("localhost"));
        createTestCertificate(new_cert, new_key);
        std::filesystem::copy_file(
            new_cert, old_cert, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::copy_file(new_key, db_path_ / "mcp-test-key.pem",
                                   std::filesystem::copy_options::overwrite_existing);
        ASSERT_TRUE(server_->reloadTls());

        const auto verifyNewConnection = [this](asio::ssl::context& trust) {
            asio::io_context client_io;
            beast::ssl_stream<beast::tcp_stream> client(client_io, trust);
            tcp::resolver client_resolver(client_io);
            beast::get_lowest_layer(client).connect(
                client_resolver.resolve("127.0.0.1", std::to_string(port_)));
            beast::error_code error;
            client.handshake(asio::ssl::stream_base::client, error);
            beast::error_code ignored;
            beast::get_lowest_layer(client).socket().close(ignored);
            return error;
        };
        EXPECT_TRUE(verifyNewConnection(old_trust));
        asio::ssl::context new_trust(asio::ssl::context::tls_client);
        new_trust.load_verify_file(new_cert.string());
        new_trust.set_verify_mode(asio::ssl::verify_peer);
        new_trust.set_verify_callback(asio::ssl::host_name_verification("localhost"));
        EXPECT_FALSE(verifyNewConnection(new_trust));
    }

    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_EQ(nextSubscriptionEvent(io, stream, buffer, parser, offset)["method"],
              "notifications/prompts/list_changed");
    auto stopping = std::async(std::launch::async, [this] { server_->stop(); });
    const auto completion = nextSubscriptionEvent(io, stream, buffer, parser, offset);
    EXPECT_EQ(completion["id"], "tls-subscription");
    EXPECT_EQ(completion["result"]["resultType"], "complete");
    while (!parser.is_done()) {
        readSubscriptionData(io, stream, buffer, parser, false);
    }
    beast::error_code shutdown_error;
    stream.shutdown(shutdown_error);
    EXPECT_TRUE(!shutdown_error || shutdown_error == asio::ssl::error::stream_truncated)
        << shutdown_error.message();
    stopping.get();
}

TEST_F(McpTlsNetworkTest, ClientCloseNotifyReceivesServerCloseNotify) {
    asio::io_context io;
    asio::ssl::context ssl(asio::ssl::context::tls_client);
    ssl.set_verify_mode(asio::ssl::verify_none);
    beast::ssl_stream<beast::tcp_stream> stream(io, ssl);
    tcp::resolver resolver(io);
    beast::get_lowest_layer(stream).connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(asio::ssl::stream_base::client);

    auto body = discoverRequest("tls-client-close");
    body["method"] = "subscriptions/listen";
    body["params"]["notifications"] = {{"promptsListChanged", true}};
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "localhost");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    request.set(http::field::origin, std::string(kOrigin));
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "subscriptions/listen");
    request.body() = body.dump();
    request.prepare_payload();
    http::write(stream, request);

    beast::flat_buffer buffer;
    http::response_parser<http::string_body> parser;
    readSubscriptionData(io, stream, buffer, parser, true);
    ASSERT_EQ(parser.get().result(), http::status::ok);
    std::size_t offset = 0;
    EXPECT_EQ(nextSubscriptionEvent(io, stream, buffer, parser, offset)["method"],
              "notifications/subscriptions/acknowledged");

    beast::error_code shutdown_error;
    stream.shutdown(shutdown_error);
    EXPECT_FALSE(shutdown_error) << shutdown_error.message();
    server_->stop();
}

TEST_F(McpTlsNetworkTest, TlsSubscriptionDeliversAndCompletes) {
    checkTlsSubscriptionCompletes(true);
}

TEST_F(McpTlsNetworkTest, TlsSubscriptionDeliversAndCompletesWithoutRotation) {
    checkTlsSubscriptionCompletes(false);
}

TEST_F(McpTlsNetworkTest, TlsSubscriptionStopsBeforeEventAfterTokenRevocation) {
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "127.0.0.1");
    asio::io_context io;
    asio::ssl::context ssl(asio::ssl::context::tls_client);
    ssl.set_verify_mode(asio::ssl::verify_none);
    beast::ssl_stream<beast::tcp_stream> stream(io, ssl);
    tcp::resolver resolver(io);
    beast::get_lowest_layer(stream).connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(asio::ssl::stream_base::client);
    auto body = discoverRequest("tls-revoked");
    body["method"] = "subscriptions/listen";
    body["params"]["notifications"] = {{"promptsListChanged", true}};
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "localhost");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    addForgedPeerHeaders(request);
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "subscriptions/listen");
    request.body() = body.dump();
    request.prepare_payload();
    http::write(stream, request);
    beast::flat_buffer buffer;
    http::response_parser<http::string_body> parser;
    readSubscriptionData(io, stream, buffer, parser, true);
    ASSERT_EQ(parser.get().result(), http::status::ok);
    std::size_t offset = 0;
    EXPECT_EQ(nextSubscriptionEvent(io, stream, buffer, parser, offset)["method"],
              "notifications/subscriptions/acknowledged");
    themis::server::McpHttpTestAccess::revokeAdmin(*server_);
    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_THROW(nextSubscriptionEvent(io, stream, buffer, parser, offset), beast::system_error);
}

TEST_F(McpTlsNetworkTest, TlsSubscriptionRechecksPolicyAfterForgedHeader) {
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "127.0.0.1");
    asio::io_context io;
    asio::ssl::context ssl(asio::ssl::context::tls_client);
    ssl.set_verify_mode(asio::ssl::verify_none);
    beast::ssl_stream<beast::tcp_stream> stream(io, ssl);
    tcp::resolver resolver(io);
    beast::get_lowest_layer(stream).connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(asio::ssl::stream_base::client);
    auto body = discoverRequest("tls-policy");
    body["method"] = "subscriptions/listen";
    body["params"]["notifications"] = {{"promptsListChanged", true}};
    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "localhost");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    addForgedPeerHeaders(request);
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "subscriptions/listen");
    request.body() = body.dump();
    request.prepare_payload();
    http::write(stream, request);
    beast::flat_buffer buffer;
    http::response_parser<http::string_body> parser;
    readSubscriptionData(io, stream, buffer, parser, true);
    ASSERT_EQ(parser.get().result(), http::status::ok);
    std::size_t offset = 0;
    EXPECT_EQ(nextSubscriptionEvent(io, stream, buffer, parser, offset)["method"],
              "notifications/subscriptions/acknowledged");
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "192.0.2.");
    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    EXPECT_THROW(nextSubscriptionEvent(io, stream, buffer, parser, offset), beast::system_error);
}

TEST_F(McpTlsNetworkTest, InvalidTlsSettingsFailClosed) {
    themis::server::HttpServer::Config config;
    config.host = "127.0.0.1";
    config.port = 0;
    config.health_error_service_enabled = false;
    config.enable_tls = true;
    config.tls_cert_path = (db_path_ / "mcp-test-cert.pem").string();
    config.tls_key_path = (db_path_ / "mcp-test-key.pem").string();
    const auto rejectsConfig = [&] {
        EXPECT_THROW({
            themis::server::HttpServer server(config, db_, secondary_, graph_, vector_, tx_);
        }, std::runtime_error);
    };

    config.tls_min_version = "TLSv1.1";
    rejectsConfig();
    config.tls_min_version = "TLSv1.3";
    config.tls_cipher_list = "not-a-valid-cipher";
    rejectsConfig();
    config.tls_cipher_list.clear();
    config.tls_require_client_cert = true;
    rejectsConfig();
    config.tls_require_client_cert = false;
    const auto other_cert = db_path_ / "other-cert.pem";
    const auto other_key = db_path_ / "other-key.pem";
    createTestCertificate(other_cert, other_key);
    config.tls_key_path = other_key.string();
    rejectsConfig();
    config.enable_tls = false;
    config.tls_require_client_cert = true;
    rejectsConfig();
}

TEST_F(McpTlsNetworkTest, TlsReloadPreservesMinimumVersion) {
    const auto connect = [this](int version) {
        asio::io_context io;
        asio::ssl::context ssl(asio::ssl::context::tls_client);
        ssl.set_verify_mode(asio::ssl::verify_none);
        if (SSL_CTX_set_min_proto_version(ssl.native_handle(), version) != 1 ||
            SSL_CTX_set_max_proto_version(ssl.native_handle(), version) != 1) {
            throw std::runtime_error("failed to configure test TLS version");
        }
        beast::ssl_stream<beast::tcp_stream> stream(io, ssl);
        tcp::resolver resolver(io);
        beast::get_lowest_layer(stream).connect(
            resolver.resolve("127.0.0.1", std::to_string(port_)));
        stream.handshake(asio::ssl::stream_base::client);
        EXPECT_EQ(SSL_version(stream.native_handle()), version);
        beast::error_code error;
        beast::get_lowest_layer(stream).socket().close(error);
    };
    connect(TLS1_2_VERSION);
    connect(TLS1_3_VERSION);
    ASSERT_TRUE(server_->reloadTls());
    connect(TLS1_2_VERSION);
    connect(TLS1_3_VERSION);
    std::filesystem::rename(db_path_ / "mcp-test-cert.pem", db_path_ / "mcp-test-cert.saved");
    EXPECT_FALSE(server_->reloadTls());
    connect(TLS1_2_VERSION);
    connect(TLS1_3_VERSION);
}

TEST_F(McpTlsNetworkTest, SecureWebSocketRechecksAuthorization) {
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "127.0.0.1");
    asio::io_context io;
    asio::ssl::context ssl(asio::ssl::context::tls_client);
    ssl.load_verify_file((db_path_ / "mcp-test-cert.pem").string());
    ssl.set_verify_mode(asio::ssl::verify_peer);
    ssl.set_verify_callback(asio::ssl::host_name_verification("localhost"));
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> stream(io, ssl);
    tcp::resolver resolver(io);
    beast::get_lowest_layer(stream).connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.next_layer().handshake(asio::ssl::stream_base::client);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer mcp-network-admin-token");
            request.set(http::field::origin, std::string(kOrigin));
            addForgedPeerHeaders(request);
        }));
    stream.handshake("localhost:" + std::to_string(port_), "/mcp/ws");
    const auto request = discoverRequest("wss-discovery");
    beast::flat_buffer buffer;
    const auto roundTrip = [&] {
        stream.write(asio::buffer(request.dump()));
        beast::error_code read_error = asio::error::would_block;
        asio::steady_timer timer(io, std::chrono::seconds(20));
        timer.async_wait([&stream](beast::error_code error) {
            if (!error) {
                beast::error_code ignored;
                beast::get_lowest_layer(stream).socket().close(ignored);
            }
        });
        stream.async_read(buffer, [&read_error, &timer](beast::error_code error, std::size_t) {
            read_error = error;
            timer.cancel();
        });
        io.restart();
        io.run();
        if (read_error) {
            throw beast::system_error(read_error);
        }
        const auto response = json::parse(beast::buffers_to_string(buffer.data()));
        buffer.consume(buffer.size());
        return response;
    };
    EXPECT_TRUE(roundTrip().contains("result"));

    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, false);
    EXPECT_EQ(roundTrip()["error"]["code"], -32001);
    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, true);
    EXPECT_TRUE(roundTrip().contains("result"));
    themis::server::McpHttpTestAccess::revokeAdmin(*server_);
    EXPECT_EQ(roundTrip()["error"]["code"], -32001);
    beast::error_code error;
    stream.close(websocket::close_code::normal, error);
    EXPECT_FALSE(error) << error.message();
}

TEST_F(McpNetworkTest, StreamableHttpSseDiscoversServerAndRejectsMismatchedMetadata) {
    const auto response = postMcp(discoverRequest("discover-http"));
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto content_type = response[http::field::content_type];
    EXPECT_EQ(std::string(content_type.data(), content_type.size()).substr(0, 17),
              "text/event-stream");
    EXPECT_EQ(response["X-Accel-Buffering"], "no");

    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(response.body().rfind(prefix, 0), 0);
    const auto event_end = response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto message = json::parse(response.body().substr(
        prefix.size(), event_end - prefix.size()));
    ASSERT_EQ(message["id"], "discover-http");
    EXPECT_EQ(message["result"]["resultType"], "complete");
    ASSERT_EQ(message["result"]["supportedVersions"].size(), 1);
    EXPECT_EQ(message["result"]["supportedVersions"][0].get<std::string>(),
              std::string(kProtocolVersion));
    EXPECT_EQ(message["result"]["ttlMs"], 0);
    EXPECT_EQ(message["result"]["cacheScope"], "private");
    EXPECT_TRUE(message["result"]["capabilities"]["tools"]["listChanged"].get<bool>());
    EXPECT_TRUE(message["result"]["capabilities"]["resources"]["listChanged"].get<bool>());
    EXPECT_TRUE(message["result"]["capabilities"]["prompts"]["listChanged"].get<bool>());

    themis::server::McpHttpTestAccess::registerPrompt(*server_);
    for (const auto* method : {"tools/list", "resources/list", "prompts/list"}) {
        auto list_request = discoverRequest(method);
        list_request["method"] = method;
        const auto listed = postMcp(list_request);
        ASSERT_EQ(listed.result(), http::status::ok) << method << ": " << listed.body();
        ASSERT_EQ(listed.body().rfind(prefix, 0), 0);
        const auto end = listed.body().find("\r\n\r\n");
        ASSERT_NE(end, std::string::npos);
        const auto result = json::parse(listed.body().substr(prefix.size(), end - prefix.size()));
        EXPECT_EQ(result["result"]["ttlMs"], 0);
        EXPECT_EQ(result["result"]["cacheScope"], "private");
        if (std::string_view(method) == "tools/list") {
            for (const auto& tool : result["result"]["tools"]) {
                EXPECT_EQ(tool["inputSchema"]["type"], "object") << tool.dump();
            }
        } else if (std::string_view(method) == "prompts/list") {
            bool found = false;
            for (const auto& prompt : result["result"]["prompts"]) {
                ASSERT_TRUE(prompt["arguments"].is_array()) << prompt.dump();
                if (prompt["name"] == "network-test-prompt") {
                    found = true;
                    ASSERT_EQ(prompt["arguments"].size(), 1);
                    EXPECT_EQ(prompt["arguments"][0]["name"], "topic");
                    EXPECT_EQ(prompt["arguments"][0]["description"], "A topic");
                    EXPECT_EQ(prompt["arguments"][0]["required"], true);
                }
            }
            EXPECT_TRUE(found);
        }
    }

    const auto mismatch = postMcp(discoverRequest("discover-mismatch"), "2025-11-25");
    ASSERT_EQ(mismatch.result(), http::status::bad_request);
    EXPECT_EQ(json::parse(mismatch.body())["error"]["code"], -32020);

    const auto rejected_origin = postMcp(
        discoverRequest("discover-origin"), std::string(kProtocolVersion),
        "https://untrusted.example");
    EXPECT_EQ(rejected_origin.result(), http::status::forbidden);

    const auto query_target = postMcp(discoverRequest("discover-query"),
        std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-admin-token", "/mcp?test=1");
    EXPECT_EQ(query_target.result(), http::status::ok) << query_target.body();
    const auto adjacent_target = postMcp(discoverRequest("discover-other"),
        std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-admin-token", "/mcp-other");
    EXPECT_EQ(adjacent_target.result(), http::status::moved_permanently);
    EXPECT_EQ(adjacent_target[http::field::location], "/v1/mcp-other");
}

TEST_F(McpNetworkTest, StreamableHttpRespectsAcceptQualityAndRepeatedHeaders) {
    const auto request = discoverRequest("accept");
    const auto post = [&](std::string accept, std::string additional = {}) {
        return postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                       "Bearer mcp-network-admin-token", "/mcp",
                       std::move(accept), std::move(additional)).result();
    };
    EXPECT_EQ(post("application/json;q=0, text/event-stream"), http::status::not_acceptable);
    EXPECT_EQ(post("application/json, text/event-stream;Q=0.000"), http::status::not_acceptable);
    EXPECT_EQ(post("application/json, text/event-stream;q=1.001"), http::status::not_acceptable);
    EXPECT_EQ(post("application/json, text/event-stream;q=0.0001"), http::status::not_acceptable);
    EXPECT_EQ(post("application/json;q=0.001", "text/event-stream; q=1.000"), http::status::ok);
    EXPECT_EQ(post("application/json; note=\"a,b;c\", text/event-stream"), http::status::ok);
}

TEST_F(McpNetworkTest, NetworkMcpDoesNotExposeUnscopedEntityOrIndexTools) {
    auto list_request = discoverRequest("unscoped-tools-list");
    list_request["method"] = "tools/list";
    const auto listed = postMcp(list_request);
    ASSERT_EQ(listed.result(), http::status::ok) << listed.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(listed.body().rfind(prefix, 0), 0);
    const auto event_end = listed.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto message = json::parse(listed.body().substr(
        prefix.size(), event_end - prefix.size()));
    ASSERT_TRUE(message["result"]["tools"].is_array());
    constexpr std::array<std::string_view, 5> unscoped_tools = {
        "put_entity", "get_entity", "delete_entity", "create_index", "drop_index"};
    for (const auto& tool : message["result"]["tools"]) {
        for (const auto name : unscoped_tools) {
            EXPECT_NE(tool["name"], std::string(name)) << tool.dump();
        }
    }

    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    for (const auto name : unscoped_tools) {
        const auto call = themis::server::McpHttpTestAccess::dispatch(*server_, {
            {"jsonrpc", "2.0"},
            {"id", name},
            {"method", "tools/call"},
            {"params", {
                {"_meta", metadata},
                {"name", name},
                {"arguments", json::object()}
            }}
        });
        EXPECT_EQ(call["error"]["code"], -32602) << name;
    }
}

TEST_F(McpNetworkTest, StreamableHttpRejectsUnauthorizedAndTenantScopedClients) {
    const auto request = discoverRequest("security");
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin), "")
                  .result(), http::status::unauthorized);
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                      "Bearer mcp-network-reader-token").result(),
              http::status::forbidden);
    const auto tenant = postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                                "Bearer mcp-network-tenant-token");
    EXPECT_EQ(tenant.result(), http::status::forbidden);
    EXPECT_NE(tenant.body().find("Tenant-scoped"), std::string::npos);
    const auto policy_denied = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-denied-token");
    EXPECT_EQ(policy_denied.result(), http::status::forbidden);
    EXPECT_NE(policy_denied.body().find("policy_denied"), std::string::npos);
}

TEST_F(McpNetworkTest, StartupFailsClosedWithoutRequiredNetworkSecurity) {
    auto verifyRejected = [this](themis::server::HttpServer::Config config, bool auth) {
        themis::server::HttpServer server(config, db_, secondary_, graph_, vector_, tx_);
        if (auth) {
            themis::server::McpHttpTestAccess::setAuth(server);
        } else {
            themis::server::McpHttpTestAccess::clearAuth(server);
        }
        EXPECT_THROW(server.start(), std::runtime_error);
    };

    themis::server::HttpServer::Config config;
    config.host = "127.0.0.1";
    config.port = 0;
    config.enable_mcp = true;
    config.enable_websocket = false;
    verifyRejected(config, true);
    config.enable_websocket = true;
    verifyRejected(config, false);
    config.host = "0.0.0.0";
    config.enable_tls = false;
    verifyRejected(config, true);
}

TEST_F(McpNetworkTest, CustomWebSocketTransportsJsonRpcWithoutLegacyWelcomeFrame) {
    asio::io_context io;
    tcp::resolver resolver(io);
    websocket::stream<beast::tcp_stream> stream(io);
    stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer mcp-network-admin-token");
            request.set(http::field::origin, std::string(kOrigin));
            addForgedPeerHeaders(request);
        }));
    websocket::response_type handshake_response;
    beast::error_code handshake_error;
    stream.handshake(handshake_response, "127.0.0.1:" + std::to_string(port_),
                     "/mcp/ws", handshake_error);
    ASSERT_FALSE(handshake_error) << handshake_error.message()
                                 << " status=" << handshake_response.result_int()
                                 << " body=" << handshake_response.body();

    const auto request = discoverRequest("discover-ws").dump();
    stream.write(asio::buffer(request));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto response = json::parse(beast::buffers_to_string(buffer.data()));
    EXPECT_EQ(response["id"], "discover-ws");
    EXPECT_EQ(response["result"]["resultType"], "complete");

    beast::error_code error;
    stream.close(websocket::close_code::normal, error);
    EXPECT_FALSE(error) << error.message();
}

TEST_F(McpNetworkTest, CustomWebSocketUsesAuthenticatedPrincipalForApproval) {
    ASSERT_TRUE(db_->put("approval-ws-key", "{}"));
    themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
    themis::server::McpHttpTestAccess::registerApprovalTool(*server_);

    asio::io_context io;
    tcp::resolver resolver(io);
    websocket::stream<beast::tcp_stream> stream(io);
    stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer mcp-network-admin-token");
            request.set(http::field::origin, std::string(kOrigin));
            addForgedPeerHeaders(request);
        }));
    websocket::response_type handshake_response;
    beast::error_code handshake_error;
    stream.handshake(handshake_response, "127.0.0.1:" + std::to_string(port_),
                     "/mcp/ws", handshake_error);
    ASSERT_FALSE(handshake_error) << handshake_error.message()
                                 << " status=" << handshake_response.result_int()
                                 << " body=" << handshake_response.body();

    const json request = {
        {"jsonrpc", "2.0"},
        {"id", "approval-ws"},
        {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"name", "delete_entity"},
            {"arguments", {
                {"key", "approval-ws-key"},
                {"collection", "protected"},
                {"requested_by", "attacker"}}}
        }}
    };
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto response = json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_EQ(response["id"], "approval-ws");
    ASSERT_TRUE(response.contains("result")) << response.dump();
    ASSERT_TRUE(response["result"].contains("content")) << response.dump();
    ASSERT_TRUE(response["result"]["content"].is_array()) << response.dump();
    ASSERT_FALSE(response["result"]["content"].empty()) << response.dump();
    const auto pending = json::parse(
        response["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(pending["status"], "requires_approval");
    const auto operation_id = pending["operation_id"].get<std::string>();
    const auto pending_list =
        themis::server::McpHttpTestAccess::pendingApprovals(*server_);
    ASSERT_EQ(pending_list["count"], 1) << pending_list.dump();
    EXPECT_EQ(pending_list["pending"][0]["operation_id"], operation_id);
    EXPECT_EQ(pending_list["pending"][0]["requested_by"], "mcp-admin");

    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest, CustomWebSocketRechecksAuthorizationAfterTokenRevocation) {
    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, true);
    asio::io_context io;
    tcp::resolver resolver(io);
    websocket::stream<beast::tcp_stream> stream(io);
    stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer mcp-network-admin-token");
            request.set(http::field::origin, kOrigin);
            addForgedPeerHeaders(request);
        }));
    stream.handshake("127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    auto request = discoverRequest("before-revocation");
    beast::flat_buffer buffer;
    const auto roundTrip = [&](const json& message) {
        stream.write(asio::buffer(message.dump()));
        beast::error_code read_error = asio::error::would_block;
        asio::steady_timer timer(io, std::chrono::seconds(20));
        timer.async_wait([&stream](beast::error_code error) {
            if (!error) {
                beast::error_code ignored;
                stream.next_layer().socket().close(ignored);
            }
        });
        stream.async_read(buffer, [&read_error, &timer](beast::error_code error, std::size_t) {
            read_error = error;
            timer.cancel();
        });
        io.restart();
        io.run();
        if (read_error) {
            throw beast::system_error(read_error);
        }
        const auto response = json::parse(beast::buffers_to_string(buffer.data()));
        buffer.consume(buffer.size());
        return response;
    };
    EXPECT_TRUE(roundTrip(request).contains("result"));

    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, false);
    request["id"] = "policy-denied";
    EXPECT_EQ(roundTrip(request)["error"]["code"], -32001);
    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, true);
    request["id"] = "policy-restored";
    EXPECT_TRUE(roundTrip(request).contains("result"));

    themis::server::McpHttpTestAccess::revokeAdmin(*server_);
    request["id"] = "after-revocation";
    const auto response = roundTrip(request);
    EXPECT_EQ(response["id"], "after-revocation");
    EXPECT_EQ(response["error"]["code"], -32001);
    EXPECT_FALSE(response.contains("result"));
}

TEST_F(McpNetworkTest, CustomWebSocketRejectsUnauthorizedAndUntrustedClients) {
    auto handshakeStatus = [this](std::string authorization, std::string origin) {
        asio::io_context io;
        tcp::resolver resolver(io);
        websocket::stream<beast::tcp_stream> stream(io);
        stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
        stream.set_option(websocket::stream_base::decorator(
            [&](websocket::request_type& request) {
                if (!authorization.empty()) {
                    request.set(http::field::authorization, authorization);
                }
                request.set(http::field::origin, origin);
                addForgedPeerHeaders(request);
            }));
        websocket::response_type response;
        beast::error_code error;
        stream.handshake(response, "127.0.0.1:" + std::to_string(port_),
                         "/mcp/ws", error);
        EXPECT_TRUE(error) << "Unexpectedly accepted WebSocket handshake";
        return response.result();
    };

    EXPECT_EQ(handshakeStatus("", std::string(kOrigin)), http::status::unauthorized);
    EXPECT_EQ(handshakeStatus("Bearer mcp-network-reader-token", std::string(kOrigin)),
              http::status::forbidden);
    EXPECT_EQ(handshakeStatus("Bearer mcp-network-tenant-token", std::string(kOrigin)),
              http::status::forbidden);
    EXPECT_EQ(handshakeStatus("Bearer mcp-network-denied-token", std::string(kOrigin)),
              http::status::forbidden);
    EXPECT_EQ(handshakeStatus("Bearer mcp-network-admin-token", "https://untrusted.example"),
              http::status::forbidden);
    themis::server::McpHttpTestAccess::setAddressPolicyPrefix(*server_, true, "192.0.2.");
    EXPECT_EQ(handshakeStatus("Bearer mcp-network-admin-token", std::string(kOrigin)),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, ShutdownWithOpenWebSocketReleasesConnection) {
    asio::io_context io;
    tcp::resolver resolver(io);
    websocket::stream<beast::tcp_stream> stream(io);
    stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer mcp-network-admin-token");
            request.set(http::field::origin, kOrigin);
            addForgedPeerHeaders(request);
        }));
    websocket::response_type response;
    beast::error_code error;
    stream.handshake(response, "127.0.0.1:" + std::to_string(port_), "/mcp/ws", error);
    ASSERT_FALSE(error) << error.message() << " status=" << response.result_int()
                        << " body=" << response.body();

    server_->stop();
    server_.reset();
    beast::flat_buffer buffer;
    stream.read(buffer, error);
    EXPECT_TRUE(error) << "WebSocket remained open after server destruction";
}
}
