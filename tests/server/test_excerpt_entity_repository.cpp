// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/knowledge_entity.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/excerpt_entity_repository.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <barrier>
#include <chrono>
#include <filesystem>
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
using themis::server::TenantEntityOperationService;
using themis::server::TrustedExcerptEntityRepository;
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
};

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
