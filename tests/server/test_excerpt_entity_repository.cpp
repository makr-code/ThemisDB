// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/knowledge_entity.h"
#include "agent_skills/skill_registry.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/auth_middleware.h"
#if defined(THEMIS_ENABLE_LLM)
#include "llm/agent_skills_host_bootstrap.h"
#include "llm/ai_orchestrator.h"
#include "server/tenant_entity_skill_tool_adapter.h"
#include "server/http_server.h"
#endif
#include "server/excerpt_entity_repository.h"
#include "server/excerpt_binding_store.h"
#include "server/excerpt_rights_store.h"
#include "server/excerpt_disclosure_materializer.h"
#include "server/excerpt_draft_store.h"
#include "server/excerpt_publication_store.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"
#include "security/encryption.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <barrier>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#if defined(THEMIS_ENABLE_LLM)
namespace themis::server {
class AgentSkillsHttpTestAccess {
public:
    static auto route(
        HttpServer& server,
        const boost::beast::http::request<
            boost::beast::http::string_body>& request) {
        return server.routeRequest(request);
    }
    static void setAuditLogger(
        HttpServer& server,
        std::shared_ptr<themis::utils::AuditLogger> logger) {
        server.audit_logger_ = std::move(logger);
    }
};
} // namespace themis::server
#endif

namespace {

using themis::excerpt::DomainEntityProfile;
using themis::excerpt::KnowledgeBaseEntity;
using themis::excerpt::KnowledgeEntityDocument;
using themis::excerpt::KnowledgeEntityKind;
using themis::excerpt::KnowledgeEntityReference;
using themis::excerpt::PersonalEntityProfile;
using themis::excerpt::DisclosureIdentity;
using themis::excerpt::SnapshotSourceProvider;
using themis::excerpt::SourceRevision;
using themis::excerpt::SourceRightsDecision;
using themis::excerpt::SourceRightsSnapshot;
using themis::excerpt::EntitySourceBinding;
using themis::excerpt::EntitySourceBindingState;
using themis::excerpt::DisclosureRevalidationRequest;
using themis::excerpt::DisclosureRevalidationStatus;
using themis::excerpt::SourceBindingDisclosureRevalidator;
using themis::excerpt::SourceRightsObservation;
using themis::excerpt::ExcerptDraft;
using themis::excerpt::ExcerptEntry;
using themis::excerpt::ExcerptEntryKind;
using themis::excerpt::SourceLocator;
using themis::excerpt::SynthesisDraft;
using themis::excerpt::SynthesisClaim;
using themis::excerpt::ExcerptRevisionReference;
using themis::server::TenantEntityOperationService;
using themis::server::TrustedExcerptEntityRepository;
using themis::server::ExcerptBindingStore;
using themis::server::ExcerptRightsStore;
using themis::server::ExcerptDisclosureMaterializer;
using themis::server::ExcerptDraftStore;
using themis::server::SynthesisDraftStore;
using themis::server::ExcerptPublicationStore;
using themis::server::PublicationArtifactKind;
using themis::TransactionManager;

#if defined(THEMIS_ENABLE_LLM)
class TenantReadSkillPlugin final : public themis::llm::ILLMPlugin {
public:
    bool loadModel(const std::string&, const nlohmann::json&) override { return true; }
    void unloadModel() override {}
    std::optional<themis::llm::ModelInfo> getModelInfo() const override {
        return std::nullopt;
    }
    bool isModelLoaded() const override { return true; }
    themis::llm::InferenceResponse generate(
        const themis::llm::InferenceRequest&) override {
        themis::llm::InferenceResponse response;
        response.success = true;
        response.text =
            R"({"name":"read_tenant_entity","arguments":{"collection":"excerpt_61","primary_key":"one"}})";
        return response;
    }
    themis::llm::InferenceResponse generateRAG(
        const themis::llm::RAGContext&,
        const themis::llm::InferenceRequest& request) override {
        return generate(request);
    }
    std::vector<float> embed(const std::string&) override { return {}; }
    themis::llm::LLMCapabilities getCapabilities() const override { return {}; }
    nlohmann::json getMemoryStats() const override { return {}; }
    nlohmann::json getPerformanceStats() const override { return {}; }
    bool loadLoRA(const std::string&, const std::string&, float) override { return true; }
    bool unloadLoRA(const std::string&) override { return true; }
    std::vector<themis::llm::LoRAInfo> listLoRAs() const override { return {}; }
    std::vector<uint8_t> exportLoRA(const std::string&) override { return {}; }
    bool importLoRA(const std::string&, const std::vector<uint8_t>&) override {
        return true;
    }
};

class RecordingAgentSkillsAuditLogger final : public themis::utils::AuditLogger {
public:
    void logEvent(const nlohmann::json& event) override {
        events.push_back(event);
    }

    std::vector<nlohmann::json> events;
};
#endif

KnowledgeEntityDocument makeDomainDocument(
    std::string tenant,
    std::string entity_id) {
    KnowledgeBaseEntity base;
    base.schema_version = 1;
    base.knowledge_entity_id = std::move(entity_id);
    base.kind = KnowledgeEntityKind::Domain;
    base.tenant_id = std::move(tenant);
    base.workspace_id = "workspace-1";
    base.owner_ref = "owner-1";
    base.policy_ref = "policy-1";
    base.revision = 1;
    base.created_at_ms = 100;
    base.updated_at_ms = 100;

    DomainEntityProfile profile;
    profile.schema_version = 1;
    profile.knowledge_entity_ref = {
        base.tenant_id, base.knowledge_entity_id};
    profile.profile_revision = 1;
    profile.domain_ref = "domain-1";
    profile.scope = "Initial scope";
    return {std::move(base), std::move(profile)};
}

KnowledgeEntityDocument makePersonalDocument(
    std::string tenant,
    std::string entity_id) {
    KnowledgeBaseEntity base;
    base.schema_version = 1;
    base.knowledge_entity_id = std::move(entity_id);
    base.kind = KnowledgeEntityKind::Personal;
    base.tenant_id = std::move(tenant);
    base.workspace_id = "workspace-1";
    base.owner_ref = "owner-1";
    base.policy_ref = "policy-1";
    base.revision = 1;
    base.created_at_ms = 100;
    base.updated_at_ms = 100;

    PersonalEntityProfile profile;
    profile.schema_version = 1;
    profile.knowledge_entity_ref = {
        base.tenant_id, base.knowledge_entity_id};
    profile.profile_revision = 1;
    profile.subject_ref = "subject-1";
    profile.scope = "Personal scope";
    return {std::move(base), std::move(profile)};
}

class ExcerptEntityRepositoryTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto nonce = std::chrono::steady_clock::now()
            .time_since_epoch().count();
        tenant_id_ = "excerpt-repository-" + std::to_string(nonce);
        path_ = std::filesystem::temp_directory_path() /
            ("themis-" + tenant_id_);
        std::error_code error;
        std::filesystem::create_directories(path_, error);
        ASSERT_FALSE(error);

        themis::TenantConfig tenant;
        tenant.tenant_id = tenant_id_;
        tenant.display_name = tenant_id_;
        ASSERT_EQ(tenants_.createTenant(tenant),
                  themis::TenantManager::CreateResult::Success);
        tenant_created_ = true;

        auth_ = std::make_shared<themis::AuthMiddleware>();
        themis::AuthMiddleware::TokenConfig token;
        token.token = "excerpt-repository-test-token";
        token.user_id = "excerpt-user";
        token.tenant_id = tenant_id_;
        token.scopes = {"data:read", "data:write"};
        auth_->addToken(token);
        auth_->enableApiKeyAuth();
        const auto authorization = auth_->authorize(token.token, "data:write");
        ASSERT_TRUE(authorization.authorized);
        ASSERT_FALSE(authorization.credential_revision_handle.empty());
        identity_ = {
            authorization.user_id,
            authorization.tenant_id,
            authorization.credential_revision_handle};

        ASSERT_TRUE(openDatabase());
        operations_ = std::make_shared<TenantEntityOperationService>(
            transactions_, auth_, &policies_, &tenants_);
        repository_ =
            std::make_unique<TrustedExcerptEntityRepository>(*operations_);
        bindings_ = std::make_unique<ExcerptBindingStore>(*operations_);
    }

    void TearDown() override {
        closeDatabase();
        if (other_tenant_created_) {
            (void)tenants_.deleteTenant(tenant_id_ + "-other");
        }
        if (tenant_created_) {
            (void)tenants_.deleteTenant(tenant_id_);
        }
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    bool openDatabase() {
        themis::RocksDBWrapper::Config config;
        config.db_path = (path_ / "db").string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        if (!db_->open()) {
            return false;
        }
        secondary_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*db_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*db_);
        transactions_ = std::make_shared<TransactionManager>(
            *db_, *secondary_, *graph_, *vector_);
        return true;
    }

    void closeDatabase() {
        repository_.reset();
        bindings_.reset();
        operations_.reset();
        transactions_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (db_) {
            (void)db_->close();
        }
        db_.reset();
    }

    void grantEntity(const std::string& entity_id) {
        const auto collection = "excerpt_" + [&] {
            constexpr char hex[] = "0123456789abcdef";
            std::string encoded;
            for (const unsigned char ch : entity_id) {
                encoded.push_back(hex[ch >> 4]);
                encoded.push_back(hex[ch & 0x0f]);
            }
            return encoded;
        }();
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                tenant_id_, collection);
        ASSERT_TRUE(resource);
        themis::PolicyEngine::Policy policy;
        policy.id = "excerpt-repository-policy";
        policy.name = policy.id;
        policy.subjects = {"excerpt-user"};
        policy.actions = {"read", "write"};
        policy.resources = {*resource};
        policies_.setPolicies({std::move(policy)});
    }

    void grantBindings() {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                tenant_id_, "excerpt_source_bindings");
        ASSERT_TRUE(resource);
        themis::PolicyEngine::Policy policy;
        policy.id = "excerpt-binding-policy";
        policy.name = policy.id;
        policy.subjects = {"excerpt-user"};
        policy.actions = {"read", "write"};
        policy.resources = {*resource};
        policies_.setPolicies({std::move(policy)});
    }

    std::filesystem::path path_;
    std::string tenant_id_;
    bool tenant_created_ = false;
    bool other_tenant_created_ = false;
    themis::TenantManager& tenants_ = themis::TenantManager::instance();
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<TransactionManager> transactions_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    themis::PolicyEngine policies_;
    TenantEntityOperationService::Identity identity_;
    std::shared_ptr<TenantEntityOperationService> operations_;
    std::unique_ptr<TrustedExcerptEntityRepository> repository_;
    std::unique_ptr<ExcerptBindingStore> bindings_;
};

TEST_F(ExcerptEntityRepositoryTest, TenantEntityReadReturnsFoundMissingAndEnforcesLimit) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"value"})").ok());
    const auto found = operations_->read(identity_, "excerpt_61", "one", 1024);
    ASSERT_TRUE(found.ok());
    ASSERT_TRUE(found.entity_json);
    EXPECT_EQ(nlohmann::json::parse(*found.entity_json)["name"], "value");
    const auto exact = operations_->read(
        identity_, "excerpt_61", "one", found.entity_json->size());
    ASSERT_TRUE(exact.ok());
    EXPECT_EQ(exact.entity_json, found.entity_json);
    const auto below = operations_->read(
        identity_, "excerpt_61", "one", found.entity_json->size() - 1);
    EXPECT_EQ(below.failure, TenantEntityOperationService::Failure::ResultTooLarge);
    EXPECT_FALSE(below.entity_json);

    const auto missing = operations_->read(identity_, "excerpt_61", "missing", 1024);
    ASSERT_TRUE(missing.ok());
    EXPECT_FALSE(missing.entity_json);
    const auto too_large = operations_->read(identity_, "excerpt_61", "one", 1);
    EXPECT_EQ(too_large.failure, TenantEntityOperationService::Failure::ResultTooLarge);
    EXPECT_FALSE(too_large.entity_json);
    EXPECT_EQ(operations_->read(identity_, "excerpt_61", "one", 0).failure,
              TenantEntityOperationService::Failure::InvalidInput);
    EXPECT_EQ(operations_->read(identity_, "excerpt_61", "bad:key", 1024).failure,
              TenantEntityOperationService::Failure::InvalidInput);
}

TEST_F(ExcerptEntityRepositoryTest, TenantEntityReadRequiresExactLiveAuthorization) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"secret"})").ok());
    EXPECT_EQ(operations_->read(identity_, "excerpt_62", "one", 1024).failure,
              TenantEntityOperationService::Failure::AuthorizationDenied);
    auto other_principal = identity_;
    other_principal.principal = "other-user";
    EXPECT_EQ(operations_->read(other_principal, "excerpt_61", "one", 1024).failure,
              TenantEntityOperationService::Failure::AuthorizationDenied);

    themis::AuthMiddleware::TokenConfig token;
    token.token = "read-test-without-scope";
    token.user_id = identity_.principal;
    token.tenant_id = tenant_id_;
    token.scopes = {"data:write"};
    auth_->addToken(token);
    const auto write_only = auth_->authorize(token.token, "data:write");
    ASSERT_TRUE(write_only.authorized);
    auto no_read_scope = identity_;
    no_read_scope.credential_revision_handle = write_only.credential_revision_handle;
    EXPECT_EQ(operations_->read(no_read_scope, "excerpt_61", "one", 1024).failure,
              TenantEntityOperationService::Failure::AuthorizationDenied);

    auth_->removeToken("excerpt-repository-test-token");
    const auto revoked = operations_->read(identity_, "excerpt_61", "one", 1024);
    EXPECT_EQ(revoked.failure, TenantEntityOperationService::Failure::AuthorizationDenied);
    EXPECT_FALSE(revoked.entity_json);
}

TEST_F(ExcerptEntityRepositoryTest, ReadPublicationLeaseRejectsChangedAuthorization) {
    grantEntity("a");
    TenantEntityOperationService::Result failure;
    const auto snapshot = operations_->prepareReadAuthorization(
        identity_, "excerpt_61", failure);
    ASSERT_TRUE(snapshot) << failure.message;

    policies_.setPolicies({});
    EXPECT_FALSE(operations_->acquireReadPublicationLease(*snapshot));

    grantEntity("a");
    const auto second = operations_->prepareReadAuthorization(
        identity_, "excerpt_61", failure);
    ASSERT_TRUE(second) << failure.message;
    EXPECT_TRUE(operations_->acquireReadPublicationLease(*second));
}

TEST_F(ExcerptEntityRepositoryTest, TenantEntityReadDoesNotTreatCorruptionAsAbsence) {
    grantEntity("a");
    ASSERT_TRUE(db_->put("rel:tenant:" + tenant_id_ + ":excerpt_61:corrupt", "not-json"));
    const auto direct_id = transactions_->beginTransaction(tenant_id_);
    auto direct = transactions_->getTransaction(direct_id);
    ASSERT_NE(direct, nullptr);
    const auto direct_read =
        direct->readEntityJsonChecked("excerpt_61", "corrupt", 1024);
    ASSERT_FALSE(direct_read);
    const auto expected_diagnostic = direct_read.error().message();
    ASSERT_TRUE(transactions_->rollbackTransaction(direct_id));
    const auto corrupt = operations_->read(identity_, "excerpt_61", "corrupt", 1024);
    EXPECT_EQ(corrupt.failure, TenantEntityOperationService::Failure::TransactionFailure);
    EXPECT_EQ(corrupt.message, expected_diagnostic);
    EXPECT_FALSE(corrupt.entity_json);
    policies_.setPolicies({});
    const auto denied = operations_->read(identity_, "excerpt_61", "corrupt", 1024);
    EXPECT_EQ(denied.failure, TenantEntityOperationService::Failure::AuthorizationDenied);
    EXPECT_FALSE(denied.entity_json);
}

TEST_F(ExcerptEntityRepositoryTest, TenantEntityReadIsolatesTenantAndChecksCredentialBinding) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"secret"})").ok());
    const auto other_id = tenant_id_ + "-other";
    themis::TenantConfig tenant;
    tenant.tenant_id = other_id;
    tenant.display_name = other_id;
    ASSERT_EQ(tenants_.createTenant(tenant), themis::TenantManager::CreateResult::Success);
    other_tenant_created_ = true;
    const auto resource = themis::PolicyEngine::canonicalTenantCollectionResource(
        other_id, "excerpt_61");
    ASSERT_TRUE(resource);
    themis::PolicyEngine::Policy policy;
    policy.id = "other-tenant-read";
    policy.name = policy.id;
    policy.subjects = {identity_.principal};
    policy.actions = {"read"};
    policy.resources = {*resource};
    policies_.setPolicies({std::move(policy)});

    auto other_identity = identity_;
    other_identity.tenant_id = other_id;
    EXPECT_EQ(operations_->read(other_identity, "excerpt_61", "one", 1024).failure,
              TenantEntityOperationService::Failure::AuthorizationDenied);
    themis::AuthMiddleware::TokenConfig token;
    token.token = "other-tenant-read-token";
    token.user_id = other_identity.principal;
    token.tenant_id = other_id;
    token.scopes = {"data:read"};
    auth_->addToken(token);
    const auto authenticated = auth_->authorize(token.token, "data:read");
    ASSERT_TRUE(authenticated.authorized);
    other_identity.credential_revision_handle = authenticated.credential_revision_handle;
    const auto isolated = operations_->read(other_identity, "excerpt_61", "one", 1024);
    ASSERT_TRUE(isolated.ok());
    EXPECT_FALSE(isolated.entity_json);
    ASSERT_TRUE(tenants_.setTenantEnabled(other_id, false));
    EXPECT_EQ(operations_->read(other_identity, "excerpt_61", "one", 1024).failure,
              TenantEntityOperationService::Failure::TenantUnavailable);
}

#if defined(THEMIS_ENABLE_LLM)
TEST_F(ExcerptEntityRepositoryTest, DelegatedSkillReadUsesFixedIdentityAndBudgets) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"secret"})").ok());
    themis::llm::ToolRegistry tools;
    registerTenantEntityReadSkillTool(
        tools, operations_, identity_, 1024,
        [](std::string_view, std::string_view, const themis::llm::SkillPermission&) {
            return true;
        });
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(resource);
    auto delegation = themis::llm::SkillDelegationContext::createRoot(
        identity_.principal, identity_.tenant_id,
        themis::llm::SkillPermissionSet{
            {"tool.invoke", "read_tenant_entity"},
            {"entity.read", *resource}},
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{4, 4, 4096},
        [](std::string_view principal, std::string_view tenant,
           const themis::llm::SkillPermission&) {
            return principal == "excerpt-user" && !tenant.empty();
        });
    ASSERT_TRUE(delegation);
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.tools_allowed = {"read_tenant_entity"};

    const auto found = tools.invokeTool(
        "read_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "one"}}, mode, *delegation);
    ASSERT_TRUE(found.contains("entity"));
    EXPECT_TRUE(found["found"]);
    EXPECT_EQ(nlohmann::json::parse(found["entity"].get<std::string>())["name"],
              "secret");
    const auto missing = tools.invokeTool(
        "read_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "missing"}}, mode, *delegation);
    EXPECT_FALSE(missing["found"]);

    const auto injection = tools.invokeTool(
        "read_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "one"},
         {"tenant_id", tenant_id_ + "-other"}},
        mode, *delegation);
    EXPECT_TRUE(injection.contains("error"));
    EXPECT_EQ(tools.invokeTool(
                  "read_tenant_entity",
                  {{"collection", "excerpt_61"}, {"primary_key", "one"}},
                  mode, *delegation)["found"],
              true);
}

TEST_F(ExcerptEntityRepositoryTest, DelegatedSkillDescriptionReturnsShapeWithoutValues) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(
        identity_, "excerpt_61", "one",
        R"({"name":"ENC[DEK:v1]:ciphertext","count":3,"active":true})").ok());
    themis::llm::ToolRegistry tools;
    registerTenantEntityDescriptionSkillTool(
        tools, operations_, identity_, 1024,
        [](std::string_view, std::string_view,
           const themis::llm::SkillPermission&) { return true; });
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(resource);
    auto delegation = themis::llm::SkillDelegationContext::createRoot(
        identity_.principal, identity_.tenant_id,
        themis::llm::SkillPermissionSet{
            {"tool.invoke", "describe_tenant_entity"},
            {"entity.read", *resource}},
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{1, 1, 4096},
        [](std::string_view, std::string_view,
           const themis::llm::SkillPermission&) { return true; });
    ASSERT_TRUE(delegation);
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.tools_allowed = {"describe_tenant_entity"};
    const auto result = tools.invokeTool(
        "describe_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "one"}},
        mode, *delegation);
    ASSERT_TRUE(result["found"]);
    EXPECT_EQ(result["fields"].size(), 3u);
    const auto dumped = result.dump();
    EXPECT_EQ(dumped.find("ENC[DEK:v1]:ciphertext"), std::string::npos);
    EXPECT_EQ(dumped.find("ciphertext"), std::string::npos);
}

TEST_F(ExcerptEntityRepositoryTest, DelegatedCollectionSchemaIsTenantBoundAndValueFree) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(
        identity_, "excerpt_61", "one",
        R"({"name":"ENC[DEK:v1]:ciphertext","count":3})").ok());
    ASSERT_TRUE(operations_->put(
        identity_, "excerpt_61", "two",
        R"({"name":"other","active":true})").ok());
    themis::llm::ToolRegistry tools;
    registerTenantCollectionDescriptionSkillTool(
        tools, db_, identity_, "excerpt_61", 1024,
        [](std::string_view, std::string_view,
           const themis::llm::SkillPermission&) { return true; });
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(resource);
    auto delegation = themis::llm::SkillDelegationContext::createRoot(
        identity_.principal, identity_.tenant_id,
        themis::llm::SkillPermissionSet{
            {"tool.invoke", "describe_tenant_collection"},
            {"entity.read", *resource}},
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{1, 128, 1'000'000},
        [](std::string_view, std::string_view,
           const themis::llm::SkillPermission&) { return true; });
    ASSERT_TRUE(delegation);
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.tools_allowed = {"describe_tenant_collection"};
    const auto result = tools.invokeTool(
        "describe_tenant_collection", nlohmann::json::object(), mode,
        *delegation);
    ASSERT_FALSE(result.contains("error")) << result.dump();
    EXPECT_EQ(result["entities_sampled"], 2);
    ASSERT_EQ(result["fields"].size(), 3u);
    const auto dumped = result.dump();
    EXPECT_EQ(dumped.find("ENC[DEK:v1]:ciphertext"), std::string::npos);
    EXPECT_EQ(dumped.find("ciphertext"), std::string::npos);
    EXPECT_EQ(dumped.find("other"), std::string::npos);
}

TEST_F(ExcerptEntityRepositoryTest, DelegatedSkillReadChargesContentBudget) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"secret"})").ok());
    themis::llm::ToolRegistry tools;
    registerTenantEntityReadSkillTool(
        tools, operations_, identity_, 1024,
        [](std::string_view, std::string_view, const themis::llm::SkillPermission&) {
            return true;
        });
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(resource);
    auto delegation = themis::llm::SkillDelegationContext::createRoot(
        identity_.principal, identity_.tenant_id,
        themis::llm::SkillPermissionSet{
            {"tool.invoke", "read_tenant_entity"},
            {"entity.read", *resource}},
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{1, 1, 1},
        [](std::string_view, std::string_view, const themis::llm::SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(delegation);
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.tools_allowed = {"read_tenant_entity"};
    const auto denied = tools.invokeTool(
        "read_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "one"}}, mode, *delegation);
    EXPECT_TRUE(denied.contains("error"));
    EXPECT_EQ(static_cast<themis::errors::ErrorCode>(
                  denied["error_code"].get<int>()),
              themis::errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
}

TEST_F(ExcerptEntityRepositoryTest, DelegatedSkillReadRejectsWrongIdentityAndOversize) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"secret"})").ok());
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(resource);
    themis::llm::ToolRegistry tools;
    registerTenantEntityReadSkillTool(
        tools, operations_, identity_, 1,
        [](std::string_view, std::string_view, const themis::llm::SkillPermission&) {
            return true;
        });
    auto identity_mismatch = themis::llm::SkillDelegationContext::createRoot(
        "other-principal", identity_.tenant_id,
        themis::llm::SkillPermissionSet{
            {"tool.invoke", "read_tenant_entity"},
            {"entity.read", *resource}},
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{1, 1, 1024},
        [](std::string_view, std::string_view, const themis::llm::SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(identity_mismatch);
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.tools_allowed = {"read_tenant_entity"};
    const auto denied = tools.invokeTool(
        "read_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "one"}},
        mode, *identity_mismatch);
    EXPECT_EQ(static_cast<themis::errors::ErrorCode>(
                  denied["error_code"].get<int>()),
              themis::errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);

    auto matching = themis::llm::SkillDelegationContext::createRoot(
        identity_.principal, identity_.tenant_id,
        themis::llm::SkillPermissionSet{
            {"tool.invoke", "read_tenant_entity"},
            {"entity.read", *resource}},
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{1, 1, 1024},
        [](std::string_view, std::string_view, const themis::llm::SkillPermission&) {
            return true;
        });
    ASSERT_TRUE(matching);
    const auto oversized = tools.invokeTool(
        "read_tenant_entity",
        {{"collection", "excerpt_61"}, {"primary_key", "one"}},
        mode, *matching);
    EXPECT_EQ(static_cast<themis::errors::ErrorCode>(
                  oversized["error_code"].get<int>()),
              themis::errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
}

TEST_F(ExcerptEntityRepositoryTest, SelectedSkillExecutionReadsOneBoundEntity) {
    grantEntity("a");
    ASSERT_TRUE(operations_->put(identity_, "excerpt_61", "one", R"({"name":"secret"})").ok());
    const auto roots = path_ / "skills";
    const auto package = roots / "entity-reader";
    ASSERT_TRUE(std::filesystem::create_directories(package));
    {
        std::ofstream manifest(package / "SKILL.md", std::ios::binary);
        ASSERT_TRUE(manifest);
        manifest << "---\nname: entity-reader\n"
                    "description: Read one permitted entity.\n"
                    "---\nRead the requested permitted entity.\n";
    }
    auto registry = std::make_shared<themis::llm::SkillRegistry>(
        themis::llm::SkillRegistryOptions{.roots = {roots}});
    ASSERT_TRUE(registry->refresh());
    auto descriptors = registry->list();
    ASSERT_TRUE(descriptors);
    ASSERT_EQ(descriptors->size(), 1u);
    themis::llm::SkillSelectionIssuer issuer(registry);
    themis::llm::SkillSelectionRequest request;
    request.package_root = package;
    request.name = "entity-reader";
    request.manifest_revision_sha256 = descriptors->front().revision_sha256;
    request.authenticated_principal = identity_.principal;
    request.tenant = identity_.tenant_id;
    request.resolved_mode = "skill";
    request.policy_decision =
        themis::llm::SkillSelectionPolicyDecision::Allow;
    request.evaluated_at = std::chrono::steady_clock::now();
    const auto selection = issuer.issue(request);
    ASSERT_TRUE(selection);

    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(resource);
    const themis::llm::SkillPermissionSet permissions{
        {"tool.invoke", "load_skill"},
        {"skill.read", "entity-reader"},
        {"tool.invoke", "read_tenant_entity"},
        {"tool.invoke", "describe_tenant_entity"},
        {"tool.invoke", "describe_tenant_collection"},
        {"entity.read", *resource}};
    const themis::llm::SkillDelegationContext::PermissionAuthorizer authorize =
        [](std::string_view principal, std::string_view tenant,
           const themis::llm::SkillPermission&) {
            return principal == "excerpt-user" && !tenant.empty();
        };
    const auto delegation = themis::llm::SkillDelegationContext::createRoot(
        identity_.principal, identity_.tenant_id, permissions,
        themis::llm::SkillDelegationContext::Clock::now() +
            std::chrono::minutes(1),
        themis::llm::SkillBudgetLimits{4, 4, 4096}, authorize);
    ASSERT_TRUE(delegation);
    themis::llm::ModePack pack;
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.mode_id = themis::llm::ModeId::Agentic;
    mode.tools_allowed = {"load_skill", "read_tenant_entity"};
    mode.tools_allowed.push_back("describe_tenant_entity");
    mode.tools_allowed.push_back("describe_tenant_collection");
    mode.budgets.max_tokens = 512;
    pack.modes = {std::move(mode)};

    auto execution = createTenantEntitySelectedSkillExecution(
        pack, issuer, *selection,
        std::make_shared<themis::llm::SkillDelegationContext>(*delegation),
        authorize, std::make_shared<TenantReadSkillPlugin>(), operations_,
        identity_, 1024, "excerpt_61", db_);
    ASSERT_TRUE(execution);
    const auto result = (*execution)->run("Read entity one");
    ASSERT_TRUE(result.success) << result.error;
    ASSERT_EQ(result.metadata.tool_calls_made,
              std::vector<std::string>{"read_tenant_entity"});
    const auto payload = nlohmann::json::parse(result.text);
    ASSERT_TRUE(payload["found"]);
    EXPECT_EQ(nlohmann::json::parse(payload["entity"].get<std::string>())["name"],
              "secret");
}

TEST_F(ExcerptEntityRepositoryTest, HttpRouteRequiresExplicitPolicyAndExecutesBoundRead) {
    grantEntity("a");
    constexpr std::string_view ciphertext =
        "ENC[DEK:v1]:base64-secret-ciphertext";
    ASSERT_TRUE(operations_->put(
        identity_, "excerpt_61", "one",
        R"({"name":"ENC[DEK:v1]:base64-secret-ciphertext"})").ok());
    const auto roots = path_ / "http-skills";
    const auto package = roots / "entity-reader";
    ASSERT_TRUE(std::filesystem::create_directories(package));
    {
        std::ofstream manifest(package / "SKILL.md", std::ios::binary);
        ASSERT_TRUE(manifest);
        manifest << "---\nname: entity-reader\n"
                    "description: Read one permitted entity.\n"
                    "---\nRead the requested permitted entity.\n";
    }
    auto catalog_result = themis::llm::bootstrapAgentSkillsHost(
        {{"llm", {{"agent_skills", {
            {"enabled", true},
            {"root", roots.string()},
            {"http_execution_enabled", true},
            {"http_governance_key_id", "agent-skills-governance-test"}
        }}}}});
    ASSERT_TRUE(catalog_result.startupAllowed());
    ASSERT_TRUE(catalog_result.host);

    themis::llm::ModePack pack;
    themis::llm::ModeSpec mode;
    mode.id = "skill";
    mode.mode_id = themis::llm::ModeId::Agentic;
    mode.tools_allowed = {"load_skill", "read_tenant_entity"};
    mode.tools_allowed.push_back("describe_tenant_entity");
    mode.tools_allowed.push_back("describe_tenant_collection");
    mode.budgets.max_tokens = 512;
    mode.budgets.timeout_ms = 5000;
    pack.modes = {std::move(mode)};

    themis::server::HttpServer::Config config;
    config.host = "127.0.0.1";
    config.health_error_service_enabled = false;
    themis::server::HttpServer server(
        config, db_, secondary_, graph_, vector_, transactions_);
    auto audit = std::make_shared<RecordingAgentSkillsAuditLogger>();
    themis::server::AgentSkillsHttpTestAccess::setAuditLogger(server, audit);
    auto auth = server.getAuthMiddleware();
    ASSERT_TRUE(auth);
    themis::AuthMiddleware::TokenConfig token;
    token.token = "agent-skills-http-token";
    token.user_id = identity_.principal;
    token.tenant_id = tenant_id_;
    token.scopes = {"llm.skills.execute", "data:read",
                    "llm.skills.audit.write"};
    auth->addToken(token);
    auth->enableApiKeyAuth();
    ASSERT_TRUE(auth->authorize(token.token, "llm.skills.execute").authorized);
    ASSERT_TRUE(auth->authorize(token.token, "data:read").authorized);
    ASSERT_TRUE(auth->authorize(
        token.token, "llm.skills.audit.write").authorized);
    const auto route_resource = "/api/v1/llm/skills/execute";
    const auto collection_resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_61");
    ASSERT_TRUE(collection_resource);
    themis::PolicyEngine::Policy route_policy;
    route_policy.id = "agent-skills-route";
    route_policy.name = route_policy.id;
    route_policy.subjects = {identity_.principal};
    route_policy.actions = {"skills.execute"};
    route_policy.resources = {route_resource};
    themis::PolicyEngine::Policy collection_policy;
    collection_policy.id = "agent-skills-collection";
    collection_policy.name = collection_policy.id;
    collection_policy.subjects = {identity_.principal};
    collection_policy.actions = {"read"};
    collection_policy.resources = {*collection_resource};
    const auto governance_resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "__agent_skill_runs");
    ASSERT_TRUE(governance_resource);
    themis::PolicyEngine::Policy governance_policy;
    governance_policy.id = "agent-skills-governance";
    governance_policy.name = governance_policy.id;
    governance_policy.subjects = {identity_.principal};
    governance_policy.actions = {"write"};
    governance_policy.resources = {*governance_resource};
    server.getPolicyEngine()->setPolicies(
        {route_policy, collection_policy, governance_policy});
    const auto route_decision =
        server.getPolicyEngine()->authorizeWithEmptyPolicyDefault(
            identity_.principal, "skills.execute", route_resource,
            std::nullopt, std::nullopt, false, true);
    ASSERT_TRUE(route_decision.allowed);
    const auto grant = server.getPolicyEngine()->authorizeTenantCollection(
        identity_.principal, tenant_id_, "excerpt_61", "read");
    ASSERT_TRUE(grant.allowed);
    const auto authenticated = auth->authorize(token.token, "llm.skills.execute");
    ASSERT_TRUE(authenticated.authorized);
    ASSERT_FALSE(authenticated.credential_revision_handle.empty());
    auto server_operations =
        std::make_shared<themis::server::TenantEntityOperationService>(
            transactions_, auth, server.getPolicyEngine(), &tenants_);
    const auto direct_read = server_operations->read(
        {authenticated.user_id, authenticated.tenant_id,
         authenticated.credential_revision_handle},
        "excerpt_61", "one", 1024);
    ASSERT_TRUE(direct_read.ok()) << direct_read.message;
    ASSERT_NE(server.getKeyProvider(), nullptr);
    server.getKeyProvider()->createKeyFromBytes(
        "agent-skills-governance-test",
        std::vector<std::uint8_t>(32, 0x5a));
    server.setTenantEntityOperationService(server_operations);
    EXPECT_THROW(
        server.setAgentSkillsExecutionHost(
            catalog_result.host, pack,
            []() -> std::shared_ptr<themis::llm::ILLMPlugin> {
                return std::make_shared<TenantReadSkillPlugin>();
            },
            1024, "missing-agent-skills-governance-key"),
        std::invalid_argument);
    server.setAgentSkillsExecutionHost(
        catalog_result.host, pack,
        []() -> std::shared_ptr<themis::llm::ILLMPlugin> {
            return std::make_shared<TenantReadSkillPlugin>();
        },
        1024, "agent-skills-governance-test");

    boost::beast::http::request<boost::beast::http::string_body> request;
    request.method(boost::beast::http::verb::post);
    request.target(route_resource);
    request.set(boost::beast::http::field::content_type, "application/json");
    request.body() = R"({"skill":"entity-reader","collection":"excerpt_61","prompt":"Read entity one"})";
    request.prepare_payload();
    request.set(boost::beast::http::field::authorization,
                "Bearer " + token.token);
    const auto response =
        themis::server::AgentSkillsHttpTestAccess::route(server, request);
    EXPECT_EQ(response.result(), boost::beast::http::status::ok) << response.body();
    EXPECT_NE(response.body().find(ciphertext), std::string::npos);
    EXPECT_EQ(response[boost::beast::http::field::cache_control], "no-store");
    EXPECT_EQ(response[boost::beast::http::field::pragma], "no-cache");
    std::vector<std::string> governance_values;
    db_->scanPrefix(
        "rel:tenant:" + tenant_id_ + ":__agent_skill_runs:",
        [&governance_values](std::string_view, std::string_view value) {
            governance_values.emplace_back(value);
            return true;
        });
    ASSERT_EQ(governance_values.size(), 1u);
    const auto governance = nlohmann::json::parse(governance_values.front());
    EXPECT_EQ(governance["outcome"], "committed_pending_publication");
    EXPECT_EQ(governance["tenant_id"], tenant_id_);
    EXPECT_EQ(governance["principal"], identity_.principal);
    EXPECT_EQ(governance["skill"], "entity-reader");
    EXPECT_EQ(governance_values.front().find("Read entity one"),
              std::string::npos);
    EXPECT_EQ(governance_values.front().find(ciphertext), std::string::npos);
    EXPECT_TRUE(governance.contains("skill_manifest_encrypted"));
    EXPECT_TRUE(governance.contains("response_encrypted"));
    EXPECT_TRUE(governance.contains("prompt_sha256"));
    EXPECT_TRUE(governance.contains("response_sha256"));
    auto field_encryption =
        std::make_shared<themis::FieldEncryption>(server.getKeyProvider());
    const auto encrypted_manifest = themis::EncryptedBlob::fromBase64(
        governance["skill_manifest_encrypted"].get<std::string>());
    const auto encrypted_response = themis::EncryptedBlob::fromBase64(
        governance["response_encrypted"].get<std::string>());
    const auto selected_document =
        catalog_result.host->registry()->load("entity-reader");
    ASSERT_TRUE(selected_document);
    EXPECT_EQ(field_encryption->decryptToString(encrypted_manifest),
              selected_document->manifest_bytes);
    EXPECT_NE(field_encryption->decryptToString(encrypted_response)
                  .find(ciphertext),
              std::string::npos);

    auto invalid_record = governance;
    invalid_record["execution_id"] = "invalid-extra-field";
    invalid_record["plaintext_prompt"] = "must never be persisted";
    const auto invalid = server_operations->persistSkillExecutionRecord(
        {authenticated.user_id, authenticated.tenant_id,
         authenticated.credential_revision_handle},
        "skillrun_invalid-extra-field", invalid_record.dump(),
        "agent-skills-governance-test");
    EXPECT_EQ(invalid.failure,
              TenantEntityOperationService::Failure::InvalidInput);
    auto wrong_key_record = governance;
    const auto wrong_key = server_operations->persistSkillExecutionRecord(
        {authenticated.user_id, authenticated.tenant_id,
         authenticated.credential_revision_handle},
        "skillrun_" + governance["execution_id"].get<std::string>(),
        wrong_key_record.dump(), "another-governance-key");
    EXPECT_EQ(wrong_key.failure,
              TenantEntityOperationService::Failure::InvalidInput);
    auto malformed_id_record = governance;
    malformed_id_record["execution_id"] = "not-a-uuid";
    const auto malformed_id = server_operations->persistSkillExecutionRecord(
        {authenticated.user_id, authenticated.tenant_id,
         authenticated.credential_revision_handle},
        "skillrun_not-a-uuid", malformed_id_record.dump(),
        "agent-skills-governance-test");
    EXPECT_EQ(malformed_id.failure,
              TenantEntityOperationService::Failure::InvalidInput);
    auto malformed_time_record = governance;
    malformed_time_record["created_at_unix_ms"] = 0;
    const auto malformed_time =
        server_operations->persistSkillExecutionRecord(
            {authenticated.user_id, authenticated.tenant_id,
             authenticated.credential_revision_handle},
            "skillrun_" + governance["execution_id"].get<std::string>(),
            malformed_time_record.dump(),
            "agent-skills-governance-test");
    EXPECT_EQ(malformed_time.failure,
              TenantEntityOperationService::Failure::InvalidInput);
    auto malformed_tools_record = governance;
    malformed_tools_record["execution_metadata"]["tool_calls"] =
        nlohmann::json::array();
    for (std::size_t index = 0; index < 17; ++index) {
        malformed_tools_record["execution_metadata"]["tool_calls"].push_back(
            "read_tenant_entity");
    }
    const auto malformed_tools =
        server_operations->persistSkillExecutionRecord(
            {authenticated.user_id, authenticated.tenant_id,
             authenticated.credential_revision_handle},
            "skillrun_" + governance["execution_id"].get<std::string>(),
            malformed_tools_record.dump(),
            "agent-skills-governance-test");
    EXPECT_EQ(malformed_tools.failure,
              TenantEntityOperationService::Failure::InvalidInput);
    auto malformed_blob_record = governance;
    auto malformed_blob = themis::EncryptedBlob::fromBase64(
        malformed_blob_record["response_encrypted"].get<std::string>());
    malformed_blob.tag.clear();
    malformed_blob_record["response_encrypted"] =
        malformed_blob.toBase64();
    const auto invalid_blob =
        server_operations->persistSkillExecutionRecord(
            {authenticated.user_id, authenticated.tenant_id,
             authenticated.credential_revision_handle},
            "skillrun_" + governance["execution_id"].get<std::string>(),
            malformed_blob_record.dump(),
            "agent-skills-governance-test");
    EXPECT_EQ(invalid_blob.failure,
              TenantEntityOperationService::Failure::InvalidInput);
    const auto duplicate = server_operations->persistSkillExecutionRecord(
        {authenticated.user_id, authenticated.tenant_id,
         authenticated.credential_revision_handle},
        "skillrun_" + governance["execution_id"].get<std::string>(),
        governance.dump(), "agent-skills-governance-test");
    EXPECT_EQ(duplicate.failure,
              TenantEntityOperationService::Failure::TransactionFailure);
    std::size_t records_after_rejection = 0;
    db_->scanPrefix(
        "rel:tenant:" + tenant_id_ + ":__agent_skill_runs:",
        [&records_after_rejection](std::string_view, std::string_view) {
            ++records_after_rejection;
            return true;
        });
    EXPECT_EQ(records_after_rejection, 1u);

    const auto repeated =
        themis::server::AgentSkillsHttpTestAccess::route(server, request);
    EXPECT_EQ(repeated.result(), boost::beast::http::status::ok)
        << repeated.body();
    std::size_t repeated_governance_count = 0;
    db_->scanPrefix(
        "rel:tenant:" + tenant_id_ + ":__agent_skill_runs:",
        [&repeated_governance_count](std::string_view, std::string_view) {
            ++repeated_governance_count;
            return true;
        });
    EXPECT_EQ(repeated_governance_count, 2u);

    server.getPolicyEngine()->setPolicies({route_policy, collection_policy});
    const auto governance_denied =
        themis::server::AgentSkillsHttpTestAccess::route(server, request);
    EXPECT_EQ(governance_denied.result(),
              boost::beast::http::status::service_unavailable);
    EXPECT_EQ(governance_denied.body().find(ciphertext), std::string::npos);
    std::size_t governance_count = 0;
    db_->scanPrefix(
        "rel:tenant:" + tenant_id_ + ":__agent_skill_runs:",
        [&governance_count](std::string_view, std::string_view) {
            ++governance_count;
            return true;
        });
    EXPECT_EQ(governance_count, 2u);

    server.getPolicyEngine()->setPolicies({route_policy});
    const auto denied =
        themis::server::AgentSkillsHttpTestAccess::route(server, request);
    EXPECT_EQ(denied.result(), boost::beast::http::status::forbidden);

    const auto audit_text = nlohmann::json(audit->events).dump();
    EXPECT_EQ(audit_text.find("Read entity one"), std::string::npos);
    EXPECT_EQ(audit_text.find(ciphertext), std::string::npos);
    EXPECT_EQ(audit_text.find(token.token), std::string::npos);
    EXPECT_NE(audit_text.find("agent_skill_execution_published"), std::string::npos);

    server.getPolicyEngine()->setPolicies({route_policy, collection_policy});
    auto injected = request;
    injected.body() =
        R"({"skill":"entity-reader","collection":"excerpt_61","prompt":"Read one","tenant_id":"other"})";
    injected.prepare_payload();
    const auto injection =
        themis::server::AgentSkillsHttpTestAccess::route(server, injected);
    EXPECT_EQ(injection.result(), boost::beast::http::status::bad_request);

    auth->removeToken(token.token);
    const auto revoked =
        themis::server::AgentSkillsHttpTestAccess::route(server, request);
    EXPECT_EQ(revoked.result(), boost::beast::http::status::unauthorized);

    request.erase(boost::beast::http::field::authorization);
    const auto unauthenticated =
        themis::server::AgentSkillsHttpTestAccess::route(server, request);
    EXPECT_EQ(unauthenticated.result(), boost::beast::http::status::unauthorized);

    server.stop(
        themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
    catalog_result.host->shutdown();
    db_->close();
    themis::RocksDBWrapper::Config reopened_config;
    reopened_config.db_path = (path_ / "db").string();
    themis::RocksDBWrapper reopened(reopened_config);
    ASSERT_TRUE(reopened.open());
    std::vector<std::string> reopened_records;
    reopened.scanPrefix(
        "rel:tenant:" + tenant_id_ + ":__agent_skill_runs:",
        [&reopened_records](std::string_view, std::string_view value) {
            reopened_records.emplace_back(value);
            return true;
        });
    EXPECT_EQ(reopened_records.size(), 2u);
    for (const auto& serialized : reopened_records) {
        const auto persisted = nlohmann::json::parse(serialized);
        EXPECT_EQ(persisted["tenant_id"], tenant_id_);
        EXPECT_EQ(persisted["outcome"], "committed_pending_publication");
        EXPECT_EQ(serialized.find(ciphertext), std::string::npos);
        EXPECT_TRUE(persisted["skill_manifest_encrypted"].is_string());
        EXPECT_TRUE(persisted["response_encrypted"].is_string());
    }
    reopened.close();
}
#endif

TEST_F(ExcerptEntityRepositoryTest, DurableBindingHistoryIsAppendOnly) {
    grantBindings();
    themis::excerpt::EntitySourceBinding first{
        1, "binding-1", {tenant_id_, "entity-1"}, 1,
        "source-1", "revision-1", "policy-1",
        themis::excerpt::EntitySourceBindingState::Active, 100};
    ASSERT_TRUE(bindings_->append(identity_, first).ok());

    themis::excerpt::DisclosureIdentity disclosure_identity{
        identity_.principal, identity_.tenant_id,
        identity_.credential_revision_handle};
    auto history = bindings_->bindingHistory(
        disclosure_identity, "entity-1", "binding-1");
    ASSERT_TRUE(history);
    ASSERT_EQ(history->size(), 1U);
    EXPECT_EQ(history->front().binding_revision, 1U);

    auto second = first;
    second.binding_revision = 2;
    second.state = themis::excerpt::EntitySourceBindingState::Revoked;
    second.created_at_ms = 101;
    ASSERT_TRUE(bindings_->append(identity_, second).ok());
    history = bindings_->bindingHistory(
        disclosure_identity, "entity-1", "binding-1");
    ASSERT_TRUE(history);
    ASSERT_EQ(history->size(), 2U);
    EXPECT_EQ(history->back().state,
              themis::excerpt::EntitySourceBindingState::Revoked);

    EXPECT_FALSE(bindings_->append(identity_, second).ok());
    EXPECT_FALSE(bindings_->bindingHistory(
        {"wrong", tenant_id_, identity_.credential_revision_handle},
        "entity-1", "binding-1"));
}

TEST_F(ExcerptEntityRepositoryTest, DurableRightsStorePersistsRevocation) {
    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "excerpt_source_rights");
    ASSERT_TRUE(resource);
    themis::PolicyEngine::Policy policy;
    policy.id = "excerpt-rights-policy";
    policy.name = policy.id;
    policy.subjects = {"excerpt-user"};
    policy.actions = {"read", "write"};
    policy.resources = {*resource};
    policies_.setPolicies({std::move(policy)});

    SnapshotSourceProvider revisions(
        {SourceRevision{1, "source-1", "revision-1",
                        std::string(64, 'a'), "origin", 100,
                        "rights-1"}},
        {});
    ExcerptRightsStore rights(*operations_, revisions);
    SourceRightsSnapshot allowed{
        1, "rights-1", SourceRightsDecision::Allowed, 100, 0, 0};
    ASSERT_TRUE(rights.put(identity_, allowed).ok());

    DisclosureIdentity disclosure{
        identity_.principal, identity_.tenant_id,
        identity_.credential_revision_handle};
    auto current =
        rights.resolveCurrentRights(disclosure, "rights-1");
    ASSERT_TRUE(current);
    EXPECT_EQ(current->decision, SourceRightsDecision::Allowed);

    SourceRightsSnapshot denied = allowed;
    denied.decision = SourceRightsDecision::Denied;
    denied.resolved_at_ms = 101;
    ASSERT_TRUE(rights.put(identity_, denied).ok());
    current = rights.resolveCurrentRights(disclosure, "rights-1");
    ASSERT_TRUE(current);
    EXPECT_EQ(current->decision, SourceRightsDecision::Denied);
    EXPECT_EQ(current->resolved_at_ms, 101U);
}

TEST_F(ExcerptEntityRepositoryTest, DurableDisclosureCompositionMaterializesEntity) {
    const std::string entity_id = "composed-entity";
    const auto entity_collection = "excerpt_" + [&] {
        constexpr char hex[] = "0123456789abcdef";
        std::string encoded;
        for (const unsigned char ch : entity_id) {
            encoded.push_back(hex[ch >> 4]);
            encoded.push_back(hex[ch & 0x0f]);
        }
        return encoded;
    }();
    themis::PolicyEngine::Policy policy;
    policy.id = "excerpt-composed-policy";
    policy.name = policy.id;
    policy.subjects = {"excerpt-user"};
    policy.actions = {"read", "write"};
    for (const auto& collection : {
             entity_collection,
             std::string("excerpt_source_bindings"),
             std::string("excerpt_source_rights"),
             std::string("excerpt_drafts"),
             std::string("excerpt_synthesis_drafts")}) {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                tenant_id_, collection);
        ASSERT_TRUE(resource);
        policy.resources.push_back(*resource);
    }
    policies_.setPolicies({std::move(policy)});

    auto document = makeDomainDocument(tenant_id_, entity_id);
    ASSERT_TRUE(repository_->create(identity_, document, "compose-create").ok());
    EntitySourceBinding binding{
        1, "binding-compose", {tenant_id_, entity_id}, 1,
        "source-1", "revision-1", "policy-1",
        EntitySourceBindingState::Active, 100};
    ASSERT_TRUE(bindings_->append(identity_, binding).ok());
    EntitySourceBinding counter_binding{
        1, "binding-counter", {tenant_id_, entity_id}, 1,
        "source-2", "revision-2", "policy-1",
        EntitySourceBindingState::Active, 100};
    ASSERT_TRUE(bindings_->append(identity_, counter_binding).ok());

    SnapshotSourceProvider revisions(
        {SourceRevision{1, "source-1", "revision-1",
                        std::string(64, 'a'), "origin", 100,
                        "rights-compose"},
         SourceRevision{1, "source-2", "revision-2",
                        std::string(64, 'b'), "origin", 100,
                        "rights-counter"}},
        {});
    ExcerptRightsStore rights(*operations_, revisions);
    SourceRightsSnapshot granted{
        1, "rights-compose", SourceRightsDecision::Allowed,
        static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count()),
        0, 0};
    ASSERT_TRUE(rights.put(identity_, granted).ok());
    SourceRightsSnapshot counter_granted = granted;
    counter_granted.rights_record_ref = "rights-counter";
    ASSERT_TRUE(rights.put(identity_, counter_granted).ok());

    SourceBindingDisclosureRevalidator revalidator(
        rights, *bindings_, SourceRightsObservation{0, 1000});
    DisclosureRevalidationRequest request{
        {identity_.principal, identity_.tenant_id,
         identity_.credential_revision_handle},
        {tenant_id_, entity_id},
        entity_id,
        "binding-compose", 1, "revision-1"};
    EXPECT_EQ(revalidator.revalidate(request),
              DisclosureRevalidationStatus::Active);

    ExcerptDisclosureMaterializer materializer(*repository_);
    const auto materialized =
        materializer.materialize(request, "excerpt.entity.read");
    ASSERT_TRUE(materialized.available);
    EXPECT_NE(materialized.body.find(entity_id), std::string::npos);

    ExcerptDraftStore draft_store(*operations_, *bindings_);
    ExcerptDraft excerpt{
        1, "draft-1", {tenant_id_, entity_id}, 1, "question",
        {{ExcerptEntryKind::Quotation, "quoted",
          {"source-1", "revision-1", "wiki", "source-path"}}},
        {}};
    ASSERT_TRUE(draft_store.put(identity_, excerpt).ok());
    ExcerptDraft counter_excerpt{
        1, "draft-counter", {tenant_id_, entity_id}, 1, "counter question",
        {{ExcerptEntryKind::Quotation, "counter quoted",
          {"source-2", "revision-2", "wiki", "counter-path"}}},
        {}};
    ASSERT_TRUE(draft_store.put(identity_, counter_excerpt).ok());

    SynthesisDraftStore synthesis_store(*operations_, draft_store);
    SynthesisDraft synthesis{
        1, "synthesis-1", {tenant_id_, entity_id}, 1,
        {SynthesisClaim{
            "claim", {{"draft-1", 1}}, {{"draft-counter", 1}}}},
        {}};
    ASSERT_TRUE(synthesis_store.put(identity_, synthesis).ok());

    ExcerptDisclosureMaterializer draft_materializer(
        *repository_, bindings_.get(), &draft_store, &synthesis_store,
        &rights, 1000);
    auto draft_request = request;
    draft_request.resource_id = "draft-1";
    const auto draft_materialized = draft_materializer.materialize(
        draft_request, "excerpt.draft.read");
    ASSERT_TRUE(draft_materialized.available);
    EXPECT_NE(draft_materialized.body.find("quoted"), std::string::npos);
    ASSERT_EQ(draft_materialized.evidence_requests.size(), 1U);
    EXPECT_EQ(
        draft_materialized.evidence_requests.front().binding_id,
        "binding-compose");

    auto synthesis_request = request;
    synthesis_request.resource_id = "synthesis-1";
    const auto synthesis_materialized = draft_materializer.materialize(
        synthesis_request, "excerpt.synthesis.read");
    ASSERT_TRUE(synthesis_materialized.available);
    EXPECT_NE(synthesis_materialized.body.find("claim"), std::string::npos);
    ASSERT_EQ(synthesis_materialized.evidence_requests.size(), 2U);
    EXPECT_EQ(
        synthesis_materialized.evidence_requests.front().binding_id,
        "binding-compose");
    EXPECT_EQ(
        synthesis_materialized.evidence_requests.back().binding_id,
        "binding-counter");

    auto revoked_counter = counter_binding;
    revoked_counter.binding_revision = 2;
    revoked_counter.state = EntitySourceBindingState::Revoked;
    revoked_counter.created_at_ms = 101;
    ASSERT_TRUE(bindings_->append(identity_, revoked_counter).ok());
    EXPECT_FALSE(draft_materializer.materialize(
        synthesis_request, "excerpt.synthesis.read").available);
}

TEST_F(ExcerptEntityRepositoryTest, PublicationRequiresDistinctApprovalAndGrantedRights) {
    grantBindings();
    std::string approver_principal = "excerpt-approver";
    themis::AuthMiddleware::TokenConfig approver_token;
    approver_token.token = "excerpt-approver-token";
    approver_token.user_id = approver_principal;
    approver_token.tenant_id = tenant_id_;
    approver_token.scopes = {"data:write", "ai.approvals.write"};
    auth_->addToken(approver_token);
    const auto approver_auth =
        auth_->authorize(approver_token.token, "ai.approvals.write");
    ASSERT_TRUE(approver_auth.authorized);
    const TenantEntityOperationService::Identity approver{
        approver_auth.user_id, approver_auth.tenant_id,
        approver_auth.credential_revision_handle};

    for (const auto& collection : {
             std::string("excerpt_drafts"),
             std::string("excerpt_source_rights"),
             std::string("excerpt_source_revisions"),
             std::string("excerpt_publications")}) {
        const auto resource =
            themis::PolicyEngine::canonicalTenantCollectionResource(
                tenant_id_, collection);
        ASSERT_TRUE(resource);
        themis::PolicyEngine::Policy policy;
        policy.id = collection + "-policy";
        policy.name = policy.id;
        policy.subjects = {"excerpt-user", "excerpt-approver"};
        policy.actions = {"read", "write", "approve"};
        policy.resources = {*resource};
        policies_.addPolicy(std::move(policy));
    }

    ExcerptDraftStore drafts(*operations_, *bindings_);
    SynthesisDraftStore syntheses(*operations_, drafts);
    SnapshotSourceProvider revisions(
        {SourceRevision{1, "source-1", "revision-1",
                        std::string(64, 'a'), "origin", 100,
                        "rights-publish"}},
        {});
    ExcerptRightsStore rights(*operations_, revisions);
    ASSERT_TRUE(rights.putRevision(
        identity_,
        {1, "source-1", "revision-1",
         std::string(64, 'a'), "origin", 100, "rights-publish"}).ok());
    ExcerptPublicationStore publications(
        *operations_, drafts, syntheses, *bindings_, rights, 60000);
    const KnowledgeEntityReference entity{tenant_id_, "publication-entity"};
    ASSERT_TRUE(bindings_->append(
        identity_,
        EntitySourceBinding{
            1, "binding-publish", entity, 1,
            "source-1", "revision-1", "policy-1",
            EntitySourceBindingState::Active, 100}).ok());
    ExcerptDraft draft{
        1, "publish-draft", entity, 1, "question",
        {{ExcerptEntryKind::Quotation, "quoted",
          {"source-1", "revision-1", "wiki", "source-path"}}},
        {}};
    ASSERT_TRUE(drafts.put(identity_, draft).ok());

    EXPECT_FALSE(publications.publishExcerpt(
        identity_, identity_, entity, "publish-draft", 1).ok());
    EXPECT_FALSE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());

    SourceRightsSnapshot allowed{
        1, "rights-publish", SourceRightsDecision::Allowed,
        static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count()),
        0, 0};
    ASSERT_TRUE(rights.put(identity_, allowed).ok());
    ASSERT_TRUE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());
    ASSERT_TRUE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());
    const auto latest = publications.readLatest(
        {identity_.principal, identity_.tenant_id,
         identity_.credential_revision_handle},
        entity, PublicationArtifactKind::Excerpt, "publish-draft");
    ASSERT_TRUE(latest.ok());
    ASSERT_TRUE(latest.entity_json);
    const auto record = nlohmann::json::parse(*latest.entity_json);
    EXPECT_EQ(record.at("publication_revision"), 2);
    EXPECT_EQ(record.at("rights_record_refs"),
              nlohmann::json::array({"rights-publish"}));
    EXPECT_NE(record.at("content_sha256").get<std::string>().size(), 0U);

    const auto future = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count()) +
        60000;
    ASSERT_TRUE(rights.put(
        identity_,
        {1, "rights-publish", SourceRightsDecision::Allowed,
         future, 0, 0}).ok());
    EXPECT_FALSE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());

    const auto expired = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    ASSERT_TRUE(rights.put(
        identity_,
        {1, "rights-publish", SourceRightsDecision::Allowed,
         expired, 0, expired - 1}).ok());
    EXPECT_FALSE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());

    ASSERT_TRUE(rights.put(
        identity_,
        {1, "rights-publish", SourceRightsDecision::Allowed,
         static_cast<std::uint64_t>(
             std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::system_clock::now().time_since_epoch()).count()),
         0, 0}).ok());
    ASSERT_TRUE(rights.put(
        identity_,
        {1, "rights-concurrent", SourceRightsDecision::Allowed,
         static_cast<std::uint64_t>(
             std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::system_clock::now().time_since_epoch()).count()),
         0, 0}).ok());
    const SourceRevision mapped_revision{
        1, "source-1", "revision-1", std::string(64, 'a'),
        "origin", 100, "rights-concurrent"};
    std::barrier start(3);
    auto publication_race = std::async(std::launch::async, [&] {
        start.arrive_and_wait();
        return publications.publishExcerpt(
            identity_, approver, entity, "publish-draft", 1);
    });
    auto mapping_race = std::async(std::launch::async, [&] {
        start.arrive_and_wait();
        return rights.putRevision(identity_, mapped_revision);
    });
    start.arrive_and_wait();
    (void)publication_race.get();
    const auto raced_mapping = mapping_race.get();
    if (!raced_mapping.ok()) {
        ASSERT_TRUE(rights.putRevision(identity_, mapped_revision).ok());
    }
    ASSERT_TRUE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());
    const auto mapped_latest = publications.readLatest(
        {identity_.principal, identity_.tenant_id,
         identity_.credential_revision_handle},
        entity, PublicationArtifactKind::Excerpt, "publish-draft");
    ASSERT_TRUE(mapped_latest.ok() && mapped_latest.entity_json);
    EXPECT_EQ(
        nlohmann::json::parse(*mapped_latest.entity_json)
            .at("rights_record_refs"),
        nlohmann::json::array({"rights-concurrent"}));
    EntitySourceBinding revoked{
        1, "binding-publish", entity, 2,
        "source-1", "revision-1", "policy-1",
        EntitySourceBindingState::Revoked, 101};
    ASSERT_TRUE(bindings_->append(identity_, revoked).ok());
    EXPECT_FALSE(publications.publishExcerpt(
        identity_, approver, entity, "publish-draft", 1).ok());
}
TEST_F(ExcerptEntityRepositoryTest, StoresOneBaseProfileAggregateRow) {
    auto document = makeDomainDocument(tenant_id_, "domain-entity");
    grantEntity(document.base.knowledge_entity_id);

    const auto created = repository_->create(identity_, document, "create-1");
    ASSERT_EQ(created.outcome, TrustedExcerptEntityRepository::Outcome::Success);

    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    const auto read = repository_->read(identity_, reference);
    ASSERT_EQ(read.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    ASSERT_TRUE(read.has_document);
    ASSERT_TRUE(std::holds_alternative<DomainEntityProfile>(read.document.profile));
    EXPECT_EQ(read.document.base.knowledge_entity_id,
              document.base.knowledge_entity_id);

    const auto transaction_id = transactions_->beginTransaction(
        tenant_id_, themis::IsolationLevel::SERIALIZABLE);
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_TRUE(transaction);
    const auto entity_key = [&] {
        constexpr char hex[] = "0123456789abcdef";
        std::string encoded;
        for (const unsigned char ch : document.base.knowledge_entity_id) {
            encoded.push_back(hex[ch >> 4]);
            encoded.push_back(hex[ch & 0x0f]);
        }
        return encoded;
    }();
    const auto stored = transaction->readEntityJson("excerpt_entities", entity_key);
    ASSERT_TRUE(stored);
    ASSERT_TRUE(stored.value());
    const auto shape = nlohmann::json::parse(*stored.value());
    EXPECT_TRUE(shape.contains("base"));
    EXPECT_TRUE(shape.contains("domain_profile"));
    EXPECT_FALSE(shape.contains("personal_profile"));
    EXPECT_EQ(shape.size(), 2U);
    const auto profile_version =
        transaction->getEntityVersion("excerpt_profiles", entity_key);
    ASSERT_TRUE(profile_version);
    ASSERT_TRUE(profile_version.value());
    EXPECT_EQ(*profile_version.value(), 0U);
    EXPECT_EQ(transactions_->rollbackTransactionOutcome(transaction_id),
              TransactionManager::RollbackOutcome::RolledBack);
}

TEST_F(ExcerptEntityRepositoryTest, RepositoryStorageCorruptionIsNotAbsence) {
    auto document = makeDomainDocument(tenant_id_, "corrupt-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_TRUE(repository_->create(
        identity_, document, "create-corrupt").ok());

    const auto entity_key = [&] {
        constexpr char hex[] = "0123456789abcdef";
        std::string encoded;
        for (const unsigned char ch : document.base.knowledge_entity_id) {
            encoded.push_back(hex[ch >> 4]);
            encoded.push_back(hex[ch & 0x0f]);
        }
        return encoded;
    }();
    ASSERT_TRUE(db_->put(
        "rel:tenant:" + tenant_id_ + ":excerpt_entities:" + entity_key,
        "not-a-serialized-entity"));

    const auto read = repository_->read(
        identity_, {tenant_id_, document.base.knowledge_entity_id});
    EXPECT_EQ(read.outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);
    EXPECT_FALSE(read.has_document);
    EXPECT_NE(read.diagnostic.find("storage read failed"),
              std::string::npos);
}

TEST_F(ExcerptEntityRepositoryTest, RejectsInvalidReferenceBeforePolicyLookup) {
    const std::string oversized_id(257, 'x');
    const auto oversized = repository_->read(
        identity_, {tenant_id_, oversized_id});
    EXPECT_EQ(oversized.outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);

    const auto control_character = repository_->resolve(
        identity_,
        {tenant_id_, std::string("invalid\nentity")},
        TrustedExcerptEntityRepository::Operation::Create,
        "invalid-reference");
    EXPECT_EQ(control_character.outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);
}

TEST_F(ExcerptEntityRepositoryTest, RejectsColonAliasesInEntityNamespace) {
    const auto colon_tenant = repository_->read(
        identity_, {std::string("tenant:a"), "entity"});
    EXPECT_EQ(colon_tenant.outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);

    const auto colon_entity = repository_->read(
        identity_, {tenant_id_, "entity:alias"});
    EXPECT_EQ(colon_entity.outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);

    const auto rel_alias = repository_->read(
        identity_, {std::string("rel:tenant:a"), "entity"});
    EXPECT_EQ(rel_alias.outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);
}

TEST_F(ExcerptEntityRepositoryTest, PersistsPersonalProfileAndRejectsKeyReuse) {
    auto document = makePersonalDocument(tenant_id_, "personal-entity");
    grantEntity(document.base.knowledge_entity_id);

    const auto created = repository_->create(identity_, document, "personal-create");
    ASSERT_EQ(created.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    const auto read = repository_->read(
        identity_, {tenant_id_, document.base.knowledge_entity_id});
    ASSERT_EQ(read.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    ASSERT_TRUE(std::holds_alternative<PersonalEntityProfile>(read.document.profile));
    EXPECT_EQ(std::get<PersonalEntityProfile>(read.document.profile).subject_ref,
              "subject-1");

    auto different_request = document;
    different_request.base.owner_ref = "different-owner";
    EXPECT_EQ(repository_->create(
                  identity_, different_request, "personal-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Conflict);
}

TEST_F(ExcerptEntityRepositoryTest, CreateFailsClosedWithoutExactGrant) {
    auto document = makeDomainDocument(tenant_id_, "denied-entity");
    EXPECT_EQ(repository_->create(identity_, document, "denied-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    grantEntity(document.base.knowledge_entity_id);
    EXPECT_EQ(repository_->create(identity_, document, "denied-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
}

TEST_F(ExcerptEntityRepositoryTest, PolicyRevocationDeniesReadMutationAndOutcomeDisclosure) {
    auto document = makeDomainDocument(tenant_id_, "revoked-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "revoked-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    policies_.setPolicies({});

    const auto denied_read = repository_->read(identity_, reference);
    EXPECT_EQ(denied_read.outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);
    EXPECT_FALSE(denied_read.has_document);

    auto replacement = document;
    replacement.base.owner_ref = "owner-after-revocation";
    replacement.base.revision = 2;
    replacement.base.updated_at_ms = 101;
    EXPECT_EQ(repository_->replace(
                  identity_, reference, 1, 1, replacement,
                  "revoked-replace").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);
    EXPECT_EQ(repository_->resolve(
                  identity_, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "revoked-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    grantEntity(document.base.knowledge_entity_id);
    const auto current = repository_->read(identity_, reference);
    ASSERT_EQ(current.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(current.document.base.revision, 1U);
    EXPECT_EQ(current.document.base.owner_ref, "owner-1");
}

TEST_F(ExcerptEntityRepositoryTest, CreateConflictIsDurablyResolved) {
    auto document = makeDomainDocument(tenant_id_, "unique-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "create-original").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    auto duplicate = repository_->create(identity_, document, "create-duplicate");
    EXPECT_EQ(duplicate.outcome, TrustedExcerptEntityRepository::Outcome::Conflict);
    const auto resolved = repository_->resolve(
        identity_,
        {tenant_id_, document.base.knowledge_entity_id},
        TrustedExcerptEntityRepository::Operation::Create,
        "create-duplicate");
    EXPECT_EQ(resolved.outcome, TrustedExcerptEntityRepository::Outcome::Conflict);
}

TEST_F(ExcerptEntityRepositoryTest, ReplaceUsesBothLogicalRevisions) {
    auto document = makeDomainDocument(tenant_id_, "replace-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "create-before-replace").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    auto replacement = document;
    replacement.base.owner_ref = "owner-2";
    replacement.base.revision = 2;
    replacement.base.updated_at_ms = 101;
    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    const auto updated = repository_->replace(
        identity_, reference, 1, 1, replacement, "replace-1");
    ASSERT_EQ(updated.outcome, TrustedExcerptEntityRepository::Outcome::Success);

    const auto stale = repository_->replace(
        identity_, reference, 1, 1, replacement, "replace-stale");
    EXPECT_EQ(stale.outcome, TrustedExcerptEntityRepository::Outcome::Conflict);
    const auto current = repository_->read(identity_, reference);
    ASSERT_EQ(current.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(current.document.base.revision, 2U);
    EXPECT_EQ(current.document.base.owner_ref, "owner-2");
    EXPECT_EQ(std::get<DomainEntityProfile>(current.document.profile).profile_revision, 1U);
}

TEST_F(
    ExcerptEntityRepositoryTest,
    ConcurrentReplacementsWithSameExpectedRevisionCommitAtMostOnce) {
    auto document = makeDomainDocument(tenant_id_, "concurrent-replace-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "concurrent-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    auto first_replacement = document;
    first_replacement.base.owner_ref = "owner-race-a";
    first_replacement.base.revision = 2;
    first_replacement.base.updated_at_ms = 101;
    auto second_replacement = document;
    second_replacement.base.owner_ref = "owner-race-b";
    second_replacement.base.revision = 2;
    second_replacement.base.updated_at_ms = 101;

    std::barrier start(3);
    std::optional<TrustedExcerptEntityRepository::Result> first_result;
    std::optional<TrustedExcerptEntityRepository::Result> second_result;
    std::thread first_writer([&] {
        start.arrive_and_wait();
        first_result = repository_->replace(
            identity_, reference, 1, 1, first_replacement, "concurrent-replace-a");
    });
    std::thread second_writer([&] {
        start.arrive_and_wait();
        second_result = repository_->replace(
            identity_, reference, 1, 1, second_replacement, "concurrent-replace-b");
    });

    start.arrive_and_wait();
    first_writer.join();
    second_writer.join();

    ASSERT_TRUE(first_result.has_value());
    ASSERT_TRUE(second_result.has_value());
    EXPECT_FALSE(first_result->outcome == TrustedExcerptEntityRepository::Outcome::Replay);
    EXPECT_FALSE(second_result->outcome == TrustedExcerptEntityRepository::Outcome::Replay);
    EXPECT_FALSE(
        first_result->outcome == TrustedExcerptEntityRepository::Outcome::Success &&
        second_result->outcome == TrustedExcerptEntityRepository::Outcome::Success);

    const auto current = repository_->read(identity_, reference);
    ASSERT_EQ(current.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    ASSERT_EQ(current.document.base.revision, 2U);

    const auto first_status = repository_->resolve(
        identity_, reference, TrustedExcerptEntityRepository::Operation::Replace,
        "concurrent-replace-a");
    const auto second_status = repository_->resolve(
        identity_, reference, TrustedExcerptEntityRepository::Operation::Replace,
        "concurrent-replace-b");
    const bool first_committed =
        first_status.outcome == TrustedExcerptEntityRepository::Outcome::Replay;
    const bool second_committed =
        second_status.outcome == TrustedExcerptEntityRepository::Outcome::Replay;
    ASSERT_NE(first_committed, second_committed);
    EXPECT_EQ(current.document.base.owner_ref,
              first_committed ? first_replacement.base.owner_ref
                              : second_replacement.base.owner_ref);
}

TEST_F(ExcerptEntityRepositoryTest, RetryAndRestartReturnDurableReplay) {
    auto document = makeDomainDocument(tenant_id_, "restart-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "restart-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(repository_->create(identity_, document, "restart-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);

    closeDatabase();
    ASSERT_TRUE(openDatabase());
    operations_ = std::make_shared<TenantEntityOperationService>(
        transactions_, auth_, &policies_, &tenants_);
    repository_ =
        std::make_unique<TrustedExcerptEntityRepository>(*operations_);
    EXPECT_EQ(repository_->create(identity_, document, "restart-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);
    EXPECT_EQ(repository_->resolve(
                  identity_,
                  {tenant_id_, document.base.knowledge_entity_id},
                  TrustedExcerptEntityRepository::Operation::Create,
                  "restart-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);
}

TEST_F(ExcerptEntityRepositoryTest,
       GovernanceRecordsAreAppendOnlyAndSurviveRestart) {
    themis::AuthMiddleware::TokenConfig token;
    token.token = "skill-governance-recovery-token";
    token.user_id = identity_.principal;
    token.tenant_id = tenant_id_;
    token.scopes = {"llm.skills.audit.write"};
    auth_->addToken(token);
    const auto authenticated =
        auth_->authorize(token.token, "llm.skills.audit.write");
    ASSERT_TRUE(authenticated.authorized);

    const auto governance_resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, "__agent_skill_runs");
    ASSERT_TRUE(governance_resource);
    themis::PolicyEngine::Policy policy;
    policy.id = "skill-governance-recovery";
    policy.name = policy.id;
    policy.subjects = {identity_.principal};
    policy.actions = {"write"};
    policy.resources = {*governance_resource};
    policies_.setPolicies({policy});

    themis::EncryptedBlob blob;
    blob.key_id = "skill-governance-recovery-key";
    blob.key_version = 1;
    blob.iv.assign(12, 0x11);
    blob.ciphertext = {0x21, 0x22, 0x23};
    blob.tag.assign(16, 0x31);
    const std::string execution_id =
        "00000000-0000-4000-8000-000000000001";
    const auto record_key = std::string("skillrun_") + execution_id;
    const nlohmann::json record = {
        {"record_version", 1},
        {"execution_id", execution_id},
        {"created_at_unix_ms", 1},
        {"principal", identity_.principal},
        {"tenant_id", tenant_id_},
        {"skill", "entity-reader"},
        {"manifest_revision_sha256", std::string(64, 'a')},
        {"manifest_content_sha256", std::string(64, 'a')},
        {"skill_manifest_encrypted", blob.toBase64()},
        {"prompt_sha256", std::string(64, 'b')},
        {"response_sha256", std::string(64, 'c')},
        {"response_encrypted", blob.toBase64()},
        {"mode", "skill"},
        {"collection", "excerpt_61"},
        {"outcome", "committed_pending_publication"},
        {"governance_key_id", "skill-governance-recovery-key"},
        {"execution_metadata", {
            {"mode_id", "skill"},
            {"model_id", "recovery-test"},
            {"tool_calls", {"read_tenant_entity"}},
            {"tokens_prompt", 1},
            {"tokens_generated", 1},
            {"latency_total_ms", 1}}}};
    const TenantEntityOperationService::Identity authenticated_identity{
        authenticated.user_id,
        authenticated.tenant_id,
        authenticated.credential_revision_handle};
    const auto first = operations_->persistSkillExecutionRecord(
        authenticated_identity, record_key, record.dump(),
        "skill-governance-recovery-key");
    ASSERT_TRUE(first.ok()) << first.message;
    const auto duplicate = operations_->persistSkillExecutionRecord(
        authenticated_identity, record_key, record.dump(),
        "skill-governance-recovery-key");
    EXPECT_EQ(duplicate.failure,
              TenantEntityOperationService::Failure::TransactionFailure);

    closeDatabase();
    ASSERT_TRUE(openDatabase());
    std::vector<std::string> recovered;
    db_->scanPrefix(
        "rel:tenant:" + tenant_id_ + ":__agent_skill_runs:",
        [&recovered](std::string_view, std::string_view value) {
            recovered.emplace_back(value);
            return true;
        });
    ASSERT_EQ(recovered.size(), 1u);
    const auto stored = nlohmann::json::parse(recovered.front());
    EXPECT_EQ(stored["execution_id"], execution_id);
    EXPECT_EQ(stored["tenant_id"], tenant_id_);
    EXPECT_EQ(stored["outcome"], "committed_pending_publication");
}

} // namespace
