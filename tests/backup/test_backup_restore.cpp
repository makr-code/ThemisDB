/*
 * ThemisDB | File: test_backup_restore.cpp | Version: 0.0.47
 * Maturity: 🟢 PRODUCTION-READY | Score: 100/100
 * Gap Summary: total=3; TODO=1, Stub=1, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

#include <gtest/gtest.h>
#include "storage/rocksdb_wrapper.h"
#include <filesystem>
#include <chrono>
#include <string>

namespace fs = std::filesystem;

static void cleanupPath(const std::string& p) {
    std::error_code ec; fs::remove_all(p, ec);
}

TEST(BackupRestoreTest, CreateAndRestoreCheckpoint) {
    const auto stamp = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::string db_path = "./data/vccdb_backup_test_" + stamp;
    const std::string cp_path = "./data/vccdb_backup_test_cp_" + stamp;

    cleanupPath(db_path);
    cleanupPath(cp_path);

    {
        themis::RocksDBWrapper::Config cfg;
        cfg.db_path = db_path;
        themis::RocksDBWrapper db(cfg);
        ASSERT_TRUE(db.open());

        // Put initial value
        std::vector<uint8_t> v1{'v','1'};
        ASSERT_TRUE(db.put("test:key", v1));

        // Create checkpoint
        ASSERT_TRUE(db.createCheckpoint(cp_path));

        // Modify DB after checkpoint
        std::vector<uint8_t> v2{'v','2'};
        ASSERT_TRUE(db.put("test:key", v2));

        // Restore from checkpoint (should bring back v1)
        ASSERT_TRUE(db.restoreFromCheckpoint(cp_path));

        auto val = db.get("test:key");
        ASSERT_TRUE(val);
        ASSERT_TRUE(val.value());
        std::string s(val.value()->begin(), val.value()->end());
        EXPECT_EQ(s, "v1");
    }

    // Cleanup
    cleanupPath(db_path);
    cleanupPath(cp_path);
}
