// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include "user_storage_encrypted/command_timeout_manager.hpp"
#include "user_storage_encrypted/key_derivation_service.hpp"
#include "user_storage_encrypted/key_rotation_scheduler.hpp"
#include "user_storage_encrypted/multi_level_storage.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace themis::plugins::user_storage {
namespace {

class UserStorageIntegrityTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = std::filesystem::temp_directory_path() /
                ("themis_user_storage_integrity_" + std::to_string(
                    static_cast<unsigned long>(::testing::UnitTest::GetInstance()->random_seed())));
        std::filesystem::create_directories(root_);
    }

    void TearDown() override {
        Argon2idKeyDerivationService::setDeriveKeyFn({});
        std::error_code ec;
        std::filesystem::remove_all(root_, ec);
    }

    std::string plainConfiguration() const {
        return R"({"multi_level_storage":{"levels":[{"name":"offen","encrypted":false,"path":")" +
               root_.string() + R"("}]}})";
    }

    std::filesystem::path root_;
};

TEST_F(UserStorageIntegrityTest, RejectsMissingConfigurationInsteadOfDefaulting) {
    MultiLevelEncryptedStorage storage;
    EXPECT_FALSE(storage.initialize(nullptr));
    EXPECT_FALSE(storage.initialize("{}"));
    EXPECT_FALSE(storage.initialize(R"({"multi_level_storage":{}})"));
}

TEST_F(UserStorageIntegrityTest, RejectsAmbiguousOrUnsupportedConfiguration) {
    MultiLevelEncryptedStorage storage;
    const auto duplicate = R"({
        "multi_level_storage": {"levels": [
            {"name":"offen","encrypted":false,"path":"/tmp/themis-a"},
            {"name":"offen","encrypted":false,"path":"/tmp/themis-b"}
        ]}})";
    EXPECT_FALSE(storage.initialize(duplicate));

    const auto unsupported = R"({
        "multi_level_storage": {"levels": [{
            "name":"geheim","encrypted":true,
            "encrypted_dir":"/tmp/themis-encrypted",
            "mount_point":"/tmp/themis-mounted",
            "encryption":{"backend":"fscrypt","key_id":"test","key_provider":"mock"}
        }]}})";
    EXPECT_FALSE(storage.initialize(unsupported));
}

TEST_F(UserStorageIntegrityTest, ListUsersFailsInsteadOfReturningPartialData) {
    MultiLevelEncryptedStorage storage;
    const auto config = plainConfiguration();
    ASSERT_TRUE(storage.initialize(config.c_str()));

    std::filesystem::create_directories(root_ / "users");
    std::ofstream(root_ / "users" / "broken.json") << R"({"user_id":)";

    auto users = storage.listUsers(SecurityLevel::OFFEN);
    EXPECT_TRUE(users.isError());
    EXPECT_NE(users.error().find("broken.json"), std::string::npos);
}

TEST_F(UserStorageIntegrityTest, ListGroupsFailsInsteadOfReturningPartialData) {
    MultiLevelEncryptedStorage storage;
    const auto config = plainConfiguration();
    ASSERT_TRUE(storage.initialize(config.c_str()));

    std::filesystem::create_directories(root_ / "groups");
    std::ofstream(root_ / "groups" / "broken.json") << R"({"group_id":)";

    auto groups = storage.listGroups(SecurityLevel::OFFEN);
    EXPECT_TRUE(groups.isError());
    EXPECT_NE(groups.error().find("broken.json"), std::string::npos);
}

TEST_F(UserStorageIntegrityTest, SchedulerRejectsUnboundedOrCallbacklessIntervals) {
    KeyRotationScheduler scheduler;
    EXPECT_TRUE(scheduler.initialize(0).isError());
    EXPECT_TRUE(scheduler.initialize(-1).isError());
    EXPECT_TRUE(scheduler.scheduleRotation(
        SecurityLevel::GEHEIM, 0, false, {}).isError());
    EXPECT_TRUE(scheduler.scheduleRotation(
        SecurityLevel::GEHEIM, 1, true, {}).isError());
}

TEST_F(UserStorageIntegrityTest, InjectedKdfFailureDoesNotSilentlyFallback) {
    Argon2idKeyDerivationService::setDeriveKeyFn(
        [](const auto&, const auto&) -> Result<std::vector<std::uint8_t>> {
            throw std::runtime_error("provider unavailable");
        });

    const Argon2idKeyDerivationService service;
    auto result = service.deriveKey({1}, {2});
    EXPECT_TRUE(result.isError());
    EXPECT_NE(result.error().find("Injected KDF failed"), std::string::npos);
}

#if !defined(_WIN32)
TEST_F(UserStorageIntegrityTest, RecoveryWaitIsBoundedAndReapsChild) {
    const pid_t child = fork();
    ASSERT_NE(child, -1);
    if (child == 0) {
        execlp("sleep", "sleep", "30", nullptr);
        _exit(127);
    }

    int status = 0;
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(CommandTimeoutManager::waitForProcess(
        child, std::chrono::milliseconds(50), status));
    EXPECT_LT(
        std::chrono::steady_clock::now() - start,
        std::chrono::seconds(3));

    int ignored = 0;
    EXPECT_EQ(waitpid(child, &ignored, WNOHANG), -1);
}
#endif

}  // namespace
}  // namespace themis::plugins::user_storage
