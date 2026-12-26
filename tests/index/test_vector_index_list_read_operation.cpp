#include <gtest/gtest.h>

#include "index/detail/vector_ownership_schema.h"
#include "index/vector_index_list_read_operation.h"
#include "index/vector_index.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "server/scoped_vector_writer_registry.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace {

using themis::AuthMiddleware;
using themis::PolicyEngine;
using themis::VectorIndexManager;
using themis::index::VectorIndexListReadContext;
using themis::index::VectorIndexListReadErrorCode;
using themis::index::VectorIndexListReadOperation;

themis::BaseEntity ownedEntity(std::string primary_key,
                               std::string_view tenant,
                               std::string_view collection) {
  themis::BaseEntity entity(std::move(primary_key));
  entity.setField("embedding", std::vector<float>{1.0F, 0.0F, 0.0F});
  themis::index::detail::VectorOwnership ownership;
  ownership.tenant_id = std::string(tenant);
  ownership.collection = std::string(collection);
  ownership.logical_pk = entity.getPrimaryKey();
  const auto encoded =
      themis::index::detail::encodeVectorOwnership(ownership);
  EXPECT_TRUE(encoded);
  if (encoded) {
    entity.setField("vector_ownership", *encoded);
  }
  return entity;
}

class VectorIndexListReadOperationTest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<std::uint64_t> sequence{0};
    path_ = std::filesystem::temp_directory_path() /
            ("themis-vector-index-list-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(sequence.fetch_add(1)));
    themis::RocksDBWrapper::Config config;
    config.db_path = path_.string();
    database_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database_->open());
    manager_ = std::make_shared<VectorIndexManager>(*database_);
    registry_ =
        std::make_shared<themis::server::ScopedVectorWriterRegistry>();
    policy_ = std::make_shared<PolicyEngine>();
    auth_ = std::make_shared<AuthMiddleware>();
    AuthMiddleware::TokenConfig token;
    token.token = "vector-list-token";
    token.user_id = "alice";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "data:read"};
    auth_->addToken(std::move(token));
    grant("docs");
  }

  void TearDown() override {
    if (registry_) {
      registry_->clear();
    }
    registry_.reset();
    manager_.reset();
    if (database_) {
      database_->close();
    }
    database_.reset();
    policy_.reset();
    auth_.reset();
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    EXPECT_FALSE(error) << error.message();
  }

  void grant(std::string_view collection) {
    PolicyEngine::Policy policy;
    policy.id = "read-" + std::string(collection);
    policy.subjects = {"alice"};
    policy.actions = {"read"};
    policy.resources = {
        *PolicyEngine::canonicalTenantCollectionResource(
            "tenant-a", collection)};
    policy_->addPolicy(std::move(policy));
  }

  void initializeManager() {
    const auto initialized = manager_->initScoped(
        themis::VectorNamespaceIdentity{"tenant-a", "docs"},
        "docs-vectors", 3, VectorIndexManager::Metric::L2);
    ASSERT_TRUE(initialized.ok) << initialized.message;
    ASSERT_TRUE(registry_->registerWriter(
        {"tenant-a", "docs", "docs-vectors", manager_}));
  }

  [[nodiscard]] VectorIndexListReadContext context() const {
    const auto authorization =
        auth_->authorize("vector-list-token", "data:read");
    EXPECT_TRUE(authorization.authorized);
    return {"alice", "tenant-a", authorization.credential_revision_handle,
            "trace", std::nullopt, std::stop_token{}};
  }

  [[nodiscard]] std::shared_ptr<VectorIndexListReadOperation>
  operation() const {
    return std::make_shared<VectorIndexListReadOperation>(
        registry_, policy_, auth_, "tenant-a");
  }

  std::filesystem::path path_;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<VectorIndexManager> manager_;
  std::shared_ptr<themis::server::ScopedVectorWriterRegistry> registry_;
  std::shared_ptr<PolicyEngine> policy_;
  std::shared_ptr<AuthMiddleware> auth_;
};

TEST_F(VectorIndexListReadOperationTest,
       ReturnsRealScopedManagerIdentityAndCount) {
  initializeManager();
  ASSERT_TRUE(
      manager_->addEntity(ownedEntity("one", "tenant-a", "docs")).ok);

  const auto filtered =
      operation()->read(context(), {{"collection", "docs"}});
  ASSERT_TRUE(filtered.succeeded())
      << (filtered.error ? filtered.error->message : std::string{});
  ASSERT_EQ(filtered.result->indexes.size(), 1u);
  EXPECT_EQ(filtered.result->indexes[0]["name"], "docs-vectors");
  EXPECT_EQ(filtered.result->indexes[0]["collection"], "docs");
  EXPECT_EQ(filtered.result->indexes[0]["dimension"], 3);
  EXPECT_EQ(filtered.result->indexes[0]["metric"], "l2");
  EXPECT_EQ(filtered.result->indexes[0]["vector_count"], 1);
  EXPECT_EQ(filtered.result->indexes[0]["status"], "initialized");

  const auto omitted = operation()->read(context(), nlohmann::json::object());
  ASSERT_TRUE(omitted.succeeded());
  EXPECT_EQ(omitted.result->indexes, filtered.result->indexes);
}

TEST_F(VectorIndexListReadOperationTest,
       ExactFilterIsAuthorizedBeforeUninitializedManagerAccess) {
  policy_->removePolicy("read-docs");
  const auto denied =
      operation()->read(context(), {{"collection", "docs"}});
  ASSERT_TRUE(denied.error);
  EXPECT_EQ(denied.error->code, VectorIndexListReadErrorCode::forbidden);

  grant("docs");
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "docs", "docs-vectors", manager_}));
  const auto uninitialized =
      operation()->read(context(), {{"collection", "docs"}});
  ASSERT_TRUE(uninitialized.error);
  EXPECT_EQ(uninitialized.error->code,
            VectorIndexListReadErrorCode::uninitialized);
}

TEST_F(VectorIndexListReadOperationTest,
       RejectsLegacyManagerAndMissingBindingWithoutFallback) {
  ASSERT_TRUE(manager_->init(
                  "legacy", 3, VectorIndexManager::Metric::COSINE).ok);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "docs", "legacy", manager_}));
  const auto unscoped =
      operation()->read(context(), {{"collection", "docs"}});
  ASSERT_TRUE(unscoped.error);
  EXPECT_EQ(unscoped.error->code, VectorIndexListReadErrorCode::unscoped);

  manager_.reset();
  manager_ = std::make_shared<VectorIndexManager>(*database_);
  registry_->unregister("tenant-a", "docs");
  initializeManager();
  grant("other");
  const auto no_match =
      operation()->read(context(), {{"collection", "other"}});
  ASSERT_TRUE(no_match.error);
  EXPECT_EQ(no_match.error->code,
            VectorIndexListReadErrorCode::provider_unavailable);
}

TEST_F(VectorIndexListReadOperationTest,
       EnumeratesOnlyAuthorizedBindingsFromTheVerifiedTenant) {
  initializeManager();
  auto orders =
      std::make_shared<VectorIndexManager>(*database_);
  ASSERT_TRUE(orders->initScoped(
                  themis::VectorNamespaceIdentity{"tenant-a", "orders"},
                  "orders-vectors", 2,
                  VectorIndexManager::Metric::COSINE).ok);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "orders", "orders-vectors", orders}));
  auto protected_index =
      std::make_shared<VectorIndexManager>(*database_);
  ASSERT_TRUE(protected_index->initScoped(
                  themis::VectorNamespaceIdentity{"tenant-a", "protected"},
                  "protected-vectors", 1,
                  VectorIndexManager::Metric::DOT).ok);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "protected", "protected-vectors",
       protected_index}));
  auto other_tenant =
      std::make_shared<VectorIndexManager>(*database_);
  ASSERT_TRUE(other_tenant->initScoped(
                  themis::VectorNamespaceIdentity{"tenant-b", "secret"},
                  "secret-vectors", 4,
                  VectorIndexManager::Metric::COSINE).ok);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-b", "secret", "secret-vectors", other_tenant}));
  grant("orders");

  const auto listed =
      operation()->read(context(), nlohmann::json::object());
  ASSERT_TRUE(listed.succeeded())
      << (listed.error ? listed.error->message : std::string{});
  ASSERT_EQ(listed.result->indexes.size(), 2u);
  EXPECT_EQ(listed.result->indexes[0]["collection"], "docs");
  EXPECT_EQ(listed.result->indexes[1]["collection"], "orders");
  for (const auto &entry : listed.result->indexes) {
    EXPECT_NE(entry["collection"], "protected");
    EXPECT_NE(entry["collection"], "secret");
  }

  const auto filtered =
      operation()->read(context(), {{"collection", "orders"}});
  ASSERT_TRUE(filtered.succeeded());
  ASSERT_EQ(filtered.result->indexes.size(), 1u);
  EXPECT_EQ(filtered.result->indexes[0]["name"], "orders-vectors");
}

TEST_F(VectorIndexListReadOperationTest,
       RejectsSpoofingTenantMismatchAndMissingOrStaleCredential) {
  initializeManager();
  const auto spoofed =
      operation()->read(context(), {{"collection", "docs"},
                                    {"tenant_id", "tenant-b"}});
  ASSERT_TRUE(spoofed.error);
  EXPECT_EQ(spoofed.error->code,
            VectorIndexListReadErrorCode::invalid_request);

  auto wrong_tenant = context();
  wrong_tenant.tenant_id = "tenant-b";
  const auto tenant =
      operation()->read(wrong_tenant, {{"collection", "docs"}});
  ASSERT_TRUE(tenant.error);
  EXPECT_EQ(tenant.error->code,
            VectorIndexListReadErrorCode::tenant_mismatch);

  auto missing = context();
  missing.credential_revision_handle.clear();
  const auto absent =
      operation()->read(missing, {{"collection", "docs"}});
  ASSERT_TRUE(absent.error);
  EXPECT_EQ(absent.error->code,
            VectorIndexListReadErrorCode::invalid_request);

  auto stale = context();
  auth_->removeToken("vector-list-token");
  const auto credential =
      operation()->read(stale, {{"collection", "docs"}});
  ASSERT_TRUE(credential.error);
  EXPECT_EQ(credential.error->code,
            VectorIndexListReadErrorCode::credential_stale);
}

TEST_F(VectorIndexListReadOperationTest,
       InconsistentManagerCountIsTypedInsteadOfEmptySuccess) {
  initializeManager();
  ASSERT_TRUE(
      manager_->addEntity(ownedEntity("one", "tenant-a", "docs")).ok);
  std::string scoped_key;
  ASSERT_TRUE(database_->scanPrefix(
      "v2:vec:", [&](std::string_view key, std::string_view) {
        scoped_key = std::string(key);
        return false;
      }));
  ASSERT_FALSE(scoped_key.empty());
  ASSERT_TRUE(registry_->unregister("tenant-a", "docs"));
  manager_.reset();
  ASSERT_TRUE(database_->put(
      scoped_key, std::vector<std::uint8_t>{0xff, 0x00, 0x01}));

  manager_ = std::make_shared<VectorIndexManager>(*database_);
  const auto recovery = manager_->initScoped(
      themis::VectorNamespaceIdentity{"tenant-a", "docs"},
      "docs-vectors", 3, VectorIndexManager::Metric::L2);
  ASSERT_FALSE(recovery.ok);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "docs", "docs-vectors", manager_}));

  const auto outcome =
      operation()->read(context(), {{"collection", "docs"}});
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            VectorIndexListReadErrorCode::inconsistent);
}

TEST_F(VectorIndexListReadOperationTest,
       MissingProvidersAndStoppedRequestsFailExplicitly) {
  initializeManager();
  VectorIndexListReadOperation missing_manager(
      nullptr, policy_, auth_, "tenant-a");
  EXPECT_EQ(missing_manager.read(context(), nlohmann::json::object())
                .error->code,
            VectorIndexListReadErrorCode::provider_unavailable);
  VectorIndexListReadOperation missing_policy(
      registry_, nullptr, auth_, "tenant-a");
  EXPECT_EQ(missing_policy.read(context(), nlohmann::json::object())
                .error->code,
            VectorIndexListReadErrorCode::provider_unavailable);

  std::stop_source cancellation;
  auto stopped_context = context();
  stopped_context.cancellation = cancellation.get_token();
  cancellation.request_stop();
  EXPECT_EQ(operation()->read(stopped_context, nlohmann::json::object())
                .error->code,
            VectorIndexListReadErrorCode::cancelled);
}

} // namespace
