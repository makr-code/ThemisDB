#include <gtest/gtest.h>

#include "index/vector_index.h"
#include "index/vector_index_inventory_operation.h"
#include "server/auth_middleware.h"
#include "server/scoped_vector_writer_registry.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

using json = nlohmann::json;
using themis::AuthMiddleware;
using themis::index::VectorIndexInventoryContext;
using themis::index::VectorIndexInventoryErrorCode;
using themis::index::VectorIndexInventoryOperation;

class CountingRegistry
    : public themis::server::ScopedVectorWriterRegistry {
public:
  [[nodiscard]] themis::server::ScopedVectorWriterInventorySnapshot
  inventorySnapshot() const override {
    snapshot_calls.fetch_add(1, std::memory_order_relaxed);
    return ScopedVectorWriterRegistry::inventorySnapshot();
  }

  mutable std::atomic<int> snapshot_calls{0};
};

class UnregisteringRegistry
    : public themis::server::ScopedVectorWriterRegistry {
public:
  [[nodiscard]] themis::server::ScopedVectorWriterInventorySnapshot
  inventorySnapshot() const override {
    auto snapshot = ScopedVectorWriterRegistry::inventorySnapshot();
    const_cast<UnregisteringRegistry*>(this)->unregister(
        tenant_id, collection);
    return snapshot;
  }

  std::string tenant_id;
  std::string collection;
};

class ScriptedRegistry
    : public themis::server::ScopedVectorWriterRegistry {
public:
  [[nodiscard]] themis::server::ScopedVectorWriterInventorySnapshot
  inventorySnapshot() const override {
    return snapshot;
  }

  [[nodiscard]] std::uint64_t inventoryGeneration() const noexcept override {
    return snapshot.generation();
  }

  themis::server::ScopedVectorWriterInventorySnapshot snapshot{
      1, 0, {}, themis::server::ScopedVectorWriterInventoryCompleteness::complete};
};

class VectorIndexInventoryOperationTest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<std::uint64_t> sequence{0};
    path_ = std::filesystem::temp_directory_path() /
        ("themis-vector-index-inventory-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()) +
         "-" + std::to_string(sequence.fetch_add(1)));
    themis::RocksDBWrapper::Config config;
    config.db_path = path_.string();
    database_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database_->open());
    registry_ = std::make_shared<CountingRegistry>();
    auth_ = std::make_shared<AuthMiddleware>();
    addToken("inventory-token", {"admin", "vector:index:inventory"});
  }

  void TearDown() override {
    if (registry_) {
      registry_->clear();
    }
    registry_.reset();
    auth_.reset();
    database_->close();
    database_.reset();
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    EXPECT_FALSE(error) << error.message();
  }

  void addToken(std::string value,
                std::vector<std::string> scopes) {
    AuthMiddleware::TokenConfig token;
    token.token = std::move(value);
    token.user_id = "alice";
    token.tenant_id = "admin-tenant";
    token.scopes =
        std::unordered_set<std::string>(scopes.begin(), scopes.end());
    auth_->addToken(std::move(token));
  }

  [[nodiscard]] std::shared_ptr<themis::VectorIndexManager>
  manager(std::string tenant,
          std::string collection,
          std::string name,
          int dimension) {
    auto value = std::make_shared<themis::VectorIndexManager>(*database_);
    const auto initialized = value->initScoped(
        {std::move(tenant), std::move(collection)},
        name,
        dimension,
        themis::VectorIndexManager::Metric::COSINE);
    EXPECT_TRUE(initialized.ok) << initialized.message;
    return value;
  }

  [[nodiscard]] VectorIndexInventoryContext
  context(std::string token = "inventory-token") const {
    const auto authorization =
        auth_->authorize(token, "vector:index:inventory");
    EXPECT_TRUE(authorization.authorized);
    return {"alice", "admin-tenant",
            authorization.credential_revision_handle,
            "trace", std::nullopt, std::stop_token{}};
  }

  std::filesystem::path path_;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<CountingRegistry> registry_;
  std::shared_ptr<AuthMiddleware> auth_;
};

TEST_F(VectorIndexInventoryOperationTest,
       DeniesMissingAndStaleScopeBeforeRegistryAccess) {
  addToken("admin-only-token", {"admin"});
  const auto admin_only =
      auth_->authorize("admin-only-token", "admin");
  ASSERT_TRUE(admin_only.authorized);
  VectorIndexInventoryOperation operation(
      registry_, auth_, nullptr, 10, std::chrono::seconds{2});
  const VectorIndexInventoryContext missing_scope{
      "alice", "admin-tenant", admin_only.credential_revision_handle,
      {}, std::nullopt, std::stop_token{}};
  const auto denied = operation.read(missing_scope, json::object());
  ASSERT_TRUE(denied.error);
  EXPECT_EQ(denied.error->code,
            VectorIndexInventoryErrorCode::forbidden);
  EXPECT_EQ(registry_->snapshot_calls.load(), 0);

  const auto stale = context();
  auth_->removeToken("inventory-token");
  const auto stale_result = operation.read(stale, json::object());
  ASSERT_TRUE(stale_result.error);
  EXPECT_EQ(stale_result.error->code,
            VectorIndexInventoryErrorCode::credential_stale);
  EXPECT_EQ(registry_->snapshot_calls.load(), 0);
}

TEST_F(VectorIndexInventoryOperationTest,
       EnumeratesMultipleTenantsWithExactManagerMetadata) {
  auto first = manager("tenant-a", "docs", "docs-vectors", 3);
  auto second = manager("tenant-b", "orders", "orders-vectors", 2);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "docs", "docs-vectors", first}));
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-b", "orders", "orders-vectors", second}));

  VectorIndexInventoryOperation operation(
      registry_, auth_, nullptr, 100, std::chrono::seconds{5});
  const auto outcome = operation.read(context(), json::object());
  ASSERT_TRUE(outcome.succeeded())
      << (outcome.error ? outcome.error->message : std::string{});
  EXPECT_EQ(outcome.result->completeness,
            themis::index::VectorIndexInventoryCompleteness::complete);
  ASSERT_EQ(outcome.result->indexes.size(), 2u);
  EXPECT_EQ(outcome.result->indexes[0]["tenant_id"], "tenant-a");
  EXPECT_EQ(outcome.result->indexes[0]["collection"], "docs");
  EXPECT_EQ(outcome.result->indexes[0]["logical_index_name"],
            "docs-vectors");
  EXPECT_EQ(outcome.result->indexes[0]["manager"]["object_name"],
            "docs-vectors");
  EXPECT_EQ(outcome.result->indexes[1]["tenant_id"], "tenant-b");
  EXPECT_EQ(outcome.result->indexes[1]["manager"]["dimension"], 2);
  EXPECT_GT(outcome.result->source_generation, 0u);
}

TEST_F(VectorIndexInventoryOperationTest,
       PublishesMissingAndInconsistentBindingsAsExplicitPartial) {
  auto valid = manager("tenant-a", "docs", "docs-vectors", 3);
  themis::server::ScopedVectorWriterBinding missing{
      "tenant-a", "missing", "missing-vectors", nullptr};
  themis::server::ScopedVectorWriterBinding valid_binding{
      "tenant-b", "orders", "orders-vectors", valid};
  auto scripted = std::make_shared<ScriptedRegistry>();
  scripted->snapshot =
      themis::server::ScopedVectorWriterInventorySnapshot(
          7, 3, {missing, valid_binding},
          themis::server::ScopedVectorWriterInventoryCompleteness::partial, 2);
  VectorIndexInventoryOperation operation(
      scripted, auth_, nullptr, 100, std::chrono::seconds{5});

  const auto outcome = operation.read(context(), json::object());
  ASSERT_TRUE(outcome.succeeded()) << outcome.error->message;
  EXPECT_EQ(outcome.result->completeness,
            themis::index::VectorIndexInventoryCompleteness::partial);
  EXPECT_TRUE(outcome.result->indexes.empty());
  EXPECT_EQ(outcome.result->issues.size(), 3u);
  EXPECT_EQ(outcome.result->source_generation, 7u);
}

TEST_F(VectorIndexInventoryOperationTest,
       DetectsGenerationMutationDuringSnapshotPublication) {
  auto value = manager("tenant-a", "docs", "docs-vectors", 3);
  auto mutating = std::make_shared<UnregisteringRegistry>();
  mutating->tenant_id = "tenant-a";
  mutating->collection = "docs";
  ASSERT_TRUE(mutating->registerWriter(
      {"tenant-a", "docs", "docs-vectors", value}));
  VectorIndexInventoryOperation operation(
      mutating, auth_, nullptr, 100, std::chrono::seconds{5});

  const auto outcome = operation.read(context(), json::object());
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            VectorIndexInventoryErrorCode::source_generation_mismatch);
  EXPECT_TRUE(outcome.error->source_generation);
}

TEST_F(VectorIndexInventoryOperationTest,
       FailedSnapshotIsNeverPublishedAsEmptySuccess) {
  auto scripted = std::make_shared<ScriptedRegistry>();
  scripted->snapshot =
      themis::server::ScopedVectorWriterInventorySnapshot(
          9, 0, {},
          themis::server::ScopedVectorWriterInventoryCompleteness::failed, 1);
  VectorIndexInventoryOperation operation(
      scripted, auth_, nullptr, 100, std::chrono::seconds{5});
  const auto outcome = operation.read(context(), json::object());
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            VectorIndexInventoryErrorCode::source_failed);
}

TEST_F(VectorIndexInventoryOperationTest,
       PaginatesWithOneBoundOpaqueCursorAndDetectsStaleGeneration) {
  std::vector<std::shared_ptr<themis::VectorIndexManager>> managers;
  for (const auto* collection : {"a", "b", "c"}) {
    auto value = manager("tenant-a", collection,
                         std::string(collection) + "-vectors", 2);
    managers.push_back(value);
    ASSERT_TRUE(registry_->registerWriter(
        {"tenant-a", collection,
         std::string(collection) + "-vectors", value}));
  }
  VectorIndexInventoryOperation operation(
      registry_, auth_, nullptr, 1, std::chrono::seconds{5});
  const auto first = operation.read(context(), {{"limit", 1}});
  ASSERT_TRUE(first.succeeded())
      << (first.error ? first.error->message : std::string{});
  ASSERT_EQ(first.result->indexes.size(), 1u);
  ASSERT_FALSE(first.result->next_cursor.empty());

  const auto second_start =
      operation.read(context(), {{"limit", 1}});
  ASSERT_TRUE(second_start.error);
  EXPECT_EQ(second_start.error->code,
            VectorIndexInventoryErrorCode::cursor_limit_exceeded);

  const auto changed_limit = operation.read(
      context(),
      {{"cursor", first.result->next_cursor}, {"limit", 1}});
  ASSERT_TRUE(changed_limit.error);
  EXPECT_EQ(changed_limit.error->code,
            VectorIndexInventoryErrorCode::invalid_request);

  ASSERT_TRUE(registry_->unregister("tenant-a", "c"));
  const auto stale = operation.read(
      context(), {{"cursor", first.result->next_cursor}});
  ASSERT_TRUE(stale.error);
  EXPECT_EQ(stale.error->code,
            VectorIndexInventoryErrorCode::source_generation_mismatch);
  const auto unknown =
      operation.read(context(), {{"cursor", "unknown-opaque-cursor"}});
  ASSERT_TRUE(unknown.error);
  EXPECT_EQ(unknown.error->code,
            VectorIndexInventoryErrorCode::cursor_unknown);
}

TEST_F(VectorIndexInventoryOperationTest,
       CursorRejectsCallerOffsetAndExpiryExplicitly) {
  auto first = manager("tenant-a", "a", "a-vectors", 2);
  auto second = manager("tenant-a", "b", "b-vectors", 2);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "a", "a-vectors", first}));
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "b", "b-vectors", second}));
  VectorIndexInventoryOperation operation(
      registry_, auth_, nullptr, 1, std::chrono::seconds{1});
  const auto offset =
      operation.read(context(), {{"limit", 1}, {"offset", 1}});
  ASSERT_TRUE(offset.error);
  EXPECT_EQ(offset.error->code,
            VectorIndexInventoryErrorCode::invalid_request);

  const auto page = operation.read(context(), {{"limit", 1}});
  ASSERT_TRUE(page.succeeded()) << page.error->message;
  std::this_thread::sleep_for(std::chrono::milliseconds{1100});
  const auto expired = operation.read(
      context(), {{"cursor", page.result->next_cursor}});
  ASSERT_TRUE(expired.error);
  EXPECT_EQ(expired.error->code,
            VectorIndexInventoryErrorCode::cursor_expired);
}

TEST_F(VectorIndexInventoryOperationTest,
       CursorIsBoundToCredentialTenantAndPrincipal) {
  auto first = manager("tenant-a", "a", "a-vectors", 2);
  auto second = manager("tenant-a", "b", "b-vectors", 2);
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "a", "a-vectors", first}));
  ASSERT_TRUE(registry_->registerWriter(
      {"tenant-a", "b", "b-vectors", second}));
  AuthMiddleware::TokenConfig other_revision;
  other_revision.token = "inventory-other-revision";
  other_revision.user_id = "alice";
  other_revision.tenant_id = "admin-tenant";
  other_revision.scopes = {"admin", "vector:index:inventory"};
  auth_->addToken(std::move(other_revision));
  AuthMiddleware::TokenConfig other_principal;
  other_principal.token = "inventory-other-principal";
  other_principal.user_id = "bob";
  other_principal.tenant_id = "admin-tenant";
  other_principal.scopes = {"admin", "vector:index:inventory"};
  auth_->addToken(std::move(other_principal));
  AuthMiddleware::TokenConfig other_tenant;
  other_tenant.token = "inventory-other-tenant";
  other_tenant.user_id = "alice";
  other_tenant.tenant_id = "other-admin-tenant";
  other_tenant.scopes = {"admin", "vector:index:inventory"};
  auth_->addToken(std::move(other_tenant));

  VectorIndexInventoryOperation operation(
      registry_, auth_, nullptr, 1, std::chrono::seconds{5});
  const auto page = operation.read(context(), {{"limit", 1}});
  ASSERT_TRUE(page.succeeded()) << page.error->message;
  const auto revision_auth =
      auth_->authorize("inventory-other-revision",
                       "vector:index:inventory");
  ASSERT_TRUE(revision_auth.authorized);
  const auto revision_stale = operation.read(
      {"alice", "admin-tenant",
       revision_auth.credential_revision_handle,
       {}, std::nullopt, std::stop_token{}},
      {{"cursor", page.result->next_cursor}});
  ASSERT_TRUE(revision_stale.error);
  EXPECT_EQ(revision_stale.error->code,
            VectorIndexInventoryErrorCode::cursor_binding_stale);

  const auto principal_page =
      operation.read(context(), {{"limit", 1}});
  ASSERT_TRUE(principal_page.succeeded()) << principal_page.error->message;
  const auto principal_auth =
      auth_->authorize("inventory-other-principal",
                       "vector:index:inventory");
  ASSERT_TRUE(principal_auth.authorized);
  const auto principal_stale = operation.read(
      {"bob", "admin-tenant",
       principal_auth.credential_revision_handle,
       {}, std::nullopt, std::stop_token{}},
      {{"cursor", principal_page.result->next_cursor}});
  ASSERT_TRUE(principal_stale.error);
  EXPECT_EQ(principal_stale.error->code,
            VectorIndexInventoryErrorCode::cursor_binding_stale);

  const auto tenant_page =
      operation.read(context(), {{"limit", 1}});
  ASSERT_TRUE(tenant_page.succeeded()) << tenant_page.error->message;
  const auto tenant_auth =
      auth_->authorize("inventory-other-tenant",
                       "vector:index:inventory");
  ASSERT_TRUE(tenant_auth.authorized);
  const auto tenant_stale = operation.read(
      {"alice", "other-admin-tenant",
       tenant_auth.credential_revision_handle,
       {}, std::nullopt, std::stop_token{}},
      {{"cursor", tenant_page.result->next_cursor}});
  ASSERT_TRUE(tenant_stale.error);
  EXPECT_EQ(tenant_stale.error->code,
            VectorIndexInventoryErrorCode::cursor_binding_stale);
}

} // namespace
