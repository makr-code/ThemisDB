/**
 * @file test_streaming_join.cpp
 * @brief Focused unit tests for analytics::HashJoin and analytics::IntervalJoin.
 *
 * Includes deterministic exact-row edge and high-cardinality regressions.
 */

#include <gtest/gtest.h>
#include "analytics/streaming_join.h"
#include "analytics/columnar_execution.h"

#include <memory>
#include <algorithm>
#include <limits>
#include <string>
#include <tuple>
#include <vector>

using namespace themisdb::analytics;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/// Build a ColumnBatch with int64 "id" and string "name" columns.
static ColumnBatch makeIdNameBatch(const std::vector<std::pair<int64_t, std::string>>& rows) {
    auto id_col   = std::make_shared<Column>("id",   ColumnType::Int64);
    auto name_col = std::make_shared<Column>("name", ColumnType::String);
    for (const auto& [id, name] : rows) {
        id_col->appendInt64(id);
        name_col->appendString(name);
    }
    ColumnBatch batch(rows.size());
    batch.addColumn(id_col);
    batch.addColumn(name_col);
    return batch;
}

/// Build a ColumnBatch with int64 "id" and int64 "score" columns.
static ColumnBatch makeIdScoreBatch(const std::vector<std::pair<int64_t, int64_t>>& rows) {
    auto id_col    = std::make_shared<Column>("id",    ColumnType::Int64);
    auto score_col = std::make_shared<Column>("score", ColumnType::Int64);
    for (const auto& [id, score] : rows) {
        id_col->appendInt64(id);
        score_col->appendInt64(score);
    }
    ColumnBatch batch(rows.size());
    batch.addColumn(id_col);
    batch.addColumn(score_col);
    return batch;
}

/// Build a ColumnBatch with int64 "id", int64 "ts", and string "val" columns.
static ColumnBatch makeTimestampBatch(
    const std::vector<std::tuple<int64_t, int64_t, std::string>>& rows)
{
    auto id_col  = std::make_shared<Column>("id",  ColumnType::Int64);
    auto ts_col  = std::make_shared<Column>("ts",  ColumnType::Int64);
    auto val_col = std::make_shared<Column>("val", ColumnType::String);
    for (const auto& [id, ts, val] : rows) {
        id_col->appendInt64(id);
        ts_col->appendInt64(ts);
        val_col->appendString(val);
    }
    ColumnBatch batch(rows.size());
    batch.addColumn(id_col);
    batch.addColumn(ts_col);
    batch.addColumn(val_col);
    return batch;
}

// ===========================================================================
// SJ-01  HashJoin: empty probe returns empty result
// ===========================================================================
TEST(StreamingJoinTest, SJ01_HashJoinEmptyProbe) {
    HashJoin join(HashJoin::Config{.join_keys = {"id"}});
    join.addBuildBatch(makeIdNameBatch({{1, "alice"}, {2, "bob"}}));

    ColumnBatch empty_probe(0);
    auto id_col = std::make_shared<Column>("id", ColumnType::Int64);
    empty_probe.addColumn(id_col);

    auto result = join.probe(empty_probe);
    EXPECT_EQ(result.rowCount(), 0u);
}

// ===========================================================================
// SJ-02  HashJoin: inner join basic correctness
// ===========================================================================
TEST(StreamingJoinTest, SJ02_HashJoinInnerBasic) {
    HashJoin join(HashJoin::Config{
        .join_keys = {"id"},
        .join_type = JoinType::Inner,
    });
    join.addBuildBatch(makeIdNameBatch({{1, "alice"}, {2, "bob"}, {3, "charlie"}}));

    auto probe = makeIdScoreBatch({{1, 100}, {2, 200}, {4, 400}});
    auto result = join.probe(probe);

    // id=4 has no match → dropped in inner join
    EXPECT_EQ(result.rowCount(), 2u);

    auto id_out = result.getColumn("id");
    ASSERT_NE(id_out, nullptr);
    EXPECT_EQ(id_out->int64Data()[0], 1);
    EXPECT_EQ(id_out->int64Data()[1], 2);

    auto name_out = result.getColumn("name");
    ASSERT_NE(name_out, nullptr);
    EXPECT_EQ(name_out->stringData()[0], "alice");
    EXPECT_EQ(name_out->stringData()[1], "bob");
}

// ===========================================================================
// SJ-03  HashJoin: left-outer join preserves unmatched probe rows
// ===========================================================================
TEST(StreamingJoinTest, SJ03_HashJoinLeftOuter) {
    HashJoin join(HashJoin::Config{
        .join_keys = {"id"},
        .join_type = JoinType::LeftOuter,
    });
    join.addBuildBatch(makeIdNameBatch({{1, "alice"}}));

    auto probe = makeIdScoreBatch({{1, 100}, {99, 999}});
    auto result = join.probe(probe);

    EXPECT_EQ(result.rowCount(), 2u); // both probe rows kept

    auto name_out = result.getColumn("name");
    ASSERT_NE(name_out, nullptr);
    EXPECT_FALSE(name_out->isNull(0)); // matched
    EXPECT_TRUE(name_out->isNull(1));  // unmatched → null
}

// ===========================================================================
// SJ-04  HashJoin: multiple matches per key (fan-out)
// ===========================================================================
TEST(StreamingJoinTest, SJ04_HashJoinFanOut) {
    HashJoin join(HashJoin::Config{.join_keys = {"id"}, .join_type = JoinType::Inner});
    // Build side has two rows with id=1.
    join.addBuildBatch(makeIdNameBatch({{1, "alice"}, {1, "alex"}}));

    auto probe = makeIdScoreBatch({{1, 42}});
    auto result = join.probe(probe);

    EXPECT_EQ(result.rowCount(), 2u); // fan-out: one probe row × two build rows

    auto name_out = result.getColumn("name");
    ASSERT_NE(name_out, nullptr);
    // Both "alice" and "alex" should appear.
    auto& names = name_out->stringData();
    EXPECT_TRUE(std::find(names.begin(), names.end(), "alice") != names.end());
    EXPECT_TRUE(std::find(names.begin(), names.end(), "alex")  != names.end());
}

// ===========================================================================
// SJ-05  HashJoin: reset clears build side
// ===========================================================================
TEST(StreamingJoinTest, SJ05_HashJoinReset) {
    HashJoin join(HashJoin::Config{.join_keys = {"id"}, .join_type = JoinType::Inner});
    join.addBuildBatch(makeIdNameBatch({{1, "alice"}}));
    EXPECT_EQ(join.buildSideSize(), 1u);

    join.reset();
    EXPECT_EQ(join.buildSideSize(), 0u);

    // After reset, probe should find nothing (build is empty → no inner matches).
    // Re-add build.
    join.addBuildBatch(makeIdNameBatch({{2, "bob"}}));
    auto probe = makeIdScoreBatch({{1, 10}});
    auto result = join.probe(probe);
    EXPECT_EQ(result.rowCount(), 0u); // id=1 not in build
}

// ===========================================================================
// SJ-06  HashJoin: build accumulation across multiple batches
// ===========================================================================
TEST(StreamingJoinTest, SJ06_HashJoinMultiBuildBatch) {
    HashJoin join(HashJoin::Config{.join_keys = {"id"}, .join_type = JoinType::Inner});
    join.addBuildBatch(makeIdNameBatch({{1, "alice"}}));
    join.addBuildBatch(makeIdNameBatch({{2, "bob"}}));
    join.addBuildBatch(makeIdNameBatch({{3, "charlie"}}));

    EXPECT_EQ(join.buildSideSize(), 3u);

    auto probe = makeIdScoreBatch({{1, 10}, {2, 20}, {3, 30}});
    auto result = join.probe(probe);
    EXPECT_EQ(result.rowCount(), 3u);
}

// ===========================================================================
// SJ-07  HashJoin: max_build_rows limit respected
// ===========================================================================
TEST(StreamingJoinTest, SJ07_HashJoinMaxBuildRows) {
    HashJoin join(HashJoin::Config{
        .join_keys     = {"id"},
        .max_build_rows = 2,
    });
    EXPECT_TRUE(join.addBuildBatch(makeIdNameBatch({{1, "a"}, {2, "b"}})));
    // Adding another row should fail.
    bool ok = join.addBuildBatch(makeIdNameBatch({{3, "c"}}));
    EXPECT_FALSE(ok);
    EXPECT_EQ(join.buildSideSize(), 2u);
}

// ===========================================================================
// SJ-08  HashJoin: no-key (empty join_keys) throws
// ===========================================================================
TEST(StreamingJoinTest, SJ08_HashJoinEmptyKeysThrows) {
    EXPECT_THROW(HashJoin join(HashJoin::Config{.join_keys = {}}),
                 std::invalid_argument);
}

// ===========================================================================
// SJ-09  IntervalJoin: basic time-interval inner join
// ===========================================================================
TEST(StreamingJoinTest, SJ09_IntervalJoinBasicInner) {
    IntervalJoin join(IntervalJoin::Config{
        .join_keys   = {"id"},
        .time_column = "ts",
        .before_ms   = 1000,
        .after_ms    = 1000,
        .join_type   = JoinType::Inner,
    });

    // Build side: id=1 at ts=100, id=2 at ts=200.
    join.addBuildBatch(makeTimestampBatch({{1, 100, "build_A"}, {2, 200, "build_B"}}));

    // Probe: id=1 at ts=100 (match), id=2 at ts=5000 (no match — too far).
    auto probe = makeTimestampBatch({{1, 100, "probe_A"}, {2, 5000, "probe_B"}});
    auto result = join.probe(probe);

    EXPECT_EQ(result.rowCount(), 1u); // only id=1 matches
    auto id_out = result.getColumn("id");
    ASSERT_NE(id_out, nullptr);
    EXPECT_EQ(id_out->int64Data()[0], 1);
}

// ===========================================================================
// SJ-10  IntervalJoin: left-outer preserves unmatched probe
// ===========================================================================
TEST(StreamingJoinTest, SJ10_IntervalJoinLeftOuter) {
    IntervalJoin join(IntervalJoin::Config{
        .join_keys   = {"id"},
        .time_column = "ts",
        .before_ms   = 500,
        .after_ms    = 500,
        .join_type   = JoinType::LeftOuter,
    });

    join.addBuildBatch(makeTimestampBatch({{1, 100, "B"}}));
    auto probe = makeTimestampBatch({{1, 100, "P"}, {2, 100, "Q"}});
    auto result = join.probe(probe);

    EXPECT_EQ(result.rowCount(), 2u); // both probe rows emitted
}

// ===========================================================================
// SJ-11  IntervalJoin: before/after asymmetry
// ===========================================================================
TEST(StreamingJoinTest, SJ11_IntervalJoinAsymmetric) {
    IntervalJoin join(IntervalJoin::Config{
        .join_keys   = {},  // no key: all build rows in window match
        .time_column = "ts",
        .before_ms   = 0,   // only build ts == probe ts or later
        .after_ms    = 100,
        .join_type   = JoinType::Inner,
    });

    // Build: ts=50 and ts=200.
    auto id_col  = std::make_shared<Column>("id", ColumnType::Int64);
    auto ts_col  = std::make_shared<Column>("ts", ColumnType::Int64);
    auto val_col = std::make_shared<Column>("val", ColumnType::String);
    id_col->appendInt64(1);  ts_col->appendInt64(50);  val_col->appendString("B50");
    id_col->appendInt64(2);  ts_col->appendInt64(200); val_col->appendString("B200");
    ColumnBatch build(2);
    build.addColumn(id_col); build.addColumn(ts_col); build.addColumn(val_col);
    join.addBuildBatch(build);

    // Probe at ts=100: window [100, 200]. Build ts=50 is BEFORE 100 → no match.
    // Build ts=200 is inside [100,200] → match.
    auto probe = makeTimestampBatch({{99, 100, "P"}});
    auto result = join.probe(probe);
    EXPECT_EQ(result.rowCount(), 1u);
}

// ===========================================================================
// SJ-12  IntervalJoin: reset clears build buffer
// ===========================================================================
TEST(StreamingJoinTest, SJ12_IntervalJoinReset) {
    IntervalJoin join(IntervalJoin::Config{
        .join_keys   = {"id"},
        .time_column = "ts",
        .before_ms   = 1000,
        .after_ms    = 1000,
    });
    join.addBuildBatch(makeTimestampBatch({{1, 100, "B"}}));
    EXPECT_EQ(join.buildSideSize(), 1u);
    join.reset();
    EXPECT_EQ(join.buildSideSize(), 0u);
}

// ===========================================================================
// SJ-13  IntervalJoin: build buffer pruning (old events discarded)
// ===========================================================================
TEST(StreamingJoinTest, SJ13_IntervalJoinPruning) {
    IntervalJoin join(IntervalJoin::Config{
        .join_keys   = {},
        .time_column = "ts",
        .before_ms   = 500,
        .after_ms    = 500,
        .slack_ms    = 0,
    });

    // Build: events from ts=0 to ts=100.
    for (int64_t t = 0; t <= 100; t += 10) {
        auto ts_col = std::make_shared<Column>("ts", ColumnType::Int64);
        ts_col->appendInt64(t);
        ColumnBatch b(1); b.addColumn(ts_col);
        join.addBuildBatch(b);
    }
    EXPECT_EQ(join.buildSideSize(), 11u);

    // Probe at ts=10000 (far future). After this probe the buffer should be
    // pruned to only events >= 10000 - 500 = 9500 → all old events removed.
    auto probe_ts_col = std::make_shared<Column>("ts", ColumnType::Int64);
    probe_ts_col->appendInt64(10000);
    ColumnBatch probe(1); probe.addColumn(probe_ts_col);
    join.probe(probe);

    EXPECT_EQ(join.buildSideSize(), 0u) << "All old build events should have been pruned";
}

// ===========================================================================
// SJ-14  IntervalJoin: missing time_column config throws
// ===========================================================================
TEST(StreamingJoinTest, SJ14_IntervalJoinMissingTimeColumnThrows) {
    EXPECT_THROW(
        IntervalJoin join(IntervalJoin::Config{.join_keys = {}, .time_column = ""}),
        std::invalid_argument
    );
}

// ===========================================================================
// SJ-15  HashJoin: project build_select and probe_select
// ===========================================================================
TEST(StreamingJoinTest, SJ15_HashJoinSelectProjection) {
    HashJoin join(HashJoin::Config{
        .join_keys    = {"id"},
        .join_type    = JoinType::Inner,
        .build_select = {"id", "name"},     // only "id" and "name" from build
        .probe_select = {"id", "score"},    // only "id" and "score" from probe
    });

    join.addBuildBatch(makeIdNameBatch({{1, "alice"}, {2, "bob"}}));
    auto probe = makeIdScoreBatch({{1, 99}, {2, 88}});
    auto result = join.probe(probe);

    EXPECT_EQ(result.rowCount(), 2u);
    // "score" should be present (from probe_select).
    EXPECT_NE(result.getColumn("score"), nullptr);
    // "name" should be present (from build_select, non-key).
    EXPECT_NE(result.getColumn("name"), nullptr);
    // "id" should appear once (not duplicated).
    size_t id_count = 0;
    for (size_t i = 0; i < result.columnCount(); ++i) {
        if (result.getColumnAt(i)->name() == "id") {
          ++id_count;
        }
    }
    EXPECT_EQ(id_count, 1u);
}

namespace {

using Rows = std::vector<std::vector<ColumnValue>>;

// The constructor argument is not a logical row count once the first column
// is added. Reserve storage independently and never append padding rows.
ColumnBatch eventBatch(
    const std::vector<std::tuple<int64_t, int64_t, std::string>>& rows,
    const std::string& value_name, size_t capacity = 1024) {
    ColumnBatch batch(capacity);
    auto id = std::make_shared<Column>("id", ColumnType::Int64);
    auto ts = std::make_shared<Column>("ts", ColumnType::Int64);
    auto value = std::make_shared<Column>(value_name, ColumnType::String);
    id->reserve(capacity);
    ts->reserve(capacity);
    value->reserve(capacity);
    for (const auto& [key, time, text] : rows) {
        id->appendInt64(key);
        ts->appendInt64(time);
        value->appendString(text);
    }
    batch.addColumn(id);
    batch.addColumn(ts);
    batch.addColumn(value);
    EXPECT_EQ(batch.rowCount(), rows.size());
    return batch;
}

void expectRows(const ColumnBatch& batch, const std::vector<std::string>& names,
                Rows expected, bool unordered = false) {
    ASSERT_EQ(batch.columnCount(), names.size());
    ASSERT_EQ(batch.rowCount(), expected.size());
    Rows actual(batch.rowCount());
    for (size_t c = 0; c < names.size(); ++c) {
        auto column = batch.getColumnAt(c);
        ASSERT_NE(column, nullptr);
        ASSERT_EQ(column->name(), names[c]);
        ASSERT_EQ(column->size(), batch.rowCount());
        for (size_t r = 0; r < batch.rowCount(); ++r) {
            actual[r].push_back(column->get(r));
        }
    }
    // Interval ties have no stable build order; compare full-row multisets,
    // preserving multiplicity rather than comparing independent columns.
    if (unordered) {
        for (const auto& row : expected) {
            auto it = std::find(actual.begin(), actual.end(), row);
            ASSERT_NE(it, actual.end());
            actual.erase(it);
        }
        EXPECT_TRUE(actual.empty());
        return;
    }
    EXPECT_EQ(actual, expected);
}

IntervalJoin::Config intervalConfig(JoinType type = JoinType::Inner) {
    IntervalJoin::Config cfg;
    cfg.join_keys = {"id"};
    cfg.time_column = "ts";
    cfg.before_ms = 10;
    cfg.after_ms = 10;
    cfg.join_type = type;
    cfg.build_select = {"id", "build_value"};
    return cfg;
}

HashJoin::Config hashConfig(JoinType type = JoinType::Inner) {
    HashJoin::Config cfg;
    cfg.join_keys = {"id"};
    cfg.join_type = type;
    cfg.build_select = {"id", "build_value"};
    return cfg;
}

const std::vector<std::string> eventOutput = {"id", "ts", "probe_value", "build_value"};

} // namespace

TEST(StreamingJoinTest, PartialCapacityDuplicateFanoutExactRows) {
    HashJoin hash(hashConfig(JoinType::LeftOuter));
    IntervalJoin interval(intervalConfig(JoinType::LeftOuter));
    const auto first = eventBatch({{7, 100, "a"}, {7, 100, "b"}}, "build_value");
    const auto second = eventBatch({{7, 105, "c"}, {8, 100, "d"}}, "build_value", 4096);
    ASSERT_TRUE(hash.addBuildBatch(first));
    ASSERT_TRUE(hash.addBuildBatch(second));
    interval.addBuildBatch(first);
    interval.addBuildBatch(second);
    const auto probe = eventBatch({{7, 100, "p"}, {9, 100, "missing"}, {7, 105, "q"}},
                                  "probe_value", 8192);
    const Rows expected = {
        {int64_t{7}, int64_t{100}, std::string{"p"}, std::string{"a"}},
        {int64_t{7}, int64_t{100}, std::string{"p"}, std::string{"b"}},
        {int64_t{7}, int64_t{100}, std::string{"p"}, std::string{"c"}},
        {int64_t{9}, int64_t{100}, std::string{"missing"}, nullptr},
        {int64_t{7}, int64_t{105}, std::string{"q"}, std::string{"a"}},
        {int64_t{7}, int64_t{105}, std::string{"q"}, std::string{"b"}},
        {int64_t{7}, int64_t{105}, std::string{"q"}, std::string{"c"}},
    };
    EXPECT_EQ(hash.buildSideSize(), 4u);
    EXPECT_EQ(interval.buildSideSize(), 4u);
    expectRows(hash.probe(probe), eventOutput, expected);
    expectRows(interval.probe(probe), eventOutput, expected, true);
}

TEST(StreamingJoinTest, EmptyPartialCapacityBuildAndProbe) {
    const auto empty_build = eventBatch({}, "build_value", 8192);
    const auto empty_probe = eventBatch({}, "probe_value", 8192);
    const auto probe = eventBatch({{1, 100, "p"}}, "probe_value");
    for (auto type : {JoinType::Inner, JoinType::LeftOuter}) {
        HashJoin hash(hashConfig(type));
        IntervalJoin interval(intervalConfig(type));
        ASSERT_TRUE(hash.addBuildBatch(empty_build));
        interval.addBuildBatch(empty_build);
        EXPECT_EQ(hash.probe(empty_probe).rowCount(), 0u);
        EXPECT_EQ(interval.probe(empty_probe).rowCount(), 0u);
        // Empty builds do not initialize a schema. With no keys an interval
        // join can probe it; keyed interval probes currently reject it.
        EXPECT_THROW(interval.probe(probe), std::invalid_argument);
        expectRows(hash.probe(probe), {"id", "ts", "probe_value"},
                   type == JoinType::Inner ? Rows{} :
                   Rows{{int64_t{1}, int64_t{100}, std::string{"p"}}});
        auto cfg = intervalConfig(type);
        cfg.join_keys.clear();
        IntervalJoin unkeyed(cfg);
        unkeyed.addBuildBatch(empty_build);
        if (type == JoinType::LeftOuter) {
            expectRows(unkeyed.probe(probe), {"id", "ts", "probe_value"},
                       {{int64_t{1}, int64_t{100}, std::string{"p"}}});
        } else {
            EXPECT_EQ(unkeyed.probe(probe).rowCount(), 0u);
        }
        const auto build = eventBatch({{1, 100, "b"}}, "build_value");
        ASSERT_TRUE(hash.addBuildBatch(build));
        interval.addBuildBatch(build);
        EXPECT_EQ(hash.probe(empty_probe).rowCount(), 0u);
        EXPECT_EQ(interval.probe(empty_probe).rowCount(), 0u);
        EXPECT_EQ(hash.buildSideSize(), 1u);
        EXPECT_EQ(interval.buildSideSize(), 1u);
        const Rows expected{{int64_t{1}, int64_t{100}, std::string{"p"}, std::string{"b"}}};
        expectRows(hash.probe(probe), eventOutput, expected);
        expectRows(interval.probe(probe), eventOutput, expected);
    }
}

TEST(StreamingJoinTest, IntervalOutOfOrderAndLateProbesUseBatchMinimumPruning) {
    auto cfg = intervalConfig(JoinType::LeftOuter);
    cfg.slack_ms = 5;
    IntervalJoin join(cfg);
    join.addBuildBatch(eventBatch({{1, 120, "future"}, {1, 85, "slack"},
                                  {1, 100, "present"}, {1, 84, "expired"}}, "build_value"));
    expectRows(join.probe(eventBatch({{1, 120, "new"}, {1, 100, "old"}}, "probe_value")),
               eventOutput, {
                   {int64_t{1}, int64_t{120}, std::string{"new"}, std::string{"future"}},
                   {int64_t{1}, int64_t{100}, std::string{"old"}, std::string{"present"}},
               });
    // Pruning occurs AFTER the whole batch, using min(probe.ts)-before-slack.
    // The cutoff is inclusive: 85 survives, 84 is discarded.
    EXPECT_EQ(join.buildSideSize(), 3u);
    expectRows(join.probe(eventBatch({{1, 85, "late"}}, "probe_value")), eventOutput,
               {{int64_t{1}, int64_t{85}, std::string{"late"}, std::string{"slack"}}});
    expectRows(join.probe(eventBatch({{1, 200, "advance"}}, "probe_value")), eventOutput,
               {{int64_t{1}, int64_t{200}, std::string{"advance"}, nullptr}});
    EXPECT_EQ(join.buildSideSize(), 0u);
    // A later call cannot recover discarded build rows; there is no global
    // watermark or late-probe rejection in this existing component contract.
    expectRows(join.probe(eventBatch({{1, 100, "too_late"}}, "probe_value")), eventOutput,
               {{int64_t{1}, int64_t{100}, std::string{"too_late"}, nullptr}});
}

TEST(StreamingJoinTest, IntervalTimestampInt64ExtremaSaturateAndPrune) {
    constexpr auto lo = std::numeric_limits<int64_t>::min();
    constexpr auto hi = std::numeric_limits<int64_t>::max();
    auto cfg = intervalConfig();
    cfg.slack_ms = hi;
    IntervalJoin join(cfg);
    join.addBuildBatch(eventBatch({{1, lo, "min"}, {1, lo + 10, "min_edge"},
                                  {2, hi - 10, "max_edge"}, {2, hi, "max"}},
                                 "build_value"));
    expectRows(join.probe(eventBatch({{2, hi, "high"}, {1, lo, "low"}}, "probe_value")),
               eventOutput, {
                   {int64_t{2}, hi, std::string{"high"}, std::string{"max_edge"}},
                   {int64_t{2}, hi, std::string{"high"}, std::string{"max"}},
                   {int64_t{1}, lo, std::string{"low"}, std::string{"min"}},
                   {int64_t{1}, lo, std::string{"low"}, std::string{"min_edge"}},
               });
    EXPECT_EQ(join.buildSideSize(), 4u); // saturated retention cutoff at MIN

    cfg.slack_ms = 0;
    IntervalJoin max_only(cfg);
    max_only.addBuildBatch(eventBatch({{2, hi - 11, "expired"}, {2, hi - 10, "edge"},
                                      {2, hi, "max"}}, "build_value"));
    expectRows(max_only.probe(eventBatch({{2, hi, "p"}}, "probe_value")), eventOutput,
               {{int64_t{2}, hi, std::string{"p"}, std::string{"edge"}},
                {int64_t{2}, hi, std::string{"p"}, std::string{"max"}}});
    EXPECT_EQ(max_only.buildSideSize(), 2u); // MAX is a timestamp, not a sentinel

    cfg.before_ms = hi;
    cfg.after_ms = hi;
    cfg.slack_ms = hi;
    IntervalJoin wide(cfg);
    wide.addBuildBatch(eventBatch({{1, lo, "min"}, {1, -1, "negative"},
                                  {1, 0, "zero"}, {1, hi, "max"}}, "build_value"));
    expectRows(wide.probe(eventBatch({{1, 0, "p"}}, "probe_value")), eventOutput,
               {{int64_t{1}, int64_t{0}, std::string{"p"}, std::string{"negative"}},
                {int64_t{1}, int64_t{0}, std::string{"p"}, std::string{"zero"}},
                {int64_t{1}, int64_t{0}, std::string{"p"}, std::string{"max"}}});
    EXPECT_EQ(wide.buildSideSize(), 4u);
}

TEST(StreamingJoinTest, CompositeKeysEmbeddedDelimitersAndNullBytesDoNotCollide) {
    const std::string boundary("\x01\xff" "S", 3);
    const std::string nul("x\0y", 3);
    auto make = [&](const std::string& payload) {
        ColumnBatch batch(2048);
        auto a = std::make_shared<Column>("a", ColumnType::String);
        auto b = std::make_shared<Column>("b", ColumnType::String);
        auto ts = std::make_shared<Column>("ts", ColumnType::Int64);
        auto value = std::make_shared<Column>(payload, ColumnType::String);
        const std::vector<std::pair<std::string, std::string>> keys{
            {"a" + boundary + "b", "c"}, {"a", "b" + boundary + "c"},
            {nul, "z"}, {"x", std::string("\0yz", 3)}};
        for (size_t i = 0; i < keys.size(); ++i) {
            a->appendString(keys[i].first);
            b->appendString(keys[i].second);
            ts->appendInt64(100);
            value->appendString(payload + std::to_string(i));
        }
        batch.addColumn(a); batch.addColumn(b); batch.addColumn(ts); batch.addColumn(value);
        return batch;
    };
    HashJoin::Config hc;
    hc.join_keys = {"a", "b"};
    hc.build_select = {"a", "b", "build_value"};
    auto ic = intervalConfig();
    ic.join_keys = {"a", "b"};
    ic.build_select = hc.build_select;
    HashJoin hash(hc);
    IntervalJoin interval(ic);
    const auto build = make("build_value");
    const auto probe = make("probe_value");
    ASSERT_TRUE(hash.addBuildBatch(build));
    interval.addBuildBatch(build);
    Rows expected;
    for (size_t i = 0; i < probe.rowCount(); ++i) {
        expected.push_back({probe.getColumn("a")->get(i), probe.getColumn("b")->get(i),
                            int64_t{100}, std::string{"probe_value"} + std::to_string(i),
                            std::string{"build_value"} + std::to_string(i)});
    }
    expectRows(hash.probe(probe), {"a", "b", "ts", "probe_value", "build_value"}, expected);
    expectRows(interval.probe(probe), {"a", "b", "ts", "probe_value", "build_value"}, expected, true);
}

TEST(StreamingJoinTest, JoinKeysKeepNumericTypesDistinct) {
    auto make = [](ColumnType type, const std::string& payload) {
        ColumnBatch batch(1024);
        auto key = std::make_shared<Column>("id", type);
        if (type == ColumnType::Int64) key->appendInt64(1);
        else key->appendDouble(1.0);
        auto ts = std::make_shared<Column>("ts", ColumnType::Int64);
        ts->appendInt64(100);
        auto value = std::make_shared<Column>(payload, ColumnType::String);
        value->appendString(payload);
        batch.addColumn(key); batch.addColumn(ts); batch.addColumn(value);
        return batch;
    };
    HashJoin hash(hashConfig(JoinType::LeftOuter));
    IntervalJoin interval(intervalConfig(JoinType::LeftOuter));
    const auto build = make(ColumnType::Int64, "build_value");
    ASSERT_TRUE(hash.addBuildBatch(build));
    interval.addBuildBatch(build);
    const auto probe = make(ColumnType::Double, "probe_value");
    const Rows expected{{1.0, int64_t{100}, std::string{"probe_value"}, nullptr}};
    expectRows(hash.probe(probe), eventOutput, expected);
    expectRows(interval.probe(probe), eventOutput, expected);
}

TEST(StreamingJoinTest, HighCardinalityMultiBatchStateExactRows) {
    constexpr int64_t keys = 16384;
    constexpr int64_t chunk = 257; // partial final batch, deliberately not a divisor
    HashJoin hash(hashConfig());
    auto cfg = intervalConfig();
    cfg.before_ms = 0;
    cfg.after_ms = 0;
    IntervalJoin interval(cfg);
    for (int64_t begin = 0; begin < keys; begin += chunk) {
        std::vector<std::tuple<int64_t, int64_t, std::string>> rows;
        for (int64_t k = begin; k < std::min(keys, begin + chunk); ++k) {
            rows.emplace_back(k, k, "b" + std::to_string(k));
        }
        const auto batch = eventBatch(rows, "build_value");
        ASSERT_TRUE(hash.addBuildBatch(batch));
        interval.addBuildBatch(batch);
    }
    EXPECT_EQ(hash.buildSideSize(), static_cast<size_t>(keys));
    EXPECT_EQ(interval.buildSideSize(), static_cast<size_t>(keys));
    std::vector<std::tuple<int64_t, int64_t, std::string>> probes;
    Rows expected;
    for (int64_t i = 0; i < keys; ++i) {
        const int64_t k = (i * 8191) % keys; // deterministic permutation
        const auto p = "p" + std::to_string(k);
        probes.emplace_back(k, k, p);
        expected.push_back({k, k, p, "b" + std::to_string(k)});
    }
    const auto probe = eventBatch(probes, "probe_value", 32768);
    expectRows(hash.probe(probe), eventOutput, expected);
    expectRows(interval.probe(probe), eventOutput, expected);
    EXPECT_EQ(hash.buildSideSize(), static_cast<size_t>(keys));
    EXPECT_EQ(interval.buildSideSize(), static_cast<size_t>(keys));
}

TEST(StreamingJoinTest, HotKeyFanoutStressExactRows) {
    constexpr int64_t duplicates = 128;
    constexpr int64_t probe_count = 64;
    HashJoin hash(hashConfig(JoinType::LeftOuter));
    auto cfg = intervalConfig(JoinType::LeftOuter);
    cfg.before_ms = duplicates;
    cfg.after_ms = duplicates;
    IntervalJoin interval(cfg);
    // Distinct increasing times establish interval output order without
    // depending on the unstable ordering of equal-timestamp build rows.
    std::vector<std::tuple<int64_t, int64_t, std::string>> builds;
    for (int64_t i = 0; i < duplicates; ++i) {
        builds.emplace_back(1, i, "hot" + std::to_string(i));
    }
    builds.emplace_back(2, 64, "cold");
    const auto build = eventBatch(builds, "build_value");
    ASSERT_TRUE(hash.addBuildBatch(build));
    interval.addBuildBatch(build);
    std::vector<std::tuple<int64_t, int64_t, std::string>> probes;
    Rows expected;
    for (int64_t p = 0; p < probe_count; ++p) {
        const auto value = "p" + std::to_string(p);
        probes.emplace_back(1, 64, value);
        for (int64_t b = 0; b < duplicates; ++b) {
            expected.push_back({int64_t{1}, int64_t{64}, value, "hot" + std::to_string(b)});
        }
    }
    probes.emplace_back(2, 64, "cold_probe");
    probes.emplace_back(3, 64, "missing");
    expected.push_back({int64_t{2}, int64_t{64}, std::string{"cold_probe"}, std::string{"cold"}});
    expected.push_back({int64_t{3}, int64_t{64}, std::string{"missing"}, nullptr});
    const auto probe = eventBatch(probes, "probe_value");
    expectRows(hash.probe(probe), eventOutput, expected);
    expectRows(interval.probe(probe), eventOutput, expected);
    EXPECT_EQ(hash.buildSideSize(), 129u);
    EXPECT_EQ(interval.buildSideSize(), 129u);
}

TEST(StreamingJoinTest, HashRowCapPartiallyAcceptsBatchWithoutPaddingOrRollback) {
    auto cfg = hashConfig();
    cfg.max_build_rows = 3;
    HashJoin join(cfg);
    ASSERT_TRUE(join.addBuildBatch(eventBatch({{1, 100, "a"}}, "build_value")));
    EXPECT_FALSE(join.addBuildBatch(eventBatch({{2, 100, "b"}, {2, 100, "c"},
                                               {3, 100, "rejected"}}, "build_value")));
    EXPECT_EQ(join.buildSideSize(), 3u);
    // Existing row-cap semantics accept the available prefix; retrying the
    // batch at capacity does not insert another copy.
    EXPECT_FALSE(join.addBuildBatch(eventBatch({{2, 100, "b"}}, "build_value")));
    ASSERT_TRUE(join.addBuildBatch(eventBatch({}, "build_value")));
    expectRows(join.probe(eventBatch({{2, 100, "p"}, {3, 100, "missing"},
                                     {1, 100, "q"}}, "probe_value")), eventOutput,
               {{int64_t{2}, int64_t{100}, std::string{"p"}, std::string{"b"}},
                {int64_t{2}, int64_t{100}, std::string{"p"}, std::string{"c"}},
                {int64_t{1}, int64_t{100}, std::string{"q"}, std::string{"a"}}});
    EXPECT_EQ(join.buildSideSize(), 3u);
}
