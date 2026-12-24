/**
 * @file test_cdc_materialized_view.cpp
 * @brief Focused replay-contract tests for CDC-backed incremental views.
 */

#include <gtest/gtest.h>

#include "cdc/cdc_materialized_view.h"
#include "storage/rocksdb_wrapper.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

using themis::Changefeed;
using themis::cdc::CDCApplyResult;
using themis::cdc::CDCApplyStatus;
using themis::cdc::CDCMaterializedViewMaintainer;
using themis::cdc::CDCMaterializedViewOptions;
using themis::cdc::CDCMaterializedViewState;
using themis::cdc::CDCMaterializedViewStateStore;
using themis::RocksDBWrapper;
using themisdb::analytics::FieldValue;
using themisdb::analytics::ViewAggFunc;
using themisdb::analytics::ViewDefinition;
using themisdb::analytics::ViewQueryResult;

namespace {

constexpr int64_t kTimestampMs = 1'700'000'000'000;

ViewDefinition salesView(const std::string& name = "sales_by_region") {
    ViewDefinition definition;
    definition.name = name;
    definition.source_collection = "sales";
    definition.dimensions = {"region"};
    definition.aggregations = {
        {"total", ViewAggFunc::SUM, "amount"},
        {"orders", ViewAggFunc::COUNT, ""}};
    return definition;
}

Changefeed::ChangeEvent httpPut(
    uint64_t sequence,
    const std::string& key,
    const std::string& after,
    std::optional<std::string> before = std::nullopt) {
    Changefeed::ChangeEvent event;
    event.sequence = sequence;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = key;
    event.value = after;
    event.timestamp_ms = kTimestampMs + static_cast<int64_t>(sequence);
    event.metadata = {
        {"table", "sales"},
        {"pk", key.substr(key.find(':') + 1)}};
    event.before_snapshot = std::move(before);
    event.after_snapshot = after;
    return event;
}

Changefeed::ChangeEvent httpDelete(
    uint64_t sequence,
    const std::string& key,
    const std::string& before) {
    Changefeed::ChangeEvent event;
    event.sequence = sequence;
    event.type = Changefeed::ChangeEventType::EVENT_DELETE;
    event.key = key;
    event.timestamp_ms = kTimestampMs + static_cast<int64_t>(sequence);
    event.metadata = {
        {"table", "sales"},
        {"pk", key.substr(key.find(':') + 1)}};
    event.before_snapshot = before;
    return event;
}

Changefeed::ChangeEvent marker(
    uint64_t sequence,
    Changefeed::ChangeEventType type) {
    Changefeed::ChangeEvent event;
    event.sequence = sequence;
    event.type = type;
    event.key = "transaction:" + std::to_string(sequence);
    event.timestamp_ms = kTimestampMs + static_cast<int64_t>(sequence);
    event.metadata = {{"tx_id", event.key}};
    return event;
}

FieldValue aggregate(
    const ViewQueryResult& result,
    const std::string& region,
    const std::string& output) {
    for (const auto& row : result.rows) {
        const auto group = row.group_key.find("region");
        const auto value = row.values.find(output);
        if (group != row.group_key.end() && group->second == region &&
            value != row.values.end()) {
            return value->second;
        }
    }
    return FieldValue{nullptr};
}

void expectSuccess(const CDCApplyResult& result) {
    ASSERT_TRUE(result.succeeded()) << result.message;
}

class TestDatabase {
public:
    TestDatabase() : path_(uniquePath()) {
        open();
    }

    ~TestDatabase() {
        database_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    RocksDBWrapper& database() {
        return *database_;
    }

    const std::filesystem::path& path() const {
        return path_;
    }

    void reopen() {
        close();
        open();
    }

    void close() {
        database_.reset();
    }

private:
    static std::filesystem::path uniquePath() {
        static std::atomic<uint64_t> sequence{0};
        return std::filesystem::temp_directory_path() /
            ("themis_cdc_materialized_view_" +
             std::to_string(
                 std::chrono::steady_clock::now()
                     .time_since_epoch()
                     .count()) +
             "_" + std::to_string(sequence.fetch_add(1)));
    }

    void open() {
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.memtable_size_mb = 32;
        config.block_cache_size_mb = 64;
        config.enable_statistics = false;
        database_ = std::make_unique<RocksDBWrapper>(config);
        if (!database_->open()) {
            throw std::runtime_error("failed to open materialized-view test DB");
        }
    }

    std::filesystem::path path_;
    std::unique_ptr<RocksDBWrapper> database_;
};

CDCMaterializedViewOptions durableOptions(
    const std::string& tenant = {}) {
    return {
        .state_store_id = "sales-view-state",
        .tenant_id = tenant};
}

[[noreturn]] void writeCrashState(const std::filesystem::path& path) {
    RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.memtable_size_mb = 32;
    config.block_cache_size_mb = 64;
    config.enable_statistics = false;
    RocksDBWrapper database(config);
    if (!database.open()) {
        std::_Exit(2);
    }
    CDCMaterializedViewMaintainer maintainer(
        database, durableOptions());
    if (!maintainer.createView(salesView())) {
        std::_Exit(3);
    }
    const auto result = maintainer.applyEvent(
        httpPut(1, "sales:1", R"({"region":"EU","amount":10.0})"));
    std::_Exit(result.succeeded() ? 0 : 4);
}

}  // namespace

TEST(CDCMaterializedViewReplay, ViewLifecycleRemainsAvailable) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    EXPECT_TRUE(maintainer.createView(salesView()));
    EXPECT_TRUE(maintainer.hasView("sales_by_region"));
    ASSERT_NE(maintainer.getView("sales_by_region"), nullptr);
    ASSERT_EQ(maintainer.listViews().size(), 1u);
    EXPECT_TRUE(maintainer.dropView("sales_by_region"));
    EXPECT_FALSE(maintainer.hasView("sales_by_region"));
}

TEST(CDCMaterializedViewReplay, HttpShapesApplyInsertUpdateAndDelete) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));

    expectSuccess(maintainer.applyEvent(httpPut(
        1, "sales:1", R"({"region":"EU","amount":100.0})")));
    expectSuccess(maintainer.applyEvent(httpPut(
        2, "sales:1", R"({"region":"US","amount":150.0})",
        R"({"region":"EU","amount":100.0})")));
    expectSuccess(maintainer.applyEvent(httpDelete(
        3, "sales:1", R"({"region":"US","amount":150.0})")));

    EXPECT_TRUE(maintainer.query("sales_by_region").rows.empty());
    EXPECT_EQ(maintainer.totalEventsProcessed(), 3u);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 3u);
}

TEST(CDCMaterializedViewReplay, DurableViewDefinitionPersistsBeforeReplay) {
    TestDatabase database;
    {
        CDCMaterializedViewMaintainer bootstrap(
            database.database(), durableOptions("tenant-a"));
        ASSERT_TRUE(bootstrap.createView(salesView()));
    }
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions("tenant-a"));
    ASSERT_TRUE(maintainer.hasView("sales_by_region"));

    auto event = httpPut(
        1, "sales:1", R"({"region":"EU","amount":5.0})");
    event.metadata["tenant_id"] = "tenant-a";
    const auto result = maintainer.applyEvent(event);

    expectSuccess(result);
    EXPECT_EQ(result.checkpoint_sequence, 1u);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 1u);
}

TEST(CDCMaterializedViewReplay, TenantMismatchFailsClosed) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions("tenant-a"));
    ASSERT_TRUE(maintainer.createView(salesView()));
    auto event = httpPut(
        1, "sales:1", R"({"region":"EU","amount":5.0})");
    event.metadata["tenant_id"] = "tenant-b";

    const auto result = maintainer.applyEvent(event);

    EXPECT_EQ(result.status, CDCApplyStatus::TENANT_MISMATCH);
    EXPECT_EQ(result.checkpoint_sequence, 0u);
    EXPECT_TRUE(maintainer.query("sales_by_region").rows.empty());
}

TEST(CDCMaterializedViewReplay, TransactionMarkersConsumeSequenceOnly) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));

    const auto commit = maintainer.applyEvent(marker(
        1, Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT));
    const auto rollback = maintainer.applyEvent(marker(
        2, Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK));

    EXPECT_EQ(
        commit.status, CDCApplyStatus::TRANSACTION_MARKER_APPLIED);
    EXPECT_EQ(
        rollback.status, CDCApplyStatus::TRANSACTION_MARKER_APPLIED);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 2u);
    EXPECT_EQ(maintainer.totalEventsProcessed(), 0u);
    EXPECT_TRUE(maintainer.query("sales_by_region").rows.empty());
}

TEST(CDCMaterializedViewReplay, TransactionMarkerRejectsRowImage) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    auto event = marker(
        1, Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT);
    event.after_snapshot = R"({"region":"EU"})";

    EXPECT_EQ(
        maintainer.applyEvent(event).status,
        CDCApplyStatus::INVALID_TRANSACTION_MARKER);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 0u);
}

TEST(CDCMaterializedViewReplay, CollectionResolutionIsStrict) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));

    auto bare_without_collection = httpPut(
        1, "sales:1", R"({"region":"EU","amount":5.0})");
    bare_without_collection.key = "1";
    bare_without_collection.metadata.erase("table");
    EXPECT_EQ(
        maintainer.applyEvent(bare_without_collection).status,
        CDCApplyStatus::INVALID_COLLECTION);

    auto explicit_outbox_collection = httpPut(
        1, "sales:1", R"({"region":"EU","amount":5.0})");
    explicit_outbox_collection.key = "primary-key";
    explicit_outbox_collection.metadata = {
        {"collection", "sales"},
        {"_cdc_outbox_sequence", 7},
        {"cdc_operation", "INSERT"}};
    expectSuccess(maintainer.applyEvent(explicit_outbox_collection));
}

TEST(CDCMaterializedViewReplay, ConflictingCollectionIdentityFailsClosed) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    auto event = httpPut(
        1, "sales:1", R"({"region":"EU","amount":5.0})");
    event.metadata["collection"] = "orders";

    EXPECT_EQ(
        maintainer.applyEvent(event).status,
        CDCApplyStatus::INVALID_COLLECTION);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 0u);
}

TEST(CDCMaterializedViewReplay, DuplicateAndGappedSequencesDoNotMutate) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));
    expectSuccess(maintainer.applyEvent(httpPut(
        1, "sales:1", R"({"region":"EU","amount":10.0})")));

    EXPECT_EQ(
        maintainer.applyEvent(httpPut(
            1, "sales:2", R"({"region":"US","amount":90.0})")).status,
        CDCApplyStatus::DUPLICATE_EVENT);
    EXPECT_EQ(
        maintainer.applyEvent(httpPut(
            3, "sales:2", R"({"region":"US","amount":90.0})")).status,
        CDCApplyStatus::OUT_OF_ORDER_EVENT);

    const auto result = maintainer.query("sales_by_region");
    EXPECT_DOUBLE_EQ(std::get<double>(aggregate(result, "EU", "total")), 10.0);
    EXPECT_TRUE(std::holds_alternative<std::nullptr_t>(
        aggregate(result, "US", "total")));
    EXPECT_EQ(maintainer.totalEventsProcessed(), 1u);
}

TEST(CDCMaterializedViewReplay, MissingAndMalformedImagesAreExplicitFailures) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));

    auto missing_after = httpPut(
        1, "sales:missing", R"({"region":"EU","amount":1.0})");
    missing_after.value.reset();
    missing_after.after_snapshot.reset();
    EXPECT_EQ(
        maintainer.applyEvent(missing_after).status,
        CDCApplyStatus::MISSING_AFTER_IMAGE);

    auto invalid_after = httpPut(
        1, "sales:invalid", R"({"region":"EU","amount":1.0})");
    invalid_after.after_snapshot = "not-json";
    invalid_after.value = R"({"region":"EU","amount":1.0})";
    EXPECT_EQ(
        maintainer.applyEvent(invalid_after).status,
        CDCApplyStatus::INCONSISTENT_IMAGES);

    invalid_after.after_snapshot = "not-json";
    invalid_after.value.reset();
    EXPECT_EQ(
        maintainer.applyEvent(invalid_after).status,
        CDCApplyStatus::INVALID_AFTER_IMAGE);

    invalid_after.after_snapshot = "[]";
    EXPECT_EQ(
        maintainer.applyEvent(invalid_after).status,
        CDCApplyStatus::INVALID_AFTER_IMAGE);

    invalid_after.after_snapshot = "{}";
    EXPECT_EQ(
        maintainer.applyEvent(invalid_after).status,
        CDCApplyStatus::INVALID_AFTER_IMAGE);

    auto missing_before = httpDelete(
        1, "sales:delete", R"({"region":"EU","amount":1.0})");
    missing_before.before_snapshot.reset();
    EXPECT_EQ(
        maintainer.applyEvent(missing_before).status,
        CDCApplyStatus::MISSING_BEFORE_IMAGE);

    EXPECT_EQ(maintainer.lastAppliedSequence(), 0u);
    EXPECT_EQ(maintainer.totalEventsProcessed(), 0u);
    EXPECT_TRUE(maintainer.query("sales_by_region").rows.empty());
}

TEST(CDCMaterializedViewReplay, MalformedUpdateBeforeImageDoesNotFallback) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));
    expectSuccess(maintainer.applyEvent(httpPut(
        1, "sales:1", R"({"region":"EU","amount":10.0})")));

    auto update = httpPut(
        2, "sales:1", R"({"region":"EU","amount":20.0})", "[]");
    const auto result = maintainer.applyEvent(update);

    EXPECT_EQ(result.status, CDCApplyStatus::INVALID_BEFORE_IMAGE);
    EXPECT_EQ(result.checkpoint_sequence, 1u);
    EXPECT_DOUBLE_EQ(
        std::get<double>(
            aggregate(maintainer.query("sales_by_region"), "EU", "total")),
        10.0);
}

TEST(CDCMaterializedViewReplay, RedactedEventCannotProduceAggregateFallback) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    auto event = httpPut(
        1, "sales:1", R"({"region":"EU","amount":10.0})");
    event.redacted = true;

    EXPECT_EQ(
        maintainer.applyEvent(event).status,
        CDCApplyStatus::REDACTED_EVENT);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 0u);
}

TEST(CDCMaterializedViewReplay, OutboxOperationIsRequiredAndImagesRemainTyped) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));

    Changefeed::ChangeEvent old_shape;
    old_shape.sequence = 1;
    old_shape.type = Changefeed::ChangeEventType::EVENT_PUT;
    old_shape.key = "sales:1";
    old_shape.value = R"({"region":"EU","amount":10.0})";
    old_shape.timestamp_ms = kTimestampMs;
    old_shape.metadata = {
        {"collection", "sales"},
        {"_cdc_outbox_sequence", 9},
        {"wal_lsn", "1/2"}};
    EXPECT_EQ(
        maintainer.applyEvent(old_shape).status,
        CDCApplyStatus::MISSING_OUTBOX_OPERATION);

    old_shape.metadata["cdc_operation"] = "INSERT";
    expectSuccess(maintainer.applyEvent(old_shape));

    Changefeed::ChangeEvent update = old_shape;
    update.sequence = 2;
    update.metadata["cdc_operation"] = "UPDATE";
    EXPECT_EQ(
        maintainer.applyEvent(update).status,
        CDCApplyStatus::MISSING_BEFORE_IMAGE);

    update.before_snapshot = R"({"region":"EU","amount":10.0})";
    update.after_snapshot = R"({"region":"EU","amount":20.0})";
    update.value = update.after_snapshot;
    expectSuccess(maintainer.applyEvent(update));
}

TEST(CDCMaterializedViewReplay, BatchValidationIsAtomic) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    ASSERT_TRUE(maintainer.createView(salesView()));
    std::vector<Changefeed::ChangeEvent> batch = {
        httpPut(1, "sales:1", R"({"region":"EU","amount":10.0})"),
        httpPut(3, "sales:2", R"({"region":"US","amount":20.0})")};

    const auto result = maintainer.applyEvents(batch);

    EXPECT_EQ(result.status, CDCApplyStatus::OUT_OF_ORDER_EVENT);
    EXPECT_EQ(result.event_index, 1u);
    EXPECT_EQ(result.checkpoint_sequence, 0u);
    EXPECT_EQ(maintainer.totalEventsProcessed(), 0u);
    EXPECT_TRUE(maintainer.query("sales_by_region").rows.empty());

    batch[1].sequence = 2;
    const auto accepted = maintainer.applyEvents(batch);
    expectSuccess(accepted);
    EXPECT_EQ(accepted.events_applied, 2u);
    EXPECT_EQ(maintainer.lastAppliedSequence(), 2u);
}

TEST(CDCMaterializedViewReplay, SerializedRealChangeEventShapePreservesContract) {
    TestDatabase database;
    CDCMaterializedViewMaintainer maintainer(
        database.database(), durableOptions());
    auto original = httpPut(
        1, "sales:1", R"({"region":"EU","amount":10.0})");
    const auto decoded = Changefeed::ChangeEvent::fromJson(original.toJson());

    EXPECT_EQ(decoded.sequence, 1u);
    ASSERT_TRUE(decoded.after_snapshot.has_value());
    expectSuccess(maintainer.applyEvent(decoded));
}

TEST(CDCMaterializedViewDurability, ProcessCrashWorker) {
    const char* path = std::getenv("THEMIS_CDC_MV_CRASH_DB");
    if (!path || !*path) {
        GTEST_SKIP() << "worker is spawned by ProcessExitReopensExactRecoveryUnit";
    }
    writeCrashState(std::filesystem::path(path));
}

TEST(CDCMaterializedViewDurability, ProcessExitReopensExactRecoveryUnit) {
    TestDatabase database;
    const auto path = database.path();
    database.close();

#ifdef _WIN32
    char executable[MAX_PATH];
    ASSERT_NE(
        ::GetModuleFileNameA(
            nullptr, executable, static_cast<DWORD>(sizeof(executable))),
        0u);
    const char* previous =
        std::getenv("THEMIS_CDC_MV_CRASH_DB");
    const std::string previous_value =
        previous ? previous : std::string{};
    ASSERT_TRUE(::SetEnvironmentVariableA(
        "THEMIS_CDC_MV_CRASH_DB", path.string().c_str()));
    std::string command =
        "\"" + std::string(executable) +
        "\" --gtest_filter=CDCMaterializedViewDurability.ProcessCrashWorker";
    std::vector<char> command_line(command.begin(), command.end());
    command_line.push_back('\0');
    STARTUPINFOA startup{};
    PROCESS_INFORMATION process{};
    startup.cb = sizeof(startup);
    ASSERT_TRUE(::CreateProcessA(
        nullptr, command_line.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process));
    ::WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exit_code = 0;
    EXPECT_TRUE(::GetExitCodeProcess(
        process.hProcess, &exit_code));
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
    if (previous) {
        ::SetEnvironmentVariableA(
            "THEMIS_CDC_MV_CRASH_DB", previous_value.c_str());
    } else {
        ::SetEnvironmentVariableA(
            "THEMIS_CDC_MV_CRASH_DB", nullptr);
    }
    ASSERT_EQ(exit_code, 0u);
#else
    const auto child = ::fork();
    ASSERT_NE(child, -1);
    if (child == 0) {
        writeCrashState(path);
    }
    int worker_status = 0;
    ASSERT_EQ(::waitpid(child, &worker_status, 0), child);
    ASSERT_TRUE(WIFEXITED(worker_status));
    ASSERT_EQ(WEXITSTATUS(worker_status), 0);
#endif

    database.reopen();
    CDCMaterializedViewMaintainer recovered(
        database.database(), durableOptions());
    EXPECT_TRUE(recovered.hasView("sales_by_region"));
    EXPECT_EQ(recovered.lastAppliedSequence(), 1u);
    EXPECT_DOUBLE_EQ(
        std::get<double>(aggregate(
            recovered.query("sales_by_region"), "EU", "total")),
        10.0);

    EXPECT_EQ(
        recovered.applyEvent(httpPut(
            1, "sales:duplicate",
            R"({"region":"US","amount":99.0})")).status,
        CDCApplyStatus::DUPLICATE_EVENT);
    EXPECT_EQ(
        recovered.applyEvent(httpPut(
            3, "sales:gap",
            R"({"region":"US","amount":99.0})")).status,
        CDCApplyStatus::OUT_OF_ORDER_EVENT);
    expectSuccess(recovered.applyEvent(httpPut(
        2, "sales:2", R"({"region":"EU","amount":5.0})")));
    EXPECT_EQ(recovered.lastAppliedSequence(), 2u);
}

TEST(CDCMaterializedViewDurability, CorruptRecoveryUnitFailsClosedAfterReopen) {
    TestDatabase database;
    {
        CDCMaterializedViewMaintainer maintainer(
            database.database(), durableOptions());
        ASSERT_TRUE(maintainer.createView(salesView()));
        expectSuccess(maintainer.applyEvent(httpPut(
            1, "sales:1", R"({"region":"EU","amount":10.0})")));
    }

    const std::string state_id = "sales-view-state";
    const std::vector<uint8_t> corrupt{'c', 'o', 'r', 'r', 'u', 'p', 't'};
    const std::string key =
        "cdc_materialized_view_state:v1:" +
        [&state_id] {
            static constexpr char hex[] = "0123456789abcdef";
            std::string encoded;
            encoded.reserve(state_id.size() * 2);
            for (const unsigned char byte : state_id) {
                encoded.push_back(hex[byte >> 4]);
                encoded.push_back(hex[byte & 0x0f]);
            }
            return encoded;
        }();
    EXPECT_EQ(
        database.database().putWithOutcome(key, corrupt),
        RocksDBWrapper::CommitOutcome::Committed);
    database.reopen();

    EXPECT_THROW(
        CDCMaterializedViewMaintainer(
            database.database(), durableOptions()),
        std::runtime_error);
}

TEST(CDCMaterializedViewDurability, CorruptAggregateSnapshotFailsClosed) {
    TestDatabase database;
    CDCMaterializedViewStateStore store(
        database.database(), "sales-view-state", "");
    ASSERT_TRUE(store.commit(
        CDCMaterializedViewState{
            .checkpoint_sequence = 12,
            .view_snapshot = "{}"})
        .succeeded());

    EXPECT_THROW(
        CDCMaterializedViewMaintainer(
            database.database(), durableOptions()),
        std::runtime_error);
}

TEST(CDCMaterializedViewDurability, ReopenPreservesCompleteAggregateState) {
    ViewDefinition definition = salesView("all_aggregates");
    definition.aggregations = {
        {"total", ViewAggFunc::SUM, "amount"},
        {"orders", ViewAggFunc::COUNT, ""},
        {"minimum", ViewAggFunc::MIN, "amount"},
        {"maximum", ViewAggFunc::MAX, "amount"},
        {"average", ViewAggFunc::AVG, "amount"},
        {"distinct", ViewAggFunc::COUNT_DISTINCT, "amount"},
        {"stddev", ViewAggFunc::STDDEV, "amount"},
        {"variance", ViewAggFunc::VARIANCE, "amount"},
        {"first", ViewAggFunc::FIRST, "amount"},
        {"last", ViewAggFunc::LAST, "amount"}};

    TestDatabase database;
    {
        CDCMaterializedViewMaintainer maintainer(
            database.database(), durableOptions());
        ASSERT_TRUE(maintainer.createView(definition));
        expectSuccess(maintainer.applyEvents({
            httpPut(
                1, "sales:1",
                R"({"region":"EU","amount":10.0})"),
            httpPut(
                2, "sales:2",
                R"({"region":"EU","amount":5.0})"),
            httpPut(
                3, "sales:3",
                R"({"region":"EU","amount":5.0})")}));
    }
    database.reopen();
    {
        CDCMaterializedViewMaintainer recovered(
            database.database(), durableOptions());
        expectSuccess(recovered.applyEvent(httpDelete(
            4, "sales:2",
            R"({"region":"EU","amount":5.0})")));
        const auto result =
            recovered.query("all_aggregates");
        EXPECT_DOUBLE_EQ(
            std::get<double>(
                aggregate(result, "EU", "total")),
            15.0);
        EXPECT_DOUBLE_EQ(
            std::get<double>(
                aggregate(result, "EU", "minimum")),
            5.0);
        EXPECT_DOUBLE_EQ(
            std::get<double>(
                aggregate(result, "EU", "maximum")),
            10.0);
        EXPECT_EQ(
            std::get<int64_t>(
                aggregate(result, "EU", "distinct")),
            2);
        EXPECT_EQ(
            std::get<int64_t>(
                aggregate(result, "EU", "orders")),
            2);
    }
}

TEST(CDCMaterializedViewDurability, ScopeIdentityMismatchCannotRecover) {
    TestDatabase database;
    {
        CDCMaterializedViewMaintainer maintainer(
            database.database(), durableOptions("tenant-a"));
        ASSERT_TRUE(maintainer.createView(salesView()));
    }

    EXPECT_THROW(
        CDCMaterializedViewMaintainer(
            database.database(), durableOptions("tenant-b")),
        std::runtime_error);
}

TEST(
    CDCMaterializedViewDurability,
    ConfirmedPersistenceFailureLeavesBatchAndCheckpointUnpublished) {
    TestDatabase database;
    {
        CDCMaterializedViewMaintainer maintainer(
            database.database(), durableOptions());
        ASSERT_TRUE(maintainer.createView(salesView()));
        expectSuccess(maintainer.applyEvent(httpPut(
            1, "sales:1", R"({"region":"EU","amount":10.0})")));
        ASSERT_TRUE(database.database().close());

        const auto result = maintainer.applyEvents({
            httpPut(
                2, "sales:2",
                R"({"region":"EU","amount":20.0})"),
            httpPut(
                3, "sales:3",
                R"({"region":"US","amount":30.0})")});
        EXPECT_EQ(result.status, CDCApplyStatus::PERSISTENCE_FAILED);
        EXPECT_EQ(result.checkpoint_sequence, 1u);
        EXPECT_EQ(maintainer.lastAppliedSequence(), 1u);
        EXPECT_DOUBLE_EQ(
            std::get<double>(aggregate(
                maintainer.query("sales_by_region"),
                "EU", "total")),
            10.0);
    }

    database.reopen();
    CDCMaterializedViewMaintainer recovered(
        database.database(), durableOptions());
    EXPECT_EQ(recovered.lastAppliedSequence(), 1u);
    EXPECT_TRUE(std::holds_alternative<std::nullptr_t>(
        aggregate(
            recovered.query("sales_by_region"), "US", "total")));
}
