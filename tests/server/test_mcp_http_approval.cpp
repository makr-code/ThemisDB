#include <gtest/gtest.h>
#include <boost/asio/io_context.hpp>
#include <boost/beast/http.hpp>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "mcp_test_access.h"
#include "auth/session_manager.h"
#include "server/http_server.h"
#include "server/session_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "utils/audit_logger.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <openssl/evp.h>

namespace themis::server {
struct McpHttpTestAccess {
    static void setAuth(HttpServer& server, bool enabled) {
        server.auth_ = std::make_shared<themis::AuthMiddleware>();
        if (enabled) {
            themis::AuthMiddleware::TokenConfig token;
            token.token = "test-admin-token";
            token.user_id = "admin";
            token.scopes = {"admin"};
            server.auth_->addToken(token);
            token.token = "test-reader-token";
            token.user_id = "reader";
            token.scopes = {"data:read"};
            server.auth_->addToken(token);
            token.token = "test-scope-token";
            token.user_id = "scope-user";
            token.scopes = {"private:secret_scope"};
            server.auth_->addToken(token);
        }
    }

    static void setAuditLogger(
        HttpServer& server,
        std::shared_ptr<themis::utils::AuditLogger> audit_logger) {
        server.audit_logger_ = std::move(audit_logger);
    }

    static void disablePolicyEngine(HttpServer& server) {
        server.policy_engine_.reset();
    }

    static std::optional<http::response<http::string_body>> requireScope(
        HttpServer& server,
        const http::request<http::string_body>& request,
        std::string_view scope) {
        return server.requireScope(request, scope);
    }

    static std::optional<http::response<http::string_body>> requireAccess(
        HttpServer& server,
        const http::request<http::string_body>& request,
        std::string_view required_scope,
        std::string_view action,
        std::string_view resource) {
        return server.requireAccess(
            request, required_scope, action, resource,
            /*require_explicit_policy=*/false,
            /*auth_context=*/nullptr,
            /*client_ip_override=*/std::nullopt,
            /*audit_token_validation=*/false);
    }

    static http::response<http::string_body> route(
        HttpServer& server, const http::request<http::string_body>& request,
        bool verified_peer = false) {
        auto routed_request = request;
        if (verified_peer) {
            routed_request.set("X-Themis-Peer-Addr", "127.0.0.1");
        }
        return server.routeRequest(
            routed_request, themis::query::RequestContext{}, verified_peer);
    }
};
}

namespace {
using json = nlohmann::json;
namespace http = boost::beast::http;

std::string decodeBase64(const std::string& encoded) {
    if (encoded.empty() || encoded.size() % 4 != 0) {
        return {};
    }

    std::string decoded(((encoded.size() + 3) / 4) * 3, '\0');
    const int decoded_size = EVP_DecodeBlock(
        reinterpret_cast<unsigned char*>(decoded.data()),
        reinterpret_cast<const unsigned char*>(encoded.data()),
        static_cast<int>(encoded.size()));
    if (decoded_size < 0) {
        return {};
    }

    std::size_t output_size = static_cast<std::size_t>(decoded_size);
    for (auto it = encoded.rbegin(); it != encoded.rend() && *it == '='; ++it) {
        --output_size;
    }
    decoded.resize(output_size);
    return decoded;
}

TEST(McpHttpApprovalTest, RequiresAuthenticationAndUsesVerifiedPrincipal) {
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_mcp_http_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{path};

    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = path.string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());
    auto secondary = std::make_shared<themis::SecondaryIndexManager>(*db);
    auto graph = std::make_shared<themis::GraphIndexManager>(*db);
    auto vector = std::make_shared<themis::VectorIndexManager>(*db);
    auto tx = std::make_shared<themis::TransactionManager>(*db, *secondary, *graph, *vector);

    boost::asio::io_context io;
    themis::server::McpServer::Config mcp_config;
    mcp_config.enable_stdio = false;
    mcp_config.enable_sse = false;
    mcp_config.enable_websocket = false;
    auto mcp = std::make_shared<themis::server::McpServer>(io, mcp_config);
    mcp->attachDatabase(db);
    mcp->start();
    themis::security::AiOperationGuard::Config guard_config;
    guard_config.approval_threshold = themis::security::OperationClass::DESTRUCTIVE;
    guard_config.auto_snapshot = false;
    themis::server::McpServerTestAccess::setGuard(*mcp, guard_config);
    ASSERT_TRUE(db->put("approval-key", "{}"));

    themis::server::HttpServer::Config config;
    config.health_error_service_enabled = false;
    config.enable_mcp = true;
    themis::server::HttpServer server(config, db, secondary, graph, vector, tx);
    server.setMcpServer(mcp);
    themis::server::McpHttpTestAccess::setAuth(server, true);

    http::request<http::string_body> mcp_request{http::verb::post, "/mcp", 11};
    mcp_request.set(http::field::host, "localhost");
    mcp_request.set(http::field::authorization, "Bearer test-admin-token");
    mcp_request.set(http::field::content_type, "application/json");
    mcp_request.set(http::field::accept, "application/json, text/event-stream");
    mcp_request.set("MCP-Protocol-Version", "2026-07-28");
    mcp_request.set("Mcp-Method", "tools/call");
    mcp_request.set("Mcp-Name", "=?base64?ZGVsZXRlX2VudGl0eQ==?=");
    mcp_request.body() = json{
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {
            {"_meta", {
                {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
                {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
            {"name", "delete_entity"},
            {"arguments", {
                {"key", "approval-key"},
                {"collection", "protected"},
                {"requested_by", "attacker"}}}
        }}
    }.dump();
    mcp_request.prepare_payload();
    const auto mcp_response =
        themis::server::McpHttpTestAccess::route(server, mcp_request, true);
    ASSERT_EQ(mcp_response.result(), http::status::ok) << mcp_response.body();
    constexpr std::string_view event_prefix = "data: ";
    const auto event_start = mcp_response.body().find(event_prefix);
    ASSERT_NE(event_start, std::string::npos) << mcp_response.body();
    const auto event_end = mcp_response.body().find("\r\n\r\n", event_start);
    ASSERT_NE(event_end, std::string::npos) << mcp_response.body();
    const auto queued = json::parse(mcp_response.body().substr(
        event_start + event_prefix.size(),
        event_end - event_start - event_prefix.size()));
    ASSERT_TRUE(queued.contains("result")) << queued.dump();
    const auto pending = json::parse(
        queued["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(pending["status"], "requires_approval");
    const auto op_id = pending["operation_id"].get<std::string>();

    http::request<http::string_body> request{http::verb::post, "/v1/ai/approve/" + op_id, 11};
    request.set(http::field::host, "localhost");
    request.prepare_payload();

    themis::server::McpHttpTestAccess::setAuth(server, false);
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, request).result(),
              http::status::service_unavailable);
    themis::server::McpHttpTestAccess::setAuth(server, true);
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, request).result(),
              http::status::unauthorized);
    request.set(http::field::authorization, "Bearer invalid");
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, request).result(),
              http::status::forbidden);
    request.set(http::field::authorization, "Bearer test-reader-token");
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, request).result(),
              http::status::forbidden);
    for (const auto& route : {
             std::pair{http::verb::get, std::string("/v1/ai/pending-approvals")},
             std::pair{http::verb::post, std::string("/v1/ai/deny/") + op_id},
             std::pair{http::verb::post, std::string("/v1/ai/rollback/example")}}) {
        http::request<http::string_body> restricted{route.first, route.second, 11};
        restricted.set(http::field::host, "localhost");
        restricted.prepare_payload();
        EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, restricted).result(),
                  http::status::unauthorized);
        restricted.set(http::field::authorization, "Bearer test-reader-token");
        EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, restricted).result(),
                  http::status::forbidden);
    }
    request.set(http::field::authorization, "Bearer test-admin-token");
    http::request<http::string_body> rollback_request{
        http::verb::post, "/v1/ai/rollback/example", 11};
    rollback_request.set(http::field::host, "localhost");
    rollback_request.set(http::field::authorization, "Bearer test-admin-token");
    rollback_request.prepare_payload();
    const auto rollback = themis::server::McpHttpTestAccess::route(server, rollback_request);
    EXPECT_EQ(rollback.result(), http::status::service_unavailable);
    EXPECT_EQ(json::parse(rollback.body())["error_code"], "ROLLBACK_UNAVAILABLE");

    http::request<http::string_body> pending_request{
        http::verb::get, "/v1/ai/pending-approvals", 11};
    pending_request.set(http::field::host, "localhost");
    pending_request.set(http::field::authorization, "Bearer test-admin-token");
    const auto pending_response = themis::server::McpHttpTestAccess::route(server, pending_request);
    ASSERT_EQ(pending_response.result(), http::status::ok);
    const auto pending_list = json::parse(pending_response.body());
    ASSERT_EQ(pending_list["count"], 1);
    EXPECT_EQ(pending_list["pending"][0]["requested_by"], "admin");
    EXPECT_EQ(pending_list["pending"][0]["created_at"], pending["created_at"]);
    EXPECT_EQ(pending_list["pending"][0]["expires_at"], pending["expires_at"]);
    EXPECT_LT(pending["created_at"].get<std::string>(), pending["expires_at"].get<std::string>());
    EXPECT_EQ(pending["impact_estimate"]["reversible"], false);

    const auto approved = themis::server::McpHttpTestAccess::route(server, request);
    ASSERT_EQ(approved.result(), http::status::ok) << approved.body();
    EXPECT_EQ(json::parse(approved.body())["approved_by"], "admin");
    EXPECT_EQ(json::parse(approved.body())["requested_by"], "admin");
    std::string value;
    EXPECT_FALSE(db->get("approval-key", value));
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, request).result(),
              http::status::not_found);

    ASSERT_TRUE(db->put("approval-key", "{}"));
    const auto queued_deny = mcp->handleRequest({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
        {"params", {{"name", "delete_entity"},
                    {"arguments", {{"key", "approval-key"}, {"collection", "protected"}}}}}
    });
    ASSERT_TRUE(queued_deny.contains("result")) << queued_deny.dump();
    const auto deny_pending = json::parse(queued_deny["result"]["content"][0]["text"].get<std::string>());
    ASSERT_EQ(deny_pending["status"], "requires_approval");
    const auto deny_id = deny_pending["operation_id"].get<std::string>();
    http::request<http::string_body> deny_request{
        http::verb::post, "/v1/ai/deny/" + deny_id, 11};
    deny_request.set(http::field::host, "localhost");
    deny_request.set(http::field::authorization, "Bearer test-admin-token");
    deny_request.prepare_payload();
    const auto denied = themis::server::McpHttpTestAccess::route(server, deny_request);
    ASSERT_EQ(denied.result(), http::status::ok) << denied.body();
    EXPECT_EQ(json::parse(denied.body())["denied_by"], "admin");
    EXPECT_TRUE(db->get("approval-key", value));
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, deny_request).result(),
              http::status::not_found);

    auto queue_operation = [&]() {
        const auto queued = mcp->handleRequest({
            {"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"},
            {"params", {{"name", "delete_entity"},
                        {"arguments", {{"key", "approval-key"}, {"collection", "protected"}}}}}
        });
        return json::parse(queued["result"]["content"][0]["text"].get<std::string>());
    };
    auto approve_request = [](const std::string& id) {
        http::request<http::string_body> result{http::verb::post, "/v1/ai/approve/" + id, 11};
        result.set(http::field::host, "localhost");
        result.set(http::field::authorization, "Bearer test-admin-token");
        result.prepare_payload();
        return result;
    };

    guard_config.auto_snapshot = true;
    guard_config.snapshot_dir = (path / "CURRENT").string();
    themis::server::McpServerTestAccess::setGuard(*mcp, guard_config);
    const auto snapshot_pending = queue_operation();
    ASSERT_EQ(snapshot_pending["status"], "requires_approval");
    const auto snapshot_response = themis::server::McpHttpTestAccess::route(
        server, approve_request(snapshot_pending["operation_id"].get<std::string>()));
    EXPECT_EQ(snapshot_response.result(), http::status::service_unavailable);
    EXPECT_EQ(json::parse(snapshot_response.body())["error_code"], "SNAPSHOT_FAILED");
    EXPECT_TRUE(db->get("approval-key", value));

    guard_config.auto_snapshot = false;
    themis::server::McpServerTestAccess::setGuard(*mcp, guard_config);
    mcp->registerTool("delete_entity", "failing handler", json::object(),
        [&mcp](const json& args) -> json {
            if (const auto decision = themis::server::McpServerTestAccess::guard(
                    *mcp, "delete_entity", args)) {
                return *decision;
            }
            return {{"status", "error"}, {"message", "operation failed"}};
        });
    const auto failure_pending = queue_operation();
    ASSERT_EQ(failure_pending["status"], "requires_approval");
    const auto failed_response = themis::server::McpHttpTestAccess::route(
        server, approve_request(failure_pending["operation_id"].get<std::string>()));
    EXPECT_EQ(failed_response.result(), http::status::internal_server_error);
    EXPECT_EQ(json::parse(failed_response.body())["error_code"], "EXECUTION_FAILED");

    std::promise<void> execution_started;
    std::promise<void> finish_execution;
    const auto finish_future = finish_execution.get_future().share();
    mcp->registerTool("delete_entity", "blocking handler", json::object(),
        [&mcp, &execution_started, finish_future](const json& args) -> json {
            if (const auto decision = themis::server::McpServerTestAccess::guard(
                    *mcp, "delete_entity", args)) {
                return *decision;
            }
            execution_started.set_value();
            finish_future.wait();
            return {{"status", "success"}};
        });
    const auto concurrent_pending = queue_operation();
    ASSERT_EQ(concurrent_pending["status"], "requires_approval");
    const auto concurrent_request = approve_request(
        concurrent_pending["operation_id"].get<std::string>());
    auto first_approval = std::async(std::launch::async, [&] {
        return themis::server::McpHttpTestAccess::route(server, concurrent_request);
    });
    if (execution_started.get_future().wait_for(std::chrono::seconds(10)) !=
        std::future_status::ready) {
        finish_execution.set_value();
        const auto response = first_approval.get();
        FAIL() << "Approved handler did not start: " << response.body();
    }
    const auto duplicate = themis::server::McpHttpTestAccess::route(server, concurrent_request);
    finish_execution.set_value();
    EXPECT_EQ(duplicate.result(), http::status::conflict);
    EXPECT_EQ(json::parse(duplicate.body())["error_code"], "ALREADY_EXECUTED");
    EXPECT_EQ(first_approval.get().result(), http::status::ok);
}

TEST(McpHttpApprovalTest, AuthorizationAuditOmitsRawScopeValues) {
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_auth_audit_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code error;
            std::filesystem::remove_all(path, error);
        }
    } cleanup{path};

    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (path / "db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());
    auto secondary = std::make_shared<themis::SecondaryIndexManager>(*db);
    auto graph = std::make_shared<themis::GraphIndexManager>(*db);
    auto vector = std::make_shared<themis::VectorIndexManager>(*db);
    auto tx = std::make_shared<themis::TransactionManager>(
        *db, *secondary, *graph, *vector);

    themis::server::HttpServer::Config config;
    config.health_error_service_enabled = false;
    themis::server::HttpServer server(config, db, secondary, graph, vector, tx);
    themis::server::McpHttpTestAccess::setAuth(server, true);
    themis::server::McpHttpTestAccess::disablePolicyEngine(server);

    themis::utils::AuditLoggerConfig audit_config;
    audit_config.log_path = (path / "audit.jsonl").string();
    audit_config.encrypt_then_sign = false;
    audit_config.enable_hash_chain = false;
    auto audit_logger = std::make_shared<themis::utils::AuditLogger>(
        nullptr, nullptr, audit_config);
    themis::server::McpHttpTestAccess::setAuditLogger(server, audit_logger);

    constexpr std::string_view secret_scope = "private:secret_scope";
    http::request<http::string_body> request{http::verb::get, "/test", 11};
    request.set(http::field::host, "localhost");
    request.set(http::field::authorization, "Bearer test-scope-token");
    request.prepare_payload();

    EXPECT_FALSE(themis::server::McpHttpTestAccess::requireScope(
        server, request, secret_scope).has_value());
    EXPECT_FALSE(themis::server::McpHttpTestAccess::requireAccess(
        server, request, secret_scope, "read", "/test/resource").has_value());

    auto session_auth = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig session_token;
    session_token.token = "session-scope-token";
    session_token.user_id = "session-scope-user";
    session_token.scopes = {"private:secret_scope"};
    session_auth->addToken(session_token);
    auto session_manager = std::make_shared<themis::auth::SessionManager>();
    themis::server::SessionApiHandler session_handler(
        session_auth, session_manager, audit_logger);
    EXPECT_EQ(
        session_handler.listSessions("session-scope-token")["status_code"].get<int>(),
        401);

    std::ifstream audit_file(audit_config.log_path);
    ASSERT_TRUE(audit_file.is_open());
    std::string line;
    int record_count = 0;
    while (std::getline(audit_file, line)) {
        const auto record = json::parse(line);
        ASSERT_EQ(record.at("payload").at("type"), "plaintext");
        const auto event = json::parse(decodeBase64(
            record.at("payload").at("data_b64").get<std::string>()));
        const auto details = event.value("details", json::object());
        EXPECT_EQ(event.dump().find(secret_scope), std::string::npos);
        EXPECT_EQ(event.dump().find("auth:sessions"), std::string::npos);
        if (details.value("function", "") == "requireScope") {
            EXPECT_FALSE(details.contains("scope"));
        } else if (details.value("component", "") == "session_api_handler") {
            EXPECT_FALSE(details.contains("scope"));
        } else {
            const auto resource = event.value("resource", "");
            EXPECT_TRUE(resource.empty() || resource == "authorization");
        }
        ++record_count;
    }
    EXPECT_EQ(record_count, 3);
}
}
