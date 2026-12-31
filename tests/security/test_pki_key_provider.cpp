#include <gtest/gtest.h>

#include "security/pki_key_provider.h"
#include "storage/rocksdb_wrapper.h"

#include <chrono>
#include <filesystem>
#include <memory>

namespace {

class PKIKeyProviderTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                ("themis_pki_provider_test_" + std::to_string(suffix));
        themis::RocksDBWrapper::Config config;
        config.db_path = path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        provider_ = std::make_unique<themis::security::PKIKeyProvider>(
            db_, "test-service");
    }

    void TearDown() override {
        provider_.reset();
        if (db_) {
            db_->close();
            db_.reset();
        }
        std::filesystem::remove_all(path_);
    }

    void ReopenDatabase() {
        ASSERT_NE(db_, nullptr);
        ASSERT_TRUE(db_->close());
        db_.reset();
        themis::RocksDBWrapper::Config config;
        config.db_path = path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
    }

    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::security::PKIKeyProvider> provider_;
};

TEST_F(PKIKeyProviderTest, KeyLookupAndRotationDoNotDeadlock) {
    const auto dek = provider_->getKey("dek");
    const auto field = provider_->getKey("audit");
    EXPECT_EQ(dek.size(), 32);
    EXPECT_EQ(field.size(), 32);
    EXPECT_EQ(provider_->getKey("audit"), field);

    const auto previous_version = provider_->getCurrentDEKVersion();
    const auto new_version = provider_->rotateDEK();
    EXPECT_GT(new_version, previous_version);
    EXPECT_EQ(provider_->getKey("dek", previous_version), dek);
    EXPECT_NE(provider_->getKey("dek"), dek);
    EXPECT_NE(provider_->getKey("audit"), field);
}

TEST_F(PKIKeyProviderTest, RotationPersistsActiveVersionAndPreservesOldDEKAfterRestart) {
    const auto v1 = provider_->getKey("dek");
    const auto v2_number = provider_->rotateDEK();
    const auto v2 = provider_->getKey("dek");
    ASSERT_EQ(v2_number, 2u);
    ASSERT_NE(v2, v1);

    provider_.reset();
    ReopenDatabase();
    provider_ =
        std::make_unique<themis::security::PKIKeyProvider>(db_, "test-service");

    EXPECT_EQ(provider_->getCurrentDEKVersion(), v2_number);
    EXPECT_EQ(provider_->getKey("dek"), v2);
    EXPECT_EQ(provider_->getKey("dek", 1), v1);
    EXPECT_TRUE(db_->get("dek:encrypted:v1").value());
    EXPECT_TRUE(db_->get("dek:encrypted:v2").value());
    const auto active = db_->get("dek:active-version");
    ASSERT_TRUE(active);
    ASSERT_TRUE(active.value());
    EXPECT_EQ(std::string(active.value()->begin(), active.value()->end()), "2");
}

TEST_F(PKIKeyProviderTest, ConstructionFailsWhenActiveVersionStateIsMissing) {
    ASSERT_EQ(provider_->rotateDEK(), 2u);
    provider_.reset();
    ASSERT_TRUE(db_->del("dek:active-version"));

    EXPECT_THROW(
        std::make_unique<themis::security::PKIKeyProvider>(db_, "test-service"),
        std::runtime_error);
}

TEST_F(PKIKeyProviderTest, ConstructionFailsWhenActiveVersionStateIsCorrupt) {
    provider_.reset();
    const std::string corrupt = "not-a-version";
    ASSERT_TRUE(db_->put(
        "dek:active-version",
        std::vector<uint8_t>(corrupt.begin(), corrupt.end())));

    EXPECT_THROW(
        std::make_unique<themis::security::PKIKeyProvider>(db_, "test-service"),
        std::runtime_error);
}

TEST_F(PKIKeyProviderTest, ConstructionFailsWhenActiveVersionReferencesMissingDEK) {
    ASSERT_EQ(provider_->rotateDEK(), 2u);
    provider_.reset();
    ASSERT_TRUE(db_->del("dek:encrypted:v2"));

    EXPECT_THROW(
        std::make_unique<themis::security::PKIKeyProvider>(db_, "test-service"),
        std::runtime_error);
}

TEST_F(PKIKeyProviderTest, ExistingGroupDEKLookupReturnsPersistedKeyAfterReopen) {
    const auto original = provider_->getGroupDEK("investigations");
    ASSERT_EQ(original.size(), 32u);

    provider_.reset();
    provider_ = std::make_unique<themis::security::PKIKeyProvider>(
        db_, "test-service");

    const auto restored = provider_->getExistingGroupDEK("investigations");
    ASSERT_TRUE(restored);
    EXPECT_EQ(*restored, original);
}

TEST_F(PKIKeyProviderTest, ExistingGroupDEKLookupReportsConfirmedAbsenceWithoutWrites) {
    const auto result = provider_->getExistingGroupDEK("unknown-group");
    EXPECT_FALSE(result);

    const auto metadata = db_->get("key:group:unknown-group:meta");
    const auto key = db_->get("key:group:unknown-group:v1");
    ASSERT_TRUE(metadata);
    ASSERT_TRUE(key);
    EXPECT_FALSE(metadata.value());
    EXPECT_FALSE(key.value());
}

TEST_F(PKIKeyProviderTest, ExistingGroupDEKLookupPropagatesStorageReadFailureWithoutWrites) {
    ASSERT_EQ(provider_->getGroupDEK("cached-group").size(), 32u);
    const auto metadata_before = db_->get("key:group:cached-group:meta");
    const auto key_before = db_->get("key:group:cached-group:v1");
    ASSERT_TRUE(metadata_before);
    ASSERT_TRUE(key_before);
    ASSERT_TRUE(metadata_before.value());
    ASSERT_TRUE(key_before.value());

    ASSERT_TRUE(db_->close());

    EXPECT_THROW(
        (void)provider_->getExistingGroupDEK("cached-group"),
        themis::StorageReadException);

    ASSERT_TRUE(db_->open());
    const auto metadata_after = db_->get("key:group:cached-group:meta");
    const auto key_after = db_->get("key:group:cached-group:v1");
    ASSERT_TRUE(metadata_after);
    ASSERT_TRUE(key_after);
    EXPECT_EQ(metadata_after.value(), metadata_before.value());
    EXPECT_EQ(key_after.value(), key_before.value());
}

TEST_F(PKIKeyProviderTest, ExistingGroupDEKLookupRejectsMalformedRecordWithoutWrites) {
    ASSERT_EQ(provider_->getGroupDEK("damaged-group").size(), 32u);
    provider_.reset();

    const std::vector<uint8_t> malformed_record(8, 0x5a);
    ASSERT_TRUE(db_->put("key:group:damaged-group:v1", malformed_record));
    const auto metadata_before = db_->get("key:group:damaged-group:meta");
    ASSERT_TRUE(metadata_before);
    ASSERT_TRUE(metadata_before.value());

    provider_ = std::make_unique<themis::security::PKIKeyProvider>(
        db_, "test-service");
    EXPECT_THROW(
        (void)provider_->getExistingGroupDEK("damaged-group"),
        std::runtime_error);

    const auto metadata_after = db_->get("key:group:damaged-group:meta");
    const auto key_after = db_->get("key:group:damaged-group:v1");
    ASSERT_TRUE(metadata_after);
    ASSERT_TRUE(key_after);
    EXPECT_EQ(metadata_after.value(), metadata_before.value());
    EXPECT_EQ(key_after.value(), std::make_optional(malformed_record));
}

} // namespace
