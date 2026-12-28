#include <gtest/gtest.h>

#include "storage/backup_manager.h"
#include "storage/rocksdb_wrapper.h"

#include <algorithm>
#include <cstdint>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>
#include <fstream>
#include <nlohmann/json.hpp>

namespace themis {
namespace {

class BackupOptionFailureTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = std::filesystem::temp_directory_path() /
                ("themis-backup-options-" +
                 std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        std::filesystem::remove_all(root_);

        RocksDBWrapper::Config config;
        config.db_path = (root_ / "db").string();
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        manager_ = std::make_unique<BackupManager>(db_);
    }

    void TearDown() override {
        manager_.reset();
        if (db_) {
            (void)db_->close();
        }
        db_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(root_, ignored);
    }

    std::filesystem::path root_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::unique_ptr<BackupManager> manager_;
};

TEST_F(BackupOptionFailureTest, RejectsEncryptionBeforeMutation) {
    BackupOptions options;
    options.encrypt = true;
    options.encryption_key = "requested-secret";
    std::error_code ec;

    EXPECT_FALSE(manager_->createFullBackup((root_ / "backups").string(), ec,
                                            options));
    EXPECT_EQ(ec, std::make_error_code(std::errc::function_not_supported));
    EXPECT_FALSE(std::filesystem::exists(root_ / "backups"));
}

TEST_F(BackupOptionFailureTest, RejectsUnsupportedCompressionBeforeMutation) {
    BackupOptions options;
    options.compression = CompressionType::GZIP;
    std::error_code ec;

    EXPECT_FALSE(manager_->createFullBackup((root_ / "backups").string(), ec,
                                            options));
    EXPECT_EQ(ec, std::make_error_code(std::errc::function_not_supported));
    EXPECT_FALSE(std::filesystem::exists(root_ / "backups"));
}

TEST_F(BackupOptionFailureTest, PropagatesRemoteDeliveryFailure) {
    BackupOptions options;
    options.storage = StorageBackend::S3;
    options.storage_path = "not-a-cloud-uri";
    std::error_code ec;

    EXPECT_FALSE(manager_->createFullBackup((root_ / "backups").string(), ec,
                                            options));
    EXPECT_EQ(ec, std::make_error_code(std::errc::io_error));
    EXPECT_TRUE(std::filesystem::exists(root_ / "backups"));
}

TEST_F(BackupOptionFailureTest, FullBackupRoundTripsWithSealedArtifacts) {
    ASSERT_TRUE(db_->put("sealed:key", {'o', 'r', 'i', 'g', 'i', 'n'}));
    auto backup = manager_->createFullBackup((root_ / "backups").string());
    ASSERT_TRUE(backup.has_value()) << backup.error().message();
    EXPECT_TRUE(std::filesystem::is_regular_file(
        std::filesystem::path(*backup) / "INTEGRITY_MANIFEST.json"));
    EXPECT_TRUE(manager_->verifyBackup(*backup).has_value());

    ASSERT_TRUE(db_->put("sealed:key", {'c', 'h', 'a', 'n', 'g', 'e'}));
    auto restore = manager_->restoreFromBackup(*backup);
    ASSERT_TRUE(restore.has_value()) << restore.error().message();
    auto value = db_->get("sealed:key");
    ASSERT_TRUE(value.has_value() && value->has_value());
    EXPECT_EQ(std::string(value->value().begin(), value->value().end()),
              "origin");
}

TEST_F(BackupOptionFailureTest, CorruptArtifactFailsClosedWithoutMutatingDatabase) {
    ASSERT_TRUE(db_->put("fault:key", {'b', 'a', 'c', 'k', 'u', 'p'}));
    auto backup = manager_->createFullBackup((root_ / "backups").string());
    ASSERT_TRUE(backup.has_value()) << backup.error().message();

    nlohmann::json integrity;
    {
        std::ifstream input(std::filesystem::path(*backup) /
                            "INTEGRITY_MANIFEST.json");
        ASSERT_TRUE(input);
        input >> integrity;
    }
    ASSERT_TRUE(integrity.is_array());
    ASSERT_FALSE(integrity.empty());
    const std::string relative_path =
        integrity.front().value("path", std::string{});
    ASSERT_FALSE(relative_path.empty());
    {
        std::ofstream output(std::filesystem::path(*backup) / relative_path,
                             std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(output);
        output << "corruption";
    }

    ASSERT_TRUE(db_->put("fault:key", {'l', 'i', 'v', 'e'}));
    auto result_verify = manager_->verifyBackup(*backup);
    EXPECT_FALSE(result_verify.has_value());

    auto result_restore = manager_->restoreFromBackup(*backup);
    EXPECT_FALSE(result_restore.has_value());
    std::error_code ec;
    const auto detailed = manager_->restoreFromBackupDetailed(*backup, ec);
    EXPECT_FALSE(detailed.ok);
    EXPECT_EQ(detailed.phase, BackupRestorePhase::Integrity);
    EXPECT_EQ(ec, std::make_error_code(std::errc::io_error));

    auto value = db_->get("fault:key");
    ASSERT_TRUE(value.has_value() && value->has_value());
    EXPECT_EQ(std::string(value->value().begin(), value->value().end()), "live");
}

TEST_F(BackupOptionFailureTest, InvalidManifestExposesPhaseAndPreservesStore) {
    ASSERT_TRUE(db_->put("manifest:key", {'b', 'a', 's', 'e'}));
    auto backup = manager_->createFullBackup((root_ / "backups").string());
    ASSERT_TRUE(backup.has_value()) << backup.error().message();
    {
        std::ofstream manifest(
            std::filesystem::path(*backup) / "MANIFEST.json",
            std::ios::binary | std::ios::trunc);
        manifest << "{\"type\":";
    }
    ASSERT_TRUE(db_->put("manifest:key", {'l', 'i', 'v', 'e'}));

    std::error_code ec;
    const auto restore =
        manager_->restoreFromBackupDetailed(*backup, ec);
    EXPECT_FALSE(restore.ok);
    EXPECT_EQ(restore.phase, BackupRestorePhase::Manifest);
    EXPECT_EQ(ec, std::make_error_code(std::errc::invalid_argument));
    const auto value = db_->get("manifest:key");
    ASSERT_TRUE(value.has_value() && value->has_value());
    EXPECT_EQ(std::string(value->value().begin(), value->value().end()),
    "live");
}

TEST_F(BackupOptionFailureTest, PitrReplayFailureRestoresPrePitrStore) {
    ASSERT_TRUE(db_->put("pitr:key", {'b', 'a', 's', 'e'}));
    auto backup = manager_->createFullBackup((root_ / "backups").string());
    ASSERT_TRUE(backup.has_value()) << backup.error().message();
    ASSERT_TRUE(db_->put("pitr:key", {'l', 'i', 'v', 'e'}));

    manager_->setWalReplayFn(
        [](const std::string&, std::chrono::system_clock::time_point,
           std::error_code& replay_ec) {
            replay_ec = std::make_error_code(std::errc::io_error);
            return false;
        });
    PITROptions options;
    options.target_time =
        std::chrono::system_clock::now() + std::chrono::seconds(1);
    std::error_code ec;
    EXPECT_FALSE(manager_->performPITR(
        (root_ / "backups").string(), options, ec));
    EXPECT_EQ(ec, std::make_error_code(std::errc::io_error));

    const auto value = db_->get("pitr:key");
    ASSERT_TRUE(value.has_value() && value->has_value());
    EXPECT_EQ(std::string(value->value().begin(), value->value().end()),
    "live");
}

TEST_F(BackupOptionFailureTest, MissingArtifactInventoryFailsVerification) {
    ASSERT_TRUE(db_->put("inventory:key", {'v'}));
    auto backup = manager_->createFullBackup((root_ / "backups").string());
    ASSERT_TRUE(backup.has_value()) << backup.error().message();
    std::error_code ec;
    ASSERT_TRUE(std::filesystem::remove(
        std::filesystem::path(*backup) / "INTEGRITY_MANIFEST.json", ec));
    EXPECT_FALSE(manager_->verifyBackup(*backup).has_value());
}

#if defined(THEMIS_HAS_ZSTD) || defined(THEMIS_HAS_LZ4)
class BackupCompressionRoundTripTest : public ::testing::TestWithParam<CompressionType> {
protected:
    void SetUp() override {
        root_ = std::filesystem::temp_directory_path() /
                ("themis-backup-compression-" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch().count()));
        ASSERT_TRUE(std::filesystem::create_directories(root_));
        RocksDBWrapper::Config config;
        config.db_path = (root_ / "db").string();
        db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        BackupManager::Config manager_config;
        manager_config.backup_base_dir = root_.string();
        manager_ = std::make_unique<BackupManager>(db_, manager_config);
    }

    void TearDown() override {
        manager_.reset();
        if (db_) {
            (void)db_->close();
        }
        std::error_code ec;
        std::filesystem::remove_all(root_, ec);
    }

    const char* suffix() const {
        return GetParam() == CompressionType::ZSTD ? ".zst" : ".lz4";
    }

    std::filesystem::path root_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::unique_ptr<BackupManager> manager_;
};

TEST_P(BackupCompressionRoundTripTest, FullBackupRemainsDiscoverableAndRestores) {
    ASSERT_TRUE(db_->put("roundtrip:key", {'o', 'r', 'i', 'g', 'i', 'n', 'a', 'l'}));
    BackupOptions options;
    options.compression = GetParam();
    std::error_code ec;
    ASSERT_TRUE(manager_->createFullBackup((root_ / "backups").string(), ec,
                                           options))
        << ec.message();

    const auto backups = manager_->listBackups((root_ / "backups").string());
    ASSERT_EQ(backups.size(), 1U);
    const auto backup = root_ / "backups" / backups.front();
    ASSERT_TRUE(std::filesystem::is_regular_file(backup / "MANIFEST.json"));
    nlohmann::json manifest;
    std::ifstream manifest_input(backup / "MANIFEST.json");
    ASSERT_TRUE(manifest_input);
    manifest_input >> manifest;
    EXPECT_EQ(manifest["compression"]["layout"], "per-file-v1");
    bool found_compressed = false;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(backup)) {
        found_compressed |=
            entry.is_regular_file() && entry.path().extension() == suffix();
    }
    EXPECT_TRUE(found_compressed);
    EXPECT_TRUE(manager_->verifyBackup(backup.string()).has_value());

    ASSERT_TRUE(db_->put("roundtrip:key", {'c', 'h', 'a', 'n', 'g', 'e', 'd'}));
    auto restore = manager_->restoreFromBackup(backup.string());
    ASSERT_TRUE(restore.has_value()) << restore.error().message();
    auto value = db_->get("roundtrip:key");
    ASSERT_TRUE(value.has_value() && value->has_value());
    EXPECT_EQ(std::string(value->value().begin(), value->value().end()),
              "original");

    ASSERT_TRUE(db_->put("roundtrip:key",
                         {'c', 'h', 'a', 'n', 'g', 'e', 'd', '2'}));
    restore = manager_->restoreFromBackup(backup.string());
    ASSERT_TRUE(restore.has_value()) << restore.error().message();
    value = db_->get("roundtrip:key");
    ASSERT_TRUE(value.has_value() && value->has_value());
    EXPECT_EQ(std::string(value->value().begin(), value->value().end()),
              "original");
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(
            db_->getConfig().db_path +
            ".backup-manager-restore-transaction")));
    EXPECT_FALSE(std::filesystem::exists(
        std::filesystem::path(
            db_->getConfig().db_path + ".backup-restore-materialized")));
}

TEST_P(BackupCompressionRoundTripTest, DifferentialPayloadMaterializesForVerification) {
    ASSERT_TRUE(db_->put("base:key", {'b', 'a', 's', 'e'}));
    ASSERT_TRUE(manager_->createFullBackup((root_ / "backups").string()).has_value());
    ASSERT_TRUE(db_->put("diff:key", {'d', 'i', 'f', 'f'}));

    BackupOptions options;
    options.compression = GetParam();
    std::error_code ec;
    ASSERT_TRUE(manager_->createDifferentialBackup((root_ / "backups").string(),
                                                    ec, options))
        << ec.message();
    const auto backups = manager_->listBackups((root_ / "backups").string());
    ASSERT_GE(backups.size(), 2U);
    const auto differential_name =
        *std::find_if(backups.begin(), backups.end(), [](const std::string& name) {
            return name.starts_with("diff_");
        });
    const auto differential = root_ / "backups" / differential_name;
    ASSERT_TRUE(differential.filename().string().starts_with("diff_"));
    ASSERT_TRUE(std::filesystem::is_regular_file(
        differential / "MANIFEST.json"));
    bool found_compressed = false;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(differential)) {
        found_compressed |=
            entry.is_regular_file() && entry.path().extension() == suffix();
    }
    EXPECT_TRUE(found_compressed);
    EXPECT_TRUE(manager_->verifyBackup(differential.string()).has_value());
}

std::vector<CompressionType> availableCompressionCodecs() {
    std::vector<CompressionType> codecs;
#if defined(THEMIS_HAS_ZSTD)
    codecs.push_back(CompressionType::ZSTD);
#endif
#if defined(THEMIS_HAS_LZ4)
    codecs.push_back(CompressionType::LZ4);
#endif
    return codecs;
}

INSTANTIATE_TEST_SUITE_P(
    AvailableCodecs, BackupCompressionRoundTripTest,
    ::testing::ValuesIn(availableCompressionCodecs()));
#endif

TEST_F(BackupOptionFailureTest, DifferentialRemoveFailureFailsClosed) {
#if defined(THEMIS_HAS_ZSTD)
    ASSERT_TRUE(db_->put("base:key", {'b'}));
    ASSERT_TRUE(manager_->createFullBackup((root_ / "backups").string()).has_value());
    manager_.reset();

    BackupManager::Config config;
    config.backup_base_dir = root_.string();
    unsigned remove_count = 0;
    config.remove_all_fn =
        [&remove_count](const std::filesystem::path& path,
                        std::error_code& ec) {
            if (++remove_count == 4) {
                ec = std::make_error_code(std::errc::io_error);
                return std::uintmax_t{0};
            }
            return std::filesystem::remove_all(path, ec);
        };
    manager_ = std::make_unique<BackupManager>(db_, config);
    BackupOptions options;
    options.compression = CompressionType::ZSTD;
    std::error_code ec;
    EXPECT_FALSE(manager_->createDifferentialBackup(
        (root_ / "backups").string(), ec, options));
    EXPECT_TRUE(ec);
    const auto differential = manager_->listBackups(
        (root_ / "backups").string()).back();
    EXPECT_TRUE(std::filesystem::is_regular_file(
        root_ / "backups" / differential / "MANIFEST.json"));
#else
    GTEST_SKIP() << "ZSTD unavailable";
#endif
}

TEST_F(BackupOptionFailureTest, DifferentialRenameFailureRollsBack) {
#if defined(THEMIS_HAS_ZSTD)
    ASSERT_TRUE(db_->put("base:key", {'b'}));
    ASSERT_TRUE(manager_->createFullBackup((root_ / "backups").string()).has_value());
    manager_.reset();

    BackupManager::Config config;
    config.backup_base_dir = root_.string();
    unsigned rename_count = 0;
    config.rename_fn =
        [&rename_count](const std::filesystem::path& source,
                        const std::filesystem::path& destination,
                        std::error_code& ec) {
            if (++rename_count == 2) {
                ec = std::make_error_code(std::errc::io_error);
                return;
            }
            std::filesystem::rename(source, destination, ec);
        };
    manager_ = std::make_unique<BackupManager>(db_, config);
    BackupOptions options;
    options.compression = CompressionType::ZSTD;
    std::error_code ec;
    EXPECT_FALSE(manager_->createDifferentialBackup(
        (root_ / "backups").string(), ec, options));
    EXPECT_TRUE(ec);
    const auto differential = manager_->listBackups(
        (root_ / "backups").string()).back();
    EXPECT_TRUE(std::filesystem::is_regular_file(
        root_ / "backups" / differential / "MANIFEST.json"));
#else
    GTEST_SKIP() << "ZSTD unavailable";
#endif
}

}  // namespace
}  // namespace themis
