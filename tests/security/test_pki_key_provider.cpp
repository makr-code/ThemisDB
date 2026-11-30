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
            std::shared_ptr<themis::utils::VCCPKIClient>{}, db_, "test-service");
    }

    void TearDown() override {
        provider_.reset();
        db_.reset();
        std::filesystem::remove_all(path_);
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

} // namespace
