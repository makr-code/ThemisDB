#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <map>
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

std::map<std::string, std::string> snapshotDatabase(RocksDBWrapper& db) {
    std::map<std::string, std::string> snapshot;
    const auto scan = db.scanPrefix(
        "", [&snapshot](std::string_view key, std::string_view value) {
            snapshot.emplace(std::string(key), std::string(value));
            return true;
        });
    EXPECT_TRUE(scan);
    return snapshot;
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

TEST(SecondaryIndexGenerationTest,
     ExactRecreationIsIdempotentAcrossAllSecondaryIndexCategories) {
    RocksDBWrapper::Config config;
    config.db_path = makeTempPath();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);

    ASSERT_TRUE(index.put(
        "regular", BaseEntity::fromFields(
                       "regular-1", {{"value", "alpha"}})).ok);
    ASSERT_TRUE(index.createIndex("regular", "value").ok);

    ASSERT_TRUE(index.put(
        "composite", BaseEntity::fromFields(
                         "composite-1",
                         {{"first", "alpha"}, {"second", "beta"}})).ok);
    ASSERT_TRUE(index.createCompositeIndex(
        "composite", {"first", "second"}).ok);

    ASSERT_TRUE(index.put(
        "sparse", BaseEntity::fromFields(
                      "sparse-1", {{"value", "alpha"}})).ok);
    ASSERT_TRUE(index.createSparseIndex("sparse", "value").ok);

    ASSERT_TRUE(index.put(
        "range", BaseEntity::fromFields(
                     "range-1", {{"value", "10"}})).ok);
    ASSERT_TRUE(index.createRangeIndex("range", "value").ok);

    ASSERT_TRUE(index.createGeoIndex("geo", "location").ok);
    ASSERT_TRUE(index.put(
        "geo", BaseEntity::fromFields(
                   "geo-1",
                   {{"location_lat", "52.5200"},
                    {"location_lon", "13.4050"}})).ok);

    ASSERT_TRUE(index.createTTLIndex("ttl", "created_at", 60).ok);
    ASSERT_TRUE(index.put(
        "ttl", BaseEntity::fromFields(
                   "ttl-1", {{"created_at", "1700000000"}})).ok);

    SecondaryIndexManager::FulltextConfig fulltext;
    fulltext.stemming_enabled = true;
    fulltext.language = "en";
    fulltext.stopwords_enabled = true;
    fulltext.stopwords = {"the"};
    fulltext.normalize_umlauts = true;
    ASSERT_TRUE(index.createFulltextIndex(
        "fulltext", "body", fulltext).ok);
    ASSERT_TRUE(index.put(
        "fulltext", BaseEntity::fromFields(
                        "fulltext-1", {{"body", "The archive"}})).ok);

    ASSERT_TRUE(index.createPartialIndex(
        "partial", "state", "state = 'ready'").ok);
    ASSERT_TRUE(index.put(
        "partial", BaseEntity::fromFields(
                       "partial-1", {{"state", "ready"}})).ok);

    const auto before = snapshotDatabase(db);
    ASSERT_TRUE(index.createIndex("regular", "value").ok);
    ASSERT_TRUE(index.createCompositeIndex(
        "composite", {"first", "second"}).ok);
    ASSERT_TRUE(index.createSparseIndex("sparse", "value").ok);
    ASSERT_TRUE(index.createRangeIndex("range", "value").ok);
    ASSERT_TRUE(index.createGeoIndex("geo", "location").ok);
    ASSERT_TRUE(index.createTTLIndex("ttl", "created_at", 60).ok);
    ASSERT_TRUE(index.createFulltextIndex(
        "fulltext", "body", fulltext).ok);
    ASSERT_TRUE(index.createPartialIndex(
        "partial", "state", "state = 'ready'").ok);

    EXPECT_EQ(snapshotDatabase(db), before);
    EXPECT_TRUE(index.hasIndex("regular", "value"));
    EXPECT_TRUE(index.hasCompositeIndex(
        "composite", {"first", "second"}));
    EXPECT_TRUE(index.hasSparseIndex("sparse", "value"));
    EXPECT_TRUE(index.hasRangeIndex("range", "value"));
    EXPECT_TRUE(index.hasGeoIndex("geo", "location"));
    EXPECT_TRUE(index.hasTTLIndex("ttl", "created_at"));
    EXPECT_TRUE(index.hasFulltextIndex("fulltext", "body"));
    EXPECT_TRUE(index.hasPartialIndex("partial", "state"));

    db.close();
}

TEST(SecondaryIndexGenerationTest,
     DefinitionChangesAreRejectedWithoutMutatingActiveIndexes) {
    RocksDBWrapper::Config config;
    config.db_path = makeTempPath();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);

    ASSERT_TRUE(index.put(
        "regular", BaseEntity::fromFields(
                       "regular-1", {{"value", "alpha"}})).ok);
    ASSERT_TRUE(index.createIndex("regular", "value", false).ok);

    ASSERT_TRUE(index.put(
        "composite", BaseEntity::fromFields(
                         "composite-1",
                         {{"first", "alpha"}, {"second", "beta"}})).ok);
    ASSERT_TRUE(index.createCompositeIndex(
        "composite", {"first", "second"}, false).ok);

    ASSERT_TRUE(index.put(
        "sparse", BaseEntity::fromFields(
                      "sparse-1", {{"value", "alpha"}})).ok);
    ASSERT_TRUE(index.createSparseIndex("sparse", "value", false).ok);

    ASSERT_TRUE(index.put(
        "range", BaseEntity::fromFields(
                     "range-1", {{"value", "10"}})).ok);
    ASSERT_TRUE(index.createRangeIndex("range", "value").ok);

    ASSERT_TRUE(index.createGeoIndex("geo", "location").ok);
    ASSERT_TRUE(index.put(
        "geo", BaseEntity::fromFields(
                   "geo-1",
                   {{"location_lat", "52.5200"},
                    {"location_lon", "13.4050"}})).ok);
    ASSERT_TRUE(index.createTTLIndex("ttl", "created_at", 60).ok);
    ASSERT_TRUE(index.put(
        "ttl", BaseEntity::fromFields(
                   "ttl-1", {{"created_at", "1700000000"}})).ok);

    SecondaryIndexManager::FulltextConfig fulltext;
    fulltext.language = "en";
    fulltext.stopwords = {"the"};
    ASSERT_TRUE(index.createFulltextIndex(
        "fulltext", "body", fulltext).ok);
    ASSERT_TRUE(index.put(
        "fulltext", BaseEntity::fromFields(
                        "fulltext-1", {{"body", "the archive"}})).ok);

    ASSERT_TRUE(index.createPartialIndex(
        "partial", "state", "state = 'ready'").ok);
    ASSERT_TRUE(index.put(
        "partial", BaseEntity::fromFields(
                       "partial-1", {{"state", "ready"}})).ok);

    const auto before = snapshotDatabase(db);

    EXPECT_FALSE(index.createIndex("regular", "value", true).ok);
    EXPECT_FALSE(index.createCompositeIndex(
        "composite", {"second", "first"}, false).ok);
    EXPECT_FALSE(index.createCompositeIndex(
        "composite", {"first", "changed"}, false).ok);
    EXPECT_FALSE(index.createCompositeIndex(
        "composite", {"first", "second"}, true).ok);
    EXPECT_FALSE(index.createSparseIndex("sparse", "value", true).ok);
    EXPECT_FALSE(index.createSparseIndex("range", "value", false).ok);
    EXPECT_FALSE(index.createTTLIndex("geo", "location", 60).ok);
    EXPECT_FALSE(index.createTTLIndex("ttl", "created_at", 120).ok);

    SecondaryIndexManager::FulltextConfig changed_fulltext = fulltext;
    changed_fulltext.normalize_umlauts = true;
    EXPECT_FALSE(index.createFulltextIndex(
        "fulltext", "body", changed_fulltext).ok);
    EXPECT_FALSE(index.createPartialIndex(
        "partial", "state", "state = 'waiting'").ok);
    EXPECT_FALSE(index.createPartialIndex(
        "partial", "state", "state = 'ready'", true).ok);

    EXPECT_EQ(snapshotDatabase(db), before);
    EXPECT_TRUE(index.hasIndex("regular", "value"));
    EXPECT_TRUE(index.hasCompositeIndex(
        "composite", {"first", "second"}));
    EXPECT_TRUE(index.hasSparseIndex("sparse", "value"));
    EXPECT_TRUE(index.hasRangeIndex("range", "value"));
    EXPECT_TRUE(index.hasGeoIndex("geo", "location"));
    EXPECT_TRUE(index.hasTTLIndex("ttl", "created_at"));
    EXPECT_TRUE(index.hasFulltextIndex("fulltext", "body"));
    EXPECT_TRUE(index.hasPartialIndex("partial", "state"));

    db.close();
}

}  // namespace
