#include <gtest/gtest.h>

#include "llm/lora_framework/adapter_consistency_checker.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace themis::llm::lora;

class AdapterConsistencyCheckerTest : public ::testing::Test {
protected:
    void SetUp() override {
        AdapterConsistencyChecker::Config config;
        config.enable_checksums = true;
        config.enable_signatures = true;
        checker_ = std::make_unique<AdapterConsistencyChecker>(config);
    }

    std::unique_ptr<AdapterConsistencyChecker> checker_;
};

TEST_F(AdapterConsistencyCheckerTest, CalculateChecksum) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};
    const std::string checksum = checker_->calculateChecksum(data);

    EXPECT_EQ(checksum.size(), 64);
}

TEST_F(AdapterConsistencyCheckerTest, VerifyChecksum) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};
    const std::string checksum = checker_->calculateChecksum(data);

    EXPECT_TRUE(checker_->verifyChecksum(data, checksum));
    EXPECT_FALSE(checker_->verifyChecksum(data, "invalid_checksum"));
}

TEST_F(AdapterConsistencyCheckerTest, ChecksumConsistency) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};

    EXPECT_EQ(checker_->calculateChecksum(data), checker_->calculateChecksum(data));
}

TEST_F(AdapterConsistencyCheckerTest, GenerateSignature) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};
    const std::string signature = checker_->generateSignature(data);

    EXPECT_FALSE(signature.empty());
}

TEST_F(AdapterConsistencyCheckerTest, VerifySignature) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};
    const std::string signature = checker_->generateSignature(data);

    EXPECT_TRUE(checker_->verifySignature(data, signature, ""));
}

TEST_F(AdapterConsistencyCheckerTest, CheckAdapter) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};
    AdapterMetadata metadata;
    metadata.adapter_id = "test_adapter";
    metadata.base_model = "llama-2-7b";
    metadata.version = "1";
    metadata.updated_at = std::chrono::system_clock::now();
    metadata.checksum = checker_->calculateChecksum(data);
    metadata.signature = checker_->generateSignature(data);

    const auto result = checker_->checkAdapter("test_adapter", data, metadata);

    EXPECT_TRUE(result.is_valid);
    EXPECT_TRUE(result.signature_valid);
    EXPECT_EQ(result.version, "1");
    EXPECT_FALSE(result.checksum.empty());
}

TEST_F(AdapterConsistencyCheckerTest, CheckAdapterRejectsInvalidChecksum) {
    const std::vector<uint8_t> data{1, 2, 3, 4, 5};
    AdapterMetadata metadata;
    metadata.adapter_id = "test_adapter";
    metadata.version = "1";
    metadata.checksum = "invalid_checksum";

    const auto result = checker_->checkAdapter("test_adapter", data, metadata);

    EXPECT_FALSE(result.is_valid);
    EXPECT_FALSE(result.error_message.empty());
}

TEST_F(AdapterConsistencyCheckerTest, CompareVersions) {
    ConsistencyCheckResult local;
    local.version = "1";
    local.timestamp = 1000;

    ConsistencyCheckResult remote;
    remote.version = "2";
    remote.timestamp = 2000;

    EXPECT_EQ(checker_->compareVersions(local, remote), -1);
    EXPECT_EQ(checker_->compareVersions(remote, local), 1);
    EXPECT_EQ(checker_->compareVersions(local, local), 0);
}

TEST_F(AdapterConsistencyCheckerTest, TimestampBreaksVersionTie) {
    ConsistencyCheckResult local;
    local.version = "1";
    local.timestamp = 1000;

    ConsistencyCheckResult remote;
    remote.version = "1";
    remote.timestamp = 2000;

    EXPECT_EQ(checker_->compareVersions(local, remote), -1);
}

TEST_F(AdapterConsistencyCheckerTest, ResolveConflictKeepsNewerVersion) {
    ConsistencyCheckResult local;
    local.version = "1";
    local.timestamp = 1000;

    ConsistencyCheckResult remote;
    remote.version = "2";
    remote.timestamp = 2000;

    const auto winner = checker_->resolveConflict(local, remote);

    EXPECT_EQ(winner.version, "2");
    EXPECT_EQ(winner.timestamp, 2000);
}
