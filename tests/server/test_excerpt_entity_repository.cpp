// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/knowledge_entity.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/excerpt_entity_repository.h"
#include "server/excerpt_binding_store.h"
#include "server/excerpt_rights_store.h"
#include "server/excerpt_disclosure_materializer.h"
#include "server/excerpt_draft_store.h"
#include "server/excerpt_publication_store.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <barrier>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>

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
        operations_ = std::make_unique<TenantEntityOperationService>(
            transactions_, auth_, &policies_, &tenants_);
        repository_ =
            std::make_unique<TrustedExcerptEntityRepository>(*operations_);
        bindings_ = std::make_unique<ExcerptBindingStore>(*operations_);
    }

    void TearDown() override {
        closeDatabase();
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
            db_->close();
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
    themis::TenantManager& tenants_ = themis::TenantManager::instance();
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<TransactionManager> transactions_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    themis::PolicyEngine policies_;
    TenantEntityOperationService::Identity identity_;
    std::unique_ptr<TenantEntityOperationService> operations_;
    std::unique_ptr<TrustedExcerptEntityRepository> repository_;
    std::unique_ptr<ExcerptBindingStore> bindings_;
};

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
    const auto shape = nlohmann::json::parse(*stored);
    EXPECT_TRUE(shape.contains("base"));
    EXPECT_TRUE(shape.contains("domain_profile"));
    EXPECT_FALSE(shape.contains("personal_profile"));
    EXPECT_EQ(shape.size(), 2U);
    EXPECT_EQ(transaction->getEntityVersion("excerpt_profiles", entity_key), 0U);
    EXPECT_EQ(transactions_->rollbackTransactionOutcome(transaction_id),
              TransactionManager::RollbackOutcome::RolledBack);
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
    operations_ = std::make_unique<TenantEntityOperationService>(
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

} // namespace
