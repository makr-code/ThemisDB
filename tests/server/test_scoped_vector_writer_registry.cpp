#include <gtest/gtest.h>

#include "index/vector_index.h"
#include "server/scoped_vector_writer_registry.h"
#include "storage/rocksdb_wrapper.h"
#include "themis/base/interfaces/index_interface.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace {

class ScopedVectorWriterRegistryTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis_scoped_writer_registry_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()));
        themis::RocksDBWrapper::Config config;
        config.db_path = path_.string();
        storage_ = std::make_unique<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());
        first_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        second_ = std::make_shared<themis::VectorIndexManager>(*storage_);
    }

    void TearDown() override {
        second_.reset();
        first_.reset();
        storage_->close();
        storage_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    std::filesystem::path path_;
    std::unique_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::VectorIndexManager> first_;
    std::shared_ptr<themis::VectorIndexManager> second_;
};

TEST_F(ScopedVectorWriterRegistryTest, ResolvesOnlyExactTenantCollectionAndIndex) {
    themis::server::ScopedVectorWriterRegistry registry;
    ASSERT_TRUE(registry.registerWriter({
        "tenant-a", "docs-a", "vectors-a", first_}));

    const auto found =
        registry.lookup("tenant-a", "docs-a", "vectors-a");
    ASSERT_TRUE(found);
    EXPECT_EQ(found->tenant_id, "tenant-a");
    EXPECT_EQ(found->collection, "docs-a");
    EXPECT_EQ(found->logical_index_name, "vectors-a");
    EXPECT_EQ(found->manager, first_);

    EXPECT_FALSE(registry.lookup("tenant-b", "docs-a", "vectors-a"));
    EXPECT_FALSE(registry.lookup("tenant-a", "docs-b", "vectors-a"));
    EXPECT_FALSE(registry.lookup("tenant-a", "docs-a", "vectors-b"));
    EXPECT_FALSE(registry.lookup("tenant-a", "", "vectors-a"));
    EXPECT_EQ(registry.size(), 1u);
}

TEST_F(ScopedVectorWriterRegistryTest, ReaderResolverUsesExactBindingWithoutIndexInput) {
    themis::server::ScopedVectorWriterRegistry registry;
    ASSERT_TRUE(registry.registerWriter({
        "tenant-a", "docs-a", "vectors-a", first_}));

    const auto provider = registry.resolve("tenant-a", "docs-a");
    ASSERT_TRUE(provider);
    EXPECT_EQ(provider->getName(), "vectors-a");
    EXPECT_FALSE(registry.resolve("tenant-b", "docs-a"));
    EXPECT_FALSE(registry.resolve("tenant-a", "docs-b"));
}

TEST_F(ScopedVectorWriterRegistryTest, RejectsDuplicateAndAmbiguousBindings) {
    themis::server::ScopedVectorWriterRegistry registry;
    ASSERT_TRUE(registry.registerWriter({
        "tenant-a", "docs-a", "shared-name", first_}));
    EXPECT_FALSE(registry.registerWriter({
        "tenant-a", "docs-a", "other-name", second_}));

    const auto found = registry.lookup("tenant-a", "docs-a");
    ASSERT_TRUE(found);
    EXPECT_EQ(found->manager, first_);

    ASSERT_TRUE(registry.registerWriter({
        "tenant-a", "docs-b", "shared-name", second_}));
    EXPECT_FALSE(registry.lookup("", "docs-a", "shared-name"));
    EXPECT_FALSE(registry.lookup("tenant-a", "", "shared-name"));
}

TEST_F(ScopedVectorWriterRegistryTest, RejectsIncompleteBindingsAndUnregisters) {
    themis::server::ScopedVectorWriterRegistry registry;
    EXPECT_FALSE(registry.registerWriter({"", "docs", "vectors", first_}));
    EXPECT_FALSE(registry.registerWriter({"tenant", "", "vectors", first_}));
    EXPECT_FALSE(registry.registerWriter({"tenant", "docs", "", first_}));
    EXPECT_FALSE(registry.registerWriter({
        "tenant", "docs", "vectors", nullptr}));

    ASSERT_TRUE(registry.registerWriter({
        "tenant", "docs", "vectors", first_}));
    EXPECT_TRUE(registry.unregister("tenant", "docs"));
    EXPECT_FALSE(registry.lookup("tenant", "docs", "vectors"));
    EXPECT_FALSE(registry.unregister("tenant", "docs"));
    EXPECT_EQ(registry.size(), 0u);
}

} // namespace
