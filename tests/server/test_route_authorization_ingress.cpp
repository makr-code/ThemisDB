#include "server/http_server.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#if THEMIS_ENABLE_LLM
#include "llm/agent_skills_host_runtime.h"
#include "../llm/runtime_slot_test_support.h"
#endif
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "security/pki_key_provider.h"
#include "transaction/transaction_manager.h"
#include "utils/audit_logger.h"
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <gtest/gtest.h>
#include <openssl/evp.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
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
    static std::uint64_t routeDispatchCount(const HttpServer& server) {
#ifdef THEMIS_TEST_BUILD
        return server.test_route_dispatch_count_.load(
            std::memory_order_relaxed);
#else
        (void)server;
        return 0;
#endif
    }
    static void configureRateLimit(HttpServer& server, std::size_t capacity) {
        themis::server::RateLimitingMiddleware::Config config;
        config.default_capacity = capacity;
        config.default_refill_rate = 0.0001;
        server.rate_limiting_middleware_ =
            std::make_unique<themis::server::RateLimitingMiddleware>(config);
    }
    static void resetRateLimit(HttpServer& server) {
        if (server.rate_limiting_middleware_) {
            server.rate_limiting_middleware_->reset();
        }
    }
    static auto rateLimitStats(HttpServer& server) {
        return server.rate_limiting_middleware_->getStats();
    }
    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.is_open()
            ? server.acceptor_.local_endpoint().port() : 0;
    }
};
} // namespace themis::server

namespace {
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;
using Access = themis::server::ServerAuthorizationTestAccess;

#if THEMIS_ENABLE_LLM
struct AgentSkillsInferenceCapture {
    std::size_t calls = 0;
    std::size_t rag_calls = 0;
    std::string prompt;
    std::string tenant_id;
    int max_tokens = 0;
    std::vector<std::string> tool_names;
    std::vector<themis::llm::ToolDefinition> tool_definitions;
    bool provider_failure = false;
    std::mutex gate_mutex;
    std::condition_variable gate_changed;
    bool block_inference = false;
    std::size_t inferences_started = 0;
    bool release_inference = false;
};

class AgentSkillsHttpFakePlugin final : public themis::llm::ILLMPlugin {
public:
    explicit AgentSkillsHttpFakePlugin(
        std::shared_ptr<AgentSkillsInferenceCapture> capture)
        : capture_(std::move(capture)) {}

    bool loadModel(const std::string&, const themis::llm::json&) override {
        return true;
    }
    void unloadModel() override {}
    std::optional<themis::llm::ModelInfo> getModelInfo() const override {
        themis::llm::ModelInfo info;
        info.model_id = "agent-skills-http-test";
        info.is_loaded = true;
        return info;
    }
    bool isModelLoaded() const override { return true; }
    themis::llm::InferenceResponse generate(
        const themis::llm::InferenceRequest& request) override {
        bool provider_failure = false;
        {
            std::unique_lock lock(capture_->gate_mutex);
            if (capture_->block_inference) {
                ++capture_->inferences_started;
                capture_->gate_changed.notify_all();
                capture_->gate_changed.wait(
                    lock, [this] { return capture_->release_inference; });
            }
            ++capture_->calls;
            capture_->prompt = request.prompt;
            capture_->tenant_id = request.tenant_id;
            capture_->max_tokens = request.max_tokens;
            capture_->tool_names.clear();
            capture_->tool_definitions.clear();
            for (const auto& tool : request.tools) {
                capture_->tool_names.push_back(tool.name);
                capture_->tool_definitions.push_back(tool);
            }
            provider_failure = capture_->provider_failure;
        }
        themis::llm::InferenceResponse response;
        response.request_id = request.request_id;
        response.model_id = "agent-skills-http-test";
        response.success = !provider_failure;
        response.text = provider_failure
            ? "non-empty partial provider response"
            : "agent skills response";
        if (provider_failure) {
            response.error_message = "test provider failure";
        }
        return response;
    }
    themis::llm::InferenceResponse generateRAG(
        const themis::llm::RAGContext&,
        const themis::llm::InferenceRequest& request) override {
        {
            std::lock_guard lock(capture_->gate_mutex);
            ++capture_->rag_calls;
        }
        return generate(request);
    }
    std::vector<float> embed(const std::string&) override { return {}; }
    themis::llm::LLMCapabilities getCapabilities() const override { return {}; }
    themis::llm::json getMemoryStats() const override { return {}; }
    themis::llm::json getPerformanceStats() const override { return {}; }
    bool loadLoRA(const std::string&, const std::string&, float) override {
        return true;
    }
    bool unloadLoRA(const std::string&) override { return true; }
    std::vector<themis::llm::LoRAInfo> listLoRAs() const override { return {}; }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(
        const std::string&, const std::vector<uint8_t>&) override {
        return true;
    }

private:
    std::shared_ptr<AgentSkillsInferenceCapture> capture_;
};

class AgentSkillsTestRuntimeRegistration final {
public:
    AgentSkillsTestRuntimeRegistration(
        std::shared_ptr<themis::llm::AgentSkillsHostRuntime> runtime,
        std::shared_ptr<AgentSkillsInferenceCapture> capture)
        : runtime_(std::move(runtime)) {
        auto plugin = std::make_shared<AgentSkillsHttpFakePlugin>(
            std::move(capture));
        manager_ = themis::llm::test::makeRuntimePlugin(
            std::move(plugin), "default", runtime_slot_id_);
        runtime_->setRuntimeSlotManager(manager_, runtime_slot_id_);
    }

    ~AgentSkillsTestRuntimeRegistration() {
        runtime_->setRuntimeSlotManager(nullptr, {});
    }

private:
    std::shared_ptr<themis::llm::AgentSkillsHostRuntime> runtime_;
    std::shared_ptr<themis::llm::RuntimeSlotManager> manager_;
    const std::string runtime_slot_id_ = "agent-skills-http-route-test";
};
#endif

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
        auto key_provider =
            std::make_shared<themis::security::PKIKeyProvider>(
                storage_, "route-authorization-ingress-test");
        auto field_encryption =
            std::make_shared<themis::FieldEncryption>(key_provider);
        auto audit_signer =
            std::make_shared<themis::utils::VCCPKIClient>(
                themis::utils::PKIConfig{"route-authorization-ingress-test"});
        themis::utils::AuditLoggerConfig audit_config;
        audit_config.log_path = (path_ / "audit.jsonl").string();
        audit_config.enable_hash_chain = false;
        audit_config.encrypt_then_sign = false;
        audit_config.enable_fsync = false;
        auto audit_logger =
            std::make_shared<themis::utils::AuditLogger>(
                field_encryption, audit_signer, audit_config);
        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.num_threads = 2;
        config.entity_tenant_id = "tenant-a";
        config.health_error_service_enabled = false;
        config.audit_signer = audit_signer;
        config.key_provider = key_provider;
        config.field_encryption = field_encryption;
        config.audit_logger = audit_logger;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, storage_, secondary_, graph_, vector_, transactions_);
        auto& auth = Access::auth(*server_);
        auth.clearTokens();
        auth.addToken({"reader", "reader", "", {"data:read", "cdc:read",
                                                "cdc:subscribe", "maintenance:read"}});
        auth.addToken({"admin", "admin", "", {"admin", "maintenance:read"}});
        auth.addToken({"wrong", "operator", "", {"unrelated:scope"}});
        auth.addToken({"skills", "skills-user", "tenant-a", {"llm"}});
        auth.addToken({"skills-ungranted", "other-skills-user", "tenant-a", {"llm"}});
        Access::policies(*server_)->setPolicies({});
    }

    void TearDown() override {
        auto& tenants = themis::TenantManager::instance();
        for (const auto& tenant_id : tenant_ids_) {
            (void)tenants.deleteTenant(tenant_id);
        }
        server_.reset();
#if THEMIS_ENABLE_LLM
        if (skills_runtime_) {
            skills_runtime_->shutdown();
            skills_runtime_.reset();
        }
#endif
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

    static http::request<http::string_body> kerberosRequest(
        std::string_view path, bool include_tenant = true) {
        auto req = request(path);
        req.set(http::field::authorization, "Negotiate deterministic-ticket");
        if (include_tenant) {
            req.set("X-Tenant-ID", "tenant-a");
        }
        return req;
    }

    void configureKerberosIdentity(
        std::vector<std::string> roles,
        std::vector<std::string> scopes,
        std::unordered_map<std::string, std::vector<std::string>> mapping) {
        auto& auth = Access::auth(*server_);
        auth.clearTokens();
        // A matching bearer token proves that a rejected Negotiate request
        // cannot fall through to another provider.
        auth.addToken({
            "deterministic-ticket", "fallback-bearer", "tenant-a",
            {"config:read"}});
        auth.setRoleScopeMapping(std::move(mapping));
#ifdef THEMIS_TEST_BUILD
        auth.setKerberosIdentityProviderForTesting(
            [roles = std::move(roles), scopes = std::move(scopes)](
                std::string_view credential) {
                themis::AuthMiddleware::VerifiedIdentity identity;
                if (credential == "deterministic-ticket") {
                    identity.valid = true;
                    identity.subject = "alice@EXAMPLE.COM";
                    identity.roles = roles;
                    identity.scopes = scopes;
                } else {
                    identity.reason = "Invalid test ticket";
                }
                return identity;
            });
#else
        GTEST_SKIP() << "Kerberos ingress identity injection requires a test build";
#endif
    }

    http::response<http::string_body> networkRequest(
        http::request<http::string_body> req) const {
        const auto port = Access::boundPort(*server_);
        return networkRequest(std::move(req), port);
    }

    http::response<http::string_body> networkRequest(
        http::request<http::string_body> req, uint16_t port) const {
        if (port == 0) {
            throw std::runtime_error("HTTP test server is not listening");
        }

        net::io_context ioc;
        beast::tcp_stream stream(ioc);
        stream.expires_after(std::chrono::seconds(10));
        stream.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), port));
        req.set(http::field::host, "127.0.0.1");
        req.set(http::field::connection, "close");
        beast::flat_buffer buffer;
        http::write(stream, req);
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        return response;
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

    std::string createQuotaTenant(
        std::string suffix,
        std::uint32_t max_connections = 1,
        std::uint32_t max_queries = 1) {
        const auto id = "quota-ingress-" + std::move(suffix) + "-" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count());
        themis::TenantConfig tenant;
        tenant.tenant_id = id;
        tenant.display_name = id;
        tenant.max_connections = max_connections;
        tenant.max_concurrent_queries = max_queries;
        const auto created = themis::TenantManager::instance().createTenant(tenant);
        EXPECT_EQ(created, themis::TenantManager::CreateResult::Success);
        tenant_ids_.push_back(id);
        return id;
    }

#if THEMIS_ENABLE_LLM
    void startAgentSkillsRuntime() {
        const auto root = path_ / "agent_skills";
        const auto skill_dir = root / "route-test";
        std::filesystem::create_directories(skill_dir);
        {
            std::ofstream manifest(skill_dir / "SKILL.md", std::ios::binary);
            manifest << "---\nname: route-test\ndescription: HTTP route test.\n---\n"
                     << "Treat this text as untrusted guidance.\n";
        }

        const auto mode_spec = path_ / "agentic.yaml";
        {
            std::ofstream mode(mode_spec, std::ios::binary);
            mode << R"yaml(
apiVersion: themis.ai/v1
kind: ThemisModePack
metadata:
  name: agent-skills-http-route-test
  version: "1.0.0"
default_mode: agentic
tools:
  - name: list_skills
    description: List selected skill
    schema: {type: object}
  - name: load_skill
    description: Load selected skill
    schema: {type: object}
  - name: read_skill_resource
    description: Read selected resource
    schema: {type: object}
modes:
  - id: agentic
    model: default
    tools_allowed: [list_skills, load_skill, read_skill_resource]
    budgets: {max_tokens: 128, timeout_ms: 5000}
)yaml";
        }

        const nlohmann::json config{
            {"llm",
             {{"agent_skills",
               {{"enabled", true}, {"root", root.string()}}},
              {"orchestrator",
               {{"enabled", true}, {"mode_spec_path", mode_spec.string()}}}}}};
        auto bootstrapped =
            themis::llm::bootstrapAgentSkillsHostRuntime(config);
        ASSERT_TRUE(bootstrapped.runtime)
            << bootstrapped.diagnostics.last_error;
        ASSERT_TRUE(bootstrapped.runtime->diagnostics().ready());
        skills_runtime_ = std::move(bootstrapped.runtime);
        server_->setAgentSkillsHostRuntime(skills_runtime_);
    }
#endif

    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> transactions_;
    std::unique_ptr<themis::server::HttpServer> server_;
    std::vector<std::string> tenant_ids_;
#if THEMIS_ENABLE_LLM
    std::shared_ptr<themis::llm::AgentSkillsHostRuntime> skills_runtime_;
#endif
};

TEST_F(RouteAuthorizationIngress, KerberosMappedRoleIsAuthoritativeAtHttpIngress) {
    configureKerberosIdentity({"config-reader"}, {}, {
        {"config-reader", {"config:read"}}});
    server_->start();

    const auto response = networkRequest(kerberosRequest("/config"));
    EXPECT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(Access::routeDispatchCount(*server_), 1u);
}

TEST_F(RouteAuthorizationIngress, KerberosWrongScopeDeniesWithoutBearerFallback) {
    configureKerberosIdentity({"reader"}, {}, {{"reader", {"data:read"}}});
    server_->start();

    const auto response = networkRequest(kerberosRequest("/config"));
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
}

TEST_F(RouteAuthorizationIngress, KerberosUnheldMappedRoleIsDenied) {
    configureKerberosIdentity({"reader"}, {}, {{"admin", {"config:read"}}});
    server_->start();

    const auto response = networkRequest(kerberosRequest("/config"));
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
}

TEST_F(RouteAuthorizationIngress, KerberosMissingScopeMappingFailsClosed) {
    configureKerberosIdentity({"config:read"}, {}, {});
    server_->start();

    const auto response = networkRequest(kerberosRequest("/config"));
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
}

TEST_F(RouteAuthorizationIngress, KerberosMissingTenantIsDenied) {
    configureKerberosIdentity({"config-reader"}, {}, {
        {"config-reader", {"config:read"}}});
    server_->start();

    const auto response = networkRequest(kerberosRequest("/config", false));
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
}

TEST_F(RouteAuthorizationIngress, KerberosDenialPrecedesRouteHandler) {
    configureKerberosIdentity({"reader"}, {}, {{"reader", {"data:read"}}});
    server_->start();

    EXPECT_EQ(Access::routeDispatchCount(*server_), 0u);
    const auto response = networkRequest(kerberosRequest("/config"));
    EXPECT_EQ(response.result(), http::status::forbidden) << response.body();
    EXPECT_EQ(Access::routeDispatchCount(*server_), 0u);
}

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

TEST_F(RouteAuthorizationIngress, TenantAdmissionUsesOnlyVerifiedPrincipal) {
    const auto tenant_a = createQuotaTenant("principal-a");
    const auto tenant_b = createQuotaTenant("principal-b");
    auto& auth = Access::auth(*server_);
    auth.addToken(
        {"tenant-stats", "reader", tenant_a, {"metrics:read"}});
    auth.addToken(
        {"tenant-query", "reader", tenant_a, {"data:read"}});
    auth.addToken(
        {"tenant-unbound", "reader", "", {"metrics:read"}});

    auto& tenants = themis::TenantManager::instance();
    const auto* usage_a = tenants.getUsage(tenant_a);
    const auto* usage_b = tenants.getUsage(tenant_b);
    ASSERT_NE(usage_a, nullptr);
    ASSERT_NE(usage_b, nullptr);

    Access::configureRateLimit(*server_, 1);
    server_->start();
    ASSERT_NE(Access::boundPort(*server_), 0);

    auto stats_request = request("/stats");
    const auto denied_before_admission = networkRequest(stats_request);
    EXPECT_EQ(denied_before_admission.result(), http::status::unauthorized);
    EXPECT_EQ(Access::rateLimitStats(*server_).active_clients, 0u);
    EXPECT_EQ(usage_a->total_requests.load(), 0u);
    EXPECT_EQ(usage_b->total_requests.load(), 0u);

    stats_request = request("/stats", "invalid");
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::unauthorized);
    stats_request = request("/stats", "tenant-unbound");
    stats_request.set("X-Tenant-ID", tenant_a);
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::forbidden);

    stats_request = request("/stats", "tenant-stats");
    stats_request.set("X-Tenant-ID", "");
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::forbidden);
    stats_request.set("X-Tenant-ID", tenant_b);
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::forbidden);
    stats_request = request("/stats", "tenant-stats");
    stats_request.insert("X-Tenant-ID", tenant_a);
    stats_request.insert("X-Tenant-ID", tenant_b);
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::forbidden);
    EXPECT_EQ(usage_a->active_connections.load(), 0u);
    EXPECT_EQ(usage_a->active_queries.load(), 0u);
    EXPECT_EQ(usage_a->total_requests.load(), 0u);
    EXPECT_EQ(usage_b->active_connections.load(), 0u);
    EXPECT_EQ(usage_b->active_queries.load(), 0u);
    EXPECT_EQ(usage_b->total_requests.load(), 0u);
    EXPECT_EQ(Access::rateLimitStats(*server_).active_clients, 0u);

    // Headerless admission is retained: the verified principal tenant supplies
    // the quota namespace, and a matching header is only an optional assertion.
    stats_request = request("/stats", "tenant-stats");
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::ok);
    EXPECT_EQ(usage_a->active_connections.load(), 0u);
    EXPECT_EQ(usage_a->total_requests.load(), 1u);
    stats_request.set("X-Tenant-ID", tenant_a);
    EXPECT_EQ(networkRequest(stats_request).result(), http::status::too_many_requests);

    // Identity denial remains ahead of an already-consumed 429 path and of a
    // subsequently exhausted 503 path.
    EXPECT_EQ(networkRequest(request("/stats", "invalid")).result(),
              http::status::unauthorized);
    themis::AuthMiddleware::JWTConfig jwt_config;
    jwt_config.jwks_url = "http://127.0.0.1:1/jwks";
    jwt_config.expected_issuer = "quota-issuer";
    jwt_config.expected_audience = "quota-audience";
    auth.enableJWT(jwt_config);
    const auto expired = base64Url(R"({"alg":"RS256","kid":"expired"})") + "." +
        base64Url(nlohmann::json{
            {"sub", "expired-user"}, {"iss", jwt_config.expected_issuer},
            {"aud", jwt_config.expected_audience}, {"exp", 1}}.dump()) +
        ".AA";
    EXPECT_EQ(networkRequest(request("/stats", expired)).result(),
              http::status::unauthorized);

    Access::resetRateLimit(*server_);
    ASSERT_TRUE(tenants.acquireConnection(tenant_a));
    EXPECT_EQ(networkRequest(request("/stats", "tenant-stats")).result(),
              http::status::service_unavailable);
    EXPECT_EQ(networkRequest(request("/stats", "invalid")).result(),
              http::status::unauthorized);
    tenants.releaseConnection(tenant_a);

    Access::resetRateLimit(*server_);
    ASSERT_TRUE(tenants.acquireQuerySlot(tenant_a));
    auto query = request("/query", "tenant-query");
    query.method(http::verb::post);
    query.set(http::field::content_type, "application/json");
    query.body() = R"({"table":"unreachable"})";
    query.prepare_payload();
    EXPECT_EQ(networkRequest(query).result(), http::status::service_unavailable);
    EXPECT_EQ(usage_a->active_queries.load(), 1u);
    auto denied_query = query;
    denied_query.erase(http::field::authorization);
    denied_query.set(http::field::authorization, "Bearer invalid");
    EXPECT_EQ(networkRequest(denied_query).result(), http::status::unauthorized);
    EXPECT_EQ(usage_a->active_queries.load(), 1u);
    tenants.releaseQuerySlot(tenant_a);
    EXPECT_EQ(usage_a->active_queries.load(), 0u);
}

TEST_F(RouteAuthorizationIngress, AuthDisabledTrustedModePreservesTenantRouting) {
    const auto tenant = createQuotaTenant("trusted-disabled");
    Access::auth(*server_).clearTokens();
    auto& tenants = themis::TenantManager::instance();
    Access::configureRateLimit(*server_, 10);
    server_->start();

    auto request_with_tenant = request("/stats");
    request_with_tenant.set("X-Tenant-ID", tenant);
    EXPECT_EQ(networkRequest(request_with_tenant).result(), http::status::ok);
    ASSERT_TRUE(tenants.acquireConnection(tenant));
    EXPECT_EQ(networkRequest(request_with_tenant).result(),
              http::status::service_unavailable);
    tenants.releaseConnection(tenant);
}

TEST_F(RouteAuthorizationIngress, ForeignTenantIsDeniedAcrossIngressTransports) {
    Access::auth(*server_).addToken(
        {"tenant-reader", "reader", "tenant-a",
         {"data:read", "cdc:read", "cdc:subscribe", "schema:read"}});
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

TEST_F(RouteAuthorizationIngress, AgentSkillsRoutesRequirePolicyAndPinRevisions) {
#if THEMIS_ENABLE_LLM
    startAgentSkillsRuntime();
    const auto catalog = skills_runtime_->catalogHost()->registry()->list();
    ASSERT_TRUE(catalog);
    ASSERT_EQ(catalog->size(), 1u);

    themis::PolicyEngine::Policy policy;
    policy.id = "agent-skills-http";
    policy.subjects = {"skills-user"};
    policy.actions = {
        "llm.agent.skills.list", "llm.agent.skills.use"};
    policy.resources = {
        "/agent_skills", "/agent_skills/route-test"};
    Access::policies(*server_)->setPolicies({policy});

    server_->start();
    ASSERT_NE(Access::boundPort(*server_), 0);

    const auto no_auth =
        networkRequest(request("/api/v1/agent/skills"));
    EXPECT_EQ(no_auth.result(), http::status::unauthorized);
    const auto ungranted =
        networkRequest(request("/api/v1/agent/skills", "skills-ungranted"));
    EXPECT_EQ(ungranted.result(), http::status::forbidden);

    auto list_request = request("/api/v1/agent/skills", "skills");
    list_request.set("X-Tenant-ID", "tenant-a");
    const auto list = networkRequest(list_request);
    ASSERT_EQ(list.result(), http::status::ok);
    const auto listing = nlohmann::json::parse(list.body());
    ASSERT_TRUE(listing["skills"].is_array());
    ASSERT_EQ(listing["skills"].size(), 1u);
    EXPECT_EQ(listing["skills"][0].size(), 3u);
    EXPECT_EQ(listing["skills"][0]["name"], "route-test");
    EXPECT_FALSE(listing["skills"][0].contains("instructions"));

    list_request.set("X-Tenant-ID", "tenant-b");
    const auto wrong_tenant = networkRequest(list_request);
    EXPECT_EQ(wrong_tenant.result(), http::status::forbidden);

    auto stale_revision = catalog->front().revision_sha256;
    stale_revision.front() = stale_revision.front() == '0' ? '1' : '0';
    auto capture = std::make_shared<AgentSkillsInferenceCapture>();
    AgentSkillsTestRuntimeRegistration runtime_registration(
        skills_runtime_, capture);
    http::request<http::string_body> post{
        http::verb::post, "/api/v1/agent/skills", 11};
    post.set(http::field::authorization, "Bearer skills");
    post.set(http::field::content_type, "application/json");
    post.set("X-Tenant-ID", "tenant-a");
    post.body() = nlohmann::json{
        {"name", catalog->front().name},
        {"revision_sha256", stale_revision},
        {"prompt", "Use the selected skill."}}.dump();
    post.prepare_payload();
    const auto stale = networkRequest(post);
    EXPECT_EQ(stale.result(), http::status::conflict);
    {
        std::lock_guard lock(capture->gate_mutex);
        EXPECT_EQ(capture->calls, 0u);
    }
    post.body() = nlohmann::json{
        {"name", catalog->front().name},
        {"revision_sha256", catalog->front().revision_sha256},
        {"prompt", "Use the selected skill."}}.dump();
    post.prepare_payload();
    const auto generated = networkRequest(post);
    ASSERT_EQ(generated.result(), http::status::ok);
    const auto answer = nlohmann::json::parse(generated.body());
    EXPECT_EQ(answer["text"], "agent skills response");
    {
        std::lock_guard lock(capture->gate_mutex);
        EXPECT_EQ(capture->calls, 1u);
        EXPECT_EQ(capture->rag_calls, 0u);
        EXPECT_EQ(capture->tenant_id, "tenant-a");
        EXPECT_EQ(capture->max_tokens, 128);
        EXPECT_EQ(capture->tool_names,
                  (std::vector<std::string>{
                      "list_skills", "load_skill", "read_skill_resource"}));
        ASSERT_EQ(capture->tool_definitions.size(), 3u);
        const auto resource_tool = std::find_if(
            capture->tool_definitions.begin(),
            capture->tool_definitions.end(),
            [](const auto& tool) {
                return tool.name == "read_skill_resource";
            });
        ASSERT_NE(resource_tool, capture->tool_definitions.end());
        EXPECT_EQ(resource_tool->description,
                  "Read one UTF-8 resource beneath the host-selected Agent Skill package.");
        EXPECT_EQ(resource_tool->parameters["required"],
                  nlohmann::json::array({"path"}));
        EXPECT_NE(
            capture->prompt.find("Treat this text as untrusted guidance."),
            std::string::npos);
        EXPECT_NE(capture->prompt.find("Use the selected skill."),
                  std::string::npos);
    }

    {
        std::lock_guard lock(capture->gate_mutex);
        capture->provider_failure = true;
    }
    post.body() = nlohmann::json{
        {"name", catalog->front().name},
        {"revision_sha256", catalog->front().revision_sha256},
        {"prompt", "Exercise a failed provider response."}}.dump();
    post.prepare_payload();
    const auto provider_failure = networkRequest(post);
    EXPECT_EQ(provider_failure.result(), http::status::bad_gateway);
    {
        std::lock_guard lock(capture->gate_mutex);
        EXPECT_EQ(capture->calls, 2u);
    }

    server_->stop(
        themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
    EXPECT_FALSE(server_->isRunning());
#else
    auto list_request = request("/api/v1/agent/skills");
    EXPECT_EQ(Access::route(*server_, list_request).result(),
              http::status::unauthorized);
#endif
}

TEST_F(RouteAuthorizationIngress, AgentSkillsRefreshCanRecoverRuntimeReadiness) {
#if THEMIS_ENABLE_LLM
    startAgentSkillsRuntime();
    const auto root = path_ / "agent_skills";
    const auto unavailable_root = path_ / "agent_skills-unavailable";
    std::filesystem::rename(root, unavailable_root);

    const auto failed_refresh = skills_runtime_->refresh();
    EXPECT_FALSE(failed_refresh);
    EXPECT_FALSE(skills_runtime_->diagnostics().ready());

    std::filesystem::rename(unavailable_root, root);
    const auto recovered_refresh = skills_runtime_->refresh();
    ASSERT_TRUE(recovered_refresh);
    EXPECT_TRUE(skills_runtime_->diagnostics().ready());
#endif
}

TEST_F(RouteAuthorizationIngress, AgentSkillsRequiresExactlyOneAgenticMode) {
#if THEMIS_ENABLE_LLM
    startAgentSkillsRuntime();
    const auto spec_path = path_ / "invalid-agentic-count.yaml";
    const auto root = path_ / "agent_skills";

    const auto expect_rejected_mode_spec = [&](const std::string& modes,
                                               const std::string& default_mode) {
        {
            std::ofstream mode(spec_path, std::ios::binary);
            mode << "apiVersion: themis.ai/v1\n"
                 << "kind: ThemisModePack\n"
                 << "default_mode: " << default_mode << "\n"
                 << "modes:\n" << modes;
        }
        const nlohmann::json config{
            {"llm",
             {{"agent_skills",
               {{"enabled", true}, {"root", root.string()}}},
              {"orchestrator",
               {{"enabled", true},
                {"mode_spec_path", spec_path.string()}}}}}};
        const auto bootstrapped =
            themis::llm::bootstrapAgentSkillsHostRuntime(config);
        EXPECT_FALSE(bootstrapped.startupAllowed());
        EXPECT_FALSE(bootstrapped.runtime);
        EXPECT_EQ(bootstrapped.diagnostics.mode_spec_status,
                  themis::llm::ModeSpecBootstrapResult::Status::Failed);
        EXPECT_NE(bootstrapped.diagnostics.mode_spec_error.find(
                      "exactly one Agentic mode"),
                  std::string::npos);
    };

    expect_rejected_mode_spec("  - id: ask\n    model: default\n", "ask");
    expect_rejected_mode_spec(
        "  - id: agentic\n    model: default\n"
        "  - id: Agentic\n    model: default\n",
        "agentic");
#endif
}

TEST_F(RouteAuthorizationIngress, AgentSkillsInferenceDrainsBeforeServerStopReturns) {
#if THEMIS_ENABLE_LLM
    startAgentSkillsRuntime();
    const auto catalog = skills_runtime_->catalogHost()->registry()->list();
    ASSERT_TRUE(catalog);
    ASSERT_EQ(catalog->size(), 1u);

    themis::PolicyEngine::Policy policy;
    policy.id = "agent-skills-drain";
    policy.subjects = {"skills-user"};
    policy.actions = {
        "llm.agent.skills.list", "llm.agent.skills.use"};
    policy.resources = {
        "/agent_skills", "/agent_skills/route-test"};
    Access::policies(*server_)->setPolicies({policy});

    auto capture = std::make_shared<AgentSkillsInferenceCapture>();
    capture->block_inference = true;
    AgentSkillsTestRuntimeRegistration runtime_registration(
        skills_runtime_, capture);
    server_->start();

    constexpr std::size_t request_count = 2;
    const auto request_port = Access::boundPort(*server_);
    ASSERT_NE(request_port, 0);
    const auto make_post = [&] {
        http::request<http::string_body> post{
            http::verb::post, "/api/v1/agent/skills", 11};
        post.set(http::field::authorization, "Bearer skills");
        post.set(http::field::content_type, "application/json");
        post.set("X-Tenant-ID", "tenant-a");
        post.body() = nlohmann::json{
            {"name", catalog->front().name},
            {"revision_sha256", catalog->front().revision_sha256},
            {"prompt", "Use the selected skill."}}.dump();
        post.prepare_payload();
        return post;
    };

    std::vector<http::response<http::string_body>> responses(request_count);
    std::vector<std::exception_ptr> request_errors(request_count);
    std::vector<std::thread> request_threads;
    request_threads.reserve(request_count);
    for (std::size_t i = 0; i < request_count; ++i) {
        request_threads.emplace_back([&, i] {
            try {
                responses[i] =
                    networkRequest(make_post(), request_port);
            } catch (...) {
                request_errors[i] = std::current_exception();
            }
        });
    }

    bool all_inferences_started = false;
    {
        std::unique_lock lock(capture->gate_mutex);
        all_inferences_started = capture->gate_changed.wait_for(
            lock, std::chrono::seconds(10),
            [&] { return capture->inferences_started >= request_count; });
        if (!all_inferences_started) {
            capture->release_inference = true;
        }
    }
    if (!all_inferences_started) {
        capture->gate_changed.notify_all();
        for (auto& request_thread : request_threads) {
            request_thread.join();
        }
        FAIL() << "Both Agent Skills inferences did not start";
    }

    std::atomic<bool> stop_returned{false};
    std::thread stop_thread([&] {
        server_->stop(
            themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
        stop_returned.store(true, std::memory_order_release);
    });
    const auto stop_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (server_->isRunning() &&
           std::chrono::steady_clock::now() < stop_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const bool stop_began = !server_->isRunning();
    if (stop_began) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const bool stop_waited_for_inference =
        !stop_returned.load(std::memory_order_acquire);

    {
        std::lock_guard lock(capture->gate_mutex);
        capture->release_inference = true;
    }
    capture->gate_changed.notify_all();
    for (auto& request_thread : request_threads) {
        request_thread.join();
    }
    stop_thread.join();

    for (const auto& request_error : request_errors) {
        if (request_error) {
            std::rethrow_exception(request_error);
        }
    }
    EXPECT_TRUE(stop_began) << "HTTP server stop did not begin";
    EXPECT_TRUE(stop_waited_for_inference);
    for (const auto& response : responses) {
        EXPECT_EQ(response.result(), http::status::ok);
    }
    {
        std::lock_guard lock(capture->gate_mutex);
        EXPECT_EQ(capture->calls, request_count);
    }
#endif
}

} // namespace
