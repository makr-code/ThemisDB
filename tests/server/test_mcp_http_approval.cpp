#include <gtest/gtest.h>
#include <boost/asio/io_context.hpp>
#include <boost/beast/http.hpp>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "mcp_test_access.h"
#include "auth/api_key_authenticator.h"
#include "auth/session_manager.h"
#include "server/auth_middleware.h"
#include "server/http_server.h"
#include "server/session_api_handler.h"
#include "server/policy_engine.h"
#include "server/tenant_entity_operation_service.h"
#include "server/tenant_manager.h"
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
            token.token = "test-requester-token";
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

    static void revokeRequester(HttpServer& server) {
        server.auth_->removeToken("test-requester-token");
    }

    static void setRequesterScope(HttpServer& server, const std::string& scope) {
        themis::AuthMiddleware::TokenConfig token;
        token.token = "test-requester-token";
        token.user_id = "admin";
        token.scopes = {scope};
        server.auth_->addToken(token);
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

struct TenantApprovalFixture {
    std::filesystem::path path = std::filesystem::current_path() /
        ".test-artifacts" /
        ("themis_mcp_approval_fence_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    boost::asio::io_context io;
    std::shared_ptr<themis::RocksDBWrapper> db;
    std::shared_ptr<themis::SecondaryIndexManager> secondary;
    std::shared_ptr<themis::GraphIndexManager> graph;
    std::shared_ptr<themis::VectorIndexManager> vector;
    std::shared_ptr<themis::TransactionManager> transactions;
    std::shared_ptr<themis::AuthMiddleware> auth =
        std::make_shared<themis::AuthMiddleware>();
    themis::PolicyEngine policies;
    themis::TenantManager& tenants = themis::TenantManager::instance();
    std::string tenant_id = "mcp-approval-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    bool tenant_created = false;
    std::shared_ptr<themis::server::TenantEntityOperationService> entity_service;
    std::shared_ptr<themis::server::McpServer> mcp;

    ~TenantApprovalFixture() {
        if (mcp) {
            mcp->stop();
            mcp.reset();
        }
        if (tenant_created) {
            tenants.deleteTenant(tenant_id);
        }
        if (db) {
            db->close();
        }
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    bool initialize() {
        std::filesystem::create_directories(path);
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = (path / "db").string();
        db = std::make_shared<themis::RocksDBWrapper>(db_config);
        if (!db->open()) {
            return false;
        }
        secondary = std::make_shared<themis::SecondaryIndexManager>(*db);
        graph = std::make_shared<themis::GraphIndexManager>(*db);
        vector = std::make_shared<themis::VectorIndexManager>(*db);
        transactions = std::make_shared<themis::TransactionManager>(
            *db, *secondary, *graph, *vector);

        themis::TenantConfig tenant;
        tenant.tenant_id = tenant_id;
        tenant.display_name = tenant_id;
        if (tenants.createTenant(tenant) != themis::TenantManager::CreateResult::Success) {
            return false;
        }
        tenant_created = true;

        themis::AuthMiddleware::TokenConfig token;
        token.token = "approval-requester-token";
        token.user_id = "requester";
        token.tenant_id = tenant_id;
        token.scopes = {"data:write"};
        auth->addToken(token);
        token.token = "approval-approver-token";
        token.user_id = "approver";
        token.scopes = {"ai.approvals.write"};
        auth->addToken(token);
        token.token = "approval-wrong-token";
        token.user_id = "wrong-approver";
        auth->addToken(token);
        token.token = "approval-other-tenant-token";
        token.user_id = "approver";
        token.tenant_id = tenant_id + "-other";
        auth->addToken(token);

        auth->enableApiKeyAuth();
        auth->addApiKeyCredential(
            themis::auth::ApiKeyAuthenticator::createCredential(
                "approval-api-requester", "api-requester-secret",
                "requester", {"data:write"}, {}, tenant_id));
        auth->addApiKeyCredential(
            themis::auth::ApiKeyAuthenticator::createCredential(
                "approval-api-approver", "api-approver-secret",
                "approver", {"ai.approvals.write"}, {}, tenant_id));

        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                tenant_id, "protected");
        if (!resource) {
            return false;
        }
        themis::PolicyEngine::Policy requester_policy;
        requester_policy.id = "mcp-approval-requester";
        requester_policy.name = requester_policy.id;
        requester_policy.subjects = {"requester"};
        requester_policy.actions = {"write", "delete"};
        requester_policy.resources = {*resource};
        themis::PolicyEngine::Policy approver_policy;
        approver_policy.id = "mcp-approval-approver";
        approver_policy.name = approver_policy.id;
        approver_policy.subjects = {"approver"};
        approver_policy.actions = {"approve"};
        approver_policy.resources = {*resource};
        policies.setPolicies({requester_policy, approver_policy});

        entity_service = std::make_shared<
            themis::server::TenantEntityOperationService>(
                transactions, auth, &policies, &tenants);
        themis::server::McpServer::Config mcp_config;
        mcp_config.enable_stdio = false;
        mcp_config.enable_sse = false;
        mcp_config.enable_websocket = false;
        mcp = std::make_shared<themis::server::McpServer>(io, mcp_config);
        mcp->attachDatabase(db);
        mcp->attachTenantEntityOperationService(entity_service);
        mcp->start();
        themis::security::AiOperationGuard::Config guard_config;
        guard_config.approval_threshold =
            themis::security::OperationClass::DESTRUCTIVE;
        guard_config.auto_snapshot = false;
        themis::server::McpServerTestAccess::setGuard(*mcp, guard_config);
        return true;
    }

    themis::AuthMiddleware::AuthResult requester() const {
        return auth->authorize("approval-requester-token", "data:write");
    }

    themis::AuthMiddleware::AuthResult apiRequester() const {
        return auth->authorize(
            "approval-api-requester.api-requester-secret", "data:write");
    }

    themis::AuthMiddleware::AuthResult approver() const {
        return auth->authorize("approval-approver-token", "ai.approvals.write");
    }

    themis::AuthMiddleware::AuthResult apiApprover() const {
        return auth->authorize(
            "approval-api-approver.api-approver-secret", "ai.approvals.write");
    }

    themis::AuthMiddleware::AuthResult wrongApprover() const {
        return auth->authorize("approval-wrong-token", "ai.approvals.write");
    }

    themis::AuthMiddleware::AuthResult otherTenantApprover() const {
        return auth->authorize(
            "approval-other-tenant-token", "ai.approvals.write");
    }

    bool seedEntity(std::string_view key = "approval-key") const {
        const auto identity = requester();
        return identity.authorized &&
            entity_service->put(
                {identity.user_id, identity.tenant_id,
                 identity.credential_revision_handle},
                "protected", key, R"({"seed":true})").ok();
    }

    std::string queueDelete(std::string_view key = "approval-key") const {
        return queueDelete(requester(), key);
    }

    std::string queueDelete(
        const themis::AuthMiddleware::AuthResult& identity,
        std::string_view key) const {
        const json request = {
            {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {
                {"_meta", {
                    {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
                    {"io.modelcontextprotocol/clientCapabilities", json::object()}}},
                {"name", "delete_entity"},
                {"arguments", {{"key", key}, {"collection", "protected"}}}
            }}
        };
        const auto response =
            themis::server::McpServerTestAccess::dispatchAuthenticatedLocal(
                *mcp, request, identity.user_id, identity.tenant_id,
                identity.groups, identity.credential_revision_handle);
        if (!response.contains("result") ||
            !response["result"].contains("content") ||
            response["result"]["content"].empty()) {
            return {};
        }
        const auto payload = json::parse(
            response["result"]["content"][0]["text"].get<std::string>());
        if (payload.value("status", "") != "requires_approval") {
            return {};
        }
        return payload.value("operation_id", std::string{});
    }

    bool entityExists(std::string_view key = "approval-key") const {
        const auto id = transactions->beginTransaction(tenant_id);
        const auto transaction = transactions->getTransaction(id);
        const bool exists = transaction &&
            transaction->readEntityJson("protected", key).has_value();
        transactions->rollbackTransaction(id);
        return exists;
    }

    json approve(const std::string& operation_id,
                 const themis::AuthMiddleware::AuthResult& identity) const {
        return themis::server::McpServerTestAccess::approveAuthorized(
            *mcp, operation_id, identity.user_id, identity.tenant_id,
            identity.credential_revision_handle);
    }
};

TEST(McpHttpApprovalTest, RequiresAuthenticationAndUsesVerifiedPrincipal) {
    const auto path = std::filesystem::current_path() / ".test-artifacts" /
        ("themis_mcp_http_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(path);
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
    mcp_request.set(http::field::authorization, "Bearer test-requester-token");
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
    const auto network_result = json::parse(mcp_response.body().substr(
        event_start + event_prefix.size(),
        event_end - event_start - event_prefix.size()));
    ASSERT_EQ(network_result["error"]["code"], -32602) << network_result.dump();
    // Continue testing the separate HTTP approval route with a direct request.
    const auto queued = mcp->handleRequest({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", "delete_entity"},
                    {"arguments", {{"key", "approval-key"}, {"collection", "protected"}}}}}
    });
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
    EXPECT_EQ(pending_list["pending"][0]["requested_by"], "");
    EXPECT_EQ(pending_list["pending"][0]["created_at"], pending["created_at"]);
    EXPECT_EQ(pending_list["pending"][0]["expires_at"], pending["expires_at"]);
    EXPECT_LT(pending["created_at"].get<std::string>(), pending["expires_at"].get<std::string>());
    EXPECT_EQ(pending["impact_estimate"]["reversible"], false);

    themis::server::McpHttpTestAccess::revokeRequester(server);
    const auto approved = themis::server::McpHttpTestAccess::route(server, request);
    EXPECT_EQ(approved.result(), http::status::service_unavailable) << approved.body();
    EXPECT_EQ(json::parse(approved.body())["error_code"], "AUTHORIZATION_REVALIDATION_REQUIRED");
    auto approval_after_revoke = db->getString("approval-key");
    ASSERT_TRUE(approval_after_revoke.has_value())
        << approval_after_revoke.error().message();
    EXPECT_TRUE(approval_after_revoke.value().has_value());
    EXPECT_EQ(themis::server::McpServerTestAccess::pending(*mcp)["count"], 1);
    const auto repeated = themis::server::McpHttpTestAccess::route(server, request);
    EXPECT_EQ(repeated.result(), http::status::service_unavailable);
    EXPECT_EQ(json::parse(repeated.body())["error_code"], "AUTHORIZATION_REVALIDATION_REQUIRED");
    EXPECT_EQ(themis::server::McpServerTestAccess::pending(*mcp)["count"], 1);
    auto unknown_request = request;
    unknown_request.target("/v1/ai/approve/unknown-operation");
    const auto unknown = themis::server::McpHttpTestAccess::route(server, unknown_request);
    EXPECT_EQ(unknown.result(), http::status::service_unavailable);
    EXPECT_EQ(json::parse(unknown.body())["error_code"], "AUTHORIZATION_REVALIDATION_REQUIRED");
    EXPECT_EQ(themis::server::McpServerTestAccess::pending(*mcp)["count"], 1);
    const auto direct = themis::server::McpServerTestAccess::approve(*mcp, op_id);
    EXPECT_EQ(direct["status"], "error");
    EXPECT_EQ(direct["error_code"], "EXECUTION_FAILED");
    auto approval_after_failure = db->getString("approval-key");
    ASSERT_TRUE(approval_after_failure.has_value())
        << approval_after_failure.error().message();
    EXPECT_TRUE(approval_after_failure.value().has_value());
    EXPECT_EQ(themis::server::McpServerTestAccess::approve(*mcp, op_id)["error_code"],
              "OPERATION_NOT_FOUND");

    themis::server::McpHttpTestAccess::setRequesterScope(server, "data:read");
    EXPECT_EQ(themis::server::McpHttpTestAccess::route(server, mcp_request, true).result(),
              http::status::forbidden);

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
    auto approval_after_deny = db->getString("approval-key");
    ASSERT_TRUE(approval_after_deny.has_value()) << approval_after_deny.error().message();
    EXPECT_TRUE(approval_after_deny.value().has_value());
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
    guard_config.auto_snapshot = true;
    guard_config.snapshot_dir = (path / "CURRENT").string();
    themis::server::McpServerTestAccess::setGuard(*mcp, guard_config);
    const auto snapshot_pending = queue_operation();
    ASSERT_EQ(snapshot_pending["status"], "requires_approval");
    const auto snapshot_response = themis::server::McpServerTestAccess::approve(
        *mcp, snapshot_pending["operation_id"].get<std::string>());
    EXPECT_EQ(snapshot_response["error_code"], "SNAPSHOT_FAILED");
    auto approval_after_snapshot_failure = db->getString("approval-key");
    ASSERT_TRUE(approval_after_snapshot_failure.has_value())
        << approval_after_snapshot_failure.error().message();
    EXPECT_TRUE(approval_after_snapshot_failure.value().has_value());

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
    const auto failed_response = themis::server::McpServerTestAccess::approve(
        *mcp, failure_pending["operation_id"].get<std::string>());
    EXPECT_EQ(failed_response["error_code"], "EXECUTION_FAILED");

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
    const auto concurrent_id = concurrent_pending["operation_id"].get<std::string>();
    auto first_approval = std::async(std::launch::async, [&] {
        return themis::server::McpServerTestAccess::approve(*mcp, concurrent_id);
    });
    if (execution_started.get_future().wait_for(std::chrono::seconds(10)) !=
        std::future_status::ready) {
        finish_execution.set_value();
        const auto response = first_approval.get();
        FAIL() << "Approved handler did not start: " << response.dump();
    }
    const auto duplicate = themis::server::McpServerTestAccess::approve(*mcp, concurrent_id);
    finish_execution.set_value();
    EXPECT_EQ(duplicate["error_code"], "ALREADY_EXECUTED");
    EXPECT_EQ(first_approval.get()["status"], "executed");
}

TEST(McpHttpApprovalTest, ApprovedEntityDeleteRequiresExactApproverGrant) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    ASSERT_TRUE(fixture.seedEntity());
    const auto operation_id = fixture.queueDelete();
    ASSERT_FALSE(operation_id.empty());

    const auto requester = themis::server::McpServerTestAccess::requesterContext(
        *fixture.mcp, operation_id);
    ASSERT_TRUE(requester["found"].get<bool>());
    EXPECT_EQ(requester["operation"], "delete");
    EXPECT_EQ(requester["resource"],
        *themis::PolicyEngine::canonicalTenantCollectionResource(
            fixture.tenant_id, "protected"));
    EXPECT_EQ(requester["credential_revision_handle"],
              fixture.requester().credential_revision_handle);

    const auto wrong_approver = fixture.wrongApprover();
    ASSERT_TRUE(wrong_approver.authorized);
    const auto result = fixture.approve(operation_id, wrong_approver);
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["error_code"], "EXECUTION_FAILED");
    EXPECT_TRUE(fixture.entityExists());
}

TEST(McpHttpApprovalTest, ApprovedEntityDeleteRejectsCrossTenantApprover) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    ASSERT_TRUE(fixture.seedEntity());
    const auto operation_id = fixture.queueDelete();
    ASSERT_FALSE(operation_id.empty());

    const auto other_tenant_approver = fixture.otherTenantApprover();
    ASSERT_TRUE(other_tenant_approver.authorized);
    const auto result = fixture.approve(operation_id, other_tenant_approver);
    EXPECT_EQ(result["error_code"], "APPROVER_TENANT_MISMATCH");
    EXPECT_TRUE(fixture.entityExists());
}

TEST(McpHttpApprovalTest, ApprovedEntityDeleteRejectsRevokedRequesterOrApprover) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    ASSERT_TRUE(fixture.seedEntity("approver-revoked"));
    const auto approver_operation = fixture.queueDelete("approver-revoked");
    ASSERT_FALSE(approver_operation.empty());
    const auto approver = fixture.approver();
    ASSERT_TRUE(approver.authorized);
    fixture.auth->removeToken("approval-approver-token");
    const auto approver_revoked =
        fixture.approve(approver_operation, approver);
    EXPECT_EQ(approver_revoked["status"], "error");
    EXPECT_TRUE(fixture.entityExists("approver-revoked"));

    themis::AuthMiddleware::TokenConfig token;
    token.token = "approval-approver-token";
    token.user_id = "approver";
    token.tenant_id = fixture.tenant_id;
    token.scopes = {"ai.approvals.write"};
    fixture.auth->addToken(token);
    ASSERT_TRUE(fixture.seedEntity("requester-revoked"));
    const auto requester_operation = fixture.queueDelete("requester-revoked");
    ASSERT_FALSE(requester_operation.empty());
    const auto current_approver = fixture.approver();
    ASSERT_TRUE(current_approver.authorized);
    fixture.auth->removeToken("approval-requester-token");
    const auto requester_revoked =
        fixture.approve(requester_operation, current_approver);
    EXPECT_EQ(requester_revoked["status"], "error");
    EXPECT_TRUE(fixture.entityExists("requester-revoked"));
}

TEST(McpHttpApprovalTest, ApiKeyRevocationAndReplacementInvalidatePendingApproval) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    auto requester = fixture.apiRequester();
    ASSERT_TRUE(requester.authorized) << requester.reason;
    ASSERT_TRUE(fixture.entity_service->put(
        {requester.user_id, requester.tenant_id,
         requester.credential_revision_handle},
        "protected", "api-key-revoked", R"({"seed":true})").ok());
    const auto revoked_operation =
        fixture.queueDelete(requester, "api-key-revoked");
    ASSERT_FALSE(revoked_operation.empty());

    const auto approver = fixture.apiApprover();
    ASSERT_TRUE(approver.authorized) << approver.reason;
    fixture.auth->removeApiKeyCredential("approval-api-requester");
    const auto revoked_result = fixture.approve(revoked_operation, approver);
    EXPECT_EQ(revoked_result["status"], "error");
    EXPECT_TRUE(fixture.entityExists("api-key-revoked"));

    fixture.auth->addApiKeyCredential(
        themis::auth::ApiKeyAuthenticator::createCredential(
            "approval-api-requester", "api-requester-secret",
            "requester", {"data:write"}, {}, fixture.tenant_id));
    const auto replacement = fixture.apiRequester();
    ASSERT_TRUE(replacement.authorized) << replacement.reason;
    EXPECT_NE(requester.credential_revision_handle,
              replacement.credential_revision_handle);
    ASSERT_TRUE(fixture.entity_service->put(
        {replacement.user_id, replacement.tenant_id,
         replacement.credential_revision_handle},
        "protected", "api-key-replaced", R"({"seed":true})").ok());
    const auto replaced_operation =
        fixture.queueDelete(replacement, "api-key-replaced");
    ASSERT_FALSE(replaced_operation.empty());

    fixture.auth->addApiKeyCredential(
        themis::auth::ApiKeyAuthenticator::createCredential(
            "approval-api-requester", "new-api-requester-secret",
            "requester", {"data:write"}, {}, fixture.tenant_id));
    const auto replaced_result = fixture.approve(replaced_operation, approver);
    EXPECT_EQ(replaced_result["status"], "error");
    EXPECT_TRUE(fixture.entityExists("api-key-replaced"));
}

TEST(McpHttpApprovalTest, ApiKeyApprovedOperationCannotReplay) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    const auto requester = fixture.apiRequester();
    const auto approver = fixture.apiApprover();
    ASSERT_TRUE(requester.authorized) << requester.reason;
    ASSERT_TRUE(approver.authorized) << approver.reason;
    ASSERT_TRUE(fixture.entity_service->put(
        {requester.user_id, requester.tenant_id,
         requester.credential_revision_handle},
        "protected", "api-key-replay", R"({"seed":true})").ok());

    const auto operation =
        fixture.queueDelete(requester, "api-key-replay");
    ASSERT_FALSE(operation.empty());
    const auto first = fixture.approve(operation, approver);
    EXPECT_EQ(first["status"], "executed");
    EXPECT_FALSE(fixture.entityExists("api-key-replay"));
    const auto replay = fixture.approve(operation, approver);
    EXPECT_EQ(replay["status"], "error");
    EXPECT_EQ(replay["error_code"], "OPERATION_NOT_FOUND");
    EXPECT_FALSE(fixture.entityExists("api-key-replay"));
}

TEST(McpHttpApprovalTest, ExpiringOrUnavailableApiKeyCannotCommitMutation) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    const auto expires_at = std::chrono::system_clock::now() +
        std::chrono::hours(1);
    fixture.auth->addApiKeyCredential(
        themis::auth::ApiKeyAuthenticator::createCredential(
            "approval-expiring-requester", "expiring-requester-secret",
            "requester", {"data:write"}, {}, fixture.tenant_id, expires_at));
    const auto expiring = fixture.auth->authorize(
        "approval-expiring-requester.expiring-requester-secret", "data:write");
    ASSERT_TRUE(expiring.authorized) << expiring.reason;

    const auto expiry_result = fixture.entity_service->put(
        {expiring.user_id, expiring.tenant_id,
         expiring.credential_revision_handle},
        "protected", "expiring-key-mutation", R"({"write":true})");
    EXPECT_FALSE(expiry_result.ok());
    EXPECT_FALSE(fixture.entityExists("expiring-key-mutation"));

    const std::string unavailable_revision = "ak1." + std::string(64, '0');
    const auto outage_result = fixture.entity_service->put(
        {"requester", fixture.tenant_id, unavailable_revision},
        "protected", "unavailable-key-mutation", R"({"write":true})");
    EXPECT_FALSE(outage_result.ok());
    EXPECT_FALSE(fixture.entityExists("unavailable-key-mutation"));
}

TEST(McpHttpApprovalTest, ConcurrentApprovalClaimExecutesOnlyOnce) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    ASSERT_TRUE(fixture.seedEntity());
    const auto operation_id = fixture.queueDelete();
    ASSERT_FALSE(operation_id.empty());
    const auto approver = fixture.approver();
    ASSERT_TRUE(approver.authorized);

    std::promise<void> release;
    const auto start = release.get_future().share();
    auto first = std::async(std::launch::async, [&] {
        start.wait();
        return fixture.approve(operation_id, approver);
    });
    auto second = std::async(std::launch::async, [&] {
        start.wait();
        return fixture.approve(operation_id, approver);
    });
    release.set_value();
    const auto first_result = first.get();
    const auto second_result = second.get();
    const auto executed =
        (first_result.value("status", "") == "executed" ? 1 : 0) +
        (second_result.value("status", "") == "executed" ? 1 : 0);
    EXPECT_EQ(executed, 1);
    EXPECT_FALSE(fixture.entityExists());
}

TEST(McpHttpApprovalTest, ChangedArgumentsOrResourceInvalidateApprovalWithoutMutation) {
    TenantApprovalFixture fixture;
    ASSERT_TRUE(fixture.initialize());
    ASSERT_TRUE(fixture.seedEntity("changed-args"));
    const auto changed_args = fixture.queueDelete("changed-args");
    ASSERT_FALSE(changed_args.empty());
    ASSERT_TRUE(themis::server::McpServerTestAccess::alterPendingBinding(
        *fixture.mcp, changed_args, false));
    const auto approver = fixture.approver();
    ASSERT_TRUE(approver.authorized);
    const auto args_result = fixture.approve(changed_args, approver);
    EXPECT_EQ(args_result["error_code"], "APPROVAL_BINDING_MISMATCH");
    EXPECT_TRUE(fixture.entityExists("changed-args"));

    ASSERT_TRUE(fixture.seedEntity("changed-resource"));
    const auto changed_resource = fixture.queueDelete("changed-resource");
    ASSERT_FALSE(changed_resource.empty());
    ASSERT_TRUE(themis::server::McpServerTestAccess::alterPendingBinding(
        *fixture.mcp, changed_resource, true));
    const auto resource_result = fixture.approve(changed_resource, approver);
    EXPECT_EQ(resource_result["error_code"], "APPROVAL_BINDING_MISMATCH");
    EXPECT_TRUE(fixture.entityExists("changed-resource"));
}

TEST(McpHttpApprovalTest, AuthorizationAuditOmitsRawScopeValues) {
    const auto path = std::filesystem::current_path() / ".test-artifacts" /
        ("themis_auth_audit_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(path);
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
