/// @file test_tenant_transaction_namespace.cpp
/// @brief Unit tests for the per-tenant transaction isolation namespace feature.
///
/// Verifies that:
///   1. beginTransaction(tenant_id, isolation) creates a tenant-scoped transaction.
///   2. getTenantId() returns the correct tenant ID.
///   3. Entity and relational rows use the transaction's tenant namespace,
///      so data written by tenant-A is invisible to tenant-B (and vice versa).
///   4. Per-tenant statistics are tracked (total_begun / committed / aborted).
///   5. getActiveTenantTransactionCount() and listTenantTransactionIds() report
///      only the transactions belonging to the queried tenant.
///   6. abortTenantTransactions() rolls back all active transactions for a tenant
///      and leaves other tenants' transactions untouched.
///   7. An empty tenant_id falls through to the global (non-tenant) namespace.

#include <gtest/gtest.h>
#include "transaction/transaction_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

using namespace themis;

// ── Test Fixture ─────────────────────────────────────────────────────────────

class TenantTxnTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        const auto suffix = std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
            "-" + std::to_string(sequence.fetch_add(1));
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("themis_tenant_txn_test_db-" + suffix)).string();
        ASSERT_TRUE(std::filesystem::create_directory(db_path_));
        owns_db_path_ = true;
        RocksDBWrapper::Config cfg;
        cfg.db_path = db_path_;
        cfg.enable_statistics = false;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());
        sec_idx_   = std::make_unique<SecondaryIndexManager>(*db_);
        graph_idx_ = std::make_unique<GraphIndexManager>(*db_);
        vec_idx_   = std::make_unique<VectorIndexManager>(*db_);
        mgr_ = std::make_unique<TransactionManager>(
            *db_, *sec_idx_, *graph_idx_, *vec_idx_);
    }

    void TearDown() override {
        mgr_.reset();
        vec_idx_.reset();
        graph_idx_.reset();
        sec_idx_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        if (owns_db_path_) {
            std::filesystem::remove_all(db_path_);
        }
    }

    static BaseEntity makeEntity(const std::string& pk,
                                  const std::string& value = "v") {
        BaseEntity e;
        e.setPrimaryKey(pk);
        e.setField("data", value);
        return e;
    }

    std::string                            db_path_;
    bool                                   owns_db_path_{false};
    std::unique_ptr<RocksDBWrapper>        db_;
    std::unique_ptr<SecondaryIndexManager> sec_idx_;
    std::unique_ptr<GraphIndexManager>     graph_idx_;
    std::unique_ptr<VectorIndexManager>    vec_idx_;
    std::unique_ptr<TransactionManager>    mgr_;
};

// ── getTenantId ───────────────────────────────────────────────────────────────

TEST_F(TenantTxnTest, GetTenantId_NoTenant_ReturnsEmpty) {
    auto id  = mgr_->beginTransaction();
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    EXPECT_TRUE(txn->getTenantId().empty());
    mgr_->rollbackTransaction(id);
}

TEST_F(TenantTxnTest, GetTenantId_WithTenant_ReturnsCorrectId) {
    auto id  = mgr_->beginTransaction("acme-corp");
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    EXPECT_EQ(txn->getTenantId(), "acme-corp");
    mgr_->rollbackTransaction(id);
}

TEST_F(TenantTxnTest, EmptyTenantId_FallsThroughToGlobalNamespace) {
    // An empty tenant_id must behave identically to beginTransaction().
    auto id  = mgr_->beginTransaction("", IsolationLevel::ReadCommitted);
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    EXPECT_TRUE(txn->getTenantId().empty());
    mgr_->rollbackTransaction(id);
}

TEST_F(TenantTxnTest, RejectsColonAndReservedNamespaceAliases) {
    for (const std::string tenant : {"tenant:a", "rel:tenant:a"}) {
        auto id = mgr_->beginTransaction(tenant, IsolationLevel::ReadCommitted);
        EXPECT_EQ(id, 0U) << "Reserved tenant alias must not begin a transaction";
    }
}

TEST_F(TenantTxnTest, AllowsOrdinaryTenantPrefixedCollectionName) {
    auto id = mgr_->beginTransaction("tenant-a");
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    EXPECT_TRUE(txn->putEntity(
        "tenant_users", makeEntity("ordinary-1", "allowed")).ok);
    mgr_->rollbackTransaction(id);
}

TEST_F(TenantTxnTest, PublicTransactionConstructorRejectsInvalidTenant) {
    EXPECT_THROW(
        (TransactionManager::Transaction(
            4242U, *db_, *sec_idx_, *graph_idx_, *vec_idx_,
            IsolationLevel::ReadCommitted, nullptr, "tenant:a")),
        std::invalid_argument);
}

TEST_F(TenantTxnTest, StageEntityPutRejectsInvalidTableOrPrimaryKey) {
    auto id = mgr_->beginTransaction("tenant-a");
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    EXPECT_FALSE(txn->putEntity("tenant:users", makeEntity("1", "bad")).ok);
    EXPECT_FALSE(txn->putEntity("users", makeEntity("bad:key", "bad")).ok);

    mgr_->rollbackTransaction(id);
}

TEST_F(TenantTxnTest, StageEntityEraseRejectsInvalidTableOrPrimaryKey) {
    auto id = mgr_->beginTransaction("tenant-a");
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);

    EXPECT_FALSE(txn->eraseEntity("tenant:users", "1").ok);
    EXPECT_FALSE(txn->eraseEntity("users", "bad:key").ok);

    mgr_->rollbackTransaction(id);
}

// ── Key namespace isolation ───────────────────────────────────────────────────

TEST_F(TenantTxnTest, TenantADataNotVisibleToTenantB) {
    // Write an entity for tenant-A.
    {
        auto id  = mgr_->beginTransaction("tenant-a");
        auto txn = mgr_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        ASSERT_TRUE(txn->putEntity("users", makeEntity("user1", "alice")).ok);
        ASSERT_TRUE(mgr_->commitTransaction(id).ok);
    }

    // Neither global entity nor relational keys may contain the tenant's entity.
    auto raw_key_no_prefix = std::string("rel:users:user1");
    auto raw = db_->get(raw_key_no_prefix);
    EXPECT_FALSE(raw.has_value())
        << "Tenant-A entity must not be visible under the global key prefix";
    EXPECT_FALSE(db_->get("entity:users:user1").has_value());
    EXPECT_TRUE(db_->get("tenant:tenant-a:entity:users:user1").has_value());
    EXPECT_TRUE(db_->get("rel:tenant:tenant-a:users:user1").has_value());

    {
        auto id = mgr_->beginTransaction("tenant-a");
        auto txn = mgr_->getTransaction(id);
        ASSERT_NE(txn, nullptr);
        EXPECT_TRUE(txn->readEntityJson("users", "user1").has_value());
        mgr_->rollbackTransaction(id);
    }

    // A different tenant must not see the entity through its own transaction.
    {
        auto id  = mgr_->beginTransaction("tenant-b");
        auto txn = mgr_->getTransaction(id);
        ASSERT_NE(txn, nullptr);

        EXPECT_FALSE(txn->readEntityJson("users", "user1").has_value())
            << "Tenant-B must not see Tenant-A's entity";
        EXPECT_FALSE(db_->get("tenant:tenant-b:entity:users:user1").has_value());
        EXPECT_FALSE(db_->get("rel:tenant:tenant-b:users:user1").has_value());

        mgr_->rollbackTransaction(id);
    }
}

TEST_F(TenantTxnTest, TwoTenantsCanStoreIndependentEntitiesForSameKey) {
    // Both tenants write the same logical key under distinct transaction namespaces.
    auto id_a = mgr_->beginTransaction("tenant-a");
    auto id_b = mgr_->beginTransaction("tenant-b");

    auto txn_a = mgr_->getTransaction(id_a);
    auto txn_b = mgr_->getTransaction(id_b);
    ASSERT_NE(txn_a, nullptr);
    ASSERT_NE(txn_b, nullptr);

    const auto put_a = txn_a->putEntity("records", makeEntity("record-1", "from-a"));
    const auto put_b = txn_b->putEntity("records", makeEntity("record-1", "from-b"));
    EXPECT_TRUE(put_a.ok) << put_a.message;
    EXPECT_TRUE(put_b.ok) << put_b.message;

    // Both commits must succeed because the tenant-mapped relational keys differ.
    EXPECT_TRUE(mgr_->commitTransaction(id_a).ok);
    EXPECT_TRUE(mgr_->commitTransaction(id_b).ok);

    auto key_a = std::string("rel:tenant:tenant-a:records:record-1");
    EXPECT_TRUE(db_->get(key_a).has_value())
        << "Tenant-A entity should use its tenant-specific relational table";

    auto key_b = std::string("rel:tenant:tenant-b:records:record-1");
    EXPECT_TRUE(db_->get(key_b).has_value())
        << "Tenant-B entity should use its tenant-specific relational table";
    EXPECT_FALSE(db_->get("entity:records:record-1").has_value());
    EXPECT_TRUE(db_->get("tenant:tenant-a:entity:records:record-1").has_value());
    EXPECT_TRUE(db_->get("tenant:tenant-b:entity:records:record-1").has_value());
}

// ── Per-tenant statistics ─────────────────────────────────────────────────────

TEST_F(TenantTxnTest, PerTenantStats_AfterBeginCommitRollback) {
    // Start two transactions for "stats-tenant", commit one, rollback the other.
    auto id1 = mgr_->beginTransaction("stats-tenant");
    auto id2 = mgr_->beginTransaction("stats-tenant");
    mgr_->commitTransaction(id1);
    mgr_->rollbackTransaction(id2);

    auto stats = mgr_->getTenantTransactionStats("stats-tenant");
    EXPECT_EQ(stats.tenant_id,       "stats-tenant");
    EXPECT_EQ(stats.total_begun,     2u);
    EXPECT_EQ(stats.total_committed, 1u);
    EXPECT_EQ(stats.total_aborted,   1u);
    EXPECT_EQ(stats.active_count,    0u);
}

TEST_F(TenantTxnTest, PerTenantStats_UnknownTenantReturnsZeroes) {
    auto stats = mgr_->getTenantTransactionStats("nonexistent-tenant");
    EXPECT_EQ(stats.tenant_id,       "nonexistent-tenant");
    EXPECT_EQ(stats.total_begun,     0u);
    EXPECT_EQ(stats.total_committed, 0u);
    EXPECT_EQ(stats.total_aborted,   0u);
    EXPECT_EQ(stats.active_count,    0u);
}

TEST_F(TenantTxnTest, GetAllTenantStats_ReturnsAllTenants) {
    mgr_->beginTransaction("alpha");
    auto id2 = mgr_->beginTransaction("beta");
    mgr_->commitTransaction(id2);

    auto all = mgr_->getAllTenantTransactionStats();
    ASSERT_GE(all.size(), 2u);

    bool found_alpha = false, found_beta = false;
    for (const auto& s : all) {
        if (s.tenant_id == "alpha") { found_alpha = true; EXPECT_EQ(s.total_begun, 1u); }
        if (s.tenant_id == "beta")  { found_beta  = true; EXPECT_EQ(s.total_begun, 1u); }
    }
    EXPECT_TRUE(found_alpha);
    EXPECT_TRUE(found_beta);

    // Cleanup: rollback the still-open alpha transaction
    auto ids = mgr_->listTenantTransactionIds("alpha");
    for (auto tid : ids) {
      mgr_->rollbackTransaction(tid);
    }
}

// ── Active count and ID listing ───────────────────────────────────────────────

TEST_F(TenantTxnTest, ActiveCount_OnlyCountsTenantTransactions) {
    auto id_a1 = mgr_->beginTransaction("count-tenant");
    auto id_a2 = mgr_->beginTransaction("count-tenant");
    auto id_b  = mgr_->beginTransaction("other-tenant");

    EXPECT_EQ(mgr_->getActiveTenantTransactionCount("count-tenant"), 2u);
    EXPECT_EQ(mgr_->getActiveTenantTransactionCount("other-tenant"), 1u);

    mgr_->rollbackTransaction(id_a1);
    EXPECT_EQ(mgr_->getActiveTenantTransactionCount("count-tenant"), 1u);

    mgr_->rollbackTransaction(id_a2);
    mgr_->rollbackTransaction(id_b);
    EXPECT_EQ(mgr_->getActiveTenantTransactionCount("count-tenant"), 0u);
}

TEST_F(TenantTxnTest, ListTenantTransactionIds_ReturnsCorrectIds) {
    auto id1 = mgr_->beginTransaction("list-tenant");
    auto id2 = mgr_->beginTransaction("list-tenant");
    auto id3 = mgr_->beginTransaction("other-tenant");

    auto ids = mgr_->listTenantTransactionIds("list-tenant");
    ASSERT_EQ(ids.size(), 2u);

    // Both expected IDs must appear in the result.
    bool has_id1 = std::find(ids.begin(), ids.end(), id1) != ids.end();
    bool has_id2 = std::find(ids.begin(), ids.end(), id2) != ids.end();
    EXPECT_TRUE(has_id1);
    EXPECT_TRUE(has_id2);

    // The third transaction (different tenant) must not appear.
    bool has_id3 = std::find(ids.begin(), ids.end(), id3) != ids.end();
    EXPECT_FALSE(has_id3);

    mgr_->rollbackTransaction(id1);
    mgr_->rollbackTransaction(id2);
    mgr_->rollbackTransaction(id3);
}

// ── abortTenantTransactions ───────────────────────────────────────────────────

TEST_F(TenantTxnTest, AbortTenantTransactions_AbortsAllForTenant) {
    auto id1 = mgr_->beginTransaction("abort-tenant");
    auto id2 = mgr_->beginTransaction("abort-tenant");
    auto id3 = mgr_->beginTransaction("safe-tenant");
    static_cast<void>(id1);
    static_cast<void>(id2);

    size_t aborted = mgr_->abortTenantTransactions("abort-tenant");
    EXPECT_EQ(aborted, 2u);

    // The aborted transactions must no longer be active.
    EXPECT_EQ(mgr_->getActiveTenantTransactionCount("abort-tenant"), 0u);

    // The safe-tenant transaction must still be active.
    EXPECT_EQ(mgr_->getActiveTenantTransactionCount("safe-tenant"), 1u);

    mgr_->rollbackTransaction(id3);
}

TEST_F(TenantTxnTest, AbortTenantTransactions_ReturnsZeroWhenNoActiveTransactions) {
    // Ensure calling abort on a tenant with no active transactions is safe.
    size_t aborted = mgr_->abortTenantTransactions("phantom-tenant");
    EXPECT_EQ(aborted, 0u);
}

// ── IsolationLevel parameter ─────────────────────────────────────────────────

TEST_F(TenantTxnTest, TenantTransaction_RespectsIsolationLevel) {
    auto id = mgr_->beginTransaction("iso-tenant", IsolationLevel::SERIALIZABLE);
    auto txn = mgr_->getTransaction(id);
    ASSERT_NE(txn, nullptr);
    EXPECT_EQ(txn->getIsolationLevel(), IsolationLevel::SERIALIZABLE);
    EXPECT_EQ(txn->getTenantId(), "iso-tenant");
    mgr_->rollbackTransaction(id);
}
