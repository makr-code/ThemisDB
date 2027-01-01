/*
 * ThemisDB | File: test_cdc_materialized_view.cpp | Version: 0.0.15
 * Maturity: 🟢 PRODUCTION-READY | Score: 100/100
 * Gap Summary: total=3; TODO=1, Stub=1, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

/**
 * Unit tests for CDCMaterializedViewMaintainer
 *
 * Tests CDC change event → incremental view maintenance bridge:
 *  - INSERT events update view aggregations
 *  - DELETE events roll back aggregations
 *  - UPDATE events apply before/after delta
 *  - TRANSACTION_* events consume a durable sequence without changing rows
 *  - Collection derivation from key prefix (before ':')
 *  - Value-field fallback when snapshots are absent
 *  - Multiple views dispatched from a single applyEvents() call
 *  - View lifecycle: createView / dropView / hasView / listViews / getView
 *  - totalEventsProcessed() counter
 *  - Query filters, limit, offset
 *  - Unknown collection events are silently ignored by unrelated views
 *  - Colonless keys require explicit collection metadata
 *  - Invalid JSON is rejected without changing aggregates or checkpoint
 *  - Durable recovery restores aggregates and rejects duplicate replay
 */

#include <gtest/gtest.h>
#include "cdc/cdc_materialized_view.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace themis;
using namespace themis::cdc;
using namespace themisdb::analytics;

// ============================================================================
// Helpers
// ============================================================================

namespace {

class CDCMaterializedViewMaintainerTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> counter{0};
        path_ = std::filesystem::temp_directory_path() /
            ("themis_cdc_aggregate_view_" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()) +
             "_" + std::to_string(counter.fetch_add(1)));
        openDatabase();
    }

    void TearDown() override {
        database_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
        EXPECT_FALSE(error) << error.message();
    }

    void openDatabase() {
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.memtable_size_mb = 32;
        config.block_cache_size_mb = 64;
        config.enable_statistics = false;
        database_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(database_->open());
    }

    CDCMaterializedViewOptions options() const {
        return {"aggregate-sales-view-state", ""};
    }

    std::filesystem::path path_;
    std::unique_ptr<RocksDBWrapper> database_;
};

static int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

/** Build a PUT event (INSERT when no before_snapshot). */
static Changefeed::ChangeEvent makePut(
    uint64_t sequence,
    const std::string& key,
    const std::string& after_snapshot,
    std::optional<std::string> before_snapshot = std::nullopt)
{
    Changefeed::ChangeEvent ev;
    ev.sequence        = sequence;
    ev.type            = Changefeed::ChangeEventType::EVENT_PUT;
    ev.key             = key;
    ev.value           = after_snapshot;
    ev.timestamp_ms    = nowMs();
    ev.before_snapshot = before_snapshot;
    ev.after_snapshot  = after_snapshot;
    return ev;
}

/** Build a DELETE event. */
static Changefeed::ChangeEvent makeDelete(
    uint64_t sequence,
    const std::string& key,
    const std::string& before_snapshot)
{
    Changefeed::ChangeEvent ev;
    ev.sequence        = sequence;
    ev.type            = Changefeed::ChangeEventType::EVENT_DELETE;
    ev.key             = key;
    ev.timestamp_ms    = nowMs();
    ev.before_snapshot = before_snapshot;
    return ev;
}

/** Build a sequence-consuming TRANSACTION_COMMIT event. */
static Changefeed::ChangeEvent makeTxCommit(uint64_t sequence) {
    Changefeed::ChangeEvent ev;
    ev.sequence     = sequence;
    ev.type         = Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT;
    ev.key          = "";
    ev.timestamp_ms = nowMs();
    return ev;
}

/** Build a sequence-consuming TRANSACTION_ROLLBACK event. */
static Changefeed::ChangeEvent makeTxRollback(uint64_t sequence) {
    Changefeed::ChangeEvent ev;
    ev.sequence     = sequence;
    ev.type         = Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK;
    ev.key          = "";
    ev.timestamp_ms = nowMs();
    return ev;
}

/** Build a simple COUNT/SUM-by-region view on the "sales" collection. */
static ViewDefinition salesViewDef(const std::string& name = "sales_by_region") {
    ViewDefinition def;
    def.name              = name;
    def.source_collection = "sales";
    def.dimensions        = {"region"};
    def.aggregations      = {
        {"total",  ViewAggFunc::SUM,   "amount"},
        {"orders", ViewAggFunc::COUNT, ""}
    };
    return def;
}

/** Find the aggregated value for a given dimension key in the result. */
static FieldValue findValue(
    const ViewQueryResult& result,
    const std::string& dim_val,
    const std::string& agg_name)
{
    for (const auto& row : result.rows) {
        auto it = row.group_key.find("region");
        if (it != row.group_key.end() && it->second == dim_val) {
            auto vit = row.values.find(agg_name);
            if (vit != row.values.end()) return vit->second;
        }
    }
    return FieldValue{nullptr};
}

}  // namespace

// ============================================================================
// Tests: view lifecycle
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, CreateAndHasView) {
    CDCMaterializedViewMaintainer m(*database_, options());
    EXPECT_FALSE(m.hasView("sales_by_region"));
    EXPECT_TRUE(m.createView(salesViewDef()));
    EXPECT_TRUE(m.hasView("sales_by_region"));
}

TEST_F(CDCMaterializedViewMaintainerTest, DuplicateCreateReturnsFalse) {
    CDCMaterializedViewMaintainer m(*database_, options());
    EXPECT_TRUE(m.createView(salesViewDef()));
    EXPECT_FALSE(m.createView(salesViewDef()));
}

TEST_F(CDCMaterializedViewMaintainerTest, DropView) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));
    EXPECT_TRUE(m.dropView("sales_by_region"));
    EXPECT_FALSE(m.hasView("sales_by_region"));
    EXPECT_FALSE(m.dropView("sales_by_region"));  // already gone
}

TEST_F(CDCMaterializedViewMaintainerTest, ListViews) {
    CDCMaterializedViewMaintainer m(*database_, options());
    EXPECT_TRUE(m.listViews().empty());
    ASSERT_TRUE(m.createView(salesViewDef("v1")));
    ASSERT_TRUE(m.createView(salesViewDef("v2")));
    auto names = m.listViews();
    ASSERT_EQ(names.size(), 2u);
}

TEST_F(CDCMaterializedViewMaintainerTest, GetView) {
    CDCMaterializedViewMaintainer m(*database_, options());
    EXPECT_EQ(m.getView("missing"), nullptr);
    ASSERT_TRUE(m.createView(salesViewDef()));
    EXPECT_NE(m.getView("sales_by_region"), nullptr);
}

// ============================================================================
// Tests: INSERT events
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, InsertEventUpdatesView) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    ASSERT_TRUE(m.applyEvent(makePut(1, "sales:1", R"({"region":"EU","amount":100.0})")).succeeded());
    ASSERT_TRUE(m.applyEvent(makePut(2, "sales:2", R"({"region":"EU","amount":50.0})")).succeeded());
    ASSERT_TRUE(m.applyEvent(makePut(3, "sales:3", R"({"region":"US","amount":200.0})")).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 3u);

    auto result = m.query("sales_by_region");
    ASSERT_EQ(result.rows.size(), 2u);

    auto eu_total  = findValue(result, "EU", "total");
    auto eu_orders = findValue(result, "EU", "orders");
    auto us_total  = findValue(result, "US", "total");

    EXPECT_DOUBLE_EQ(std::get<double>(eu_total), 150.0);
    EXPECT_EQ(std::get<int64_t>(eu_orders), 2);
    EXPECT_DOUBLE_EQ(std::get<double>(us_total), 200.0);
}

TEST_F(CDCMaterializedViewMaintainerTest, InsertEventCountsProcessed) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    ASSERT_TRUE(m.applyEvent(makePut(1, "sales:1", R"({"region":"EU","amount":10.0})")).succeeded());
    ASSERT_TRUE(m.applyEvent(makePut(2, "sales:2", R"({"region":"US","amount":20.0})")).succeeded());
    EXPECT_EQ(m.totalEventsProcessed(), 2u);
    EXPECT_EQ(m.lastAppliedSequence(), 2u);
}

// ============================================================================
// Tests: DELETE events
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, DeleteEventRollsBackAggregation) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    ASSERT_TRUE(m.applyEvent(makePut(1, "sales:1", R"({"region":"EU","amount":100.0})")).succeeded());
    ASSERT_TRUE(m.applyEvent(makePut(2, "sales:2", R"({"region":"EU","amount":50.0})")).succeeded());
    ASSERT_TRUE(m.applyEvent(makeDelete(3, "sales:1", R"({"region":"EU","amount":100.0})")).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 3u);

    auto result    = m.query("sales_by_region");
    auto eu_total  = findValue(result, "EU", "total");
    auto eu_orders = findValue(result, "EU", "orders");

    EXPECT_DOUBLE_EQ(std::get<double>(eu_total), 50.0);
    EXPECT_EQ(std::get<int64_t>(eu_orders), 1);
}

// ============================================================================
// Tests: UPDATE events
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, UpdateEventAppliesDelta) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    ASSERT_TRUE(m.applyEvent(makePut(1, "sales:1", R"({"region":"EU","amount":100.0})")).succeeded());

    // Update: amount changes from 100 to 150
    ASSERT_TRUE(m.applyEvent(makePut(
        2, "sales:1",
        R"({"region":"EU","amount":150.0})",   // after
        R"({"region":"EU","amount":100.0})"    // before
    )).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 2u);

    auto result   = m.query("sales_by_region");
    auto eu_total = findValue(result, "EU", "total");
    EXPECT_DOUBLE_EQ(std::get<double>(eu_total), 150.0);
}

// ============================================================================
// Tests: TRANSACTION_* events consume sequence only
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, TransactionEventsAreSkipped) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    const auto commit = m.applyEvent(makeTxCommit(1));
    ASSERT_TRUE(commit.succeeded()) << commit.message;
    EXPECT_EQ(commit.status, CDCApplyStatus::TRANSACTION_MARKER_APPLIED);
    EXPECT_EQ(commit.checkpoint_sequence, 1u);
    const auto rollback = m.applyEvent(makeTxRollback(2));
    ASSERT_TRUE(rollback.succeeded()) << rollback.message;
    EXPECT_EQ(rollback.status, CDCApplyStatus::TRANSACTION_MARKER_APPLIED);
    EXPECT_EQ(rollback.checkpoint_sequence, 2u);
    EXPECT_EQ(m.lastAppliedSequence(), 2u);

    EXPECT_EQ(m.totalEventsProcessed(), 0u);
    auto result = m.query("sales_by_region");
    EXPECT_TRUE(result.rows.empty());
}

// ============================================================================
// Tests: collection derivation from key prefix
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, CollectionExtractedFromKeyPrefix) {
    CDCMaterializedViewMaintainer m(*database_, options());
    // View watches "orders", not "sales"
    ViewDefinition def;
    def.name              = "orders_count";
    def.source_collection = "orders";
    def.dimensions        = {"status"};
    def.aggregations      = {{"cnt", ViewAggFunc::COUNT, ""}};
    ASSERT_TRUE(m.createView(def));

    // "sales:1" → collection "sales" — should not match the "orders" view
    ASSERT_TRUE(m.applyEvent(makePut(1, "sales:1", R"({"status":"new"})")).succeeded());
    // "orders:1" → collection "orders" — should match
    ASSERT_TRUE(m.applyEvent(makePut(2, "orders:1", R"({"status":"new"})")).succeeded());
    ASSERT_TRUE(m.applyEvent(makePut(3, "orders:2", R"({"status":"shipped"})")).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 3u);

    EXPECT_EQ(m.totalEventsProcessed(), 3u);  // all three were data events

    auto result = m.query("orders_count");
    EXPECT_EQ(result.rows.size(), 2u);  // "new" and "shipped"
}

TEST_F(CDCMaterializedViewMaintainerTest, KeyWithoutColonRequiresExplicitCollection) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ViewDefinition def;
    def.name              = "simple_count";
    def.source_collection = "items";
    def.dimensions        = {"cat"};
    def.aggregations      = {{"cnt", ViewAggFunc::COUNT, ""}};
    ASSERT_TRUE(m.createView(def));

    // A bare key is not a collection identity; retry at the same sequence.
    auto event = makePut(1, "items", R"({"cat":"A"})");
    const auto rejected = m.applyEvent(event);
    EXPECT_FALSE(rejected.succeeded());
    EXPECT_EQ(rejected.status, CDCApplyStatus::INVALID_COLLECTION);
    EXPECT_EQ(rejected.checkpoint_sequence, 0u);
    EXPECT_EQ(m.lastAppliedSequence(), 0u);
    EXPECT_EQ(m.totalEventsProcessed(), 0u);
    EXPECT_TRUE(m.query("simple_count").rows.empty());

    event.metadata = {{"table", "items"}};
    const auto applied = m.applyEvent(event);
    ASSERT_TRUE(applied.succeeded()) << applied.message;
    EXPECT_EQ(applied.checkpoint_sequence, 1u);
    EXPECT_EQ(m.lastAppliedSequence(), 1u);
    auto result = m.query("simple_count");
    EXPECT_EQ(result.rows.size(), 1u);
}

// ============================================================================
// Tests: value-field fallback (no snapshots)
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, ValueFallbackForInsert) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    // Build an event with no snapshots — maintainer falls back to 'value'
    Changefeed::ChangeEvent ev;
    ev.sequence     = 1;
    ev.type         = Changefeed::ChangeEventType::EVENT_PUT;
    ev.key          = "sales:99";
    ev.value        = R"({"region":"AP","amount":75.0})";
    ev.timestamp_ms = nowMs();
    // before_snapshot and after_snapshot left unset (nullopt)

    ASSERT_TRUE(m.applyEvent(ev).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 1u);

    auto result   = m.query("sales_by_region");
    auto ap_total = findValue(result, "AP", "total");
    EXPECT_DOUBLE_EQ(std::get<double>(ap_total), 75.0);
}

// ============================================================================
// Tests: applyEvents batch
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, ApplyEventsBatch) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    std::vector<Changefeed::ChangeEvent> batch = {
        makePut(1, "sales:1", R"({"region":"EU","amount":10.0})"),
        makePut(2, "sales:2", R"({"region":"EU","amount":20.0})"),
        makePut(3, "sales:3", R"({"region":"US","amount":30.0})"),
        makeTxCommit(4),     // consumes sequence without changing rows
        makeTxRollback(5),   // consumes sequence without changing rows
    };
    const auto applied = m.applyEvents(batch);
    ASSERT_TRUE(applied.succeeded()) << applied.message;
    EXPECT_EQ(applied.events_applied, 3u);
    EXPECT_EQ(applied.transaction_markers_applied, 2u);
    EXPECT_EQ(applied.checkpoint_sequence, 5u);
    EXPECT_EQ(m.lastAppliedSequence(), 5u);

    EXPECT_EQ(m.totalEventsProcessed(), 3u);

    auto result   = m.query("sales_by_region");
    auto eu_total = findValue(result, "EU", "total");
    EXPECT_DOUBLE_EQ(std::get<double>(eu_total), 30.0);
}

// ============================================================================
// Tests: multiple views
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, MultipleViewsDispatched) {
    CDCMaterializedViewMaintainer m(*database_, options());

    // Two views on the same collection
    ViewDefinition by_region = salesViewDef("by_region");
    ViewDefinition by_product;
    by_product.name              = "by_product";
    by_product.source_collection = "sales";
    by_product.dimensions        = {"product"};
    by_product.aggregations      = {{"total", ViewAggFunc::SUM, "amount"}};

    ASSERT_TRUE(m.createView(by_region));
    ASSERT_TRUE(m.createView(by_product));

    ASSERT_TRUE(m.applyEvent(makePut(1, "sales:1",
        R"({"region":"EU","product":"X","amount":50.0})")).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 1u);

    auto r1 = m.query("by_region");
    auto r2 = m.query("by_product");

    EXPECT_EQ(r1.rows.size(), 1u);
    EXPECT_EQ(r2.rows.size(), 1u);

    auto eu_total = findValue(r1, "EU", "total");
    EXPECT_DOUBLE_EQ(std::get<double>(eu_total), 50.0);
}

// ============================================================================
// Tests: query with limit / offset
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, QueryLimitOffset) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));

    for (int i = 0; i < 5; ++i) {
        std::string key = "sales:" + std::to_string(i);
        std::string doc = R"({"region":"R)" + std::to_string(i) +
                          R"(","amount":1.0})";
        ASSERT_TRUE(m.applyEvent(makePut(i + 1, key, doc)).succeeded());
    }
    EXPECT_EQ(m.lastAppliedSequence(), 5u);

    auto all    = m.query("sales_by_region");
    auto paged  = m.query("sales_by_region", {}, 2, 0);

    EXPECT_EQ(all.total_rows, 5);
    EXPECT_EQ(paged.rows.size(), 2u);
}

// ============================================================================
// Tests: query on unknown view returns empty result
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, QueryUnknownViewReturnsEmpty) {
    CDCMaterializedViewMaintainer m(*database_, options());
    auto result = m.query("does_not_exist");
    EXPECT_TRUE(result.rows.empty());
    EXPECT_EQ(result.total_rows, 0);
}

// ============================================================================
// Tests: invalid / empty JSON snapshot handled gracefully
// ============================================================================

TEST_F(CDCMaterializedViewMaintainerTest, InvalidJsonSnapshotHandledGracefully) {
    CDCMaterializedViewMaintainer m(*database_, options());
    ASSERT_TRUE(m.createView(salesViewDef()));
    ASSERT_TRUE(m.applyEvent(makePut(
        1, "sales:1", R"({"region":"EU","amount":10.0})")).succeeded());

    Changefeed::ChangeEvent ev;
    ev.sequence        = 2;
    ev.type            = Changefeed::ChangeEventType::EVENT_PUT;
    ev.key             = "sales:bad";
    ev.value           = "not-valid-json{{{";
    ev.after_snapshot  = "not-valid-json{{{";
    ev.timestamp_ms    = nowMs();

    CDCApplyResult rejected;
    EXPECT_NO_THROW(rejected = m.applyEvent(ev));
    EXPECT_FALSE(rejected.succeeded());
    EXPECT_EQ(rejected.status, CDCApplyStatus::INVALID_AFTER_IMAGE);
    EXPECT_EQ(rejected.checkpoint_sequence, 1u);
    EXPECT_EQ(m.lastAppliedSequence(), 1u);
    EXPECT_EQ(m.totalEventsProcessed(), 1u);
    const auto result = m.query("sales_by_region");
    ASSERT_EQ(result.rows.size(), 1u);
    EXPECT_DOUBLE_EQ(std::get<double>(findValue(result, "EU", "total")), 10.0);
    EXPECT_EQ(std::get<int64_t>(findValue(result, "EU", "orders")), 1);
    ASSERT_TRUE(m.applyEvent(makePut(
        2, "sales:2", R"({"region":"EU","amount":5.0})")).succeeded());
    EXPECT_EQ(m.lastAppliedSequence(), 2u);
}

TEST_F(CDCMaterializedViewMaintainerTest, ReopenRestoresCheckpointAndRejectsDuplicate) {
    const auto event = makePut(
        1, "sales:1", R"({"region":"EU","amount":10.0})");
    {
        CDCMaterializedViewMaintainer m(*database_, options());
        ASSERT_TRUE(m.createView(salesViewDef()));
        ASSERT_TRUE(m.applyEvent(event).succeeded());
        const auto marker = m.applyEvent(makeTxCommit(2));
        ASSERT_TRUE(marker.succeeded()) << marker.message;
        EXPECT_EQ(marker.checkpoint_sequence, 2u);
    }
    database_.reset();
    ASSERT_NO_FATAL_FAILURE(openDatabase());

    CDCMaterializedViewMaintainer recovered(*database_, options());
    ASSERT_TRUE(recovered.hasView("sales_by_region"));
    EXPECT_EQ(recovered.lastAppliedSequence(), 2u);
    const auto duplicate = recovered.applyEvent(makeTxCommit(2));
    EXPECT_FALSE(duplicate.succeeded());
    EXPECT_EQ(duplicate.status, CDCApplyStatus::DUPLICATE_EVENT);
    EXPECT_EQ(duplicate.checkpoint_sequence, 2u);
    auto result = recovered.query("sales_by_region");
    ASSERT_EQ(result.rows.size(), 1u);
    EXPECT_DOUBLE_EQ(std::get<double>(findValue(result, "EU", "total")), 10.0);
    EXPECT_EQ(std::get<int64_t>(findValue(result, "EU", "orders")), 1);

    const auto applied = recovered.applyEvent(makePut(
        3, "sales:1", R"({"region":"EU","amount":15.0})",
        R"({"region":"EU","amount":10.0})"));
    ASSERT_TRUE(applied.succeeded()) << applied.message;
    EXPECT_EQ(applied.checkpoint_sequence, 3u);
    EXPECT_EQ(recovered.lastAppliedSequence(), 3u);
    result = recovered.query("sales_by_region");
    ASSERT_EQ(result.rows.size(), 1u);
    EXPECT_DOUBLE_EQ(std::get<double>(findValue(result, "EU", "total")), 15.0);
    EXPECT_EQ(std::get<int64_t>(findValue(result, "EU", "orders")), 1);
}
