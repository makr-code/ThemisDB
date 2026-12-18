/**
 * @file test_query_engine_di.cpp
 * @brief Unit tests for QueryEngineBuilder (Dependency Injection)
 *
 * Tests the Builder pattern for constructing QueryEngine instances
 * using the IStorageEngine / IIndexManager interfaces.
 */

#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/query_engine_builder.h"
#include "index/index_manager.h"
#include "index/secondary_index.h"
#include "query/query_canceller.h"
#include "query/query_engine.h"
#include "query/request_context.h"
#include "storage/base_entity.h"
#include "storage/storage_engine.h"
#include "themis/base/interfaces/storage_interface.h"
#include "themis/base/interfaces/index_interface.h"
#include "utils/expected.h"

using namespace themis;
using namespace themis::errors;

// ============================================================================
// Minimal mock implementations of the DI interfaces
// ============================================================================

class MockStorageEngine : public IStorageEngine {
public:
    Result<void> open(const std::string&) override { return OkVoid(); }
    void close() override {}
    Result<void> put(const std::string&, const std::string&) override { return OkVoid(); }
    Result<std::string> get(const std::string& key) override {
        return Err<std::string>(ErrorCode::ERR_DOC_NOT_FOUND, key);
    }
    Result<void> del(const std::string&) override { return OkVoid(); }
};

class MockIndexManager : public IIndexManager {
public:
    std::optional<IndexCapabilities> getCapabilities(std::string_view) const override { return std::nullopt; }
    std::optional<IndexStatistics> getIndexSummary(std::string_view) const override { return std::nullopt; }
    Result<ISecondaryIndex*> createSecondaryIndex(
        std::string_view, std::string_view, const std::string&) override {
        return Err<ISecondaryIndex*>(ErrorCode::ERR_INDEX_CREATION_FAILED);
    }
    Result<IVectorIndex*> createVectorIndex(
        std::string_view, uint32_t, const std::string&) override {
        return Err<IVectorIndex*>(ErrorCode::ERR_INDEX_CREATION_FAILED);
    }
    Result<IGraphIndex*> createGraphIndex(
        std::string_view, const std::string&) override {
        return Err<IGraphIndex*>(ErrorCode::ERR_INDEX_CREATION_FAILED);
    }
    Result<ISecondaryIndex*> getSecondaryIndex(std::string_view) const override {
        return Err<ISecondaryIndex*>(ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    Result<IVectorIndex*> getVectorIndex(std::string_view) const override {
        return Err<IVectorIndex*>(ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    Result<IGraphIndex*> getGraphIndex(std::string_view) const override {
        return Err<IGraphIndex*>(ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    Result<std::vector<std::string>> lookupSecondaryIndex(
        std::string_view, std::string_view, std::string_view) const override {
        return Err<std::vector<std::string>>(ErrorCode::ERR_INDEX_NOT_FOUND);
    }
    Result<void> dropIndex(std::string_view) override { return OkVoid(); }
    std::vector<std::string> listIndexes() const override { return {}; }
    Result<IndexType> getIndexType(std::string_view) const override {
        return Err<IndexType>(ErrorCode::ERR_INDEX_NOT_FOUND);
    }
};

// ============================================================================
// QueryEngineBuilder tests
// ============================================================================

class QueryEngineBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {
        storage_   = std::make_shared<MockStorageEngine>();
        index_mgr_ = std::make_shared<MockIndexManager>();
    }
    std::shared_ptr<MockStorageEngine> storage_;
    std::shared_ptr<MockIndexManager>  index_mgr_;
};

// build() with both storage and index manager → succeeds
TEST_F(QueryEngineBuilderTest, BuildWithAllDeps) {
    auto engine = QueryEngineBuilder()
        .withStorage(storage_)
        .withIndexManager(index_mgr_)
        .build();
    EXPECT_NE(engine, nullptr);
}

// build() with nullptr storage (late binding) + index manager → succeeds
TEST_F(QueryEngineBuilderTest, BuildWithNullStorage) {
    auto engine = QueryEngineBuilder()
        .withStorage(nullptr)
        .withIndexManager(index_mgr_)
        .build();
    EXPECT_NE(engine, nullptr);
}

// build() without index manager → throws std::runtime_error
TEST_F(QueryEngineBuilderTest, BuildWithoutIndexManagerThrows) {
    EXPECT_THROW(
        QueryEngineBuilder().withStorage(storage_).build(),
        std::runtime_error
    );
}

// build() with no deps at all → throws std::runtime_error
TEST_F(QueryEngineBuilderTest, BuildWithNoDepsThrows) {
    EXPECT_THROW(QueryEngineBuilder().build(), std::runtime_error);
}

// standard() factory returns an empty builder that still requires deps
TEST_F(QueryEngineBuilderTest, StandardFactoryRequiresDeps) {
    EXPECT_THROW(QueryEngineBuilder::standard().build(), std::runtime_error);
}

// standard() factory + withIndexManager → succeeds
TEST_F(QueryEngineBuilderTest, StandardFactoryWithIndexManager) {
    auto engine = QueryEngineBuilder::standard()
        .withIndexManager(index_mgr_)
        .build();
    EXPECT_NE(engine, nullptr);
}

// Builder supports method chaining (fluent API)
TEST_F(QueryEngineBuilderTest, FluentChaining) {
    QueryEngineBuilder builder;
    auto& ref1 = builder.withStorage(storage_);
    auto& ref2 = ref1.withIndexManager(index_mgr_);
    // Returns reference to self → same object
    EXPECT_EQ(&ref1, &ref2);
}

// setStorage() on built engine allows late binding
TEST_F(QueryEngineBuilderTest, LateBindingViaSetStorage) {
    auto engine = QueryEngineBuilder()
        .withStorage(nullptr)
        .withIndexManager(index_mgr_)
        .build();
    ASSERT_NE(engine, nullptr);
    // setStorage() should not throw
    EXPECT_NO_THROW(engine->setStorage(storage_));
}

namespace {

std::string temporaryDatabasePath(const std::string& suffix) {
    const auto tick = std::chrono::steady_clock::now().time_since_epoch().count();
    return (std::filesystem::temp_directory_path() /
            ("themis_query_engine_di_" + suffix + "_" + std::to_string(tick))).string();
}

struct RocksProviders {
    std::string path;
    std::shared_ptr<StorageEngine> storage;
    std::shared_ptr<IndexManager> indexes;
};

RocksProviders openRocksProviders(const std::string& suffix) {
    RocksProviders providers{temporaryDatabasePath(suffix), nullptr, nullptr};
    providers.storage = StorageEngine::createDefault();
    EXPECT_TRUE(providers.storage->open(providers.path))
        << "failed to open " << providers.path;
    providers.indexes = IndexManager::createDefault();
    providers.indexes->setStorage(providers.storage);
    providers.indexes->setRocksDB(providers.storage->rawDBShared());
    return providers;
}

class OversizedIndexManager final : public MockIndexManager {
public:
    Result<std::vector<std::string>> lookupSecondaryIndex(
        std::string_view, std::string_view, std::string_view) const override {
        std::vector<std::string> keys(1'000'001);
        for (size_t i = 0; i < keys.size(); ++i) keys[i] = std::to_string(i);
        return Ok(std::move(keys));
    }
};

} // namespace

TEST(QueryEngineProviderExecutionTest, InjectedResultCapIsTerminal) {
    auto engine = QueryEngineBuilder()
        .withStorage(std::make_shared<MockStorageEngine>())
        .withIndexManager(std::make_shared<OversizedIndexManager>())
        .build();
    query::ConjunctiveQuery query{"users", {{"state", "active"}}};

    auto entities = engine->executeAndEntities(query);
    ASSERT_FALSE(entities);
    EXPECT_EQ(entities.error().code(),
              errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
}

TEST(QueryEngineProviderExecutionTest, ListsReadsAndQueriesThroughInjectedRocksProviders) {
    auto providers = openRocksProviders("execute");
    ASSERT_NE(providers.storage, nullptr);
    auto* secondary = providers.indexes->getSecondaryIndexManager().get();
    ASSERT_NE(secondary, nullptr);
    ASSERT_TRUE(providers.indexes
                    ->createSecondaryIndex("users", "state")
                    .has_value());

    ASSERT_TRUE(secondary->put(
        "users",
        BaseEntity::fromFields("u1", {{"state", std::string("active")}})).ok);
    ASSERT_TRUE(secondary->put(
        "users",
        BaseEntity::fromFields("u2", {{"state", std::string("inactive")}})).ok);

    auto engine = QueryEngineBuilder()
        .withStorage(providers.storage)
        .withIndexManager(providers.indexes)
        .build();

    auto collections = engine->listCollectionsChecked();
    ASSERT_TRUE(collections) << collections.error().message();
    EXPECT_EQ(*collections, (std::vector<std::string>{"users"}));

    query::ConjunctiveQuery query{"users", {{"state", "active"}}};
    auto keys = engine->executeAndKeys(query);
    ASSERT_TRUE(keys) << keys.error().message();
    EXPECT_EQ(*keys, (std::vector<std::string>{"u1"}));

    auto entities = engine->executeAndEntities(query);
    ASSERT_TRUE(entities) << entities.error().message();
    ASSERT_EQ(entities->size(), 1u);
    EXPECT_EQ(entities->front().getPrimaryKey(), "u1");

    query::ConjunctiveQuery missing{"users", {{"state", "missing"}}};
    auto missing_result = engine->executeAndKeys(missing);
    ASSERT_TRUE(missing_result) << missing_result.error().message();
    EXPECT_TRUE(missing_result->empty());

    query::ConjunctiveQuery unavailable_index{
        "users", {{"not-indexed", "active"}}};
    auto index_error = engine->executeAndKeys(unavailable_index);
    ASSERT_FALSE(index_error);
    EXPECT_EQ(index_error.error().code(),
              errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED);

    providers.storage->close();
    std::filesystem::remove_all(providers.path);
}

TEST(QueryEngineProviderExecutionTest, LateBindingChangesActualPrimaryKeyRead) {
    auto first = openRocksProviders("first");
    auto second = openRocksProviders("second");

    const auto first_blob =
        BaseEntity::fromFields("key", {{"provider", "first"}}).serialize();
    const auto second_blob =
        BaseEntity::fromFields("key", {{"provider", "second"}}).serialize();
    ASSERT_TRUE(first.storage->put(
        "rel:items:key", std::string(first_blob.begin(), first_blob.end())).has_value());
    ASSERT_TRUE(second.storage->put(
        "rel:items:key", std::string(second_blob.begin(), second_blob.end())).has_value());

    auto engine = QueryEngineBuilder()
        .withStorage(first.storage)
        .withIndexManager(first.indexes)
        .build();
    query::ConjunctiveQuery query;
    query.table = "items";
    query.pk_eq = "key";

    auto before = engine->executeAndEntities(query);
    ASSERT_TRUE(before) << before.error().message();
    ASSERT_EQ(before->size(), 1u);
    EXPECT_EQ(before->front().getFieldString("provider"), "first");

    engine->setStorage(second.storage);
    auto after = engine->executeAndEntities(query);
    ASSERT_TRUE(after) << after.error().message();
    ASSERT_EQ(after->size(), 1u);
    EXPECT_EQ(after->front().getFieldString("provider"), "second");

    query.pk_eq = "absent";
    auto absent = engine->executeAndEntities(query);
    ASSERT_TRUE(absent) << absent.error().message();
    EXPECT_TRUE(absent->empty());

    ASSERT_TRUE(second.storage->put(
        "rel:items:corrupt", std::string("{not-valid-json")).has_value());
    query.pk_eq = "corrupt";
    auto corrupt = engine->executeAndEntities(query);
    ASSERT_FALSE(corrupt);
    EXPECT_EQ(corrupt.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);

    first.storage->close();
    second.storage->close();
    std::filesystem::remove_all(first.path);
    std::filesystem::remove_all(second.path);
}

TEST(QueryEngineProviderExecutionTest, PropagatesUnavailableBackendAndCancellation) {
    auto providers = openRocksProviders("errors");
    auto engine = QueryEngineBuilder()
        .withStorage(nullptr)
        .withIndexManager(providers.indexes)
        .build();

    query::ConjunctiveQuery collection_query{"users", {{"state", "active"}}};
    auto unavailable = engine->executeAndKeys(collection_query);
    ASSERT_FALSE(unavailable);
    EXPECT_EQ(unavailable.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    engine->setStorage(providers.storage);
    providers.storage->close();
    query::ConjunctiveQuery primary_key_query;
    primary_key_query.table = "users";
    primary_key_query.pk_eq = "u1";
    auto backend_error = engine->executeAndKeys(primary_key_query);
    ASSERT_FALSE(backend_error);
    EXPECT_EQ(backend_error.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);

    auto token = std::make_shared<query::QueryCancellationToken>();
    token->cancel();
    query::StopReason stop_reason = query::StopReason::None;
    auto cancelled = engine->executeAndEntities(
        collection_query, query::RequestContext(token), &stop_reason);
    ASSERT_FALSE(cancelled);
    EXPECT_EQ(cancelled.error().code(), errors::ErrorCode::ERR_QUERY_CANCELLED);
    EXPECT_EQ(stop_reason, query::StopReason::Cancelled);

    query::StopReason deadline_stop = query::StopReason::None;
    auto expired = engine->executeAndKeys(
        collection_query,
        query::RequestContext(
            nullptr,
            query::RequestContext::Clock::now() - std::chrono::milliseconds(1)),
        &deadline_stop);
    ASSERT_FALSE(expired);
    EXPECT_EQ(expired.error().code(), errors::ErrorCode::ERR_QUERY_TIMEOUT);
    EXPECT_EQ(deadline_stop, query::StopReason::DeadlineExceeded);

    std::filesystem::remove_all(providers.path);
}
