#include "storage/rocksdb_wrapper.h"
#include "utils/rocksdb_open_compat.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;

class ReadOnlyRejectionTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic_uint64_t counter{0};
        for (int attempt = 0; attempt < 128; ++attempt) {
            auto candidate = fs::temp_directory_path() /
                ("themis_readonly_rejection_" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                 "_" + std::to_string(counter.fetch_add(1)));
            std::error_code ec;
            if (fs::create_directory(candidate, ec)) {
                root_ = std::move(candidate);
                return;
            }
            ASSERT_TRUE(!ec || ec == std::errc::file_exists) << ec.message();
        }
        FAIL() << "Could not create unique test directory";
    }

    void TearDown() override {
        if (!root_.empty()) {
            std::error_code ec;
            fs::remove_all(root_, ec);
        }
    }

    fs::path root_;
};

std::map<std::string, std::string> files(const fs::path& root) {
    std::map<std::string, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto relative = entry.path().lexically_relative(root).generic_string();
        if (entry.is_directory()) {
            result.emplace(relative + "/", "");
        } else if (entry.is_regular_file()) {
            std::ifstream input(entry.path(), std::ios::binary);
            if (!input) throw std::runtime_error("Cannot read " + entry.path().string());
            std::string contents((std::istreambuf_iterator<char>(input)), {});
            if (input.bad()) throw std::runtime_error("Error reading " + entry.path().string());
            result.emplace(relative, std::move(contents));
        } else {
            throw std::runtime_error("Unexpected database filesystem entry");
        }
    }
    return result;
}

TEST_F(ReadOnlyRejectionTest, DoesNotCreateDatabaseOrWalDirectories) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (root_ / "missing-db-parent" / "db").string();
    config.wal_dir = (root_ / "missing-wal-parent" / "wal").string();
    config.read_only = true;
    {
        themis::RocksDBWrapper db(config);
        EXPECT_FALSE(db.open());
        EXPECT_FALSE(db.isOpen());
        EXPECT_EQ(db.getRawDB(), nullptr);
    }
    EXPECT_FALSE(fs::exists(root_ / "missing-db-parent"));
    EXPECT_FALSE(fs::exists(root_ / "missing-wal-parent"));
}

TEST_F(ReadOnlyRejectionTest, ExistingDatabaseFilesSequenceAndValueRemainUnchanged) {
    themis::RocksDBWrapper::Config config;
    config.db_path = (root_ / "db").string();
    config.enable_blobdb = false;
    {
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());
        ASSERT_TRUE(db.put("key", "value"));
        db.close();
    }

    const auto read_state = [&]() {
        rocksdb::Options options;
        rocksdb::DB* raw = nullptr;
        const auto status = themis::storage::detail::openDbForReadOnlyCompat(
            options, config.db_path, &raw);
        EXPECT_TRUE(status.ok()) << status.ToString();
        std::unique_ptr<rocksdb::DB> db(raw);
        if (!db) return std::pair<uint64_t, std::string>{0, {}};
        std::string value;
        const auto get_status = db->Get(rocksdb::ReadOptions{}, "key", &value);
        EXPECT_TRUE(get_status.ok()) << get_status.ToString();
        return std::make_pair(db->GetLatestSequenceNumber(), value);
    };

    const auto before_state = read_state();
    ASSERT_EQ(before_state.second, "value");
    const auto before_files = files(root_ / "db");
    ASSERT_FALSE(before_files.empty());

    config.read_only = true;
    {
        themis::RocksDBWrapper db(config);
        EXPECT_FALSE(db.open());
        EXPECT_FALSE(db.isOpen());
        EXPECT_EQ(db.getRawDB(), nullptr);
    }
    EXPECT_EQ(files(root_ / "db"), before_files);
    EXPECT_EQ(read_state(), before_state);
    EXPECT_EQ(files(root_ / "db"), before_files);
}
} // namespace
