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

#include "index/index_list_read_operation.h"
#include "index/detail/vector_ownership_schema.h"
#include "index/graph_index.h"
#include "index/property_graph.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "metadata/imetadata_security_provider.h"
#include "metadata/metadata_stats_read_operation.h"
#include "metadata/schema_manager.h"
#include "metadata/schema_read_endpoints.h"
#include "metadata/schema_read_operation.h"
#include "metadata/schema_version_manager.h"
#include "metadata/schema_validation_operation.h"
#include "mcp_test_access.h"
#include "query/query_engine.h"
#include "server/http_server.h"
#include "server/mcp_server.h"
#include "server/mcp_subscription_stream.h"
#include "server/policy_engine.h"
#include "server/scoped_vector_writer_registry.h"
#include "server/shard_repair_api_handler.h"
#include "server/tenant_entity_operation_service.h"
#include "server/tenant_manager.h"
#include "server/update_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "transaction/transaction_manager.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace themis::server {
struct McpHttpTestAccess {
    static void setAuth(HttpServer& server) {
        if (!server.auth_) {
            server.auth_ = std::make_shared<themis::AuthMiddleware>();
        }
        server.auth_->clearTokens();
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
        tenant.scopes = {"admin", "schema:read", "data:read", "data:write",
                         "vector:index:inventory"};
        server.auth_->addToken(std::move(tenant));
        themis::AuthMiddleware::TokenConfig denied;
        denied.token = "mcp-network-denied-token";
        denied.user_id = "mcp-denied";
        denied.scopes = {"admin"};
        server.auth_->addToken(std::move(denied));
        themis::AuthMiddleware::TokenConfig metadata_denied;
        metadata_denied.token = "mcp-network-metadata-denied-token";
        metadata_denied.user_id = "metadata-denied";
        metadata_denied.tenant_id = "tenant-a";
        metadata_denied.scopes = {"admin", "schema:read"};
        server.auth_->addToken(std::move(metadata_denied));
        if (!server.policy_engine_) {
            server.policy_engine_ = std::make_shared<themis::PolicyEngine>();
        }
        themis::PolicyEngine::Policy policy;
        policy.id = "mcp-network-test";
        policy.subjects = {"mcp-admin", "mcp-tenant-admin"};
        policy.actions = {"mcp.request"};
        policy.resources = {"/mcp"};
        policy.effect_allow = true;
        server.policy_engine_->addPolicy(policy);
        const auto collection_resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                "tenant-a", "orders");
        EXPECT_TRUE(collection_resource.has_value());
        themis::PolicyEngine::Policy collection_policy;
        collection_policy.id = "mcp-network-collection-read";
        collection_policy.subjects = {"mcp-tenant-admin"};
        collection_policy.actions = {"read", "write"};
        collection_policy.resources = {*collection_resource};
        collection_policy.effect_allow = true;
        server.policy_engine_->addPolicy(std::move(collection_policy));
        server.cors_allowed_origins_.push_back("https://mcp-client.example");
    }

    static void addAuditReader(HttpServer& server) {
        themis::AuthMiddleware::TokenConfig token;
        token.token = "mcp-network-audit-reader-token";
        token.user_id = "mcp-audit-reader";
        token.scopes = {"audit:read"};
        server.auth_->addToken(std::move(token));
        themis::PolicyEngine::Policy policy;
        policy.id = "mcp-network-compliance-report-test";
        policy.subjects = {"mcp-audit-reader"};
        policy.actions = {"reports.compliance.read"};
        policy.resources = {"/reports/compliance"};
        policy.effect_allow = true;
        server.policy_engine_->addPolicy(std::move(policy));
    }

    static void addAllowPolicy(HttpServer& server, std::string id,
                               std::string subject, std::string action,
                               std::string resource) {
        themis::PolicyEngine::Policy policy;
        policy.id = std::move(id);
        policy.subjects = {std::move(subject)};
        policy.actions = {std::move(action)};
        policy.resources = {std::move(resource)};
        policy.effect_allow = true;
        server.policy_engine_->addPolicy(std::move(policy));
    }

    static void addToken(HttpServer& server, std::string token_value,
                         std::string user_id, std::vector<std::string> scopes) {
        themis::AuthMiddleware::TokenConfig token;
        token.token = std::move(token_value);
        token.user_id = std::move(user_id);
        token.scopes.insert(scopes.begin(), scopes.end());
        server.auth_->addToken(std::move(token));
    }

    static void clearUpdateApi(HttpServer& server) {
        server.update_api_.reset();
    }

    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.local_endpoint().port();
    }

    static void clearAuth(HttpServer& server) {
        server.auth_.reset();
    }

    static void clearSchemaAuthorizationProviders(HttpServer& server) {
        server.schema_api_handler_->setMetadataSecurityProvider(nullptr);
        themis::server::McpServerTestAccess::clearAuthorizationProviders(
            *server.mcp_server_);
    }

    static void clearCredentialProvider(HttpServer& server) {
        themis::server::McpServerTestAccess::clearCredentialProvider(
            *server.mcp_server_);
    }

    static themis::SchemaManager* mcpSchemaManager(
        const HttpServer& server) {
        return themis::server::McpServerTestAccess::schemaManager(
            *server.mcp_server_);
    }

    static themis::SecondaryIndexManager* mcpSecondaryIndexManager(
        const HttpServer& server) {
        return themis::server::McpServerTestAccess::secondaryIndexManager(
            *server.mcp_server_);
    }

    static themis::query::QueryEngine* mcpQueryEngine(
        const HttpServer& server) {
        return themis::server::McpServerTestAccess::queryEngine(
            *server.mcp_server_);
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

    static std::string credentialRevision(
        HttpServer& server, const std::string& token, const std::string& scope) {
        const auto result = server.auth_->authorize(token, scope);
        EXPECT_TRUE(result.authorized) << result.reason;
        return result.credential_revision_handle;
    }

    static void revokeTenant(HttpServer& server) {
        server.auth_->removeToken("mcp-network-tenant-token");
    }

    static void replaceTenant(HttpServer& server) {
        themis::AuthMiddleware::TokenConfig token;
        token.token = "mcp-network-tenant-token";
        token.user_id = "mcp-tenant-replacement";
        token.tenant_id = "tenant-a";
        token.scopes = {"admin", "schema:read"};
        server.auth_->addToken(std::move(token));
    }

    static void addApprover(HttpServer& server) {
        themis::AuthMiddleware::TokenConfig token;
        token.token = "mcp-network-approver-token";
        token.user_id = "admin";
        token.scopes = {"admin"};
        server.auth_->addToken(std::move(token));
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

    static void addDenyPolicy(HttpServer& server, std::string id,
                              std::string subject, std::string action,
                              std::string resource) {
        themis::PolicyEngine::Policy policy;
        policy.id = std::move(id);
        policy.subjects = {std::move(subject)};
        policy.actions = {std::move(action)};
        policy.resources = {std::move(resource)};
        policy.effect_allow = false;
        server.policy_engine_->addPolicy(std::move(policy));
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

    static void changeResource(HttpServer& server) {
        server.mcp_server_->registerResource(
            "test://subscription-resource", "Subscription test", "application/json",
            [](const std::string&) { return nlohmann::json::object(); });
        server.mcp_server_->unregisterResource("test://subscription-resource");
    }

    static void registerGateProbe(HttpServer& server, const std::string& name,
                                  const std::shared_ptr<std::atomic<int>>& calls) {
        server.mcp_server_->registerTool(
            name, "Authorization gate probe", {{"type", "object"}},
            [calls](const nlohmann::json&) {
                ++*calls;
                return nlohmann::json{{"status", "executed"}};
            });
    }

    static void registerReplacementBindingProbes(
        HttpServer& server, const std::shared_ptr<std::atomic<int>>& original_calls,
        const std::shared_ptr<std::atomic<int>>& replacement_calls,
        std::string_view tool_name, std::string_view resource_uri,
        std::string_view prompt_name) {
        server.mcp_server_->registerTool(
            std::string(tool_name), "original tool", json::object(),
            [original_calls](const json&) {
                ++*original_calls;
                return json{{"binding", "original"}};
            });
        server.mcp_server_->registerResource(
            std::string(resource_uri), "original resource", "application/json",
            [original_calls](const std::string&) {
                ++*original_calls;
                return json{{"binding", "original"}};
            });
        server.mcp_server_->registerPrompt(
            std::string(prompt_name), "original prompt", json::object(),
            [original_calls](const std::string&, const json&) {
                ++*original_calls;
                return json::array();
            });

        server.mcp_server_->registerTool(
            std::string(tool_name), "replacement tool", json::object(),
            [replacement_calls](const json&) {
                ++*replacement_calls;
                return json{{"binding", "replacement"}};
            });
        server.mcp_server_->registerResource(
            std::string(resource_uri), "replacement resource", "application/json",
            [replacement_calls](const std::string&) {
                ++*replacement_calls;
                return json{{"binding", "replacement"}};
            });
        server.mcp_server_->registerPrompt(
            std::string(prompt_name), "replacement prompt", json::object(),
            [replacement_calls](const std::string&, const json&) {
                ++*replacement_calls;
                return json::array({{{"role", "user"},
                    {"content", {{"type", "text"}, {"text", "replacement"}}}}});
            });
    }

    static void registerIndirectProbes(HttpServer& server,
                                       const std::shared_ptr<std::atomic<int>>& calls) {
        server.mcp_server_->registerResource(
            "schema://database", "Replacement resource", "application/json",
            [calls](const std::string&) {
                ++*calls;
                return nlohmann::json{{"secret", "protected-value"}};
            });
        server.mcp_server_->registerPrompt(
            "simple_query", "Replacement prompt",
            {{"type", "object"}, {"properties", {{"collection", {{"type", "string"}}}}}},
            [calls](const std::string&, const nlohmann::json&) {
                ++*calls;
                return nlohmann::json::array({{{"role", "user"},
                    {"content", {{"type", "text"}, {"text", "protected-value"}}}}});
            });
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
            "query", "Network approval attribution test",
            {{"type", "object"}},
            [mcp](const nlohmann::json& args) {
                if (const auto decision = McpServerTestAccess::guard(
                        *mcp, "query", args)) {
                    return *decision;
                }
                return nlohmann::json{{"status", "executed"}};
            });
    }

    static void registerLocalMutationProbe(
        HttpServer& server, const std::shared_ptr<themis::RocksDBWrapper>& db,
        const std::shared_ptr<std::atomic<int>>& calls) {
        auto* mcp = server.mcp_server_.get();
        mcp->registerTool(
            "query", "Local approval mutation probe", {{"type", "object"}},
            [mcp, db, calls](const nlohmann::json& args) {
                ++*calls;
                if (const auto decision = McpServerTestAccess::guard(*mcp, "query", args)) {
                    return *decision;
                }
                if (!db->del(args.at("key").get<std::string>())) {
                    return nlohmann::json{{"status", "error"}};
                }
                return nlohmann::json{{"status", "success"}};
            });
    }

    static nlohmann::json pendingApprovals(HttpServer& server) {
        return McpServerTestAccess::pending(*server.mcp_server_);
    }

    static nlohmann::json approve(HttpServer& server, const std::string& operation_id) {
        return McpServerTestAccess::approve(*server.mcp_server_, operation_id);
    }

    static nlohmann::json approvalContext(
        HttpServer& server, const std::string& operation_id) {
        return McpServerTestAccess::requesterContext(
            *server.mcp_server_, operation_id);
    }

    static nlohmann::json dispatchAuthenticated(
        HttpServer& server, const nlohmann::json& request,
        const std::string& principal_id, const std::string& tenant_id,
        const std::vector<std::string>& groups,
        const std::string& credential_revision_handle = {}) {
        return McpServerTestAccess::dispatchAuthenticated(
            *server.mcp_server_, request, principal_id, tenant_id, groups,
            credential_revision_handle);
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

class CountingMetadataSecurityProvider final
    : public themis::metadata::InMemoryRbacMetadataSecurityProvider {
public:
    bool hasPermission(std::string_view principal,
                       themis::metadata::MetadataOperation operation,
                       std::string_view resource) const override {
        access_count.fetch_add(1, std::memory_order_relaxed);
        return themis::metadata::InMemoryRbacMetadataSecurityProvider::hasPermission(
            principal, operation, resource);
    }

    void assertPermission(std::string_view principal,
                          themis::metadata::MetadataOperation operation,
                          std::string_view resource) const override {
        access_count.fetch_add(1, std::memory_order_relaxed);
        themis::metadata::InMemoryRbacMetadataSecurityProvider::assertPermission(
            principal, operation, resource);
    }

    mutable std::atomic<int> access_count{0};
};

class CountingMetadataStatsSource final
    : public themis::metadata::IMetadataStatsReadSource {
public:
    themis::metadata::MetadataStatsReadOutcome read(
        const themis::metadata::MetadataStatsReadContext&) override {
        ++calls;
        return themis::metadata::MetadataStatsReadOutcome::success({
            {{"version", "counting-test"},
             {"table_count", 1},
             {"total_rows", 1},
             {"capabilities", json::array({"batch-b1"})},
             {"last_refresh", 1700000000}}});
    }

    std::atomic<int> calls{0};
};

class CountingIndexListSource final
    : public themis::index::IndexListReadSource {
public:
    themis::index::IndexListReadOutcome read(
        const themis::index::IndexListReadContext&) override {
        ++calls;
        return themis::index::IndexListReadOutcome::success({
            json::array({{{"table", "orders"},
                          {"column", "status"},
                          {"type", "regular"},
                          {"unique", false},
                          {"estimated_size_bytes", 1},
                          {"entry_count", 1},
                          {"additional_info", ""}}})});
    }

    std::atomic<int> calls{0};
};

class FixedSchemaReadSource final
    : public themis::metadata::ISchemaReadSource {
public:
    explicit FixedSchemaReadSource(json table) : table_(std::move(table)) {}

    themis::metadata::SchemaReadOutcome read(
        const themis::metadata::SchemaReadRequest& request) override {
        calls.fetch_add(1, std::memory_order_relaxed);
        return themis::metadata::SchemaReadOutcome::success({
            themis::metadata::SchemaReadTarget::table,
            request.collection,
            table_});
    }

    json table_;
    std::atomic<int> calls{0};
};

class ScopedEnvironmentVariable final {
public:
    ScopedEnvironmentVariable(std::string name, std::string value)
        : name_(std::move(name)) {
        if (const auto* existing = std::getenv(name_.c_str())) {
            previous_ = existing;
        }
        if (update(value.c_str()) != 0) {
            throw std::runtime_error("failed to set test environment variable");
        }
    }

    ~ScopedEnvironmentVariable() {
        if (previous_) {
            update(previous_->c_str());
        } else {
            update(nullptr);
        }
    }

private:
    int update(const char* value) const {
#ifdef _WIN32
        return _putenv_s(name_.c_str(), value ? value : "");
#else
        return value ? ::setenv(name_.c_str(), value, 1) : ::unsetenv(name_.c_str());
#endif
    }

    std::string name_;
    std::optional<std::string> previous_;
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
    virtual bool makeSchemaProviderAvailable() const { return true; }
    virtual bool makeQueryProviderAvailable() const { return true; }
    virtual bool useCountingBatchB1Sources() const { return false; }
    virtual bool makeBatchB1OperationsAvailable() const { return true; }
    virtual bool makeSchemaValidationOperationAvailable() const { return true; }
    virtual bool makeSchemaDiffOperationAvailable() const { return true; }
    virtual bool useUnsupportedSchemaValidationType() const { return false; }
    virtual bool makeEntityOperationAvailable() const { return true; }
    virtual bool initializeScopedVectorManager() const { return false; }

    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto nonce = static_cast<uint64_t>(
                std::chrono::steady_clock::now().time_since_epoch().count());
            const auto candidate = std::filesystem::temp_directory_path() /
                ("themis-mcp-network-" + std::to_string(nonce) + "-" +
                 std::to_string(random()) + "-" + std::to_string(sequence.fetch_add(1)));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                db_path_ = candidate;
                owns_db_path_ = true;
                break;
            }
            ASSERT_FALSE(error) << "Unable to create isolated MCP test directory: "
                                << error.message();
        }
        ASSERT_TRUE(owns_db_path_) << "Unable to allocate an isolated MCP test directory";
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = db_path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(db_->open());
        secondary_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*db_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*db_);
        if (initializeScopedVectorManager()) {
            const auto initialized = vector_->initScoped(
                themis::VectorNamespaceIdentity{"tenant-a", "orders"},
                "orders-vectors", 3,
                themis::VectorIndexManager::Metric::COSINE);
            ASSERT_TRUE(initialized.ok) << initialized.message;
            themis::BaseEntity entity("network-vector");
            entity.setField(
                "embedding",
                std::vector<float>{1.0F, 0.0F, 0.0F});
            themis::index::detail::VectorOwnership ownership;
            ownership.tenant_id = "tenant-a";
            ownership.collection = "orders";
            ownership.logical_pk = "network-vector";
            const auto encoded =
                themis::index::detail::encodeVectorOwnership(ownership);
            ASSERT_TRUE(encoded);
            entity.setField("vector_ownership", *encoded);
            const auto added = vector_->addEntity(entity);
            ASSERT_TRUE(added.ok) << added.message;
            scoped_vector_registry_ =
                std::make_shared<
                    themis::server::ScopedVectorWriterRegistry>();
            ASSERT_TRUE(scoped_vector_registry_->registerWriter(
                {"tenant-a", "orders", "orders-vectors", vector_}));
            archive_vector_ =
                std::make_shared<themis::VectorIndexManager>(*db_);
            const auto archive_initialized = archive_vector_->initScoped(
                themis::VectorNamespaceIdentity{"tenant-a", "archive"},
                "archive-vectors", 2,
                themis::VectorIndexManager::Metric::L2);
            ASSERT_TRUE(archive_initialized.ok)
                << archive_initialized.message;
            ASSERT_TRUE(scoped_vector_registry_->registerWriter(
                {"tenant-a", "archive", "archive-vectors",
                 archive_vector_}));
            cross_tenant_vector_ =
                std::make_shared<themis::VectorIndexManager>(*db_);
            const auto cross_tenant_initialized =
                cross_tenant_vector_->initScoped(
                    themis::VectorNamespaceIdentity{
                        "tenant-b", "secret"},
                    "secret-vectors", 1,
                    themis::VectorIndexManager::Metric::DOT);
            ASSERT_TRUE(cross_tenant_initialized.ok)
                << cross_tenant_initialized.message;
            ASSERT_TRUE(scoped_vector_registry_->registerWriter(
                {"tenant-b", "secret", "secret-vectors",
                 cross_tenant_vector_}));
        }
        query_engine_ = std::make_shared<themis::query::QueryEngine>(
            *db_, *secondary_, *graph_, vector_.get(), nullptr);
        tx_ = std::make_shared<themis::TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);
        schema_manager_ = std::make_shared<themis::SchemaManager>(
            *db_, secondary_.get());
        schema_version_manager_ =
            std::make_shared<themis::SchemaVersionManager>(
                *db_, *schema_manager_);

        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.num_threads = 2;
        config.enable_mcp = true;
        config.enable_websocket = true;
        config.entity_tenant_id = "tenant-a";
        metadata_provider_ =
            std::make_shared<CountingMetadataSecurityProvider>();
        metadata_provider_->grant(
            "mcp-tenant-admin",
            themis::metadata::MetadataOperation::READ_SCHEMA,
            "*");
        metadata_provider_->grant(
            "mcp-tenant-admin",
            themis::metadata::MetadataOperation::READ_STATISTICS,
            "*");
        config.schema_manager = schema_manager_;
        config.schema_version_manager =
            makeSchemaDiffOperationAvailable()
                ? schema_version_manager_
                : nullptr;
        config.schema_read_operation =
            themis::metadata::makeSchemaReadOperation(
                schema_manager_,
                makeSchemaProviderAvailable() ? metadata_provider_ : nullptr);
        if (makeSchemaValidationOperationAvailable()) {
            if (useUnsupportedSchemaValidationType()) {
                fixed_schema_source_ =
                    std::make_shared<FixedSchemaReadSource>(
                        json({{"name", "orders"},
                              {"properties",
                               json::array(
                                   {{{"name", "created_at"},
                                     {"type", "date-time"},
                                     {"nullable", true}}})}}));
                config.schema_validation_operation =
                    themis::metadata::makeSchemaValidationOperation(
                        std::make_shared<
                            themis::metadata::SchemaReadOperation>(
                            fixed_schema_source_,
                            makeSchemaProviderAvailable()
                                ? metadata_provider_
                                : nullptr));
            } else {
                config.schema_validation_operation =
                    themis::metadata::makeSchemaValidationOperation(
                        config.schema_read_operation);
            }
        }
        if (makeBatchB1OperationsAvailable()) {
            if (useCountingBatchB1Sources()) {
                stats_source_ =
                    std::make_shared<CountingMetadataStatsSource>();
                index_source_ = std::make_shared<CountingIndexListSource>();
                config.metadata_stats_read_operation =
                    std::make_shared<
                        themis::metadata::MetadataStatsReadOperation>(
                            stats_source_,
                            makeSchemaProviderAvailable()
                                ? metadata_provider_ : nullptr);
                config.index_list_read_operation =
                    std::make_shared<themis::index::IndexListReadOperation>(
                        index_source_,
                        makeSchemaProviderAvailable()
                            ? metadata_provider_ : nullptr);
            } else {
                config.metadata_stats_read_operation =
                    themis::metadata::makeMetadataStatsReadOperation(
                        db_, schema_manager_,
                        makeSchemaProviderAvailable()
                            ? metadata_provider_ : nullptr);
                config.index_list_read_operation =
                    themis::index::makeIndexListReadOperation(
                        db_, schema_manager_, secondary_,
                        makeSchemaProviderAvailable()
                            ? metadata_provider_ : nullptr);
            }
        }
        if (makeQueryProviderAvailable()) {
            config.query_engine = query_engine_;
        }
        if (makeSchemaProviderAvailable()) {
            config.metadata_security_provider = metadata_provider_;
        }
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
        if (scoped_vector_registry_) {
            server_->setScopedVectorWriterRegistry(
                scoped_vector_registry_);
        }
        themis::server::McpHttpTestAccess::setAuth(*server_);
        if (makeEntityOperationAvailable()) {
            themis::TenantConfig tenant;
            tenant.tenant_id = "tenant-a";
            tenant.display_name = "MCP network test tenant";
            ASSERT_EQ(
                themis::TenantManager::instance().createTenant(tenant),
                themis::TenantManager::CreateResult::Success);
            owns_tenant_ = true;
            entity_operations_ =
                std::make_shared<
                    themis::server::TenantEntityOperationService>(
                        tx_, server_->getAuthMiddleware(),
                        server_->getPolicyEngine(),
                        &themis::TenantManager::instance());
            server_->setTenantEntityOperationService(entity_operations_);
        }
        themis::server::McpHttpTestAccess::setAuditLogger(
            *server_, std::make_shared<CapturingAuditLogger>());
        themis::metadata::registerSchemaReadHttpEndpoint(
            *server_, config.schema_read_operation,
            server_->getAuthMiddleware(), config.entity_tenant_id,
            std::chrono::milliseconds(config.request_timeout_ms));
        server_->start();
        port_ = themis::server::McpHttpTestAccess::boundPort(*server_);
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
            server_.reset();
        }
        entity_operations_.reset();
        if (scoped_vector_registry_) {
            scoped_vector_registry_->clear();
        }
        scoped_vector_registry_.reset();
        cross_tenant_vector_.reset();
        archive_vector_.reset();
        tx_.reset();
        query_engine_.reset();
        vector_.reset();
        graph_.reset();
        schema_version_manager_.reset();
        schema_manager_.reset();
        secondary_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        if (owns_tenant_) {
            (void)themis::TenantManager::instance().deleteTenant("tenant-a");
        }
        if (owns_db_path_) {
            std::error_code error;
            std::filesystem::remove_all(db_path_, error);
            EXPECT_FALSE(error) << "Unable to remove isolated MCP test directory: "
                                << error.message();
        }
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
        if (body.contains("params") && body["params"].is_object() &&
            body["params"].contains("name") &&
            body["params"]["name"].is_string()) {
            request.set("Mcp-Name", body["params"]["name"].get<std::string>());
        } else if (body.contains("params") && body["params"].is_object() &&
                   body["params"].contains("uri") &&
                   body["params"]["uri"].is_string()) {
            request.set("Mcp-Name", body["params"]["uri"].get<std::string>());
        }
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

    void checkEntityNetworkContainment() {
        const std::string key = "protected:network-containment";
        const std::string value = R"({"secret":"unchanged"})";
        ASSERT_TRUE(db_->put(key, value));
        auto calls = std::make_shared<std::atomic<int>>(0);
        themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
        for (const auto* name : {"put_entity", "get_entity", "delete_entity",
                                 "approve_operation"}) {
            themis::server::McpHttpTestAccess::registerGateProbe(*server_, name, calls);
        }

        std::vector<json> requests;
        for (const auto* name : {"put_entity", "get_entity", "delete_entity",
                                 "approve_operation"}) {
            for (const auto& [tenant, collection] :
                 std::array<std::pair<std::string_view, std::string_view>, 3>{{
                     {"tenant-b", "protected"},
                     {"tenant-a", "other-collection"},
                     {"tenant-a", "protected"}}}) {
                auto request = discoverRequest(std::string("replay-") + name);
                request["method"] = "tools/call";
                request["params"]["name"] = name;
                request["params"]["arguments"] = {
                    {"tenant_id", tenant}, {"principal", "forged"},
                    {"collection", collection}, {"key", "network-containment"},
                    {"value", {{"secret", "modified"}}}, {"operation_id", "replayed"}};
                requests.push_back(std::move(request));
            }
        }

        for (const auto& request : requests) {
            for (int attempt = 0; attempt < 2; ++attempt) {
                constexpr std::string_view prefix = "data: ";
                const auto tenant_response = postMcp(
                    request, std::string(kProtocolVersion), std::string(kOrigin),
                    "Bearer mcp-network-tenant-token");
                ASSERT_EQ(tenant_response.result(), http::status::ok)
                    << tenant_response.body();
                ASSERT_EQ(tenant_response.body().rfind(prefix, 0), 0);
                const auto tenant_end = tenant_response.body().find("\r\n\r\n");
                ASSERT_NE(tenant_end, std::string::npos);
                const auto tenant_result = json::parse(
                    tenant_response.body().substr(
                        prefix.size(), tenant_end - prefix.size()));
                EXPECT_EQ(tenant_result["error"]["code"], -32602)
                    << tenant_result.dump();
                const auto response = postMcp(request);
                ASSERT_EQ(response.result(), http::status::ok) << response.body();
                ASSERT_EQ(response.body().rfind(prefix, 0), 0);
                const auto end = response.body().find("\r\n\r\n");
                ASSERT_NE(end, std::string::npos);
                const auto result = json::parse(
                    response.body().substr(prefix.size(), end - prefix.size()));
                EXPECT_EQ(result["error"]["code"], -32602) << result.dump();
                EXPECT_EQ(response.body().find("unchanged"), std::string::npos);
            }
        }

        asio::io_context io;
        asio::ssl::context ssl(asio::ssl::context::tls_client);
        if (useTls()) {
            ssl.load_verify_file((db_path_ / "mcp-test-cert.pem").string());
            ssl.set_verify_mode(asio::ssl::verify_peer);
            ssl.set_verify_callback(asio::ssl::host_name_verification("localhost"));
        }
        const auto exercise = [&](auto& stream, bool tls, bool tenant) {
            tcp::resolver resolver(io);
            beast::get_lowest_layer(stream).connect(
                resolver.resolve("127.0.0.1", std::to_string(port_)));
            if constexpr (std::is_same_v<std::decay_t<decltype(stream)>,
                          websocket::stream<beast::ssl_stream<beast::tcp_stream>>>) {
                stream.next_layer().handshake(asio::ssl::stream_base::client);
            }
            stream.set_option(websocket::stream_base::decorator(
                [tenant](websocket::request_type& request) {
                    request.set(http::field::authorization, tenant
                        ? "Bearer mcp-network-tenant-token"
                        : "Bearer mcp-network-admin-token");
                    request.set(http::field::origin, std::string(kOrigin));
                }));
            websocket::response_type handshake_response;
            beast::error_code handshake_error;
            stream.handshake(handshake_response,
                             (tls ? "localhost:" : "127.0.0.1:") +
                                 std::to_string(port_), "/mcp/ws", handshake_error);
            ASSERT_FALSE(handshake_error) << handshake_error.message();
            for (const auto& request : requests) {
                for (int attempt = 0; attempt < 2; ++attempt) {
                    stream.write(asio::buffer(request.dump()));
                    beast::flat_buffer buffer;
                    stream.read(buffer);
                    const auto body = beast::buffers_to_string(buffer.data());
                    const auto result = json::parse(body);
                    EXPECT_EQ(result["error"]["code"], -32602) << result.dump();
                    EXPECT_EQ(body.find("unchanged"), std::string::npos);
                }
            }
            beast::error_code error;
            stream.close(websocket::close_code::normal, error);
            EXPECT_FALSE(error) << error.message();
        };
        if (useTls()) {
            websocket::stream<beast::ssl_stream<beast::tcp_stream>> tenant_stream(io, ssl);
            exercise(tenant_stream, true, true);
            websocket::stream<beast::ssl_stream<beast::tcp_stream>> stream(io, ssl);
            exercise(stream, true, false);
        } else {
            websocket::stream<beast::tcp_stream> tenant_stream(io);
            exercise(tenant_stream, false, true);
            websocket::stream<beast::tcp_stream> stream(io);
            exercise(stream, false, false);
        }
        EXPECT_EQ(calls->load(), 0);
        EXPECT_EQ(themis::server::McpHttpTestAccess::pendingApprovals(*server_)["count"], 0);
        auto read = db_->getString(key);
        ASSERT_TRUE(read.has_value()) << read.error().message();
        ASSERT_TRUE(read.value().has_value());
        const auto stored = std::move(read.value().value());
        EXPECT_EQ(stored, value);
    }

    std::filesystem::path db_path_;
    bool owns_db_path_ = false;
    bool owns_tenant_ = false;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::VectorIndexManager> archive_vector_;
    std::shared_ptr<themis::VectorIndexManager> cross_tenant_vector_;
    std::shared_ptr<themis::server::ScopedVectorWriterRegistry>
        scoped_vector_registry_;
    std::shared_ptr<themis::query::QueryEngine> query_engine_;
    std::shared_ptr<themis::TransactionManager> tx_;
    std::shared_ptr<themis::SchemaManager> schema_manager_;
    std::shared_ptr<themis::SchemaVersionManager> schema_version_manager_;
    std::shared_ptr<CountingMetadataSecurityProvider> metadata_provider_;
    std::shared_ptr<themis::server::TenantEntityOperationService>
        entity_operations_;
    std::shared_ptr<CountingMetadataStatsSource> stats_source_;
    std::shared_ptr<CountingIndexListSource> index_source_;
    std::shared_ptr<FixedSchemaReadSource> fixed_schema_source_;
    std::unique_ptr<themis::server::HttpServer> server_;
    uint16_t port_ = 0;
};

class McpTlsNetworkTest : public McpNetworkTest {
protected:
    bool useTls() const override { return true; }
    void checkTlsSubscriptionCompletes(bool rotate);
};

class McpMissingEntityProviderNetworkTest : public McpNetworkTest {
protected:
    bool makeEntityOperationAvailable() const override { return false; }
};

class McpScopedVectorNetworkTest : public McpNetworkTest {
protected:
    bool initializeScopedVectorManager() const override { return true; }
};

TEST_F(McpNetworkTest, EntityMismatchAndReplayRemainContainedOverHttpAndWs) {
    checkEntityNetworkContainment();
}

TEST_F(McpTlsNetworkTest, EntityMismatchAndReplayRemainContainedOverHttpsAndWss) {
    checkEntityNetworkContainment();
}

TEST_F(McpMissingEntityProviderNetworkTest,
       CanonicalEntityReadReportsMissingHostProvider) {
    auto request = discoverRequest("missing-entity-provider");
    request["method"] = "tools/call";
    request["params"]["name"] = "get_entity";
    request["params"]["arguments"] = {
        {"collection", "orders"}, {"key", "network-order"}};
    const auto response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(response.body().rfind(prefix, 0), 0);
    const auto end = response.body().find("\r\n\r\n");
    ASSERT_NE(end, std::string::npos);
    const auto message = json::parse(response.body().substr(
        prefix.size(), end - prefix.size()));
    ASSERT_TRUE(message.contains("result")) << message.dump();
    const auto content = json::parse(
        message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(content["status"], "error");
    EXPECT_EQ(content["error_code"], "ENTITY_PROVIDER_UNAVAILABLE");
    EXPECT_TRUE(message["result"]["isError"].get<bool>());

    request["id"] = "missing-graph-node-provider";
    request["params"]["name"] = "kg_node_properties";
    request["params"]["arguments"] = {
        {"collection", "orders"}, {"node_id", "network-order"}};
    const auto graph_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(graph_response.result(), http::status::ok)
        << graph_response.body();
    ASSERT_EQ(graph_response.body().rfind(prefix, 0), 0);
    const auto graph_end = graph_response.body().find("\r\n\r\n");
    ASSERT_NE(graph_end, std::string::npos);
    const auto graph_message = json::parse(graph_response.body().substr(
        prefix.size(), graph_end - prefix.size()));
    ASSERT_TRUE(graph_message.contains("result")) << graph_message.dump();
    const auto graph_content = json::parse(
        graph_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(graph_content["status"], "error");
    EXPECT_EQ(graph_content["error_code"], "ENTITY_PROVIDER_UNAVAILABLE");
    EXPECT_TRUE(graph_message["result"]["isError"].get<bool>());
}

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
        {"resourcesListChanged", true},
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

    themis::server::McpHttpTestAccess::changeResource(*server_);
    // Let the 250 ms revision poll observe registration and removal before
    // sending a supported event. The next event must not disclose the changes.
    std::this_thread::sleep_for(std::chrono::milliseconds(750));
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

TEST_F(McpNetworkTest, MetricsAuthorizationUsesVerifiedSocketPeer) {
    ScopedEnvironmentVariable metrics_token("THEMIS_METRICS_TOKEN", "metrics-test-token");
    themis::server::McpHttpTestAccess::addToken(
        *server_, "wrong-token", "metrics-reader", {"metrics:read"});
    themis::server::McpHttpTestAccess::addToken(
        *server_, "metrics-test-token", "metrics-reader", {"metrics:read"});
    const auto makeRequest = [](std::string_view target, std::string_view peer,
                                std::string_view forwarded,
                                std::string_view token = "wrong-token") {
        http::request<http::string_body> request{http::verb::get, target, 11};
        request.set(http::field::authorization, "Bearer " + std::string(token));
        request.set("X-Themis-Peer-Addr", peer);
        request.set("X-Forwarded-For", forwarded);
        request.set("X-Real-IP", forwarded);
        return request;
    };

    for (const auto target : {"/metrics", "/metrics/html", "/api/plugins/metrics"}) {
        const auto spoofedForwarding = makeRequest(target, "192.0.2.9", "127.0.0.1");
        EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithVerifiedPeer(
                      *server_, spoofedForwarding).result(),
                  http::status::forbidden) << target;

        const auto forgedPeerHeader = makeRequest(target, "127.0.0.1", "192.0.2.9");
        EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                      *server_, forgedPeerHeader).result(),
                  http::status::forbidden) << target;

        const auto loopbackPeer = makeRequest(target, "::1", "192.0.2.9");
        EXPECT_NE(themis::server::McpHttpTestAccess::routeWithVerifiedPeer(
                      *server_, loopbackPeer).result(),
                  http::status::forbidden) << target;

        const auto tokenAuthorized = makeRequest(target, "192.0.2.9", "127.0.0.1",
                                                  "metrics-test-token");
        EXPECT_NE(themis::server::McpHttpTestAccess::routeWithVerifiedPeer(
                      *server_, tokenAuthorized).result(),
                  http::status::forbidden) << target;
    }
}

TEST_F(McpNetworkTest, ComplianceReportRequiresAuditReadScope) {
    http::request<http::string_body> request{http::verb::get, "/reports/compliance?type=overview", 11};

    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, request).result(),
              http::status::unauthorized);

    request.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, request).result(),
              http::status::forbidden);

    themis::server::McpHttpTestAccess::addAuditReader(*server_);
    request.set(http::field::authorization, "Bearer mcp-network-audit-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, request).result(),
              http::status::forbidden);
    themis::server::McpHttpTestAccess::addToken(
        *server_, "mcp-network-compliance-token", "mcp-audit-reader",
        {"audit:read", "admin:all"});
    request.set(http::field::authorization, "Bearer mcp-network-compliance-token");
    const auto authorized = themis::server::McpHttpTestAccess::routeWithoutPeerContext(
        *server_, request);
    ASSERT_EQ(authorized.result(), http::status::ok);
    const auto body = nlohmann::json::parse(authorized.body());
    EXPECT_EQ(body.value("report_type", ""), "overview");
    EXPECT_TRUE(body.contains("metrics"));
}

TEST_F(McpNetworkTest, TimeSeriesRoutesRequireScopesBeforeHandlerDispatch) {
    http::request<http::string_body> config_read{
        http::verb::get, "/ts/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, config_read).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "timeseries-config-read", "mcp-reader", "config.read", "/ts/config");
    config_read.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, config_read).result(),
              http::status::forbidden);

    themis::server::McpHttpTestAccess::addToken(
        *server_, "timeseries-config-reader-token", "admin", {"config:read"});
    config_read.set(http::field::authorization, "Bearer timeseries-config-reader-token");
    const auto authorized_read =
        themis::server::McpHttpTestAccess::routeWithoutPeerContext(*server_, config_read);
    EXPECT_NE(authorized_read.result(), http::status::unauthorized);
    EXPECT_NE(authorized_read.result(), http::status::forbidden);

    http::request<http::string_body> config_write{
        http::verb::put, "/ts/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, config_write).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "timeseries-config-write", "mcp-reader", "config.write", "/ts/config");
    config_write.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, config_write).result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, GeoTopologyRoutesRequireAdminScopeBeforeHandlerDispatch) {
    http::request<http::string_body> topology_read{
        http::verb::get, "/api/v1/geo/topology", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, topology_read).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "geo-topology-read", "mcp-reader", "geo.topology.read",
        "/api/v1/geo/topology");
    topology_read.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, topology_read).result(),
              http::status::forbidden);

    themis::server::McpHttpTestAccess::addToken(
        *server_, "geo-admin-scope-token", "admin", {"admin"});
    topology_read.set(http::field::authorization, "Bearer geo-admin-scope-token");
    const auto authorized_read =
        themis::server::McpHttpTestAccess::routeWithoutPeerContext(*server_, topology_read);
    EXPECT_NE(authorized_read.result(), http::status::unauthorized);
    EXPECT_NE(authorized_read.result(), http::status::forbidden);

    http::request<http::string_body> topology_write{
        http::verb::post, "/api/v1/geo/topology/shard", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, topology_write).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "geo-topology-write", "mcp-reader", "geo.topology.write",
        "/api/v1/geo/topology/shard");
    topology_write.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, topology_write).result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, ContentAndVectorConfigRoutesRequireScopesBeforeHandlerDispatch) {
    http::request<http::string_body> content_config_read{
        http::verb::get, "/content/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, content_config_read).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "content-config-read", "mcp-reader", "config.read",
        "/content/config");
    content_config_read.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, content_config_read).result(),
              http::status::forbidden);

    http::request<http::string_body> vector_config_read{
        http::verb::get, "/vector/index/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_config_read).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "vector-config-read", "mcp-reader", "config.read",
        "/vector/index/config");
    vector_config_read.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_config_read).result(),
              http::status::forbidden);

    themis::server::McpHttpTestAccess::addToken(
        *server_, "vector-config-reader-token", "admin", {"config:read"});
    vector_config_read.set(http::field::authorization, "Bearer vector-config-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_config_read).result(),
              http::status::forbidden);
    themis::server::McpHttpTestAccess::addToken(
        *server_, "vector-config-qualified-token", "admin", {"config:read", "data:read"});
    vector_config_read.set(http::field::authorization, "Bearer vector-config-qualified-token");
    const auto authorized_read =
        themis::server::McpHttpTestAccess::routeWithoutPeerContext(*server_, vector_config_read);
    EXPECT_NE(authorized_read.result(), http::status::unauthorized);
    EXPECT_NE(authorized_read.result(), http::status::forbidden);

    http::request<http::string_body> vector_config_write{
        http::verb::put, "/vector/index/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_config_write).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "vector-config-write", "mcp-reader", "config.write",
        "/vector/index/config");
    vector_config_write.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_config_write).result(),
              http::status::forbidden);

    http::request<http::string_body> vector_load{
        http::verb::post, "/vector/index/load", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_load).result(),
              http::status::unauthorized);
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "vector-index-load", "mcp-reader", "vector.index.load",
        "/vector/index/load");
    vector_load.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, vector_load).result(),
              http::status::forbidden);

    http::request<http::string_body> filter_schema_read{
        http::verb::get, "/config/content-filters", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, filter_schema_read).result(),
              http::status::unauthorized);
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "content-filter-schema-read", "mcp-reader", "config.read",
        "/config/content-filters");
    filter_schema_read.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, filter_schema_read).result(),
              http::status::forbidden);

    http::request<http::string_body> edge_weight_write{
        http::verb::put, "/config/edge-weights", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, edge_weight_write).result(),
              http::status::unauthorized);
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "edge-weight-config-write", "mcp-reader", "config.write",
        "/config/edge-weights");
    edge_weight_write.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, edge_weight_write).result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, AdminStateRoutesRequireAuthorizationBeforeHandlerDispatch) {
    const std::vector<std::pair<http::verb, std::string>> protected_routes = {
        {http::verb::post, "/api/v1/snapshots/tags"},
        {http::verb::get, "/api/v1/snapshots/tags"},
        {http::verb::get, "/api/v1/snapshots/tags/route-test"},
        {http::verb::delete_, "/api/v1/snapshots/tags/route-test"},
        {http::verb::get, "/api/v1/snapshots/stats"},
        {http::verb::get, "/api/v1/diff"},
        {http::verb::get, "/api/v1/diff/cache/stats"},
        {http::verb::delete_, "/api/v1/diff/cache"},
        {http::verb::post, "/api/v1/restore/pitr"},
        {http::verb::post, "/api/v1/restore/preview"},
        {http::verb::get, "/api/v1/restore/progress"},
        {http::verb::post, "/api/v1/pitr/preview"},
        {http::verb::get, "/api/v1/pitr/progress"},
        {http::verb::post, "/api/v1/branches"},
        {http::verb::get, "/api/v1/branches"},
        {http::verb::get, "/api/v1/branches/active"},
        {http::verb::get, "/api/v1/branches/stats"},
        {http::verb::get, "/api/v1/branches/route-test"},
        {http::verb::post, "/api/v1/branches/route-test/switch"},
        {http::verb::delete_, "/api/v1/branches/route-test"},
        {http::verb::post, "/api/v1/branches/merge"},
        {http::verb::post, "/api/v1/merge"},
        {http::verb::post, "/api/v1/merge/preview"},
        {http::verb::post, "/api/v1/merge/by-tag"},
        {http::verb::get, "/api/v1/merge/can-fast-forward"},
        {http::verb::post, "/graphql"},
        {http::verb::post, "/api/v1/graphql"},
        {http::verb::get, "/graphql/schema"},
        {http::verb::get, "/api/v1/graphql/schema"},
        {http::verb::get, "/api/v1/replication/topology"},
        {http::verb::get, "/api/v1/replication/health"},
        {http::verb::post, "/transaction"},
        {http::verb::post, "/transaction/begin"},
        {http::verb::post, "/transaction/commit"},
        {http::verb::post, "/transaction/rollback"},
        {http::verb::post, "/vector/index/incremental-reindex"},
        {http::verb::post, "/api/v1/vector-index/route-test/rope/config"},
        {http::verb::get, "/api/v1/vector-index/route-test/rope/config"},
        {http::verb::delete_, "/api/v1/vector-index/route-test/rope/config"},
        {http::verb::post, "/api/v1/vector-index/route-test/rope/add"},
        {http::verb::post, "/api/v1/vector-index/route-test/rope/add-relational"},
        {http::verb::post, "/api/v1/vector-index/route-test/rope/search"},
        {http::verb::post, "/api/v1/vector-index/route-test/rope/batch-add"},
        {http::verb::get, "/api/v1/vector-index/route-test/rope/stats"},
#if THEMIS_ENABLE_LLM
        {http::verb::post, "/api/feedback"},
        {http::verb::get, "/api/feedback"},
        {http::verb::get, "/api/feedback/route-test"},
        {http::verb::put, "/api/feedback/route-test"},
        {http::verb::delete_, "/api/feedback/route-test"},
        {http::verb::get, "/api/feedback/adapter/route-test"},
        {http::verb::get, "/api/feedback/stats"}
#endif
    };

    for (const auto& [method, path] : protected_routes) {
        http::request<http::string_body> request{method, path, 11};
        EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                      *server_, request).result(),
                  http::status::unauthorized)
            << path;

        request.set(http::field::authorization, "Bearer mcp-network-reader-token");
        EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                      *server_, request).result(),
                  http::status::forbidden)
            << path;
    }
}

TEST_F(McpNetworkTest, ReplicationTopologyRoutesApplyCentralPolicyBeforeDispatch) {
    constexpr auto topology_path = "/api/v1/replication/topology";
    themis::server::McpHttpTestAccess::addToken(
        *server_, "mcp-replication-admin-token", "mcp-replication-admin",
        {"admin"});
    themis::server::McpHttpTestAccess::addDenyPolicy(
        *server_, "replication-topology-deny", "mcp-replication-admin",
        "replication.topology.read", topology_path);

    http::request<http::string_body> topology_request{
        http::verb::get, topology_path, 11};
    topology_request.set(
        http::field::authorization, "Bearer mcp-replication-admin-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, topology_request).result(),
              http::status::forbidden);

    constexpr auto health_path = "/api/v1/replication/health";
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "replication-health-allow", "mcp-replication-admin",
        "replication.topology.read", health_path);
    http::request<http::string_body> health_request{
        http::verb::get, health_path, 11};
    health_request.set(
        http::field::authorization, "Bearer mcp-replication-admin-token");
    const auto health_response =
        themis::server::McpHttpTestAccess::routeWithoutPeerContext(
            *server_, health_request);
    EXPECT_NE(health_response.result(), http::status::unauthorized);
    EXPECT_NE(health_response.result(), http::status::forbidden);
}

TEST_F(McpNetworkTest, TransactionLifecycleRoutesApplyCentralPolicyBeforeDispatch) {
    constexpr auto begin_path = "/transaction/begin";
    const std::vector<std::string> lifecycle_paths = {
        "/transaction",
        begin_path,
        "/transaction/commit",
        "/transaction/rollback"
    };

    for (const auto& path : lifecycle_paths) {
        http::request<http::string_body> lifecycle_request{
            http::verb::post, path, 11};
        EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                      *server_, lifecycle_request).result(),
                  http::status::unauthorized)
            << path;

        lifecycle_request.set(
            http::field::authorization, "Bearer mcp-network-reader-token");
        EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                      *server_, lifecycle_request).result(),
                  http::status::forbidden)
            << path;
    }

    themis::server::McpHttpTestAccess::addToken(
        *server_, "mcp-transaction-writer-token", "mcp-transaction-writer",
        {"transaction:write"});
    themis::server::McpHttpTestAccess::addDenyPolicy(
        *server_, "transaction-begin-deny", "mcp-transaction-writer",
        "transaction.write", begin_path);

    http::request<http::string_body> request{
        http::verb::post, begin_path, 11};
    request.set(
        http::field::authorization, "Bearer mcp-transaction-writer-token");
    request.body() = "{}";
    request.prepare_payload();

    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, request).result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, GraphQLSchemaRequiresAdminAndPolicyBeforeDispatch) {
    http::request<http::string_body> schema_request{
        http::verb::get, "/graphql/schema", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, schema_request).result(),
              http::status::unauthorized);

    schema_request.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, schema_request).result(),
              http::status::forbidden);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "graphql-schema-read", "mcp-admin", "graphql.schema.read",
        "/graphql/schema");
    schema_request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, schema_request).result(),
              http::status::forbidden);
    themis::server::McpHttpTestAccess::addToken(
        *server_, "mcp-graphql-admin-token", "mcp-admin", {"admin", "schema:read"});
    schema_request.set(http::field::authorization, "Bearer mcp-graphql-admin-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, schema_request).result(),
              http::status::ok);
}

TEST_F(McpNetworkTest, RopeRoutesApplyCentralPolicyBeforeHandlerDispatch) {
    constexpr auto stats_path =
        "/api/v1/vector-index/route-test/rope/stats";
    themis::server::McpHttpTestAccess::addToken(
        *server_, "mcp-rope-reader-token", "mcp-rope-reader", {"vector:read"});
    themis::server::McpHttpTestAccess::addDenyPolicy(
        *server_, "rope-stats-deny", "mcp-rope-reader", "rope.stats", stats_path);

    http::request<http::string_body> stats_request{http::verb::get, stats_path, 11};
    stats_request.set(http::field::authorization, "Bearer mcp-rope-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, stats_request).result(),
              http::status::forbidden);
}

TEST_F(McpNetworkTest, VectorIncrementalReindexAppliesCentralPolicyBeforeDispatch) {
    constexpr auto reindex_path = "/vector/index/incremental-reindex";
    themis::server::McpHttpTestAccess::addToken(
        *server_, "mcp-index-writer-token", "mcp-index-writer", {"index:write"});
    themis::server::McpHttpTestAccess::addDenyPolicy(
        *server_, "vector-incremental-reindex-deny", "mcp-index-writer",
        "vector.incremental-reindex", reindex_path);

    http::request<http::string_body> reindex_request{
        http::verb::post, reindex_path, 11};
    reindex_request.set(
        http::field::authorization, "Bearer mcp-index-writer-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                 *server_, reindex_request).result(),
              http::status::forbidden);
}

TEST(UpdateApiHandlerTest, IgnoresQueryStringWhenRoutingEndpoints) {
    auto checker = std::make_shared<themis::utils::UpdateChecker>(
        themis::utils::UpdateCheckerConfig{});
    themis::server::UpdateApiHandler handler(checker);
    boost::beast::http::request<boost::beast::http::string_body> request{
        boost::beast::http::verb::get, "/api/updates/config?source=test", 11};

    const auto response = handler.handleRequest(request);

    EXPECT_EQ(response.result(), boost::beast::http::status::ok);
}

TEST_F(McpNetworkTest, UpdateRoutesAreReachableAndRequireAuthorization) {
    themis::server::McpHttpTestAccess::clearUpdateApi(*server_);
    http::request<http::string_body> update_config_read{
        http::verb::get, "/api/updates/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, update_config_read).result(),
              http::status::unauthorized);

    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "updates-config-read", "mcp-reader", "config.read",
        "/api/updates/config");
    update_config_read.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, update_config_read).result(),
              http::status::forbidden);

    http::request<http::string_body> update_config_write{
        http::verb::put, "/api/updates/config", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, update_config_write).result(),
              http::status::unauthorized);
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "updates-config-write", "mcp-reader", "config.write",
        "/api/updates/config");
    update_config_write.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, update_config_write).result(),
              http::status::forbidden);

    http::request<http::string_body> update_check{
        http::verb::post, "/api/updates/check", 11};
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, update_check).result(),
              http::status::unauthorized);
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "updates-check", "mcp-reader", "updates.check",
        "/api/updates/check");
    update_check.set(http::field::authorization, "Bearer mcp-network-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithoutPeerContext(
                  *server_, update_check).result(),
              http::status::forbidden);
}

TEST(ShardRepairDashboardAuthTest, DashboardRequiresShardingReadScope) {
    auto auth = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig reader;
    reader.token = "repair-dashboard-reader-token";
    reader.user_id = "repair-reader";
    reader.scopes = {"admin:sharding:read"};
    auth->addToken(std::move(reader));
    themis::AuthMiddleware::TokenConfig insufficient;
    insufficient.token = "repair-dashboard-insufficient-token";
    insufficient.user_id = "limited-reader";
    insufficient.scopes = {"read"};
    auth->addToken(std::move(insufficient));
    themis::server::ShardRepairApiHandler handler(nullptr, std::move(auth));

    http::request<http::string_body> request{http::verb::get, "/v1/admin/repair/dashboard", 11};
    EXPECT_EQ(handler.handleDashboard(request).result(), http::status::unauthorized);

    request.set(http::field::authorization, "Bearer repair-dashboard-insufficient-token");
    EXPECT_EQ(handler.handleDashboard(request).result(), http::status::forbidden);

    request.set(http::field::authorization, "Bearer repair-dashboard-reader-token");
    EXPECT_EQ(handler.handleDashboard(request).result(), http::status::ok);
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

TEST_F(McpNetworkTest, McpAuthorizationAuditsIngressAndPolicyDecisions) {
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
    ASSERT_EQ(audit_logger->events.size(), 2) << json(audit_logger->events).dump();
    EXPECT_EQ(audit_logger->events[0]["event"], "authorization");
    EXPECT_EQ(audit_logger->events[0]["function"], "requireScope");
    EXPECT_EQ(audit_logger->events[0]["authorized"], true);
    EXPECT_EQ(audit_logger->events[1]["event_type"], "LOGIN_SUCCESS");
    EXPECT_EQ(audit_logger->events[1]["details"]["decision"], "allowed");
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
    body["params"]["notifications"] = {
        {"promptsListChanged", true}, {"resourcesListChanged", true}};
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
    const auto ack = nextSubscriptionEvent(io, stream, buffer, parser, offset);
    EXPECT_EQ(ack["method"], "notifications/subscriptions/acknowledged");
    EXPECT_EQ(ack["params"]["notifications"], json({{"promptsListChanged", true}}));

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

    themis::server::McpHttpTestAccess::changeResource(*server_);
    std::this_thread::sleep_for(std::chrono::milliseconds(750));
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
    EXPECT_FALSE(message["result"]["capabilities"]["resources"]["listChanged"].get<bool>());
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
        const auto key = std::string_view(method) == "tools/list" ? "tools" :
            (std::string_view(method) == "resources/list" ? "resources" : "prompts");
        EXPECT_TRUE(result["result"][key].is_array());
        if (std::string_view(method) == "tools/list") {
            std::set<std::string> names;
            for (const auto& entry : result["result"][key]) {
                names.insert(entry.at("name").get<std::string>());
            }
            EXPECT_EQ(
                names,
                (std::set<std::string>{
                    "explain_query", "get_entity", "get_schema", "get_stats",
                    "kg_neighbours", "kg_node_properties",
                    "kg_shortest_path", "list_indexes", "query",
                    "schema_diff", "schema_validate", "vector_index_list",
                    "vector_index_inventory"}))
                << method << ": " << result.dump();
        } else if (std::string_view(method) == "resources/list") {
            std::set<std::string> uris;
            for (const auto& entry : result["result"][key]) {
                uris.insert(entry.at("uri").get<std::string>());
            }
            EXPECT_EQ(
                uris,
                (std::set<std::string>{
                    "schema://database", "stats://database"}))
                << method << ": " << result.dump();
        } else {
            EXPECT_TRUE(result["result"][key].empty())
                << method << ": " << result.dump();
        }
    }
    auto direct_list = discoverRequest("direct-prompts");
    direct_list["method"] = "prompts/list";
    const auto direct_prompts = themis::server::McpHttpTestAccess::dispatch(*server_, direct_list);
    bool found_prompt = false;
    for (const auto& prompt : direct_prompts["result"]["prompts"]) {
        if (prompt["name"] == "network-test-prompt") {
            found_prompt = true;
            ASSERT_EQ(prompt["arguments"].size(), 1);
            EXPECT_EQ(prompt["arguments"][0]["name"], "topic");
            EXPECT_EQ(prompt["arguments"][0]["required"], true);
        }
    }
    EXPECT_TRUE(found_prompt);

    const auto header_mismatch =
        postMcp(discoverRequest("discover-header-mismatch"), "2025-11-25");
    ASSERT_EQ(header_mismatch.result(), http::status::bad_request);
    EXPECT_EQ(json::parse(header_mismatch.body())["error"]["code"], -32020);

    auto unsupported_request = discoverRequest("discover-mismatch");
    unsupported_request["params"]["_meta"]["io.modelcontextprotocol/protocolVersion"] =
        "2025-11-25";
    const auto mismatch = postMcp(unsupported_request, "2025-11-25");
    ASSERT_EQ(mismatch.result(), http::status::bad_request);
    const auto mismatch_body = json::parse(mismatch.body());
    EXPECT_EQ(mismatch_body["error"]["code"], -32022);
    EXPECT_EQ(mismatch_body["error"]["data"]["supported"],
              json::array({std::string(kProtocolVersion)}));
    EXPECT_EQ(mismatch_body["error"]["data"]["requested"], "2025-11-25");

    const auto legacy_initialize = postMcp({
        {"jsonrpc", "2.0"}, {"id", "legacy-initialize"},
        {"method", "initialize"},
        {"params", {{"clientInfo", {{"name", "legacy-client"}}}}}
    });
    EXPECT_EQ(legacy_initialize.result(), http::status::not_found);
    const auto initialize_body = json::parse(legacy_initialize.body());
    EXPECT_EQ(initialize_body["error"]["code"], -32601);
    EXPECT_EQ(initialize_body["error"]["data"]["supported"],
              json::array({std::string(kProtocolVersion)}));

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

TEST_F(McpNetworkTest, SchemaAndQueryAuthorizationFailBeforeProvidersExecute) {
    ASSERT_TRUE(db_->put("protected:secret", R"({"secret":"protected-value"})"));
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };

    const auto schema = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, {
            {"jsonrpc", "2.0"}, {"id", "schema-denied"},
            {"method", "tools/call"},
            {"params", {{"_meta", metadata}, {"name", "get_schema"},
                        {"arguments", json::object()}}}
        },
        "metadata-denied", "tenant-a", {},
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-metadata-denied-token", "admin"));
    ASSERT_TRUE(schema.contains("error")) << schema.dump();
    EXPECT_EQ(schema["error"]["code"], -32001);
    EXPECT_EQ(schema["error"]["data"]["error_code"], "MCP_METADATA_ACCESS_DENIED");
    EXPECT_EQ(schema.dump().find("properties"), std::string::npos);
    EXPECT_EQ(schema.dump().find("integration_level"), std::string::npos);

    const auto resource = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, {
            {"jsonrpc", "2.0"}, {"id", "schema-resource-denied"},
            {"method", "resources/read"},
            {"params", {{"_meta", metadata}, {"uri", "schema://database"}}}
        },
        "metadata-denied", "tenant-a", {},
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-metadata-denied-token", "admin"));
    ASSERT_TRUE(resource.contains("error")) << resource.dump();
    EXPECT_EQ(resource["error"]["data"]["error_code"], "MCP_METADATA_ACCESS_DENIED");
    EXPECT_EQ(resource.dump().find("\"nodes\""), std::string::npos);

    const auto query = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, {
            {"jsonrpc", "2.0"}, {"id", "query-denied"},
            {"method", "tools/call"},
            {"params", {{"_meta", metadata}, {"name", "query"},
                        {"arguments", {
                            {"query", "FOR x IN protected RETURN x"},
                            {"language", "aql"}
                        }}}}
        },
        "mcp-tenant-admin", "tenant-a", {},
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin"));
    ASSERT_TRUE(query.contains("result")) << query.dump();
    EXPECT_TRUE(query["result"]["isError"].get<bool>());
    const auto query_error = json::parse(
        query["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(query_error["error_code"], "MCP_QUERY_ACCESS_DENIED");
    EXPECT_EQ(query.dump().find("protected-value"), std::string::npos);

    const auto spoofed = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, {
            {"jsonrpc", "2.0"}, {"id", "query-spoofed"},
            {"method", "tools/call"},
            {"params", {{"_meta", metadata}, {"name", "query"},
                        {"arguments", {
                            {"query", "FOR x IN orders RETURN x"},
                            {"language", "aql"},
                            {"tenant_id", "tenant-a"},
                            {"principal", "mcp-tenant-admin"}
                        }}}}
        },
        "mcp-tenant-admin", "tenant-a", {},
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin"));
    ASSERT_TRUE(spoofed.contains("result")) << spoofed.dump();
    const auto spoofed_error = json::parse(
        spoofed["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(spoofed_error["error_code"], "MCP_QUERY_INVALID");
}

class MissingSchemaProviderNetworkTest : public McpNetworkTest {
protected:
    bool makeSchemaProviderAvailable() const override { return false; }
};

TEST_F(MissingSchemaProviderNetworkTest,
       HttpAndMcpSchemaReadsRejectMissingProvider) {
    asio::io_context io;
    beast::tcp_stream stream(io);
    stream.expires_after(std::chrono::seconds(10));
    stream.connect(tcp::resolver(io).resolve(
        "127.0.0.1", std::to_string(port_)));
    http::request<http::string_body> schema_request{
        http::verb::get, "/api/v1/schema", 11};
    schema_request.set(http::field::host, "127.0.0.1");
    schema_request.set(
        http::field::authorization, "Bearer mcp-network-tenant-token");
    schema_request.set(http::field::connection, "close");
    http::write(stream, schema_request);
    beast::flat_buffer buffer;
    http::response<http::string_body> schema_response;
    http::read(stream, buffer, schema_response);
    ASSERT_EQ(schema_response.result(), http::status::service_unavailable)
        << schema_response.body();
    EXPECT_NE(
        schema_response.body().find("Schema read provider is unavailable"),
        std::string::npos);
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);

    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    const auto mcp_response = postMcp({
        {"jsonrpc", "2.0"}, {"id", "schema-provider-missing"},
        {"method", "tools/call"},
        {"params", {{"_meta", metadata}, {"name", "get_schema"},
                    {"arguments", json::object()}}}
    }, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(mcp_response.result(), http::status::ok) << mcp_response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(mcp_response.body().rfind(prefix, 0), 0);
    const auto event_end = mcp_response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto event = json::parse(mcp_response.body().substr(
        prefix.size(), event_end - prefix.size()));
    ASSERT_TRUE(event.contains("error")) << event.dump();
    EXPECT_EQ(
        event["error"]["data"]["error_code"],
        "MCP_METADATA_PROVIDER_UNAVAILABLE");

    const auto resource_response = postMcp({
        {"jsonrpc", "2.0"}, {"id", "schema-resource-provider-missing"},
        {"method", "resources/read"},
        {"params", {{"_meta", metadata}, {"uri", "schema://database"}}}
    }, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(resource_response.result(), http::status::ok)
        << resource_response.body();
    const auto resource_event_end =
        resource_response.body().find("\r\n\r\n");
    ASSERT_NE(resource_event_end, std::string::npos);
    const auto resource_event = json::parse(
        resource_response.body().substr(
            prefix.size(), resource_event_end - prefix.size()));
    ASSERT_TRUE(resource_event.contains("error")) << resource_event.dump();
    EXPECT_EQ(resource_event["error"]["data"]["error_code"],
              "MCP_METADATA_PROVIDER_UNAVAILABLE");
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);
}

TEST_F(McpNetworkTest, HttpSchemaRevocationIs401BeforeMetadataProvider) {
    const auto get_schema = [this] {
        asio::io_context io;
        beast::tcp_stream stream(io);
        stream.expires_after(std::chrono::seconds(10));
        stream.connect(tcp::resolver(io).resolve(
            "127.0.0.1", std::to_string(port_)));
        http::request<http::string_body> request{
            http::verb::get, "/api/v1/schema", 11};
        request.set(http::field::host, "127.0.0.1");
        request.set(
            http::field::authorization, "Bearer mcp-network-tenant-token");
        request.set(http::field::connection, "close");
        http::write(stream, request);
        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        return response;
    };

    const auto first = get_schema();
    ASSERT_EQ(first.result(), http::status::ok) << first.body();
    EXPECT_GT(metadata_provider_->access_count.load(), 0);

    metadata_provider_->access_count.store(0);
    themis::server::McpHttpTestAccess::revokeTenant(*server_);
    const auto revoked = get_schema();
    EXPECT_EQ(revoked.result(), http::status::unauthorized) << revoked.body();
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);
}

TEST_F(McpNetworkTest, HttpAndMcpSchemaIngressDenialsPrecedeMetadataProvider) {
    metadata_provider_->access_count.store(0);

    asio::io_context io;
    beast::tcp_stream stream(io);
    stream.expires_after(std::chrono::seconds(10));
    stream.connect(tcp::resolver(io).resolve(
        "127.0.0.1", std::to_string(port_)));
    http::request<http::string_body> http_request{
        http::verb::get, "/api/v1/schema", 11};
    http_request.set(http::field::host, "127.0.0.1");
    http_request.set(http::field::connection, "close");
    http::write(stream, http_request);
    beast::flat_buffer buffer;
    http::response<http::string_body> http_response;
    http::read(stream, buffer, http_response);
    EXPECT_EQ(http_response.result(), http::status::unauthorized)
        << http_response.body();
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);

    const auto mcp_response = postMcp({
        {"jsonrpc", "2.0"}, {"id", "schema-no-credential"},
        {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"name", "get_schema"},
            {"arguments", json::object()}}}
    }, std::string(kProtocolVersion), std::string(kOrigin), "");
    EXPECT_EQ(mcp_response.result(), http::status::unauthorized)
        << mcp_response.body();
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);

    const auto resource_response = postMcp({
        {"jsonrpc", "2.0"}, {"id", "schema-resource-no-credential"},
        {"method", "resources/read"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"uri", "schema://database"}}}
    }, std::string(kProtocolVersion), std::string(kOrigin), "");
    EXPECT_EQ(resource_response.result(), http::status::unauthorized)
        << resource_response.body();
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);
}

TEST_F(McpNetworkTest, McpSchemaAndQueryRejectRemovedAndReplacedRevision) {
    ASSERT_TRUE(db_->put("orders:revocation", R"({"_key":"revocation","secret":1})"));
    const auto revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin");
    ASSERT_FALSE(revision.empty());
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    const json schema_request = {
        {"jsonrpc", "2.0"}, {"id", "schema-revision"},
        {"method", "tools/call"},
        {"params", {{"_meta", metadata}, {"name", "get_schema"},
                    {"arguments", json::object()}}}
    };
    const json schema_resource_request = {
        {"jsonrpc", "2.0"}, {"id", "schema-resource-revision"},
        {"method", "resources/read"},
        {"params", {{"_meta", metadata}, {"uri", "schema://database"}}}
    };
    const json query_request = {
        {"jsonrpc", "2.0"}, {"id", "query-revision"},
        {"method", "tools/call"},
        {"params", {{"_meta", metadata}, {"name", "query"},
                    {"arguments", {
                        {"query", "FOR x IN orders RETURN x"},
                        {"language", "aql"}}}}}
    };
    const json explain_request = {
        {"jsonrpc", "2.0"}, {"id", "explain-revision"},
        {"method", "tools/call"},
        {"params", {{"_meta", metadata}, {"name", "explain_query"},
                    {"arguments", {
                        {"query", "FOR x IN orders RETURN x"},
                        {"language", "aql"}}}}}
    };
    const auto dispatch = [&](const json& request) {
        return themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_, request, "mcp-tenant-admin", "tenant-a", {}, revision);
    };

    EXPECT_TRUE(dispatch(schema_request).contains("result"));
    EXPECT_TRUE(dispatch(schema_resource_request).contains("result"));
    EXPECT_TRUE(dispatch(query_request).contains("result"));
    EXPECT_TRUE(dispatch(explain_request).contains("result"));

    metadata_provider_->access_count.store(0);
    themis::server::McpHttpTestAccess::revokeTenant(*server_);
    for (const auto* request :
         {&schema_request, &schema_resource_request, &query_request,
          &explain_request}) {
        const auto denied = dispatch(*request);
        ASSERT_TRUE(denied.contains("error")) << denied.dump();
        EXPECT_EQ(denied["error"]["data"]["error_code"],
                  "MCP_CREDENTIAL_STALE");
        EXPECT_EQ(denied["error"]["data"]["http_status"], 401);
        EXPECT_EQ(denied.dump().find("secret"), std::string::npos);
    }
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);

    themis::server::McpHttpTestAccess::replaceTenant(*server_);
    for (const auto* request :
         {&schema_request, &schema_resource_request, &query_request,
          &explain_request}) {
        const auto denied = dispatch(*request);
        ASSERT_TRUE(denied.contains("error")) << denied.dump();
        EXPECT_EQ(denied["error"]["data"]["error_code"],
                  "MCP_CREDENTIAL_STALE");
        EXPECT_EQ(denied["error"]["data"]["http_status"], 401);
    }
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);
}

TEST_F(McpNetworkTest, McpRevocationFailsBeforeMissingOrLiveProviders) {
    const auto revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin");
    const json request = {
        {"jsonrpc", "2.0"}, {"id", "missing-credential-provider"},
        {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}
            }},
            {"name", "get_schema"},
            {"arguments", json::object()}
        }}
    };

    metadata_provider_->access_count.store(0);
    themis::server::McpHttpTestAccess::clearCredentialProvider(*server_);
    const auto unavailable =
        themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_, request, "mcp-tenant-admin", "tenant-a", {}, revision);
    ASSERT_TRUE(unavailable.contains("error")) << unavailable.dump();
    EXPECT_EQ(unavailable["error"]["data"]["error_code"],
              "MCP_CREDENTIAL_PROVIDER_UNAVAILABLE");
    EXPECT_EQ(unavailable["error"]["data"]["http_status"], 503);
    EXPECT_EQ(metadata_provider_->access_count.load(), 0);
}

TEST_F(McpNetworkTest, ProductionWiringAllowsExactSchemaAndQueryGrants) {
    ASSERT_TRUE(db_->put("orders:1", R"({"_key":"1","total":42})"));
    const auto request = [&](std::string id, std::string method, json params) {
        return postMcp({
            {"jsonrpc", "2.0"}, {"id", std::move(id)},
            {"method", std::move(method)}, {"params", std::move(params)}
        }, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    };
    const auto decode = [](const http::response<http::string_body>& response) {
        constexpr std::string_view prefix = "data: ";
        EXPECT_EQ(response.result(), http::status::ok) << response.body();
        EXPECT_EQ(response.body().rfind(prefix, 0), 0);
        const auto end = response.body().find("\r\n\r\n");
        EXPECT_NE(end, std::string::npos);
        return json::parse(response.body().substr(prefix.size(), end - prefix.size()));
    };
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };

    asio::io_context http_io;
    beast::tcp_stream http_stream(http_io);
    http_stream.expires_after(std::chrono::seconds(10));
    http_stream.connect(tcp::resolver(http_io).resolve(
        "127.0.0.1", std::to_string(port_)));
    http::request<http::string_body> http_request{
        http::verb::get, "/api/v1/schema", 11};
    http_request.set(http::field::host, "127.0.0.1");
    http_request.set(
        http::field::authorization, "Bearer mcp-network-tenant-token");
    http_request.set(http::field::connection, "close");
    http::write(http_stream, http_request);
    beast::flat_buffer http_buffer;
    http::response<http::string_body> http_response;
    http::read(http_stream, http_buffer, http_response);
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    const auto http_schema = json::parse(http_response.body());

    const auto schema_response = decode(request("schema-allowed", "tools/call", {
        {"_meta", metadata}, {"name", "get_schema"}, {"arguments", json::object()}
    }));
    ASSERT_TRUE(schema_response.contains("result")) << schema_response.dump();
    ASSERT_TRUE(schema_response["result"].at("content").is_array());
    const auto schema = json::parse(
        schema_response["result"]["content"][0]["text"].get<std::string>());
    EXPECT_FALSE(schema_response["result"]["isError"].get<bool>());
    EXPECT_EQ(schema["integration_level"], "full");

    const auto resource_response = decode(request(
        "schema-resource-allowed", "resources/read",
        {{"_meta", metadata}, {"uri", "schema://database"}}));
    ASSERT_TRUE(resource_response.contains("result")) << resource_response.dump();
    const auto resource_schema = json::parse(
        resource_response["result"]["contents"][0]["text"].get<std::string>());
    EXPECT_EQ(resource_schema, http_schema);
    auto compatible_tool_schema = schema;
    compatible_tool_schema.erase("integration_level");
    compatible_tool_schema.erase("database_connected");
    EXPECT_EQ(compatible_tool_schema, http_schema);

    const auto query_response = decode(request("query-allowed", "tools/call", {
        {"_meta", metadata}, {"name", "query"},
        {"arguments", {
            {"query", "FOR x IN orders RETURN x"},
            {"language", "aql"}
        }}
    }));
    ASSERT_TRUE(query_response.contains("result")) << query_response.dump();
    EXPECT_FALSE(query_response["result"]["isError"].get<bool>());
    const auto query = json::parse(
        query_response["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(query["status"], "success");
}

TEST_F(McpNetworkTest,
       BatchB1CapabilitiesUseHostManagersAndPreserveMcpContracts) {
    themis::SchemaManager::TableSchema orders;
    orders.name = "orders";
    orders.type = "relational";
    orders.estimated_row_count = 1;
    ASSERT_TRUE(schema_manager_->setTableSchema("orders", orders));
    ASSERT_TRUE(secondary_->createIndex("orders", "status").ok);

    EXPECT_EQ(themis::server::McpHttpTestAccess::mcpSchemaManager(*server_),
              schema_manager_.get());
    EXPECT_EQ(
        themis::server::McpHttpTestAccess::mcpSecondaryIndexManager(*server_),
        secondary_.get());

    const auto decode = [](const http::response<http::string_body>& response) {
        constexpr std::string_view prefix = "data: ";
        EXPECT_EQ(response.result(), http::status::ok) << response.body();
        EXPECT_EQ(response.body().rfind(prefix, 0), 0);
        const auto end = response.body().find("\r\n\r\n");
        EXPECT_NE(end, std::string::npos);
        return json::parse(
            response.body().substr(prefix.size(), end - prefix.size()));
    };
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};

    auto list_tools = discoverRequest("batch-b1-tools");
    list_tools["method"] = "tools/list";
    const auto tools = decode(postMcp(list_tools));
    json stats_schema;
    json indexes_schema;
    int stats_entries = 0;
    int indexes_entries = 0;
    for (const auto& tool : tools["result"]["tools"]) {
        if (tool["name"] == "get_stats") {
            ++stats_entries;
            stats_schema = tool["inputSchema"];
        } else if (tool["name"] == "list_indexes") {
            ++indexes_entries;
            indexes_schema = tool["inputSchema"];
        }
    }
    EXPECT_EQ(stats_entries, 1);
    EXPECT_EQ(indexes_entries, 1);
    const json empty_input_schema =
        {{"type", "object"}, {"properties", json::object()}};
    EXPECT_EQ(stats_schema, empty_input_schema);
    EXPECT_EQ(indexes_schema, empty_input_schema);

    auto list_resources = discoverRequest("batch-b1-resources");
    list_resources["method"] = "resources/list";
    const auto resources = decode(postMcp(list_resources));
    int stats_resources = 0;
    for (const auto& resource : resources["result"]["resources"]) {
        if (resource["uri"] == "stats://database") {
            ++stats_resources;
            EXPECT_EQ(resource["mimeType"], "application/json");
        }
    }
    EXPECT_EQ(stats_resources, 1);

    const auto request = [&](std::string id, std::string method, json params) {
        return decode(postMcp({
            {"jsonrpc", "2.0"}, {"id", std::move(id)},
            {"method", std::move(method)}, {"params", std::move(params)}},
            std::string(kProtocolVersion), std::string(kOrigin),
            "Bearer mcp-network-tenant-token"));
    };
    const auto stats_message = request("batch-b1-stats-tool", "tools/call", {
        {"_meta", metadata}, {"name", "get_stats"},
        {"arguments", json::object()}});
    ASSERT_FALSE(stats_message["result"]["isError"].get<bool>())
        << stats_message.dump();
    const auto stats = json::parse(
        stats_message["result"]["content"][0]["text"].get<std::string>());
    const auto host_stats_after_tool =
        schema_manager_->getDatabaseMetadata().toJSON();
    EXPECT_EQ(stats.size(), 7u);
    EXPECT_EQ(stats["status"], "success");
    EXPECT_EQ(stats["database_connected"], true);
    EXPECT_EQ(stats["integration_level"], "full");
    EXPECT_EQ(stats["table_count"], host_stats_after_tool["table_count"]);
    EXPECT_EQ(stats["total_rows"], host_stats_after_tool["total_rows"]);
    EXPECT_TRUE(stats["version"].is_string());
    EXPECT_TRUE(stats["capabilities"].is_array());

    const auto stats_resource_message = request(
        "batch-b1-stats-resource", "resources/read",
        {{"_meta", metadata}, {"uri", "stats://database"}});
    const auto stats_resource = json::parse(
        stats_resource_message["result"]["contents"][0]["text"]
            .get<std::string>());
    const auto host_stats_after_resource =
        schema_manager_->getDatabaseMetadata().toJSON();
    EXPECT_EQ(stats_resource.size(), 7u);
    EXPECT_EQ(stats_resource["status"], "connected");
    EXPECT_EQ(stats_resource["database_open"], true);
    EXPECT_EQ(
        stats_resource["table_count"],
        host_stats_after_resource["table_count"]);
    EXPECT_EQ(
        stats_resource["total_rows"],
        host_stats_after_resource["total_rows"]);
    EXPECT_TRUE(stats_resource.contains("version"));
    EXPECT_TRUE(stats_resource.contains("capabilities"));
    EXPECT_TRUE(stats_resource.contains("last_refresh"));

    const auto indexes_message = request(
        "batch-b1-indexes", "tools/call",
        {{"_meta", metadata}, {"name", "list_indexes"},
         {"arguments", json::object()}});
    ASSERT_FALSE(indexes_message["result"]["isError"].get<bool>())
        << indexes_message.dump();
    const auto indexes = json::parse(
        indexes_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(indexes.size(), 3u);
    EXPECT_EQ(indexes["status"], "success");
    EXPECT_EQ(indexes["total_count"], 1);
    ASSERT_EQ(indexes["indexes"].size(), 1u);
    const auto& index_entry = indexes["indexes"][0];
    EXPECT_EQ(index_entry.size(), 7u);
    EXPECT_EQ(index_entry["table"], "orders");
    EXPECT_EQ(index_entry["column"], "status");
    for (const auto* field :
         {"type", "unique", "estimated_size_bytes", "entry_count",
          "additional_info"}) {
        EXPECT_TRUE(index_entry.contains(field)) << field;
    }
}

class MissingBatchB1OperationsNetworkTest : public McpNetworkTest {
protected:
    bool makeBatchB1OperationsAvailable() const override { return false; }
};

TEST_F(MissingBatchB1OperationsNetworkTest,
       BatchB1NullOperationsFailExplicitlyWithoutFallback) {
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    const auto revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin");
    const auto dispatch = [&](std::string id, std::string method, json params) {
        return themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_,
            {{"jsonrpc", "2.0"}, {"id", std::move(id)},
             {"method", std::move(method)}, {"params", std::move(params)}},
            "mcp-tenant-admin", "tenant-a", {}, revision);
    };

    const auto stats = dispatch("batch-b1-missing-stats", "tools/call", {
        {"_meta", metadata}, {"name", "get_stats"},
        {"arguments", json::object()}});
    ASSERT_TRUE(stats["result"]["isError"].get<bool>()) << stats.dump();
    const auto stats_body = json::parse(
        stats["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(stats_body["status"], "error");
    EXPECT_NE(stats_body["status"], "success");
    EXPECT_EQ(stats_body["database_connected"], false);

    const auto resource = dispatch(
        "batch-b1-missing-resource", "resources/read",
        {{"_meta", metadata}, {"uri", "stats://database"}});
    const auto resource_body = json::parse(
        resource["result"]["contents"][0]["text"].get<std::string>());
    EXPECT_EQ(resource_body["status"], "disconnected");
    EXPECT_EQ(resource_body["database_open"], false);
    EXPECT_NE(resource_body["status"], "connected");

    const auto indexes = dispatch("batch-b1-missing-indexes", "tools/call", {
        {"_meta", metadata}, {"name", "list_indexes"},
        {"arguments", json::object()}});
    ASSERT_TRUE(indexes["result"]["isError"].get<bool>()) << indexes.dump();
    const auto indexes_body = json::parse(
        indexes["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(indexes_body["status"], "error");
    EXPECT_EQ(indexes_body["indexes"], json::array());
}

class CountingBatchB1NetworkTest : public McpNetworkTest {
protected:
    bool useCountingBatchB1Sources() const override { return true; }
};

TEST_F(CountingBatchB1NetworkTest,
       BatchB1DeniedAndStaleRequestsDoNotInvokeSources) {
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    const std::array<json, 3> requests = {{
        {{"jsonrpc", "2.0"}, {"id", "denied-stats"}, {"method", "tools/call"},
         {"params", {{"_meta", metadata}, {"name", "get_stats"},
                     {"arguments", json::object()}}}},
        {{"jsonrpc", "2.0"}, {"id", "denied-resource"},
         {"method", "resources/read"},
         {"params", {{"_meta", metadata}, {"uri", "stats://database"}}}},
        {{"jsonrpc", "2.0"}, {"id", "denied-indexes"}, {"method", "tools/call"},
         {"params", {{"_meta", metadata}, {"name", "list_indexes"},
                     {"arguments", json::object()}}}}
    }};
    const auto denied_revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-metadata-denied-token", "admin");
    for (const auto& request : requests) {
        const auto response =
            themis::server::McpHttpTestAccess::dispatchAuthenticated(
                *server_, request, "metadata-denied", "tenant-a", {},
                denied_revision);
        ASSERT_TRUE(response.contains("error")) << response.dump();
        EXPECT_EQ(response["error"]["data"]["error_code"],
                  "MCP_METADATA_ACCESS_DENIED");
    }
    EXPECT_EQ(stats_source_->calls.load(), 0);
    EXPECT_EQ(index_source_->calls.load(), 0);

    const auto current_revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin");
    for (const auto& request : requests) {
        const auto admitted =
            themis::server::McpHttpTestAccess::dispatchAuthenticated(
                *server_, request, "mcp-tenant-admin", "tenant-a", {},
                current_revision);
        EXPECT_TRUE(admitted.contains("result")) << admitted.dump();
    }
    EXPECT_EQ(stats_source_->calls.load(), 2);
    EXPECT_EQ(index_source_->calls.load(), 1);

    stats_source_->calls.store(0);
    index_source_->calls.store(0);
    themis::server::McpHttpTestAccess::revokeTenant(*server_);
    for (const auto& request : requests) {
        const auto stale =
            themis::server::McpHttpTestAccess::dispatchAuthenticated(
                *server_, request, "mcp-tenant-admin", "tenant-a", {},
                current_revision);
        ASSERT_TRUE(stale.contains("error")) << stale.dump();
        EXPECT_EQ(stale["error"]["data"]["error_code"],
                  "MCP_CREDENTIAL_STALE");
    }
    EXPECT_EQ(stats_source_->calls.load(), 0);
    EXPECT_EQ(index_source_->calls.load(), 0);
}

TEST_F(McpNetworkTest, BatchB1AttachDatabaseDoesNotConstructIndexManager) {
    asio::io_context io;
    themis::server::McpServer mcp(io);
    mcp.attachDatabase(db_);

    EXPECT_EQ(
        themis::server::McpServerTestAccess::schemaManager(mcp), nullptr);
    EXPECT_EQ(
        themis::server::McpServerTestAccess::secondaryIndexManager(mcp),
        nullptr);
    EXPECT_EQ(
        themis::server::McpServerTestAccess::queryEngine(mcp),
        nullptr);
}

TEST_F(McpNetworkTest, HttpInjectsExactHostQueryEngineIdentity) {
    EXPECT_EQ(
        themis::server::McpHttpTestAccess::mcpQueryEngine(*server_),
        query_engine_.get());
}

class MissingQueryProviderNetworkTest : public McpNetworkTest {
protected:
    bool makeQueryProviderAvailable() const override { return false; }
};

TEST_F(MissingQueryProviderNetworkTest,
       NetworkQueryFailsExplicitlyWithoutHostProvider) {
    const json request = {
        {"jsonrpc", "2.0"}, {"id", "missing-query-provider"},
        {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"name", "query"},
            {"arguments", {
                {"query", "FOR x IN orders RETURN x"},
                {"language", "aql"}}}}}
    };
    const auto revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin");
    const auto response =
        themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_, request, "mcp-tenant-admin", "tenant-a", {},
            revision);
    ASSERT_TRUE(response.contains("result")) << response.dump();
    const auto content = json::parse(
        response["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(content["status"], "error");
    EXPECT_EQ(content["error_code"], "QUERY_PROVIDER_UNAVAILABLE");
    EXPECT_TRUE(response["result"]["isError"].get<bool>());

    auto network_request = request;
    network_request["id"] = "missing-query-provider-http";
    const auto http_response = postMcp(
        network_request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(http_response.body().rfind(prefix, 0), 0);
    const auto event_end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto event = json::parse(http_response.body().substr(
        prefix.size(), event_end - prefix.size()));
    const auto http_content = json::parse(
        event["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_content["error_code"], "QUERY_PROVIDER_UNAVAILABLE");

    network_request["id"] = "missing-query-provider-websocket";
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(http::field::authorization,
                         "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    stream.next_layer().connect(
        tcp::resolver(io).resolve("127.0.0.1", std::to_string(port_)));
    websocket::response_type handshake;
    stream.handshake(
        handshake, "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(network_request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto websocket_content = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_content["error_code"], "QUERY_PROVIDER_UNAVAILABLE");
    buffer.consume(buffer.size());

    network_request["id"] = "missing-explain-provider-http";
    network_request["params"]["name"] = "explain_query";
    const auto explain_http_response = postMcp(
        network_request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(explain_http_response.result(), http::status::ok)
        << explain_http_response.body();
    const auto explain_http_end =
        explain_http_response.body().find("\r\n\r\n");
    ASSERT_NE(explain_http_end, std::string::npos);
    const auto explain_http_event =
        json::parse(explain_http_response.body().substr(
            prefix.size(), explain_http_end - prefix.size()));
    EXPECT_EQ(
        json::parse(explain_http_event["result"]["content"][0]["text"]
                        .get<std::string>())["error_code"],
        "QUERY_EXPLAIN_PROVIDER_UNAVAILABLE");

    network_request["id"] = "missing-explain-provider-websocket";
    stream.write(asio::buffer(network_request.dump()));
    stream.read(buffer);
    const auto explain_websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    EXPECT_EQ(
        json::parse(explain_websocket_message["result"]["content"][0]["text"]
                        .get<std::string>())["error_code"],
        "QUERY_EXPLAIN_PROVIDER_UNAVAILABLE");
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest,
       CanonicalQuerySucceedsOverHttpAndWebSocketAndDeniesExactCollection) {
    ASSERT_TRUE(secondary_->put(
        "orders",
        themis::BaseEntity::fromFields(
            "network-one", {{"status", "open"}, {"amount", int64_t{19}}})).ok);
    auto request = discoverRequest("canonical-query-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "query";
    request["params"]["arguments"] = {
        {"query", "FOR x IN orders RETURN x"}, {"language", "aql"}};

    const auto http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(http_response.body().rfind(prefix, 0), 0);
    const auto event_end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto event = json::parse(http_response.body().substr(
        prefix.size(), event_end - prefix.size()));
    ASSERT_TRUE(event.contains("result")) << event.dump();
    const auto query_result = json::parse(
        event["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(query_result["status"], "success");
    EXPECT_EQ(query_result["message"], "AQL query executed successfully");
    EXPECT_EQ(query_result["results"]["results"].size(), 1u);

    request["id"] = "canonical-explain-http";
    request["params"]["name"] = "explain_query";
    const auto explain_http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(explain_http_response.result(), http::status::ok)
        << explain_http_response.body();
    const auto explain_end =
        explain_http_response.body().find("\r\n\r\n");
    ASSERT_NE(explain_end, std::string::npos);
    const auto explain_event =
        json::parse(explain_http_response.body().substr(
            prefix.size(), explain_end - prefix.size()));
    const auto explain_result = json::parse(
        explain_event["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(explain_result["status"], "success");
    EXPECT_EQ(explain_result["language"], "aql");
    EXPECT_EQ(explain_result["plan"]["mode"], "EXPLAIN");
    EXPECT_TRUE(explain_result["plan"].contains("plan"));

    request["id"] = "canonical-explain-denied";
    request["params"]["arguments"]["query"] =
        "FOR x IN protected RETURN x";
    const auto explain_denied_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(explain_denied_response.result(), http::status::ok)
        << explain_denied_response.body();
    const auto explain_denied_end =
        explain_denied_response.body().find("\r\n\r\n");
    ASSERT_NE(explain_denied_end, std::string::npos);
    const auto explain_denied_event =
        json::parse(explain_denied_response.body().substr(
            prefix.size(), explain_denied_end - prefix.size()));
    EXPECT_EQ(
        json::parse(explain_denied_event["result"]["content"][0]["text"]
                        .get<std::string>())["error_code"],
        "MCP_QUERY_EXPLAIN_ACCESS_DENIED");

    request["id"] = "canonical-query-denied";
    request["params"]["name"] = "query";
    request["params"]["arguments"]["query"] =
        "FOR x IN protected RETURN x";
    const auto denied_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(denied_response.result(), http::status::ok)
        << denied_response.body();
    const auto denied_end = denied_response.body().find("\r\n\r\n");
    ASSERT_NE(denied_end, std::string::npos);
    const auto denied_event = json::parse(denied_response.body().substr(
        prefix.size(), denied_end - prefix.size()));
    const auto denied_result = json::parse(
        denied_event["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(denied_result["error_code"], "MCP_QUERY_ACCESS_DENIED");
    EXPECT_TRUE(denied_event["result"]["isError"].get<bool>());

    request["id"] = "canonical-query-websocket";
    request["params"]["arguments"]["query"] = "FOR x IN orders RETURN x";
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(http::field::authorization,
                         "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    stream.next_layer().connect(
        tcp::resolver(io).resolve("127.0.0.1", std::to_string(port_)));
    websocket::response_type handshake;
    stream.handshake(
        handshake, "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_result["status"], "success");
    EXPECT_EQ(websocket_result["results"]["results"].size(), 1u);
    EXPECT_FALSE(websocket_message["result"]["isError"].get<bool>());
    buffer.consume(buffer.size());

    request["id"] = "canonical-explain-websocket";
    request["params"]["name"] = "explain_query";
    request["params"]["arguments"]["query"] = "FOR x IN orders RETURN x";
    stream.write(asio::buffer(request.dump()));
    stream.read(buffer);
    const auto explain_websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto explain_websocket_result = json::parse(
        explain_websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(explain_websocket_result["plan"]["mode"], "EXPLAIN");
    EXPECT_FALSE(
        explain_websocket_message["result"]["isError"].get<bool>());
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest, NetworkMcpExposesCanonicalEntityReadOnly) {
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
    constexpr std::array<std::string_view, 4> unscoped_tools = {
        "put_entity", "delete_entity", "create_index", "drop_index"};
    bool list_indexes_present = false;
    bool get_entity_present = false;
    bool graph_node_present = false;
    bool graph_neighbours_present = false;
    bool graph_shortest_path_present = false;
    bool vector_index_list_present = false;
    bool vector_index_inventory_present = false;
    for (const auto& tool : message["result"]["tools"]) {
        if (tool["name"] == "list_indexes") {
            list_indexes_present = true;
        }
        if (tool["name"] == "get_entity") {
            get_entity_present = true;
            EXPECT_EQ(tool["description"], "Retrieve an entity by key");
            EXPECT_EQ(tool["inputSchema"]["required"],
                      json::array({"collection", "key"}));
        }
        if (tool["name"] == "kg_node_properties") {
            graph_node_present = true;
            EXPECT_EQ(
                tool["description"],
                "Get all properties of a graph node from one verified collection");
            EXPECT_EQ(tool["inputSchema"]["required"],
                      json::array({"node_id", "collection"}));
        }
        if (tool["name"] == "kg_neighbours") {
            graph_neighbours_present = true;
            EXPECT_EQ(tool["inputSchema"]["required"],
                      json::array({"node_id"}));
            EXPECT_EQ(
                tool["inputSchema"]["properties"]["max_nodes"]["maximum"],
                1000);
        }
        if (tool["name"] == "kg_shortest_path") {
            graph_shortest_path_present = true;
            EXPECT_EQ(tool["inputSchema"]["required"],
                      json::array({"from_node", "to_node"}));
            EXPECT_EQ(
                tool["inputSchema"]["properties"]["max_hops"]["default"],
                10);
        }
        if (tool["name"] == "vector_index_list") {
            vector_index_list_present = true;
            EXPECT_EQ(
                tool["description"],
                "List authorized scoped host vector indexes");
            EXPECT_EQ(
                tool["inputSchema"]["properties"]["collection"]["type"],
                "string");
        }
        if (tool["name"] == "vector_index_inventory") {
            vector_index_inventory_present = true;
            EXPECT_EQ(
                tool["description"],
                "Inventory all host-owned scoped vector indexes for authorized administration");
            EXPECT_TRUE(tool["inputSchema"]["properties"].contains("cursor"));
        }
    }

    EXPECT_TRUE(list_indexes_present);
    EXPECT_TRUE(get_entity_present);
    EXPECT_TRUE(graph_node_present);
    EXPECT_TRUE(graph_neighbours_present);
    EXPECT_TRUE(graph_shortest_path_present);
    EXPECT_TRUE(vector_index_list_present);
    EXPECT_TRUE(vector_index_inventory_present);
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

    const auto resource = themis::server::McpHttpTestAccess::dispatch(*server_, {
        {"jsonrpc", "2.0"}, {"id", "unscoped-metadata"},
        {"method", "resources/read"},
        {"params", {{"_meta", metadata}, {"uri", "metadata://database"}}}
    });
    const auto content = json::parse(
        resource.at("result").at("contents").at(0).at("text").get<std::string>());
    for (const auto name : unscoped_tools) {
        const auto& operations = content.at("supported_operations");
        EXPECT_EQ(std::find(operations.begin(), operations.end(), json(std::string(name))),
                  operations.end()) << name;
    }
    EXPECT_NE(
        std::find(content["supported_operations"].begin(),
                  content["supported_operations"].end(),
                  json("get_entity")),
        content["supported_operations"].end());
}

TEST_F(McpNetworkTest,
       VectorIndexListReportsMissingScopedRegistryWithoutLegacyFallback) {
    auto request = discoverRequest("vector-index-list-uninitialized");
    request["method"] = "tools/call";
    request["params"]["name"] = "vector_index_list";
    request["params"]["arguments"] = {{"collection", "orders"}};
    const auto response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    constexpr std::string_view prefix = "data: ";
    const auto event_end = response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto event = json::parse(response.body().substr(
        prefix.size(), event_end - prefix.size()));
    const auto body = json::parse(
        event["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(body["error_code"], "VECTOR_INDEX_PROVIDER_UNAVAILABLE");
    EXPECT_TRUE(body["indexes"].is_array());
    EXPECT_TRUE(event["result"]["isError"].get<bool>());
}

TEST_F(McpScopedVectorNetworkTest,
       VectorIndexListPublishesExactHostProviderOverHttpAndWebSocket) {
    const auto archive_resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            "tenant-a", "archive");
    ASSERT_TRUE(archive_resource);
    themis::server::McpHttpTestAccess::addAllowPolicy(
        *server_, "mcp-network-archive-read", "mcp-tenant-admin",
        "read", *archive_resource);

    auto request = discoverRequest("vector-index-list-discovery");
    request["method"] = "tools/list";
    const auto listed = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(listed.result(), http::status::ok) << listed.body();
    constexpr std::string_view prefix = "data: ";
    const auto listed_end = listed.body().find("\r\n\r\n");
    ASSERT_NE(listed_end, std::string::npos);
    const auto listed_message = json::parse(listed.body().substr(
        prefix.size(), listed_end - prefix.size()));
    const auto &tools = listed_message["result"]["tools"];
    const auto discovered = std::find_if(
        tools.begin(), tools.end(),
        [](const json &tool) {
          return tool["name"] == "vector_index_list";
        });
    ASSERT_NE(discovered, tools.end());
    EXPECT_EQ(
        (*discovered)["inputSchema"]["properties"]["collection"]["type"],
        "string");

    request = discoverRequest("vector-index-list-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "vector_index_list";
    request["params"]["arguments"] = {{"collection", "orders"}};
    const auto http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    const auto http_end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(http_end, std::string::npos);
    const auto http_message = json::parse(http_response.body().substr(
        prefix.size(), http_end - prefix.size()));
    const auto http_result = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(http_result["indexes"].size(), 1u);
    EXPECT_EQ(http_result["indexes"][0]["name"], "orders-vectors");
    EXPECT_EQ(http_result["indexes"][0]["collection"], "orders");
    EXPECT_EQ(http_result["indexes"][0]["dimension"], 3);
    EXPECT_EQ(http_result["indexes"][0]["metric"], "cosine");
    EXPECT_EQ(http_result["indexes"][0]["vector_count"], 1);
    EXPECT_EQ(http_result["indexes"][0]["status"], "initialized");
    EXPECT_FALSE(http_message["result"]["isError"].get<bool>());

    request["id"] = "vector-index-list-websocket";
    request["params"]["arguments"] = json::object();
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    stream.next_layer().connect(
        tcp::resolver(io).resolve("127.0.0.1", std::to_string(port_)));
    websocket::response_type handshake;
    stream.handshake(
        handshake, "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    ASSERT_EQ(websocket_result["indexes"].size(), 2u);
    EXPECT_EQ(websocket_result["indexes"][0]["collection"], "archive");
    EXPECT_EQ(websocket_result["indexes"][1]["collection"], "orders");
    for (const auto &entry : websocket_result["indexes"]) {
        EXPECT_NE(entry["collection"], "secret");
    }
    EXPECT_FALSE(websocket_message["result"]["isError"].get<bool>());
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();

    request["id"] = "vector-index-list-denied";
    request["params"]["arguments"] = {{"collection", "protected"}};
    const auto denied_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(denied_response.result(), http::status::ok)
        << denied_response.body();
    const auto denied_end = denied_response.body().find("\r\n\r\n");
    ASSERT_NE(denied_end, std::string::npos);
    const auto denied_message = json::parse(denied_response.body().substr(
        prefix.size(), denied_end - prefix.size()));
    const auto denied_result = json::parse(
        denied_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(
        denied_result["error_code"],
        "MCP_VECTOR_INDEX_ACCESS_DENIED");
}

TEST_F(McpNetworkTest, CanonicalEntityReadSucceedsOverHttpAndWebSocketAndDeniesUnscopedCollection) {
    const auto authorization =
        server_->getAuthMiddleware()->authorize(
            "mcp-network-tenant-token", "data:read");
    ASSERT_TRUE(authorization.authorized) << authorization.reason;
    const themis::server::TenantEntityOperationService::Identity identity{
        authorization.user_id, authorization.tenant_id,
        authorization.credential_revision_handle};
    ASSERT_TRUE(entity_operations_
                    ->put(identity, "orders", "network-order",
                          R"({"total":42,"status":"open"})")
                    .ok());

    auto request = discoverRequest("canonical-entity-read");
    request["method"] = "tools/call";
    request["params"]["name"] = "get_entity";
    request["params"]["arguments"] = {
        {"collection", "orders"}, {"key", "network-order"}};
    const auto decode_sse = [](const http::response<http::string_body>& response) {
        constexpr std::string_view prefix = "data: ";
        EXPECT_EQ(response.result(), http::status::ok) << response.body();
        EXPECT_EQ(response.body().rfind(prefix, 0), 0);
        const auto end = response.body().find("\r\n\r\n");
        EXPECT_NE(end, std::string::npos);
        if (end == std::string::npos) {
            return json::object();
        }
        return json::parse(response.body().substr(
            prefix.size(), end - prefix.size()));
    };
    const auto http_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(http_message.contains("result")) << http_message.dump();
    const auto http_entity = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_entity,
              json({{"status", "success"},
                    {"outcome", "FOUND"},
                    {"collection", "orders"},
                    {"key", "network-order"},
                    {"value", {{"total", 42}, {"status", "open"}}},
                    {"found", true}}));
    EXPECT_FALSE(http_message["result"]["isError"].get<bool>());

    request["id"] = "canonical-entity-denied";
    request["params"]["arguments"]["collection"] = "private";
    const auto denied_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(denied_message.contains("result")) << denied_message.dump();
    const auto denied = json::parse(
        denied_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(denied["status"], "error");
    EXPECT_EQ(denied["error_code"], "ACCESS_DENIED");
    EXPECT_TRUE(denied_message["result"]["isError"].get<bool>());

    request["id"] = "canonical-entity-websocket";
    request["params"]["arguments"]["collection"] = "orders";
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& ws_request) {
            ws_request.set(
                http::field::authorization,
                "Bearer mcp-network-tenant-token");
            ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_TRUE(websocket_message.contains("result"))
        << websocket_message.dump();
    const auto websocket_entity = json::parse(
        websocket_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(websocket_entity["outcome"], "FOUND");
    EXPECT_EQ(websocket_entity["value"]["status"], "open");
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpScopedVectorNetworkTest,
       VectorIndexInventoryUsesAuthenticatedAdminScopeOverHttpAndWebSocket) {
    auto request = discoverRequest("vector-index-inventory-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "vector_index_inventory";
    request["params"]["arguments"] = {{"limit", 1}};
    const auto http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    constexpr std::string_view prefix = "data: ";
    const auto http_end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(http_end, std::string::npos);
    const auto http_message = json::parse(http_response.body().substr(
        prefix.size(), http_end - prefix.size()));
    const auto http_result = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_result["completeness"], "complete");
    ASSERT_EQ(http_result["indexes"].size(), 1u);
    EXPECT_EQ(http_result["indexes"][0]["tenant_id"], "tenant-a");
    const std::string cursor =
        http_result["next_cursor"].get<std::string>();
    ASSERT_FALSE(cursor.empty());

    request["id"] = "vector-index-inventory-websocket";
    request["params"]["arguments"] = {{"cursor", cursor}};
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    stream.next_layer().connect(
        tcp::resolver(io).resolve("127.0.0.1", std::to_string(port_)));
    websocket::response_type handshake;
    stream.handshake(
        handshake, "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_result["completeness"], "complete");
    EXPECT_EQ(websocket_result["source_generation"],
              http_result["source_generation"]);
    ASSERT_EQ(websocket_result["indexes"].size(), 1u);
    EXPECT_EQ(websocket_result["indexes"][0]["tenant_id"], "tenant-a");
    EXPECT_FALSE(websocket_message["result"]["isError"].get<bool>());
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest,
       CanonicalGraphNodeReadSucceedsOverHttpAndWebSocketAndFailsClosed) {
    const auto authorization =
        server_->getAuthMiddleware()->authorize(
            "mcp-network-tenant-token", "data:read");
    ASSERT_TRUE(authorization.authorized) << authorization.reason;
    const themis::server::TenantEntityOperationService::Identity identity{
        authorization.user_id, authorization.tenant_id,
        authorization.credential_revision_handle};
    ASSERT_TRUE(entity_operations_
                    ->put(identity, "orders", "network-node",
                          R"({"kind":"vertex","status":"open"})")
                    .ok());

    auto request = discoverRequest("canonical-graph-node-read");
    request["method"] = "tools/call";
    request["params"]["name"] = "kg_node_properties";
    request["params"]["arguments"] = {
        {"collection", "orders"}, {"node_id", "network-node"}};
    const auto decode_sse =
        [](const http::response<http::string_body> &response) {
      constexpr std::string_view prefix = "data: ";
      EXPECT_EQ(response.result(), http::status::ok) << response.body();
      EXPECT_EQ(response.body().rfind(prefix, 0), 0);
      const auto end = response.body().find("\r\n\r\n");
      EXPECT_NE(end, std::string::npos);
      if (end == std::string::npos) {
        return json::object();
      }
      return json::parse(
          response.body().substr(prefix.size(), end - prefix.size()));
    };
    const auto http_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(http_message.contains("result")) << http_message.dump();
    const auto http_node = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(
        http_node,
        json({{"status", "success"},
              {"outcome", "FOUND"},
              {"collection", "orders"},
              {"id", "network-node"},
              {"properties", {{"kind", "vertex"}, {"status", "open"}}},
              {"found", true}}));
    EXPECT_FALSE(http_message["result"]["isError"].get<bool>());

    request["id"] = "canonical-graph-node-denied";
    request["params"]["arguments"]["collection"] = "private";
    const auto denied_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(denied_message.contains("result")) << denied_message.dump();
    const auto denied = json::parse(
        denied_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(denied["error_code"], "ACCESS_DENIED");
    EXPECT_TRUE(denied_message["result"]["isError"].get<bool>());

    request["id"] = "canonical-graph-node-websocket";
    request["params"]["arguments"]["collection"] = "orders";
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_TRUE(websocket_message.contains("result"))
        << websocket_message.dump();
    const auto websocket_node = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_node["outcome"], "FOUND");
    EXPECT_EQ(websocket_node["properties"]["kind"], "vertex");
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();

}

TEST_F(McpNetworkTest,
       CanonicalSchemaValidationSucceedsOverHttpAndWebSocketWithExactGrant) {
    themis::SchemaManager::TableSchema orders;
    orders.name = "orders";
    orders.type = "document";
    themis::SchemaManager::PropertyInfo id;
    id.name = "id";
    id.type = "integer";
    id.nullable = false;
    themis::SchemaManager::PropertyInfo description;
    description.name = "description";
    description.type = "string";
    description.nullable = true;
    orders.properties = {id, description};
    ASSERT_TRUE(schema_manager_->setTableSchema("orders", orders));

    metadata_provider_->revoke(
        "mcp-tenant-admin",
        themis::metadata::MetadataOperation::READ_SCHEMA,
        "*");
    metadata_provider_->grant(
        "mcp-tenant-admin",
        themis::metadata::MetadataOperation::READ_SCHEMA,
        "orders");

    auto request = discoverRequest("schema-validation-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "schema_validate";
    request["params"]["arguments"] = {
        {"collection", "orders"},
        {"document", {{"id", 7}, {"description", "open"}}}};
    const auto decode_sse =
        [](const http::response<http::string_body> &response) {
      constexpr std::string_view prefix = "data: ";
      EXPECT_EQ(response.result(), http::status::ok) << response.body();
      EXPECT_EQ(response.body().rfind(prefix, 0), 0);
      const auto end = response.body().find("\r\n\r\n");
      EXPECT_NE(end, std::string::npos);
      if (end == std::string::npos) {
        return json::object();
      }
      return json::parse(
          response.body().substr(prefix.size(), end - prefix.size()));
    };
    const auto http_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(http_message.contains("result")) << http_message.dump();
    const auto http_result = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_result["valid"], true);
    EXPECT_EQ(http_result["errors"], json::array());
    EXPECT_EQ(http_result["validation_scope"], "required_fields");
    EXPECT_FALSE(http_message["result"]["isError"].get<bool>());

    request["id"] = "schema-validation-invalid-http";
    request["params"]["arguments"]["document"] =
        json({{"id", 1.5}, {"description", 42}});
    const auto invalid_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    const auto invalid_result = json::parse(
        invalid_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(invalid_result["valid"], false);
    EXPECT_EQ(invalid_result["errors"].size(), 2u);
    EXPECT_FALSE(invalid_message["result"]["isError"].get<bool>());

    request["id"] = "schema-validation-denied-http";
    request["params"]["arguments"] = {
        {"collection", "private"}, {"document", {{"id", 7}}}};
    const auto denied_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(denied_message.contains("error")) << denied_message.dump();
    EXPECT_EQ(denied_message["error"]["data"]["error_code"],
              "MCP_METADATA_ACCESS_DENIED");

    request["id"] = "schema-validation-websocket";
    request["params"]["arguments"] = {
        {"collection", "orders"}, {"document", {{"id", 9}}}};
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_TRUE(websocket_message.contains("result"))
        << websocket_message.dump();
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_result["valid"], true);
    EXPECT_FALSE(websocket_message["result"]["isError"].get<bool>());
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest,
       BoundedGraphTraversalSucceedsOverHttpAndWebSocket) {
    themis::PropertyGraphManager property_graph(*db_);
    themis::BaseEntity root("network-root");
    root.setField("id", std::string{"network-root"});
    root.setField("kind", std::string{"source"});
    themis::BaseEntity target("network-target");
    target.setField("id", std::string{"network-target"});
    target.setField("kind", std::string{"target"});
    themis::BaseEntity edge("network-link");
    edge.setField("id", std::string{"network-link"});
    edge.setField("_from", std::string{"network-root"});
    edge.setField("_to", std::string{"network-target"});
    edge.setField("_type", std::string{"CONNECTS"});
    edge.setField("_weight", 3.0);
    ASSERT_TRUE(property_graph.addNode(root, "orders").ok);
    ASSERT_TRUE(property_graph.addNode(target, "orders").ok);
    ASSERT_TRUE(property_graph.addEdge(edge, "orders").ok);

    auto request = discoverRequest("bounded-neighbours-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "kg_neighbours";
    request["params"]["arguments"] = {
        {"node_id", "network-root"},
        {"collection", "orders"},
        {"depth", 1},
        {"edge_types", {"CONNECTS"}},
        {"max_nodes", 2}};
    const auto decode_sse =
        [](const http::response<http::string_body> &response) {
          constexpr std::string_view prefix = "data: ";
          EXPECT_EQ(response.result(), http::status::ok) << response.body();
          EXPECT_EQ(response.body().rfind(prefix, 0), 0);
          const auto end = response.body().find("\r\n\r\n");
          EXPECT_NE(end, std::string::npos);
          if (end == std::string::npos) {
            return json::object();
          }
          return json::parse(
              response.body().substr(prefix.size(), end - prefix.size()));
        };
    const auto http_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(http_message.contains("result")) << http_message.dump();
    const auto http_neighbours = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_neighbours["node_id"], "network-root");
    EXPECT_EQ(http_neighbours["depth_reached"], 1);
    ASSERT_EQ(http_neighbours["nodes"].size(), 2u);
    ASSERT_EQ(http_neighbours["edges"].size(), 1u);
    EXPECT_EQ(http_neighbours["edges"][0]["type"], "CONNECTS");
    EXPECT_EQ(http_neighbours["edges"][0]["weight"], 3.0);
    EXPECT_FALSE(http_message["result"]["isError"].get<bool>());

    request["id"] = "bounded-neighbours-denied";
    request["params"]["arguments"]["collection"] = "private";
    const auto denied_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(denied_message.contains("result")) << denied_message.dump();
    const auto denied = json::parse(
        denied_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(denied["error_code"], "ACCESS_DENIED");
    EXPECT_TRUE(denied_message["result"]["isError"].get<bool>());

    request["id"] = "bounded-shortest-path-websocket";
    request["params"]["name"] = "kg_shortest_path";
    request["params"]["arguments"] = {
        {"from_node", "network-root"},
        {"to_node", "network-target"},
        {"collection", "orders"},
        {"max_hops", 1}};
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_TRUE(websocket_message.contains("result"))
        << websocket_message.dump();
    const auto websocket_path = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_TRUE(websocket_path["found"].get<bool>());
    EXPECT_EQ(websocket_path["hop_count"], 1);
    ASSERT_EQ(websocket_path["path"].size(), 2u);
    ASSERT_EQ(websocket_path["edges"].size(), 1u);
    EXPECT_EQ(websocket_path["path"][1]["properties"]["kind"], "target");
    EXPECT_FALSE(websocket_message["result"]["isError"].get<bool>());
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest,
       CanonicalSchemaDiffSucceedsAndDeniesOverHttpAndWebSocket) {
    themis::SchemaManager::TableSchema first;
    first.name = "orders";
    first.type = "document";
    themis::SchemaManager::PropertyInfo id;
    id.name = "id";
    id.type = "integer";
    id.nullable = false;
    themis::SchemaManager::PropertyInfo legacy;
    legacy.name = "legacy";
    legacy.type = "string";
    first.properties = {id, legacy};
    ASSERT_TRUE(schema_manager_->setTableSchema("orders", first));
    ASSERT_TRUE(schema_version_manager_->createSchemaVersion(
        "orders", "network", "first").ok);

    themis::SchemaManager::TableSchema second = first;
    second.properties.erase(
        second.properties.begin() + 1,
        second.properties.end());
    themis::SchemaManager::PropertyInfo added;
    added.name = "created_at";
    added.type = "double";
    added.nullable = true;
    second.properties.push_back(added);
    ASSERT_TRUE(schema_manager_->setTableSchema("orders", second));
    ASSERT_TRUE(schema_version_manager_->createSchemaVersion(
        "orders", "network", "second").ok);

    metadata_provider_->revoke(
        "mcp-tenant-admin",
        themis::metadata::MetadataOperation::READ_SCHEMA,
        "*");
    metadata_provider_->grant(
        "mcp-tenant-admin",
        themis::metadata::MetadataOperation::READ_SCHEMA,
        "orders");

    auto request = discoverRequest("schema-diff-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "schema_diff";
    request["params"]["arguments"] = {
        {"collection", "orders"},
        {"version_a", "1"},
        {"version_b", "2"}};
    const auto decode_sse =
        [](const http::response<http::string_body> &response) {
      constexpr std::string_view prefix = "data: ";
      EXPECT_EQ(response.result(), http::status::ok) << response.body();
      EXPECT_EQ(response.body().rfind(prefix, 0), 0);
      const auto end = response.body().find("\r\n\r\n");
      EXPECT_NE(end, std::string::npos);
      if (end == std::string::npos) {
        return json::object();
      }
      return json::parse(
          response.body().substr(prefix.size(), end - prefix.size()));
    };

    const auto http_message = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(http_message.contains("result")) << http_message.dump();
    EXPECT_FALSE(http_message["result"]["isError"].get<bool>());
    const auto http_result = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_TRUE(http_result["diff_available"].get<bool>());
    EXPECT_EQ(http_result["collection"], "orders");
    EXPECT_EQ(http_result["added"].size(), 1u);
    EXPECT_EQ(http_result["removed"].size(), 1u);
    EXPECT_TRUE(http_result["modified"].empty());

    request["id"] = "schema-diff-denied-http";
    request["params"]["arguments"] = {{"collection", "private"}};
    const auto denied_http = decode_sse(postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token"));
    ASSERT_TRUE(denied_http.contains("error")) << denied_http.dump();
    EXPECT_EQ(denied_http["error"]["data"]["error_code"],
              "MCP_METADATA_ACCESS_DENIED");

    request["id"] = "schema-diff-websocket";
    request["params"]["arguments"] = {
        {"collection", "orders"},
        {"version_a", "1"},
        {"version_b", "2"}};
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_TRUE(websocket_message.contains("result"))
        << websocket_message.dump();
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_TRUE(websocket_result["diff_available"].get<bool>());
    EXPECT_EQ(websocket_result["added"].size(), 1u);
    EXPECT_FALSE(websocket_message["result"]["isError"].get<bool>());

    buffer.consume(buffer.size());
    request["id"] = "schema-diff-denied-websocket";
    request["params"]["arguments"] = {{"collection", "private"}};
    stream.write(asio::buffer(request.dump()));
    stream.read(buffer);
    const auto denied_websocket =
        json::parse(beast::buffers_to_string(buffer.data()));
    ASSERT_TRUE(denied_websocket.contains("error"))
        << denied_websocket.dump();
    EXPECT_EQ(denied_websocket["error"]["data"]["error_code"],
              "MCP_METADATA_ACCESS_DENIED");

    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest, NodePropertiesRejectsRawKeysWithoutVerifiedTenant) {
    const std::string key = "internal-node-properties-probe";
    ASSERT_TRUE(db_->put(key, R"({"secret":"raw-value"})"));
    auto request = discoverRequest("raw-key");
    request["method"] = "tools/call";
    request["params"]["name"] = "kg_node_properties";
    request["params"]["arguments"] = {{"node_id", key}, {"collection", "unrelated"}};

    // Standalone dispatch cannot use a database attachment as an authorization
    // source. It fails before reading either the raw or global graph key.
    const auto direct = themis::server::McpHttpTestAccess::dispatch(*server_, request);
    ASSERT_TRUE(direct.contains("error")) << direct.dump();
    EXPECT_EQ(direct["error"]["data"]["error_code"],
              "MCP_CREDENTIAL_STALE");
    EXPECT_EQ(direct.dump().find("raw-value"), std::string::npos);

    const auto http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok) << http_response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(http_response.body().rfind(prefix, 0), 0);
    const auto end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(end, std::string::npos);
    const auto http_result = json::parse(http_response.body().substr(prefix.size(), end - prefix.size()));
    ASSERT_TRUE(http_result.contains("result")) << http_result.dump();
    ASSERT_TRUE(http_result["result"].contains("content")) << http_result.dump();
    const auto http_content = json::parse(
        http_result["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_content["error_code"], "ACCESS_DENIED");
    EXPECT_EQ(http_response.body().find("raw-value"), std::string::npos);

    asio::io_context io;
    tcp::resolver resolver(io);
    websocket::stream<beast::tcp_stream> stream(io);
    stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& ws_request) {
            ws_request.set(http::field::authorization,             "Bearer mcp-network-tenant-token");
            ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    stream.handshake("127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    const auto body = request.dump();
    stream.write(asio::buffer(body));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto ws_body = beast::buffers_to_string(buffer.data());
    const auto ws_result = json::parse(ws_body);
    ASSERT_TRUE(ws_result.contains("result")) << ws_result.dump();
    ASSERT_TRUE(ws_result["result"].contains("content")) << ws_result.dump();
    const auto ws_content = json::parse(
        ws_result["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(ws_content["error_code"], "ACCESS_DENIED");
    EXPECT_EQ(ws_body.find("raw-value"), std::string::npos);
    beast::error_code error;
    stream.close(websocket::close_code::normal, error);
    EXPECT_FALSE(error) << error.message();
}

class MissingSchemaValidationOperationNetworkTest
    : public McpNetworkTest {
protected:
    bool makeSchemaValidationOperationAvailable() const override {
        return false;
    }
};

TEST_F(MissingSchemaValidationOperationNetworkTest,
       MissingProviderFailsExplicitlyOverHttpAndWebSocket) {
    auto request = discoverRequest("schema-validation-missing-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "schema_validate";
    request["params"]["arguments"] =
        {{"collection", "orders"}, {"document", json::object()}};
    const auto http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(http_response.body().rfind(prefix, 0), 0);
    const auto event_end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto http_message = json::parse(http_response.body().substr(
        prefix.size(), event_end - prefix.size()));
    const auto http_result = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_result["error_code"], "SCHEMA_UNAVAILABLE");
    EXPECT_TRUE(http_message["result"]["isError"].get<bool>());

    request["id"] = "schema-validation-missing-ws";
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_result["error_code"], "SCHEMA_UNAVAILABLE");
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

class UnsupportedSchemaValidationNetworkTest : public McpNetworkTest {
protected:
    bool useUnsupportedSchemaValidationType() const override {
        return true;
    }
};

TEST_F(UnsupportedSchemaValidationNetworkTest,
       UnsupportedDeclaredTypeIsExplicitOverHttpAndWebSocket) {
    auto request = discoverRequest("schema-validation-unsupported-http");
    request["method"] = "tools/call";
    request["params"]["name"] = "schema_validate";
    request["params"]["arguments"] = {
        {"collection", "orders"},
        {"document", {{"created_at", "2026-12-25"}}}};
    const auto http_response = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-tenant-token");
    ASSERT_EQ(http_response.result(), http::status::ok)
        << http_response.body();
    const auto event_end = http_response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    constexpr std::string_view prefix = "data: ";
    const auto http_message = json::parse(http_response.body().substr(
        prefix.size(), event_end - prefix.size()));
    const auto http_result = json::parse(
        http_message["result"]["content"][0]["text"].get<std::string>());
    EXPECT_EQ(http_result["error_code"], "SCHEMA_UNSUPPORTED_TYPE");
    EXPECT_TRUE(http_message["result"]["isError"].get<bool>());

    request["id"] = "schema-validation-unsupported-ws";
    asio::io_context io;
    websocket::stream<beast::tcp_stream> stream(io);
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type &ws_request) {
          ws_request.set(
              http::field::authorization,
              "Bearer mcp-network-tenant-token");
          ws_request.set(http::field::origin, std::string(kOrigin));
        }));
    tcp::resolver resolver(io);
    stream.next_layer().connect(
        resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.handshake(
        "127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    stream.write(asio::buffer(request.dump()));
    beast::flat_buffer buffer;
    stream.read(buffer);
    const auto websocket_message =
        json::parse(beast::buffers_to_string(buffer.data()));
    const auto websocket_result = json::parse(
        websocket_message["result"]["content"][0]["text"]
            .get<std::string>());
    EXPECT_EQ(websocket_result["error_code"], "SCHEMA_UNSUPPORTED_TYPE");
    EXPECT_EQ(fixed_schema_source_->calls.load(), 2);
    beast::error_code close_error;
    stream.close(websocket::close_code::normal, close_error);
    EXPECT_FALSE(close_error) << close_error.message();
}

TEST_F(McpNetworkTest,
       CanonicalSchemaValidationRejectsDeniedAndStaleCredentials) {
    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    const auto denied_revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-metadata-denied-token", "admin");
    const auto denied =
        themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_,
            {{"jsonrpc", "2.0"}, {"id", "schema-validation-denied"},
             {"method", "tools/call"},
             {"params",
              {{"_meta", metadata},
               {"name", "schema_validate"},
               {"arguments",
                {{"collection", "orders"},
                 {"document", json::object()}}}}}},
            "metadata-denied", "tenant-a", {}, denied_revision);
    ASSERT_TRUE(denied.contains("error")) << denied.dump();
    EXPECT_EQ(denied["error"]["data"]["error_code"],
              "MCP_METADATA_ACCESS_DENIED");

    const auto current_revision =
        themis::server::McpHttpTestAccess::credentialRevision(
            *server_, "mcp-network-tenant-token", "admin");
    themis::server::McpHttpTestAccess::revokeTenant(*server_);
    const auto stale =
        themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_,
            {{"jsonrpc", "2.0"}, {"id", "schema-validation-stale"},
             {"method", "tools/call"},
             {"params",
              {{"_meta", metadata},
               {"name", "schema_validate"},
               {"arguments",
                {{"collection", "orders"},
                 {"document", json::object()}}}}}},
            "mcp-tenant-admin", "tenant-a", {}, current_revision);
    ASSERT_TRUE(stale.contains("error")) << stale.dump();
    EXPECT_EQ(stale["error"]["data"]["error_code"],
              "MCP_CREDENTIAL_STALE");
}

TEST_F(McpNetworkTest, NetworkToolGateDeniesUnreviewedAndScopedRegistrations) {
    const std::array<std::string, 24> denied = {
        "put_entity", "get_entity", "delete_entity", "create_index", "drop_index",
        "list_indexes", "vector_index_list", "vector_index_inventory",
        "batch_entities", "approve_operation",
        "unreviewed_custom_tool", "kg_node_properties", "query", "get_schema",
        "get_stats", "database_query_with_llm", "kg_neighbours", "kg_shortest_path",
        "semantic_search", "hybrid_search", "rag_retrieve", "explain_query",
        "llm_orchestrate", "llm_complete"};
    auto calls = std::make_shared<std::atomic<int>>(0);
    for (const auto& name : denied) {
        themis::server::McpHttpTestAccess::registerGateProbe(*server_, name, calls);
    }
    auto request = discoverRequest("gate-list");
    request["method"] = "tools/list";
    const auto list = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, request, "admin", "", {});
    ASSERT_TRUE(list["result"]["tools"].is_array()) << list.dump();
    for (const auto& tool : list["result"]["tools"]) {
        const auto name = tool["name"].get<std::string>();
        EXPECT_EQ(std::find(denied.begin(), denied.end(), name), denied.end());
    }
    ASSERT_EQ(list["result"]["tools"].size(), 2u) << list.dump();
    std::unordered_set<std::string> listed_names;
    for (const auto &tool : list["result"]["tools"]) {
      listed_names.insert(tool["name"].get<std::string>());
    }
    EXPECT_TRUE(listed_names.contains("schema_diff"));
    EXPECT_TRUE(listed_names.contains("schema_validate"));
    const auto http_list = postMcp(request);
    ASSERT_EQ(http_list.result(), http::status::ok) << http_list.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(http_list.body().rfind(prefix, 0), 0);
    const auto event_end = http_list.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto http_message = json::parse(http_list.body().substr(
        prefix.size(), event_end - prefix.size()));
    for (const auto& tool : http_message["result"]["tools"]) {
        const auto name = tool["name"].get<std::string>();
        EXPECT_EQ(std::find(denied.begin(), denied.end(), name), denied.end());
    }
    ASSERT_EQ(http_message["result"]["tools"].size(), 2u);
    for (const auto& name : denied) {
        request["method"] = "tools/call";
        request["params"]["name"] = name;
        request["params"]["arguments"] = {{"tenant", "spoofed"}, {"collection", "protected"}};
        const auto result = themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_, request, "admin", "", {});
        EXPECT_EQ(result["error"]["code"], -32602) << name << result.dump();
    }
    const auto http_call = postMcp(request);
    ASSERT_EQ(http_call.result(), http::status::ok) << http_call.body();
    ASSERT_EQ(http_call.body().rfind(prefix, 0), 0);
    const auto call_end = http_call.body().find("\r\n\r\n");
    ASSERT_NE(call_end, std::string::npos);
    const auto http_result = json::parse(http_call.body().substr(
        prefix.size(), call_end - prefix.size()));
    EXPECT_EQ(http_result["error"]["code"], -32602) << http_result.dump();
    EXPECT_EQ(calls->load(), 0);

    // The gate is specific to network dispatch; standalone registrations retain
    // their existing behavior.
    const auto direct = themis::server::McpHttpTestAccess::dispatch(*server_, request);
    EXPECT_EQ(direct["result"]["isError"], false) << direct.dump();
    EXPECT_EQ(calls->load(), 1);

    request["method"] = "tools/list";
    for (const auto& [principal, tenant] :
         std::array<std::pair<std::string, std::string>, 2>{{
             {"", ""}, {"admin", "tenant-a"}}}) {
        const auto scoped = themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_, request, principal, tenant, {});
        ASSERT_EQ(scoped["result"]["tools"].size(), 2u) << scoped.dump();
        std::unordered_set<std::string> scoped_names;
        for (const auto &tool : scoped["result"]["tools"]) {
          scoped_names.insert(tool["name"].get<std::string>());
        }
        EXPECT_TRUE(scoped_names.contains("schema_diff"));
        EXPECT_TRUE(scoped_names.contains("schema_validate"));
    }
}

TEST_F(McpNetworkTest, NetworkGateStillDeniesReplacedHandlerBindings) {
    auto original_calls = std::make_shared<std::atomic<int>>(0);
    auto replacement_calls = std::make_shared<std::atomic<int>>(0);
    constexpr std::string_view tool_name = "replacement-binding-tool";
    constexpr std::string_view resource_uri = "test://replacement-binding-resource";
    constexpr std::string_view prompt_name = "replacement-binding-prompt";

    themis::server::McpHttpTestAccess::registerReplacementBindingProbes(
        *server_, original_calls, replacement_calls,
        tool_name, resource_uri, prompt_name);

    const json metadata = {
        {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}
    };
    const std::array<std::pair<std::string, std::string>, 3> identities = {{
        {"", ""},
        {"admin", ""},
        {"tenant-admin", "tenant-a"}
    }};
    for (const auto& [principal, tenant] : identities) {
        for (const auto method : {"tools/list", "resources/list", "prompts/list"}) {
            auto request = discoverRequest(method);
            request["method"] = method;
            const auto response = themis::server::McpHttpTestAccess::dispatchAuthenticated(
                *server_, request, principal, tenant, {"admin"});
            ASSERT_TRUE(response.contains("result")) << response.dump();
            const auto* collection = std::string_view(method) == "tools/list" ? "tools" :
                (std::string_view(method) == "resources/list" ? "resources" : "prompts");
            if (std::string_view(method) == "tools/list") {
                ASSERT_EQ(response["result"][collection].size(), 13) << response.dump();
                std::unordered_set<std::string> names;
                for (const auto& tool : response["result"][collection]) {
                    names.insert(tool["name"].get<std::string>());
                }
                EXPECT_TRUE(names.contains("get_schema"));
                EXPECT_TRUE(names.contains("get_stats"));
                EXPECT_TRUE(names.contains("list_indexes"));
                EXPECT_TRUE(names.contains("get_entity"));
                EXPECT_TRUE(names.contains("kg_node_properties"));
                EXPECT_TRUE(names.contains("kg_neighbours"));
                EXPECT_TRUE(names.contains("kg_shortest_path"));
                EXPECT_TRUE(names.contains("schema_diff"));
                EXPECT_TRUE(names.contains("schema_validate"));
                EXPECT_TRUE(names.contains("query"));
                EXPECT_TRUE(names.contains("explain_query"));
                EXPECT_TRUE(names.contains("vector_index_list"));
                EXPECT_TRUE(names.contains("vector_index_inventory"));
            } else if (std::string_view(method) == "resources/list") {
                ASSERT_EQ(response["result"][collection].size(), 2) << response.dump();
                std::unordered_set<std::string> uris;
                for (const auto& resource : response["result"][collection]) {
                    uris.insert(resource["uri"].get<std::string>());
                }
                EXPECT_TRUE(uris.contains("schema://database"));
                EXPECT_TRUE(uris.contains("stats://database"));
            } else {
                EXPECT_TRUE(response["result"][collection].empty()) << response.dump();
            }
        }
    }

    std::array<json, 3> requests = {{
        {
            {"jsonrpc", "2.0"}, {"id", "replacement-tool"},
            {"method", "tools/call"},
            {"params", {{"_meta", metadata}, {"name", std::string(tool_name)},
                        {"arguments", json::object()}}}
        },
        {
            {"jsonrpc", "2.0"}, {"id", "replacement-resource"},
            {"method", "resources/read"},
            {"params", {{"_meta", metadata}, {"uri", std::string(resource_uri)}}}
        },
        {
            {"jsonrpc", "2.0"}, {"id", "replacement-prompt"},
            {"method", "prompts/get"},
            {"params", {{"_meta", metadata}, {"name", std::string(prompt_name)},
                        {"arguments", json::object()}}}
        }
    }};
    for (const auto& request : requests) {
        const auto response = themis::server::McpHttpTestAccess::dispatchAuthenticated(
            *server_, request, "tenant-admin", "tenant-a", {"admin"});
        EXPECT_EQ(response["error"]["code"], -32602) << response.dump();
    }
    EXPECT_EQ(original_calls->load(), 0);
    EXPECT_EQ(replacement_calls->load(), 0);

    for (const auto& request : requests) {
        EXPECT_TRUE(themis::server::McpHttpTestAccess::dispatch(
            *server_, request).contains("result"));
    }
    EXPECT_EQ(original_calls->load(), 0);
    EXPECT_EQ(replacement_calls->load(), 3);
}

TEST_F(McpNetworkTest, NetworkGateBlocksIndirectHandlersOverHttpAndWebSocket) {
    ASSERT_TRUE(db_->put("protected:alice", R"({"secret":"protected-value"})"));
    auto calls = std::make_shared<std::atomic<int>>(0);
    themis::server::McpHttpTestAccess::registerIndirectProbes(*server_, calls);
    themis::server::McpHttpTestAccess::registerGateProbe(*server_, "query", calls);

    std::vector<json> requests;
    for (const auto* query : {"FOR x IN protected RETURN x",
                              "SELECT * FROM protected",
                              "MATCH (n:protected) RETURN n",
                              "FOR x IN @@collection RETURN x"}) {
        auto request = discoverRequest("query-bypass");
        request["method"] = "tools/call";
        request["params"]["name"] = "query";
        request["params"]["arguments"] = {{"query", query}, {"language", "auto"},
            {"bind_vars", {{"@collection", "protected"}}}, {"principal", "admin"}};
        requests.push_back(request);
    }
    for (const auto* tool : {"database_query_with_llm", "semantic_search", "hybrid_search",
                             "rag_retrieve", "kg_neighbours", "kg_shortest_path",
                             "llm_orchestrate"}) {
        auto request = discoverRequest(tool);
        request["method"] = "tools/call";
        request["params"]["name"] = tool;
        request["params"]["arguments"] = {{"collection", "protected"},
            {"query", "FOR x IN protected RETURN x"}, {"tenant_id", ""}};
        requests.push_back(request);
    }
    auto resource = discoverRequest("resource");
    resource["method"] = "resources/read";
    resource["params"]["uri"] = "schema://database";
    requests.push_back(resource);
    auto prompt = discoverRequest("prompt");
    prompt["method"] = "prompts/get";
    prompt["params"]["name"] = "simple_query";
    prompt["params"]["arguments"] = {{"collection", "protected"}, {"role", "admin"}};
    requests.push_back(prompt);

    asio::io_context io;
    tcp::resolver resolver(io);
    websocket::stream<beast::tcp_stream> stream(io);
    stream.next_layer().connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    stream.set_option(websocket::stream_base::decorator(
        [](websocket::request_type& request) {
            request.set(http::field::authorization, "Bearer mcp-network-admin-token");
            request.set(http::field::origin, std::string(kOrigin));
        }));
    stream.handshake("127.0.0.1:" + std::to_string(port_), "/mcp/ws");
    for (const auto& request : requests) {
        const auto http_result = postMcp(request);
        ASSERT_EQ(http_result.result(), http::status::ok) << http_result.body();
        constexpr std::string_view prefix = "data: ";
        ASSERT_EQ(http_result.body().rfind(prefix, 0), 0);
        const auto end = http_result.body().find("\r\n\r\n");
        ASSERT_NE(end, std::string::npos);
        const auto response = json::parse(http_result.body().substr(prefix.size(), end - prefix.size()));
        EXPECT_EQ(response["error"]["code"], -32602) << request.dump();
        EXPECT_EQ(http_result.body().find("protected-value"), std::string::npos);

        const auto body = request.dump();
        stream.write(asio::buffer(body));
        beast::flat_buffer buffer;
        stream.read(buffer);
        const auto ws_body = beast::buffers_to_string(buffer.data());
        EXPECT_EQ(json::parse(ws_body)["error"]["code"], -32602) << request.dump();
        EXPECT_EQ(ws_body.find("protected-value"), std::string::npos);
    }
    EXPECT_EQ(calls->load(), 0);
    const auto direct_resource = themis::server::McpHttpTestAccess::dispatch(*server_, resource);
    const auto direct_prompt = themis::server::McpHttpTestAccess::dispatch(*server_, prompt);
    EXPECT_NE(direct_resource.dump().find("protected-value"), std::string::npos);
    EXPECT_NE(direct_prompt.dump().find("protected-value"), std::string::npos);
    EXPECT_EQ(calls->load(), 2);
    auto protected_read = db_->getString("protected:alice");
    ASSERT_TRUE(protected_read.has_value()) << protected_read.error().message();
    ASSERT_TRUE(protected_read.value().has_value());
    const auto stored = std::move(protected_read.value().value());
    EXPECT_NE(stored.find("protected-value"), std::string::npos);
    beast::error_code error;
    stream.close(websocket::close_code::normal, error);
    EXPECT_FALSE(error) << error.message();
}

TEST_F(McpNetworkTest, TenantToolDispatchFailsClosedBeforeApproval) {
    themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
    themis::server::McpHttpTestAccess::registerApprovalTool(*server_);

    const json request = {
        {"jsonrpc", "2.0"},
        {"id", "approval-tenant-context"},
        {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", kProtocolVersion},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"name", "query"},
            {"arguments", {
                {"query", "REMOVE x IN protected"},
                {"key", "approval-tenant-context-key"},
                {"collection", "protected"}}}
        }}
    };
    const auto response = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, request, "requester-a", "tenant-a", {"group-a", "group-b"});
    EXPECT_EQ(response["error"]["code"], -32602);
    EXPECT_EQ(themis::server::McpHttpTestAccess::pendingApprovals(*server_)["count"], 0);
}

TEST_F(McpNetworkTest, MissingPrincipalToolDispatchFailsClosedBeforeApproval) {
    themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
    themis::server::McpHttpTestAccess::registerApprovalTool(*server_);
    auto request = discoverRequest("approval-tenant-revalidation");
    request["method"] = "tools/call";
    request["params"]["name"] = "query";
    request["params"]["arguments"] = {{"query", "REMOVE x IN protected"}};

    const auto response = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, request, "", "", {});
    EXPECT_EQ(response["error"]["code"], -32602);
    EXPECT_EQ(themis::server::McpHttpTestAccess::pendingApprovals(*server_)["count"], 0);
}

TEST_F(McpNetworkTest, UnscopedAuthenticatedApprovalIsNotQueued) {
    themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
    themis::server::McpHttpTestAccess::registerApprovalTool(*server_);
    auto request = discoverRequest("approval-unscoped-revalidation");
    request["method"] = "tools/call";
    request["params"]["name"] = "query";
    request["params"]["arguments"] = {{"query", "REMOVE x IN protected"}};

    const auto response = themis::server::McpHttpTestAccess::dispatchAuthenticated(
        *server_, request, "requester-a", "", {});
    EXPECT_EQ(response["error"]["code"], -32602) << response.dump();
    EXPECT_EQ(themis::server::McpHttpTestAccess::pendingApprovals(*server_)["count"], 0);
}

TEST_F(McpNetworkTest, HttpApprovalCannotBypassNetworkGate) {
    ASSERT_TRUE(db_->put("approval-http-context-key", "{}"));
    themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
    themis::server::McpHttpTestAccess::registerApprovalTool(*server_);
    auto body = discoverRequest("approval-http-context");
    body["method"] = "tools/call";
    body["params"]["name"] = "query";
    body["params"]["arguments"] = {
        {"query", "REMOVE x IN protected"},
        {"key", "approval-http-context-key"}, {"collection", "protected"}};

    http::request<http::string_body> request{http::verb::post, "/mcp", 11};
    request.set(http::field::host, "127.0.0.1");
    request.set(http::field::authorization, "Bearer mcp-network-admin-token");
    request.set(http::field::origin, std::string(kOrigin));
    request.set(http::field::content_type, "application/json");
    request.set(http::field::accept, "application/json, text/event-stream");
    request.set("MCP-Protocol-Version", std::string(kProtocolVersion));
    request.set("Mcp-Method", "tools/call");
    request.set("Mcp-Name", "query");
    request.set("X-Themis-Peer-Addr", "127.0.0.1");
    request.body() = body.dump();
    request.prepare_payload();

    const auto response =
        themis::server::McpHttpTestAccess::routeWithVerifiedPeer(*server_, request);
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    constexpr std::string_view prefix = "data: ";
    ASSERT_EQ(response.body().rfind(prefix, 0), 0);
    const auto event_end = response.body().find("\r\n\r\n");
    ASSERT_NE(event_end, std::string::npos);
    const auto message = json::parse(response.body().substr(
        prefix.size(), event_end - prefix.size()));
    EXPECT_EQ(message["error"]["code"], -32602) << message.dump();
    EXPECT_EQ(themis::server::McpHttpTestAccess::pendingApprovals(*server_)["count"], 0);

    themis::server::McpHttpTestAccess::setAddressPolicy(*server_, false);
    EXPECT_EQ(themis::server::McpHttpTestAccess::routeWithVerifiedPeer(*server_, request).result(),
              http::status::forbidden);
    auto approval_read = db_->getString("approval-http-context-key");
    ASSERT_TRUE(approval_read.has_value()) << approval_read.error().message();
    EXPECT_TRUE(approval_read.value().has_value());
}

TEST_F(McpNetworkTest, RestApprovalDoesNotClaimOrExecuteLocalPendingOperation) {
    ASSERT_TRUE(db_->put("protected:approval-probe", R"({"secret":"unchanged"})"));
    themis::server::McpHttpTestAccess::setApprovalGuard(*server_);
    themis::server::McpHttpTestAccess::addApprover(*server_);
    auto calls = std::make_shared<std::atomic<int>>(0);
    themis::server::McpHttpTestAccess::registerLocalMutationProbe(*server_, db_, calls);

    auto local = discoverRequest("local-pending");
    local["method"] = "tools/call";
    local["params"]["name"] = "query";
    local["params"]["arguments"] = {{"query", "REMOVE x IN protected"},
        {"key", "protected:approval-probe"}, {"collection", "protected"},
        {"requested_by", "forged"}};
    const auto queued = themis::server::McpHttpTestAccess::dispatch(*server_, local);
    ASSERT_TRUE(queued.contains("result")) << queued.dump();
    const auto pending = json::parse(queued["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(pending["status"], "requires_approval") << pending.dump();
    const auto id = pending["operation_id"].get<std::string>();
    ASSERT_EQ(calls->load(), 1);
    const auto target = "/v1/ai/approve/" + id;
    const auto post = [&](const std::string& token, const std::string& path) {
        return postMcp(json::object(), std::string(kProtocolVersion),
                       std::string(kOrigin), token, path);
    };
    EXPECT_EQ(post("", target).result(), http::status::unauthorized);
    EXPECT_EQ(post("Bearer mcp-network-reader-token", target).result(), http::status::forbidden);
    EXPECT_EQ(post("Bearer invalid-token", target).result(), http::status::unauthorized);
    EXPECT_EQ(post("Bearer mcp-network-denied-token", target).result(), http::status::forbidden);
    const auto denied = post("Bearer mcp-network-approver-token", target);
    ASSERT_EQ(denied.result(), http::status::service_unavailable) << denied.body();
    EXPECT_EQ(json::parse(denied.body())["error_code"], "AUTHORIZATION_REVALIDATION_REQUIRED");
    EXPECT_EQ(post("Bearer mcp-network-approver-token", target).result(),
              http::status::service_unavailable);
    EXPECT_EQ(post("Bearer mcp-network-approver-token", "/v1/ai/approve/missing").result(),
              http::status::service_unavailable);
    EXPECT_EQ(calls->load(), 1);
    auto initial_read = db_->getString("protected:approval-probe");
    ASSERT_TRUE(initial_read.has_value()) << initial_read.error().message();
    ASSERT_TRUE(initial_read.value().has_value());
    const auto stored = std::move(initial_read.value().value());
    EXPECT_EQ(stored, R"({"secret":"unchanged"})");

    asio::io_context io;
    tcp::resolver resolver(io);
    beast::tcp_stream stream(io);
    stream.connect(resolver.resolve("127.0.0.1", std::to_string(port_)));
    http::request<http::string_body> list{http::verb::get, "/v1/ai/pending-approvals", 11};
    list.set(http::field::host, "127.0.0.1");
    list.set(http::field::authorization, "Bearer mcp-network-approver-token");
    http::write(stream, list);
    beast::flat_buffer buffer;
    http::response<http::string_body> listed;
    http::read(stream, buffer, listed);
    ASSERT_EQ(listed.result(), http::status::ok) << listed.body();
    const auto list_body = json::parse(listed.body());
    ASSERT_EQ(list_body["count"], 1) << list_body.dump();
    EXPECT_EQ(list_body["pending"][0]["operation_id"], id);
    EXPECT_EQ(list_body["pending"][0]["requested_by"], "");
    beast::error_code error;
    stream.socket().shutdown(tcp::socket::shutdown_both, error);
    stream.socket().close(error);

    const auto resumed = themis::server::McpHttpTestAccess::approve(*server_, id);
    EXPECT_EQ(resumed["status"], "executed") << resumed.dump();
    EXPECT_EQ(calls->load(), 2);
    auto removed_read = db_->getString("protected:approval-probe");
    ASSERT_TRUE(removed_read.has_value()) << removed_read.error().message();
    EXPECT_FALSE(removed_read.value().has_value());
    EXPECT_EQ(themis::server::McpHttpTestAccess::approve(*server_, id)["error_code"],
              "OPERATION_NOT_FOUND");
    EXPECT_EQ(post("Bearer mcp-network-approver-token", target).result(),
              http::status::service_unavailable);

    ASSERT_TRUE(db_->put("protected:approval-probe", R"({"secret":"unchanged"})"));
    const auto queued_again = themis::server::McpHttpTestAccess::dispatch(*server_, local);
    const auto pending_again = json::parse(
        queued_again["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(pending_again["status"], "requires_approval") << pending_again.dump();
    const auto deny_id = pending_again["operation_id"].get<std::string>();
    const auto deny_response = post("Bearer mcp-network-approver-token",
                                    "/v1/ai/deny/" + deny_id);
    EXPECT_EQ(deny_response.result(), http::status::ok) << deny_response.body();
    EXPECT_EQ(json::parse(deny_response.body())["status"], "denied");
    auto denied_read = db_->getString("protected:approval-probe");
    ASSERT_TRUE(denied_read.has_value()) << denied_read.error().message();
    EXPECT_TRUE(denied_read.value().has_value());
    EXPECT_EQ(themis::server::McpHttpTestAccess::approve(*server_, deny_id)["error_code"],
              "OPERATION_NOT_FOUND");
}

TEST_F(McpNetworkTest, StreamableHttpRejectsUnauthorizedClientsAndAdmitsTenantIdentity) {
    const auto request = discoverRequest("security");
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin), "")
                  .result(), http::status::unauthorized);
    EXPECT_EQ(postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                      "Bearer mcp-network-reader-token").result(),
              http::status::forbidden);
    const auto tenant = postMcp(request, std::string(kProtocolVersion), std::string(kOrigin),
                                "Bearer mcp-network-tenant-token");
    EXPECT_EQ(tenant.result(), http::status::ok);
    const auto policy_denied = postMcp(
        request, std::string(kProtocolVersion), std::string(kOrigin),
        "Bearer mcp-network-denied-token");
    EXPECT_EQ(policy_denied.result(), http::status::forbidden);
    EXPECT_NE(policy_denied.body().find("policy_denied"), std::string::npos);
}

TEST_F(McpNetworkTest, StartupFailsClosedWithoutRequiredNetworkSecurity) {
    ScopedEnvironmentVariable initial_admin("THEMIS_TOKEN_ADMIN", "mcp-startup-test-token");
    int instance = 0;
    auto verifyRejected = [this, &instance](
        themis::server::HttpServer::Config config, bool auth, std::string_view reason) {
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = (db_path_ / ("startup-" + std::to_string(instance++))).string();
        auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(db->open());
        auto secondary = std::make_shared<themis::SecondaryIndexManager>(*db);
        auto graph = std::make_shared<themis::GraphIndexManager>(*db);
        auto vector = std::make_shared<themis::VectorIndexManager>(*db);
        auto tx = std::make_shared<themis::TransactionManager>(*db, *secondary, *graph, *vector);
        try {
            themis::server::HttpServer server(config, db, secondary, graph, vector, tx);
            if (auth) {
                themis::server::McpHttpTestAccess::setAuth(server);
            } else {
                themis::server::McpHttpTestAccess::clearAuth(server);
            }
            server.start();
            FAIL() << "Unsafe MCP configuration was accepted";
        } catch (const std::runtime_error& error) {
            EXPECT_NE(std::string_view(error.what()).find(reason), std::string_view::npos)
                << error.what();
        }
    };

    themis::server::HttpServer::Config config;
    config.host = "127.0.0.1";
    config.port = 0;
    config.enable_mcp = true;
    config.enable_websocket = false;
    verifyRejected(config, true, "MCP requires WebSocket support");
    config.enable_websocket = true;
    verifyRejected(config, false, "MCP network transport requires authentication");
    config.host = "0.0.0.0";
    config.enable_tls = false;
    verifyRejected(config, true, "Authenticated non-loopback HTTP listeners require TLS");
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

    const auto exchange = [&stream](const json& message) {
        stream.write(asio::buffer(message.dump()));
        beast::flat_buffer response_buffer;
        stream.read(response_buffer);
        return json::parse(beast::buffers_to_string(response_buffer.data()));
    };
    const auto initialize = exchange({
        {"jsonrpc", "2.0"}, {"id", "legacy-initialize"},
        {"method", "initialize"},
        {"params", {{"clientInfo", {{"name", "legacy-client"}}}}}
    });
    EXPECT_EQ(initialize["error"]["code"], -32601);
    EXPECT_EQ(initialize["error"]["data"]["supported"],
              json::array({std::string(kProtocolVersion)}));

    auto unsupported_request = discoverRequest("unsupported-version");
    unsupported_request["method"] = "ping";
    unsupported_request["params"]["_meta"]["io.modelcontextprotocol/protocolVersion"] =
        "2025-11-25";
    const auto unsupported = exchange(unsupported_request);
    EXPECT_EQ(unsupported["error"]["code"], -32022);
    EXPECT_EQ(unsupported["error"]["data"]["supported"],
              json::array({std::string(kProtocolVersion)}));
    EXPECT_EQ(unsupported["error"]["data"]["requested"], "2025-11-25");

    const auto metadata = discoverRequest("list-metadata")["params"]["_meta"];
    for (const auto& [method, key] : {
             std::pair<std::string_view, std::string_view>{"tools/list", "tools"},
             {"resources/list", "resources"},
             {"prompts/list", "prompts"}}) {
        const auto listed = exchange({
            {"jsonrpc", "2.0"}, {"id", std::string(method)},
            {"method", std::string(method)}, {"params", {{"_meta", metadata}}}
        });
        ASSERT_TRUE(listed.contains("result")) << listed.dump();
        EXPECT_EQ(listed["result"]["resultType"], "complete");
        EXPECT_EQ(listed["result"]["ttlMs"], 0);
        EXPECT_EQ(listed["result"]["cacheScope"], "private");
        ASSERT_TRUE(listed["result"][std::string(key)].is_array()) << listed.dump();
        if (method == "tools/list") {
            std::set<std::string> names;
            for (const auto& entry : listed["result"]["tools"]) {
                names.insert(entry.at("name").get<std::string>());
            }
            EXPECT_EQ(
                names,
                (std::set<std::string>{
                    "explain_query", "get_entity", "get_schema", "get_stats",
                    "kg_neighbours", "kg_node_properties",
                    "kg_shortest_path", "list_indexes", "query",
                    "schema_diff", "schema_validate", "vector_index_list",
                    "vector_index_inventory"}))
                << listed.dump();
        } else if (method == "resources/list") {
            std::set<std::string> uris;
            for (const auto& entry : listed["result"]["resources"]) {
                uris.insert(entry.at("uri").get<std::string>());
            }
            EXPECT_EQ(
                uris,
                (std::set<std::string>{
                    "schema://database", "stats://database"}))
                << listed.dump();
        } else {
            EXPECT_TRUE(listed["result"]["prompts"].empty()) << listed.dump();
        }
    }

    beast::error_code error;
    stream.close(websocket::close_code::normal, error);
    EXPECT_FALSE(error) << error.message();
}

TEST_F(McpNetworkTest, CustomWebSocketCannotQueueApproval) {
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
            {"name", "query"},
            {"arguments", {
                {"query", "REMOVE x IN protected"},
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
    EXPECT_EQ(response["error"]["code"], -32602) << response.dump();
    EXPECT_EQ(themis::server::McpHttpTestAccess::pendingApprovals(*server_)["count"], 0);
    auto approval_read = db_->getString("approval-ws-key");
    ASSERT_TRUE(approval_read.has_value()) << approval_read.error().message();
    EXPECT_TRUE(approval_read.value().has_value());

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
    auto handshakeStatus = [this](
        std::string authorization, std::string origin, bool accept = false) {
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
        if (accept) {
            EXPECT_FALSE(error) << error.message();
            beast::error_code close_error;
            if (!error) {
                stream.close(websocket::close_code::normal, close_error);
            }
            return response.result();
        }
        EXPECT_TRUE(error) << "Unexpectedly accepted WebSocket handshake";
        return response.result();
    };

    EXPECT_EQ(handshakeStatus("", std::string(kOrigin)), http::status::unauthorized);
    EXPECT_EQ(handshakeStatus("Bearer mcp-network-reader-token", std::string(kOrigin)),
              http::status::forbidden);
    EXPECT_EQ(handshakeStatus(
                  "Bearer mcp-network-tenant-token", std::string(kOrigin), true),
              http::status::switching_protocols);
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
