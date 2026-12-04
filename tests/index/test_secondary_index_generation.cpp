#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

namespace {

using namespace themis;

std::string makeTempPath() {
    namespace fs = std::filesystem;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return (fs::temp_directory_path() / ("themis_index_generation_" + std::to_string(now))).string();
}

TEST(SecondaryIndexGenerationTest, CreateBackfillsExistingEntitiesBeforeActivation) {
    RocksDBWrapper::Config config;
    config.db_path = makeTempPath();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);

    ASSERT_TRUE(index.put(
        "items", BaseEntity::fromFields("one", {{"category", "wanted"}})).ok);
    ASSERT_TRUE(index.put(
        "items", BaseEntity::fromFields("two", {{"category", "other"}})).ok);

    ASSERT_TRUE(index.createIndex("items", "category").ok);
    EXPECT_TRUE(index.hasIndex("items", "category"));

    const auto [status, keys] = index.scanKeysEqual("items", "category", "wanted");
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_EQ(keys, (std::vector<std::string>{"one"}));

    db.close();
}

TEST(SecondaryIndexGenerationTest, MetadataWithoutActiveGenerationIsUnavailable) {
    RocksDBWrapper::Config config;
    config.db_path = makeTempPath();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);

    ASSERT_TRUE(db.put(
        "idxmeta:items:category",
        std::vector<uint8_t>{'r', 'e', 'g', 'u', 'l', 'a', 'r'}));
    ASSERT_TRUE(db.put(
        "ridxmeta:items:rank",
        std::vector<uint8_t>{'r', '1'}));

    EXPECT_FALSE(index.hasIndex("items", "category"));
    EXPECT_FALSE(index.hasRangeIndex("items", "rank"));

    const auto [equality_status, equality_keys] =
        index.scanKeysEqual("items", "category", "wanted");
    EXPECT_FALSE(equality_status.ok);
    EXPECT_TRUE(equality_keys.empty());

    const auto [range_status, range_keys] =
        index.scanKeysRange("items", "rank", "1", "2", true, true);
    EXPECT_FALSE(range_status.ok);
    EXPECT_TRUE(range_keys.empty());

    db.close();
}

}  // namespace
