// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/knowledge_entity.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/excerpt_entity_api_handler.h"
#include "server/excerpt_entity_repository.h"
#include "server/policy_engine.h"
#include "server/tenant_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <barrier>
#include <array>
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
using themis::server::ExcerptEntityApiHandler;
using themis::TransactionManager;

std::optional<std::string> sha256Hex(std::string_view bytes) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), bytes.data(), bytes.size()) != 1) {
        return std::nullopt;
    }

    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(context.get(), digest.data(), &length) != 1) {
        return std::nullopt;
    }

    constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(static_cast<std::size_t>(length) * 2);
    for (unsigned int i = 0; i < length; ++i) {
        encoded.push_back(hex[digest[i] >> 4]);
        encoded.push_back(hex[digest[i] & 0x0f]);
    }
    return encoded;
}

std::optional<std::string> operationPrimaryKey(
    TrustedExcerptEntityRepository::Operation operation,
    std::string_view idempotency_key) {
    std::string material =
        operation == TrustedExcerptEntityRepository::Operation::Create
            ? "create"
            : "replace";
    material.push_back('\0');
    material.append(idempotency_key);
    return sha256Hex(material);
}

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

    bool replaceOperationRecord(
        const std::string& idempotency_key,
        const nlohmann::json& record) {
        const auto primary_key =
            operationPrimaryKey(
                TrustedExcerptEntityRepository::Operation::Create,
                idempotency_key);
        if (!primary_key) {
            return false;
        }
        const auto transaction_id = transactions_->beginTransaction(
            tenant_id_, themis::IsolationLevel::SERIALIZABLE);
        auto transaction = transactions_->getTransaction(transaction_id);
        if (!transaction) {
            return false;
        }
        const auto version =
            transaction->getEntityVersion("excerpt_operations", *primary_key);
        if (!version || *version == 0) {
            (void)transactions_->rollbackTransactionOutcome(transaction_id);
            return false;
        }
        const auto staged = transaction->optimisticPut(
            "excerpt_operations",
            themis::BaseEntity::fromJson(*primary_key, record.dump()),
            *version);
        if (!staged.ok) {
            (void)transactions_->rollbackTransactionOutcome(transaction_id);
            return false;
        }
        const auto committed = transactions_->commitTransaction(transaction_id);
        return committed.ok;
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

TEST_F(ExcerptEntityRepositoryTest, HTTPHandlerCreatesAndReadsOneExcerptAggregate) {
    ExcerptEntityApiHandler handler(
        transactions_, auth_, &policies_, &tenants_);
    auto document = makeDomainDocument(tenant_id_, "http-entity");
    grantEntity(document.base.knowledge_entity_id);
    const auto encoded =
        themis::excerpt::encodeKnowledgeEntity(document);
    ASSERT_TRUE(encoded);

    namespace http = boost::beast::http;
    http::request<http::string_body> create{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    create.set(http::field::authorization, "Bearer excerpt-repository-test-token");
    create.set("X-Tenant-ID", tenant_id_);
    create.set(http::field::content_type, "application/json");
    create.body() = nlohmann::json{
        {"idempotency_key", "http-create-1"},
        {"document", nlohmann::json::parse(*encoded)}
    }.dump();
    const auto created = handler.handle(create);
    EXPECT_EQ(created.result(), http::status::created);
    auto create_replay = handler.handle(create);
    EXPECT_EQ(create_replay.result(), http::status::ok);
    const auto replayed_create_body =
        nlohmann::json::parse(create_replay.body());
    EXPECT_TRUE(replayed_create_body.at("replayed").get<bool>());

    auto replacement = document;
    replacement.base.owner_ref = "owner-http-replaced";
    replacement.base.revision = 2;
    replacement.base.updated_at_ms = 101;
    const auto encoded_replacement =
        themis::excerpt::encodeKnowledgeEntity(replacement);
    ASSERT_TRUE(encoded_replacement);
    http::request<http::string_body> replace{
        http::verb::put, "/api/v1/excerpt/entities/http-entity", 11};
    replace.set(http::field::authorization,
                "Bearer excerpt-repository-test-token");
    replace.set("X-Tenant-ID", tenant_id_);
    replace.set(http::field::content_type, "application/json");
    replace.body() = nlohmann::json{
        {"idempotency_key", "http-replace-1"},
        {"expected_base_revision", 1},
        {"expected_profile_revision", 1},
        {"document", nlohmann::json::parse(*encoded_replacement)}
    }.dump();
    const auto replaced = handler.handle(replace);
    ASSERT_EQ(replaced.result(), http::status::ok);
    EXPECT_FALSE(nlohmann::json::parse(replaced.body()).at("replayed").get<bool>());
    const auto replace_replay = handler.handle(replace);
    EXPECT_EQ(replace_replay.result(), http::status::ok);
    EXPECT_TRUE(
        nlohmann::json::parse(replace_replay.body()).at("replayed").get<bool>());

    http::request<http::string_body> read{
        http::verb::get,
        "/api/v1/excerpt/entities/http-entity",
        11};
    read.set(http::field::authorization,
             "Bearer excerpt-repository-test-token");
    read.set("X-Tenant-ID", tenant_id_);
    const auto response = handler.handle(read);
    EXPECT_EQ(response.result(), http::status::ok);
    const auto decoded =
        themis::excerpt::decodeKnowledgeEntity(response.body());
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->base.knowledge_entity_id, "http-entity");
    EXPECT_EQ(decoded->base.owner_ref, "owner-http-replaced");
}

TEST_F(ExcerptEntityRepositoryTest, HTTPHandlerRejectsTenantMismatchAndMalformedJSON) {
    ExcerptEntityApiHandler handler(
        transactions_, auth_, &policies_, &tenants_);

    namespace http = boost::beast::http;
    http::request<http::string_body> mismatch{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    mismatch.set(http::field::authorization,
                 "Bearer excerpt-repository-test-token");
    mismatch.set("X-Tenant-ID", tenant_id_ + "-other");
    mismatch.set(http::field::content_type, "application/json");
    mismatch.body() = "{}";
    EXPECT_EQ(handler.handle(mismatch).result(),
              http::status::forbidden);

    http::request<http::string_body> malformed{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    malformed.set(http::field::authorization,
                  "Bearer excerpt-repository-test-token");
    malformed.set("X-Tenant-ID", tenant_id_);
    malformed.set(http::field::content_type, "application/json");
    malformed.body() = "{";
    EXPECT_EQ(handler.handle(malformed).result(),
              http::status::bad_request);

    http::request<http::string_body> unknown_field{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    unknown_field.set(
        http::field::authorization,
        "Bearer excerpt-repository-test-token");
    unknown_field.set("X-Tenant-ID", tenant_id_);
    unknown_field.body() = R"({"document":{},"idempotency_key":"unknown-field","extra":true})";
    EXPECT_EQ(handler.handle(unknown_field).result(),
              http::status::bad_request);

    http::request<http::string_body> conflicting_idempotency{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    conflicting_idempotency.set(
        http::field::authorization,
        "Bearer excerpt-repository-test-token");
    conflicting_idempotency.set("X-Tenant-ID", tenant_id_);
    conflicting_idempotency.set("Idempotency-Key", "header-key");
    conflicting_idempotency.body() =
        R"({"document":{},"idempotency_key":"body-key"})";
    EXPECT_EQ(handler.handle(conflicting_idempotency).result(),
              http::status::bad_request);

    http::request<http::string_body> query_parameter{
        http::verb::get,
        "/api/v1/excerpt/entities/missing?debug=true",
        11};
    query_parameter.set(
        http::field::authorization,
        "Bearer excerpt-repository-test-token");
    query_parameter.set("X-Tenant-ID", tenant_id_);
    EXPECT_EQ(handler.handle(query_parameter).result(),
              http::status::bad_request);
}

TEST_F(ExcerptEntityRepositoryTest, HTTPHandlerRejectsDuplicateJsonFieldsBeforeMutation) {
    ExcerptEntityApiHandler handler(
        transactions_, auth_, &policies_, &tenants_);
    const auto document = makeDomainDocument(tenant_id_, "duplicate-json-entity");
    grantEntity(document.base.knowledge_entity_id);
    const auto encoded = themis::excerpt::encodeKnowledgeEntity(document);
    ASSERT_TRUE(encoded);

    auto duplicate_document = *encoded;
    const auto tenant_field = duplicate_document.find("\"tenant_id\":");
    ASSERT_NE(tenant_field, std::string::npos);
    duplicate_document.insert(
        tenant_field, "\"tenant_id\":\"" + tenant_id_ + "\",");

    namespace http = boost::beast::http;
    http::request<http::string_body> create{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    create.set(http::field::authorization,
               "Bearer excerpt-repository-test-token");
    create.set("X-Tenant-ID", tenant_id_);
    create.body() =
        "{\"idempotency_key\":\"duplicate-json-create\",\"document\":" +
        duplicate_document + "}";
    EXPECT_EQ(handler.handle(create).result(), http::status::bad_request);

    create.body() =
        "{\"idempotency_key\":\"duplicate-json-create\",\"document\":" +
        *encoded + "}";
    ASSERT_EQ(handler.handle(create).result(), http::status::created);

    http::request<http::string_body> resolve{
        http::verb::post, "/api/v1/excerpt/entities/resolve", 11};
    resolve.set(http::field::authorization,
                "Bearer excerpt-repository-test-token");
    resolve.set("X-Tenant-ID", tenant_id_);
    resolve.body() =
        R"({"operation":"create","operation":"create","entity_id":"duplicate-json-entity","idempotency_key":"duplicate-json-create"})";
    EXPECT_EQ(handler.handle(resolve).result(), http::status::bad_request);
}

TEST_F(ExcerptEntityRepositoryTest, HTTPHandlerRejectsDuplicateSecurityHeaders) {
    ExcerptEntityApiHandler handler(
        transactions_, auth_, &policies_, &tenants_);
    const auto document = makeDomainDocument(tenant_id_, "duplicate-header-entity");
    grantEntity(document.base.knowledge_entity_id);
    const auto encoded = themis::excerpt::encodeKnowledgeEntity(document);
    ASSERT_TRUE(encoded);

    namespace http = boost::beast::http;
    http::request<http::string_body> create{
        http::verb::post, "/api/v1/excerpt/entities", 11};
    create.set(http::field::authorization,
               "Bearer excerpt-repository-test-token");
    create.set("X-Tenant-ID", tenant_id_);
    create.insert("Idempotency-Key", "duplicate-header-create");
    create.insert("idempotency-key", "another-key");
    create.body() = "{\"document\":" + *encoded + "}";
    EXPECT_EQ(handler.handle(create).result(), http::status::bad_request);

    create.set("Idempotency-Key", "duplicate-header-create");
    ASSERT_EQ(handler.handle(create).result(), http::status::created);

    http::request<http::string_body> read{
        http::verb::get, "/api/v1/excerpt/entities/duplicate-header-entity", 11};
    read.set(http::field::authorization,
             "Bearer excerpt-repository-test-token");
    read.insert("X-Tenant-ID", tenant_id_);
    read.insert("x-tenant-id", tenant_id_ + "-other");
    EXPECT_EQ(handler.handle(read).result(), http::status::bad_request);

    read.set("X-Tenant-ID", tenant_id_);
    read.insert(http::field::authorization, "Bearer other-token");
    EXPECT_EQ(handler.handle(read).result(), http::status::bad_request);

    read.set(http::field::authorization,
             "Bearer excerpt-repository-test-token");
    EXPECT_EQ(handler.handle(read).result(), http::status::ok);
}

TEST_F(
    ExcerptEntityRepositoryTest,
    HTTPHandlerDistinguishesInvalidCredentialsFromDeniedAccess) {
    ExcerptEntityApiHandler handler(
        transactions_, auth_, &policies_, &tenants_);
    const auto document = makeDomainDocument(tenant_id_, "http-denied-entity");
    const auto encoded =
        themis::excerpt::encodeKnowledgeEntity(document);
    ASSERT_TRUE(encoded);

    namespace http = boost::beast::http;
    const auto make_create_request = [&](std::string_view token) {
        http::request<http::string_body> request{
            http::verb::post, "/api/v1/excerpt/entities", 11};
        request.set(
            http::field::authorization,
            "Bearer " + std::string(token));
        request.set("X-Tenant-ID", tenant_id_);
        request.set(http::field::content_type, "application/json");
        request.body() = nlohmann::json{
            {"idempotency_key", "http-denied-create"},
            {"document", nlohmann::json::parse(*encoded)}
        }.dump();
        return request;
    };

    const auto invalid_credential =
        handler.handle(make_create_request("unknown-token"));
    EXPECT_EQ(invalid_credential.result(), http::status::unauthorized);

    themis::AuthMiddleware::TokenConfig read_only_token;
    read_only_token.token = "excerpt-repository-read-only-token";
    read_only_token.user_id = "excerpt-user";
    read_only_token.tenant_id = tenant_id_;
    read_only_token.scopes = {"data:read"};
    auth_->addToken(read_only_token);
    const auto missing_scope =
        handler.handle(make_create_request(read_only_token.token));
    EXPECT_EQ(missing_scope.result(), http::status::forbidden);

    const auto denied_policy =
        handler.handle(make_create_request("excerpt-repository-test-token"));
    EXPECT_EQ(denied_policy.result(), http::status::forbidden);
    EXPECT_EQ(
        nlohmann::json::parse(denied_policy.body()).at("error"),
        "excerpt_forbidden");
}

TEST_F(
    ExcerptEntityRepositoryTest,
    HTTPHandlerDecodesEncodedEntityIdsAndRejectsEncodedSeparators) {
    ExcerptEntityApiHandler handler(
        transactions_, auth_, &policies_, &tenants_);
    auto document = makeDomainDocument(tenant_id_, "http-percent%entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(
                  identity_, document, "http-percent-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    namespace http = boost::beast::http;
    http::request<http::string_body> read{
        http::verb::get,
        "/api/v1/excerpt/entities/http-percent%25entity",
        11};
    read.set(
        http::field::authorization,
        "Bearer excerpt-repository-test-token");
    read.set("X-Tenant-ID", tenant_id_);
    const auto response = handler.handle(read);
    ASSERT_EQ(response.result(), http::status::ok);
    const auto decoded =
        themis::excerpt::decodeKnowledgeEntity(response.body());
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->base.knowledge_entity_id, "http-percent%entity");

    http::request<http::string_body> encoded_separator{
        http::verb::get,
        "/api/v1/excerpt/entities/http%2Fpercent",
        11};
    encoded_separator.set(
        http::field::authorization,
        "Bearer excerpt-repository-test-token");
    encoded_separator.set("X-Tenant-ID", tenant_id_);
    EXPECT_EQ(handler.handle(encoded_separator).result(),
              http::status::bad_request);

    http::request<http::string_body> malformed_escape{
        http::verb::get,
        "/api/v1/excerpt/entities/http%2Gpercent",
        11};
    malformed_escape.set(
        http::field::authorization,
        "Bearer excerpt-repository-test-token");
    malformed_escape.set("X-Tenant-ID", tenant_id_);
    EXPECT_EQ(handler.handle(malformed_escape).result(),
              http::status::bad_request);
}

TEST_F(ExcerptEntityRepositoryTest, DisabledTenantDeniesReadMutationAndResolve) {
    auto document = makeDomainDocument(tenant_id_, "disabled-tenant-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "disabled-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    ASSERT_TRUE(tenants_.setTenantEnabled(tenant_id_, false));

    EXPECT_EQ(repository_->read(identity_, reference).outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    auto replacement = document;
    replacement.base.owner_ref = "owner-disabled-tenant";
    replacement.base.revision = 2;
    replacement.base.updated_at_ms = 101;
    EXPECT_EQ(repository_->replace(
                  identity_, reference, 1, 1, replacement,
                  "disabled-tenant-replace").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);
    EXPECT_EQ(repository_->resolve(
                  identity_, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "disabled-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    ASSERT_TRUE(tenants_.setTenantEnabled(tenant_id_, true));
    const auto current = repository_->read(identity_, reference);
    ASSERT_EQ(current.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(current.document.base.revision, 1U);
    EXPECT_EQ(current.document.base.owner_ref, "owner-1");
}

TEST_F(ExcerptEntityRepositoryTest, RevokedCredentialDeniesReadMutationAndResolve) {
    auto document = makeDomainDocument(tenant_id_, "credential-revoked-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "credential-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    TenantEntityOperationService::Identity revoked_identity = identity_;
    revoked_identity.credential_revision_handle =
        "revoked-credential-revision";

    EXPECT_EQ(repository_->read(revoked_identity, reference).outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    auto replacement = document;
    replacement.base.owner_ref = "owner-with-revoked-credential";
    replacement.base.revision = 2;
    replacement.base.updated_at_ms = 101;
    EXPECT_EQ(repository_->replace(
                  revoked_identity, reference, 1, 1, replacement,
                  "credential-replace").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);
    EXPECT_EQ(repository_->resolve(
                  revoked_identity, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "credential-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    const auto current = repository_->read(identity_, reference);
    ASSERT_EQ(current.outcome, TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(current.document.base.revision, 1U);
    EXPECT_EQ(current.document.base.owner_ref, "owner-1");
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

TEST_F(ExcerptEntityRepositoryTest, CrossTenantReferenceIsDeniedForReadMutationAndResolve) {
    auto document = makeDomainDocument(tenant_id_, "cross-tenant-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "cross-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    const std::string other_tenant =
        tenant_id_ + "-other";
    themis::TenantConfig tenant;
    tenant.tenant_id = other_tenant;
    tenant.display_name = other_tenant;
    ASSERT_EQ(tenants_.createTenant(tenant),
              themis::TenantManager::CreateResult::Success);
    struct TenantCleanup {
        themis::TenantManager& manager;
        const std::string& tenant_id;
        ~TenantCleanup() {
            (void)manager.deleteTenant(tenant_id);
        }
    } tenant_cleanup{tenants_, other_tenant};

    themis::AuthMiddleware::TokenConfig other_token;
    other_token.token = "excerpt-repository-other-token";
    other_token.user_id = "excerpt-other-user";
    other_token.tenant_id = other_tenant;
    other_token.scopes = {"data:read", "data:write"};
    auth_->addToken(other_token);
    const auto other_authorization =
        auth_->authorize(other_token.token, "data:write");
    ASSERT_TRUE(other_authorization.authorized);
    ASSERT_FALSE(
        other_authorization.credential_revision_handle.empty());
    TenantEntityOperationService::Identity other_identity{
        other_authorization.user_id,
        other_authorization.tenant_id,
        other_authorization.credential_revision_handle};

    const KnowledgeEntityReference cross_tenant_reference{
        other_tenant, document.base.knowledge_entity_id};
    const auto denied_read =
        repository_->read(other_identity, cross_tenant_reference);
    EXPECT_EQ(denied_read.outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);
    EXPECT_FALSE(denied_read.has_document);

    auto other_document =
        makeDomainDocument(other_tenant, document.base.knowledge_entity_id);
    EXPECT_EQ(repository_->create(
                  other_identity, other_document,
                  "cross-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);
    EXPECT_EQ(repository_->resolve(
                  other_identity, cross_tenant_reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "cross-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Unauthorized);

    constexpr char hex[] = "0123456789abcdef";
    std::string encoded_entity_id;
    for (const unsigned char ch :
         std::string_view(document.base.knowledge_entity_id)) {
        encoded_entity_id.push_back(hex[ch >> 4]);
        encoded_entity_id.push_back(hex[ch & 0x0f]);
    }
    const auto other_resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(
            other_tenant, "excerpt_" + encoded_entity_id);
    ASSERT_TRUE(other_resource);
    themis::PolicyEngine::Policy other_policy;
    other_policy.id = "excerpt-repository-other-policy";
    other_policy.name = other_policy.id;
    other_policy.subjects = {"excerpt-other-user"};
    other_policy.actions = {"read", "write"};
    other_policy.resources = {*other_resource};
    policies_.setPolicies({std::move(other_policy)});

    const auto isolated_read =
        repository_->read(other_identity, cross_tenant_reference);
    EXPECT_EQ(isolated_read.outcome,
              TrustedExcerptEntityRepository::Outcome::NotFound);
    EXPECT_FALSE(isolated_read.has_document);

    auto other_tenant_document =
        makeDomainDocument(other_tenant, document.base.knowledge_entity_id);
    other_tenant_document.base.owner_ref = "owner-other-tenant";
    EXPECT_EQ(repository_->create(
                  other_identity, other_tenant_document,
                  "cross-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
    const auto other_read =
        repository_->read(other_identity, cross_tenant_reference);
    ASSERT_EQ(other_read.outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(other_read.document.base.owner_ref, "owner-other-tenant");

    grantEntity(document.base.knowledge_entity_id);
    const auto original_read = repository_->read(
        identity_,
        {tenant_id_, document.base.knowledge_entity_id});
    ASSERT_EQ(original_read.outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(original_read.document.base.owner_ref, "owner-1");
    EXPECT_EQ(repository_->resolve(
                  identity_,
                  {tenant_id_, document.base.knowledge_entity_id},
                  TrustedExcerptEntityRepository::Operation::Create,
                  "cross-tenant-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);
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

TEST_F(ExcerptEntityRepositoryTest, ResolvesDurableTerminalAndCorruptOperationStates) {
    auto document = makeDomainDocument(tenant_id_, "terminal-state-entity");
    grantEntity(document.base.knowledge_entity_id);
    ASSERT_EQ(repository_->create(identity_, document, "terminal-state-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Success);

    const KnowledgeEntityReference reference{
        tenant_id_, document.base.knowledge_entity_id};
    const std::string digest(64, 'a');

    auto makeRecord = [&](std::string_view state) {
        return nlohmann::json{
            {"schema_version", 1},
            {"operation", "create"},
            {"state", std::string(state)},
            {"entity_id", document.base.knowledge_entity_id},
            {"request_digest", digest},
            {"base_revision", 1},
            {"profile_revision", 1}
        };
    };

    ASSERT_TRUE(replaceOperationRecord(
        "terminal-state-key", makeRecord("no_commit")));
    EXPECT_EQ(repository_->resolve(
                  identity_, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "terminal-state-key").outcome,
              TrustedExcerptEntityRepository::Outcome::DefiniteNoCommit);

    ASSERT_TRUE(replaceOperationRecord(
        "terminal-state-key", makeRecord("pending")));
    EXPECT_EQ(repository_->resolve(
                  identity_, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "terminal-state-key").outcome,
              TrustedExcerptEntityRepository::Outcome::OutcomeUnknown);

    auto corrupt = makeRecord("unknown");
    ASSERT_TRUE(replaceOperationRecord("terminal-state-key", corrupt));
    EXPECT_EQ(repository_->resolve(
                  identity_, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "terminal-state-key").outcome,
              TrustedExcerptEntityRepository::Outcome::InvalidOrCorrupt);

    ASSERT_TRUE(replaceOperationRecord(
        "terminal-state-key", makeRecord("committed")));
    EXPECT_EQ(repository_->resolve(
                  identity_, reference,
                  TrustedExcerptEntityRepository::Operation::Create,
                  "terminal-state-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);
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

TEST_F(
    ExcerptEntityRepositoryTest,
    ConcurrentIdenticalCreatesWithSameIdempotencyKeyHaveOneDurableOutcome) {
    auto document = makeDomainDocument(tenant_id_, "concurrent-same-key-entity");
    grantEntity(document.base.knowledge_entity_id);

    std::barrier start(3);
    std::optional<TrustedExcerptEntityRepository::Result> first_result;
    std::optional<TrustedExcerptEntityRepository::Result> second_result;
    std::thread first_writer([&] {
        start.arrive_and_wait();
        first_result = repository_->create(
            identity_, document, "concurrent-same-create");
    });
    std::thread second_writer([&] {
        start.arrive_and_wait();
        second_result = repository_->create(
            identity_, document, "concurrent-same-create");
    });

    start.arrive_and_wait();
    first_writer.join();
    second_writer.join();

    ASSERT_TRUE(first_result.has_value());
    ASSERT_TRUE(second_result.has_value());
    EXPECT_FALSE(
        first_result->outcome == TrustedExcerptEntityRepository::Outcome::Success &&
        second_result->outcome == TrustedExcerptEntityRepository::Outcome::Success);

    const auto retry = repository_->create(
        identity_, document, "concurrent-same-create");
    EXPECT_TRUE(
        retry.outcome == TrustedExcerptEntityRepository::Outcome::Success ||
        retry.outcome == TrustedExcerptEntityRepository::Outcome::Replay);
    EXPECT_EQ(repository_->create(
                  identity_, document, "concurrent-same-create").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);

    const auto current = repository_->read(
        identity_,
        {tenant_id_, document.base.knowledge_entity_id});
    ASSERT_EQ(current.outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(current.document.base.revision, 1U);
    EXPECT_EQ(current.document.base.owner_ref, "owner-1");
}

TEST_F(
    ExcerptEntityRepositoryTest,
    ConcurrentDifferentRequestsWithSameIdempotencyKeyKeepOnePayload) {
    auto first_document =
        makeDomainDocument(tenant_id_, "concurrent-reused-key-entity");
    grantEntity(first_document.base.knowledge_entity_id);
    auto second_document = first_document;
    second_document.base.owner_ref = "owner-race-second";

    std::barrier start(3);
    std::optional<TrustedExcerptEntityRepository::Result> first_result;
    std::optional<TrustedExcerptEntityRepository::Result> second_result;
    std::thread first_writer([&] {
        start.arrive_and_wait();
        first_result = repository_->create(
            identity_, first_document, "concurrent-reused-key");
    });
    std::thread second_writer([&] {
        start.arrive_and_wait();
        second_result = repository_->create(
            identity_, second_document, "concurrent-reused-key");
    });

    start.arrive_and_wait();
    first_writer.join();
    second_writer.join();

    ASSERT_TRUE(first_result.has_value());
    ASSERT_TRUE(second_result.has_value());
    EXPECT_FALSE(
        first_result->outcome == TrustedExcerptEntityRepository::Outcome::Success &&
        second_result->outcome == TrustedExcerptEntityRepository::Outcome::Success);

    const auto first_retry = repository_->create(
        identity_, first_document, "concurrent-reused-key");
    ASSERT_TRUE(
        first_retry.outcome == TrustedExcerptEntityRepository::Outcome::Success ||
        first_retry.outcome == TrustedExcerptEntityRepository::Outcome::Replay ||
        first_retry.outcome == TrustedExcerptEntityRepository::Outcome::Conflict);
    const bool first_payload_won =
        first_retry.outcome != TrustedExcerptEntityRepository::Outcome::Conflict;

    const auto& winning_document =
        first_payload_won ? first_document : second_document;
    const auto& losing_document =
        first_payload_won ? second_document : first_document;
    EXPECT_EQ(repository_->create(
                  identity_, losing_document,
                  "concurrent-reused-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Conflict);
    EXPECT_EQ(repository_->create(
                  identity_, winning_document,
                  "concurrent-reused-key").outcome,
              TrustedExcerptEntityRepository::Outcome::Replay);

    const auto current = repository_->read(
        identity_,
        {tenant_id_, first_document.base.knowledge_entity_id});
    ASSERT_EQ(current.outcome,
              TrustedExcerptEntityRepository::Outcome::Success);
    EXPECT_EQ(current.document.base.owner_ref,
              winning_document.base.owner_ref);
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
