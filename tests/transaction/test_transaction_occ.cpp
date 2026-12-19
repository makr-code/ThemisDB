#include <gtest/gtest.h>
#include "transaction/transaction_manager.h"
#include "transaction/lock_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/key_schema.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

using namespace themis;

// ── Test Fixture ─────────────────────────────────────────────────────────────

class OccTest : public ::testing::Test {
protected:
    static const std::filesystem::path& dbPath() {
        static const auto path = std::filesystem::temp_directory_path() /
            ("themis_occ_test_db_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        return path;
    }

    void SetUp() override {
        std::filesystem::remove_all(dbPath());
        RocksDBWrapper::Config cfg;
        cfg.db_path = dbPath().string();
        cfg.enable_statistics = false;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());
        sec_idx_ = std::make_unique<SecondaryIndexManager>(*db_);
        graph_idx_ = std::make_unique<GraphIndexManager>(*db_);
        vec_idx_ = std::make_unique<VectorIndexManager>(*db_);
        mgr_ = std::make_unique<TransactionManager>(
            *db_, *sec_idx_, *graph_idx_, *vec_idx_);
    }

    void TearDown() override {
        mgr_.reset();
        vec_idx_.reset();
        graph_idx_.reset();
        sec_idx_.reset();
        db_.reset();
        std::filesystem::remove_all(dbPath());
    }

    // Create a minimal BaseEntity with a given primary key
    static BaseEntity makeEntity(const std::string& pk, const std::string& name = "") {
        BaseEntity e;
        e.setPrimaryKey(pk);
        e.setField("name", name.empty() ? pk : name);
        return e;
    }

    std::unique_ptr<RocksDBWrapper>         db_;
    std::unique_ptr<SecondaryIndexManager>  sec_idx_;
    std::unique_ptr<GraphIndexManager>      graph_idx_;
    std::unique_ptr<VectorIndexManager>     vec_idx_;
    std::unique_ptr<TransactionManager>     mgr_;
};

// ── getEntityVersion ─────────────────────────────────────────────────────────

TEST_F(OccTest, GetVersionNonExistentIsZero) {
    auto id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    auto ver = txn->getEntityVersion("users", "u1");
    ASSERT_TRUE(ver);
    ASSERT_TRUE(ver.value());
    EXPECT_EQ(*ver.value(), 0u);

    mgr_->rollbackTransaction(id);
}

TEST_F(OccTest, MalformedVersionMarkerDoesNotBecomeZero) {
    ASSERT_TRUE(db_->put("occ:ver:users:u-corrupt", std::vector<uint8_t>{1, 2, 3}));

    auto id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    const auto version = txn->getEntityVersion("users", "u-corrupt");
    ASSERT_FALSE(version);
    EXPECT_EQ(version.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);

    const auto status = txn->optimisticPut("users", makeEntity("u-corrupt"), 0);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("malformed version marker"), std::string::npos)
        << status.message;

    mgr_->rollbackTransaction(id);
    const auto stored = db_->get(
        KeySchema::makeRelationalKey("users", "u-corrupt"));
    ASSERT_TRUE(stored);
    EXPECT_FALSE(stored.value());
}

TEST_F(OccTest, OptimisticEraseRejectsMalformedVersionBeforeMutation) {
    const auto entity = makeEntity("u-corrupt-erase");
    ASSERT_TRUE(db_->put("entity:users:u-corrupt-erase", entity.serialize()));
    ASSERT_TRUE(db_->put("occ:ver:users:u-corrupt-erase",
                         std::vector<uint8_t>{1, 2, 3}));

    auto id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    const auto status = txn->optimisticErase("users", "u-corrupt-erase", 1);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("malformed version marker"), std::string::npos)
        << status.message;

    mgr_->rollbackTransaction(id);
    EXPECT_TRUE(db_->get("entity:users:u-corrupt-erase").has_value());
}

TEST_F(OccTest, GetVersionAfterOptimisticPutIsOne) {
    // Insert via optimisticPut with expected_version=0
    auto id1 = mgr_->beginTransaction();
    auto txn1 = mgr_->getTransaction(id1);
    ASSERT_NE(txn1, nullptr);
    auto st = txn1->optimisticPut("users", makeEntity("u1"), 0);
    EXPECT_TRUE(st.ok) << st.message;
    mgr_->commitTransaction(id1);

    // Now read the version in a new transaction
    auto id2 = mgr_->beginTransaction();
    auto txn2 = mgr_->getTransaction(id2);
    auto ver = txn2->getEntityVersion("users", "u1");
    ASSERT_TRUE(ver);
    ASSERT_TRUE(ver.value());
    EXPECT_EQ(*ver.value(), 1u);
    mgr_->rollbackTransaction(id2);
}

TEST_F(OccTest, NormalAndBulkWritersAdvanceTheSharedOccVersion) {
    {
        const auto id = mgr_->beginTransaction();
        const auto status = mgr_->getTransaction(id)->putEntity(
            "users", makeEntity("u-normal", "first"));
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    {
        const auto id = mgr_->beginTransaction();
        const std::vector<BaseEntity> updates{
            makeEntity("u-normal", "bulk-update"),
            makeEntity("u-bulk", "bulk-create")
        };
        const auto status = mgr_->getTransaction(id)->bulkPutEntities("users", updates);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    {
        const auto id = mgr_->beginTransaction();
        const std::vector<std::string> pks{"u-normal"};
        const auto status = mgr_->getTransaction(id)->bulkEraseEntities("users", pks);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    const auto id = mgr_->beginTransaction();
    const auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    const auto deleted_version = txn->getEntityVersion("users", "u-normal");
    const auto live_version = txn->getEntityVersion("users", "u-bulk");
    ASSERT_TRUE(deleted_version);
    ASSERT_TRUE(live_version);
    ASSERT_TRUE(deleted_version.value());
    ASSERT_TRUE(live_version.value());
    EXPECT_EQ(*deleted_version.value(), 3u);
    EXPECT_EQ(*live_version.value(), 1u);
    mgr_->rollbackTransaction(id);
}

TEST_F(OccTest, LegacyEntityWithoutMarkerFailsClosedUntilNormalRewrite) {
    ASSERT_TRUE(db_->put(
        KeySchema::makeRelationalKey("users", "legacy"),
        makeEntity("legacy", "before-migration").serialize()));

    {
        const auto id = mgr_->beginTransaction();
        auto txn = mgr_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        const auto version = txn->getEntityVersion("users", "legacy");
        ASSERT_TRUE(version);
        EXPECT_FALSE(version.value());
        const auto status =
            txn->optimisticPut("users", makeEntity("legacy", "unsafe"), 0);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("no OCC version marker"), std::string::npos)
            << status.message;
        mgr_->rollbackTransaction(id);
    }

    {
        const auto id = mgr_->beginTransaction();
        const auto status =
            mgr_->getTransaction(id)->putEntity("users", makeEntity("legacy", "migrated"));
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    const auto id = mgr_->beginTransaction();
    const auto version = mgr_->getTransaction(id)->getEntityVersion("users", "legacy");
    ASSERT_TRUE(version);
    ASSERT_TRUE(version.value());
    EXPECT_EQ(*version.value(), 1u);
    mgr_->rollbackTransaction(id);
}

TEST_F(OccTest, BulkAndNormalWritersRejectStaleOptimisticUpdate) {
    {
        const auto id = mgr_->beginTransaction();
        const auto status =
            mgr_->getTransaction(id)->putEntity("users", makeEntity("u-stale", "v1"));
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    const auto stale_id = mgr_->beginTransaction();
    auto stale_txn = mgr_->getTransaction(stale_id);
    ASSERT_NE(stale_txn, nullptr);
    const auto observed_version = stale_txn->getEntityVersion("users", "u-stale");
    ASSERT_TRUE(observed_version);
    ASSERT_TRUE(observed_version.value());
    ASSERT_EQ(*observed_version.value(), 1u);

    {
        const auto id = mgr_->beginTransaction();
        const std::vector<BaseEntity> updates{makeEntity("u-stale", "v2")};
        const auto status = mgr_->getTransaction(id)->bulkPutEntities("users", updates);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    const auto status =
        stale_txn->optimisticPut("users", makeEntity("u-stale", "stale"), 1);
    EXPECT_FALSE(status.ok) << "a stale transaction must not overwrite the bulk update";
    mgr_->rollbackTransaction(stale_id);

    const auto persisted =
        db_->get(KeySchema::makeRelationalKey("users", "u-stale"));
    ASSERT_TRUE(persisted);
    ASSERT_TRUE(persisted.value());
    const std::string persisted_json(
        persisted.value()->begin(), persisted.value()->end());
    EXPECT_NE(persisted_json.find("v2"), std::string::npos);
}

TEST_F(OccTest, DeleteAndRecreateRetainMonotonicVersion) {
    {
        const auto id = mgr_->beginTransaction();
        const auto status =
            mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u-aba", "v1"), 0);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }
    {
        const auto id = mgr_->beginTransaction();
        const auto status =
            mgr_->getTransaction(id)->optimisticErase("users", "u-aba", 1);
        ASSERT_TRUE(status.ok) << status.message;
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }
    {
        const auto id = mgr_->beginTransaction();
        auto txn = mgr_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        const auto deleted_version =
            txn->getEntityVersion("users", "u-aba");
        ASSERT_TRUE(deleted_version);
        ASSERT_TRUE(deleted_version.value());
        ASSERT_EQ(*deleted_version.value(), 2u);
        const auto status =
            txn->optimisticPut("users", makeEntity("u-aba", "recreated"), 2);
        ASSERT_TRUE(status.ok) << status.message;
        const auto recreated_version =
            txn->getEntityVersion("users", "u-aba");
        ASSERT_TRUE(recreated_version);
        ASSERT_TRUE(recreated_version.value());
        ASSERT_EQ(*recreated_version.value(), 3u);
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }
}

TEST_F(OccTest, EntityMutationEntryPointsPreventReadOnlyCommitAfterWrite) {
    {
        const auto id = mgr_->beginTransaction();
        auto txn = mgr_->getTransaction(id);
        ASSERT_TRUE(txn->putEntity("users", makeEntity("u-readonly")).ok);
        EXPECT_FALSE(txn->setReadOnly().ok);
        mgr_->rollbackTransaction(id);
    }
    {
        const auto id = mgr_->beginTransaction();
        auto txn = mgr_->getTransaction(id);
        const std::vector<BaseEntity> entities{makeEntity("u-bulk-readonly")};
        ASSERT_TRUE(txn->bulkPutEntities("users", entities).ok);
        EXPECT_FALSE(txn->setReadOnly().ok);
        mgr_->rollbackTransaction(id);
    }
    {
        const auto id = mgr_->beginTransaction();
        auto txn = mgr_->getTransaction(id);
        ASSERT_TRUE(txn->optimisticPut("users", makeEntity("u-occ-readonly"), 0).ok);
        EXPECT_FALSE(txn->setReadOnly().ok);
        mgr_->rollbackTransaction(id);
    }
}

// ── optimisticPut – new entity ────────────────────────────────────────────────

TEST_F(OccTest, OptimisticPutCreateNewEntity) {
    auto id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(id);
    auto st = txn->optimisticPut("products", makeEntity("p42", "Widget"), 0);
    EXPECT_TRUE(st.ok) << st.message;
    EXPECT_EQ(mgr_->commitTransaction(id).ok, true);
}

TEST_F(OccTest, OptimisticPutCreateFailsIfAlreadyExists) {
    // First insert
    auto id1 = mgr_->beginTransaction();
    const auto insert_status =
        mgr_->getTransaction(id1)->optimisticPut("products", makeEntity("p1"), 0);
    ASSERT_TRUE(insert_status.ok) << insert_status.message;
    mgr_->commitTransaction(id1);

    // Second insert with expected_version=0 must fail
    auto id2 = mgr_->beginTransaction();
    auto txn2 = mgr_->getTransaction(id2);
    auto st = txn2->optimisticPut("products", makeEntity("p1"), 0);
    EXPECT_FALSE(st.ok);
    EXPECT_NE(st.message.find("OCC entity already exists"), std::string::npos) << st.message;
    mgr_->rollbackTransaction(id2);
}

// ── optimisticPut – update entity ────────────────────────────────────────────

TEST_F(OccTest, OptimisticPutUpdateWithCorrectVersion) {
    // Insert v1
    {
        auto id = mgr_->beginTransaction();
        const auto insert_status =
            mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u99", "Alice"), 0);
        ASSERT_TRUE(insert_status.ok) << insert_status.message;
        mgr_->commitTransaction(id);
    }
    // Update to v2
    {
        auto id = mgr_->beginTransaction();
        auto st = mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u99", "Alice Updated"), 1);
        EXPECT_TRUE(st.ok) << st.message;
        mgr_->commitTransaction(id);
    }
    // Check version is now 2
    {
        auto id = mgr_->beginTransaction();
        auto ver = mgr_->getTransaction(id)->getEntityVersion("users", "u99");
        ASSERT_TRUE(ver);
        ASSERT_TRUE(ver.value());
        EXPECT_EQ(*ver.value(), 2u);
        mgr_->rollbackTransaction(id);
    }
}

TEST_F(OccTest, OptimisticPutUpdateFailsOnVersionConflict) {
    // Insert entity at version 1
    {
        auto id = mgr_->beginTransaction();
        const auto insert_status =
            mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u5"), 0);
        ASSERT_TRUE(insert_status.ok) << insert_status.message;
        mgr_->commitTransaction(id);
    }
    // Try to update with a stale non-zero expected_version (expected=5, actual=1)
    // This exercises the "OCC version conflict" code path (expected_version != current_version
    // where both are non-zero).
    auto id = mgr_->beginTransaction();
    auto st = mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u5", "Bob"), 5);
    EXPECT_FALSE(st.ok);
    EXPECT_NE(st.message.find("OCC version conflict"), std::string::npos) << st.message;
    EXPECT_NE(st.message.find("expected=5"), std::string::npos) << st.message;
    EXPECT_NE(st.message.find("actual=1"),   std::string::npos) << st.message;
    mgr_->rollbackTransaction(id);
}

TEST_F(OccTest, OptimisticPutVersionConflictShowsExpectedAndActual) {
    // Create entity (version 1)
    {
        auto id = mgr_->beginTransaction();
        const auto insert_status =
            mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u10"), 0);
        ASSERT_TRUE(insert_status.ok) << insert_status.message;
        mgr_->commitTransaction(id);
    }
    // Update it to version 2
    {
        auto id = mgr_->beginTransaction();
        const auto update_status =
            mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u10", "updated"), 1);
        ASSERT_TRUE(update_status.ok) << update_status.message;
        mgr_->commitTransaction(id);
    }
    // Try with expected=1 (actual is 2)
    auto id = mgr_->beginTransaction();
    auto st = mgr_->getTransaction(id)->optimisticPut("users", makeEntity("u10", "stale"), 1);
    EXPECT_FALSE(st.ok);
    // Message should contain expected and actual version numbers
    EXPECT_NE(st.message.find("expected=1"), std::string::npos) << st.message;
    EXPECT_NE(st.message.find("actual=2"),   std::string::npos) << st.message;
    mgr_->rollbackTransaction(id);
}

// ── optimisticErase ───────────────────────────────────────────────────────────

TEST_F(OccTest, OptimisticEraseSuccess) {
    // Create entity
    {
        auto id = mgr_->beginTransaction();
        const auto insert_status =
            mgr_->getTransaction(id)->optimisticPut("items", makeEntity("i1"), 0);
        ASSERT_TRUE(insert_status.ok) << insert_status.message;
        mgr_->commitTransaction(id);
    }
    // Erase with correct version
    {
        auto id = mgr_->beginTransaction();
        auto st = mgr_->getTransaction(id)->optimisticErase("items", "i1", 1);
        EXPECT_TRUE(st.ok) << st.message;
        mgr_->commitTransaction(id);
    }
    // Deleted entities retain an incremented version tombstone.
    {
        auto id = mgr_->beginTransaction();
        auto ver = mgr_->getTransaction(id)->getEntityVersion("items", "i1");
        ASSERT_TRUE(ver);
        ASSERT_TRUE(ver.value());
        EXPECT_EQ(*ver.value(), 2u);
        mgr_->rollbackTransaction(id);
    }
}

TEST_F(OccTest, OptimisticEraseFailsWhenEntityNotFound) {
    auto id = mgr_->beginTransaction();
    auto st = mgr_->getTransaction(id)->optimisticErase("items", "nonexistent", 1);
    EXPECT_FALSE(st.ok);
    EXPECT_NE(st.message.find("OCC entity not found"), std::string::npos) << st.message;
    mgr_->rollbackTransaction(id);
}

TEST_F(OccTest, OptimisticEraseFailsOnVersionConflict) {
    // Create entity (version 1)
    {
        auto id = mgr_->beginTransaction();
        const auto insert_status =
            mgr_->getTransaction(id)->optimisticPut("items", makeEntity("i2"), 0);
        ASSERT_TRUE(insert_status.ok) << insert_status.message;
        mgr_->commitTransaction(id);
    }
    // Try erase with wrong version (0 instead of 1)
    auto id = mgr_->beginTransaction();
    auto st = mgr_->getTransaction(id)->optimisticErase("items", "i2", 0);
    EXPECT_FALSE(st.ok);
    EXPECT_NE(st.message.find("OCC version conflict"), std::string::npos) << st.message;
    mgr_->rollbackTransaction(id);
}

// ── OCC retry pattern ─────────────────────────────────────────────────────────

TEST_F(OccTest, ReadVersionThenOptimisticPutPattern) {
    // Insert initial entity
    {
        auto id = mgr_->beginTransaction();
        const auto insert_status =
            mgr_->getTransaction(id)->optimisticPut("counters", makeEntity("c1", "0"), 0);
        ASSERT_TRUE(insert_status.ok) << insert_status.message;
        mgr_->commitTransaction(id);
    }

    // Read-modify-write pattern (typical OCC usage)
    bool committed = false;
    for (int attempt = 0; attempt < 3 && !committed; ++attempt) {
        auto id = mgr_->beginTransaction();
        auto txn = mgr_->getTransaction(id);

        auto ver = txn->getEntityVersion("counters", "c1");
        ASSERT_TRUE(ver);
        ASSERT_TRUE(ver.value());

        auto st = txn->optimisticPut(
            "counters", makeEntity("c1", "1"), *ver.value());
        if (st.ok) {
            auto commit_st = mgr_->commitTransaction(id);
            committed = commit_st.ok;
        } else {
            mgr_->rollbackTransaction(id);
        }
    }
    EXPECT_TRUE(committed);
}

// ── Isolation level interaction ───────────────────────────────────────────────

TEST_F(OccTest, OccWorksWithAllIsolationLevels) {
    for (auto iso : {IsolationLevel::READ_COMMITTED,
                     IsolationLevel::REPEATABLE_READ,
                     IsolationLevel::SERIALIZABLE}) {
        std::string pk = "iso_test_" + std::to_string(static_cast<int>(iso));

        auto id = mgr_->beginTransaction(iso);
        auto txn = mgr_->getTransaction(id);
        ASSERT_NE(txn, nullptr);

        // getEntityVersion
        auto ver = txn->getEntityVersion("iso_table", pk);
        ASSERT_TRUE(ver);
        ASSERT_TRUE(ver.value());
        EXPECT_EQ(*ver.value(), 0u);

        // optimisticPut
        auto st = txn->optimisticPut("iso_table", makeEntity(pk), 0);
        EXPECT_TRUE(st.ok) << "isolation=" << static_cast<int>(iso) << " err=" << st.message;

        mgr_->commitTransaction(id);
    }
}

// ── getEntityVersion returns nullopt when transaction is finished ─────────────

TEST_F(OccTest, GetVersionReturnsNulloptWhenFinished) {
    auto id = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(id);
    mgr_->rollbackTransaction(id);

    // Transaction is finished — mvcc_txn_ is no longer active
    auto ver = txn->getEntityVersion("users", "u1");
    EXPECT_FALSE(ver);
    EXPECT_EQ(ver.error().code(), errors::ErrorCode::ERR_STORAGE_INVALID_STATE);
}
