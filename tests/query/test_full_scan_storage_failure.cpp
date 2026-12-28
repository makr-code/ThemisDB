#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "query/query_engine.h"
#include "query/aql_runner.h"
#include "query/parallel_scan.h"
#include "query/request_context.h"
#include "query/task_group_timeout.h"
#include "query/terminal_outcome.h"
#include "query/aql_parser.h"
#include "query/cte_subquery.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/ostream_sink.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

#if defined(__has_include)
#if __has_include(<tbb/parallel_invoke.h>)
#define THEMIS_FULL_SCAN_TEST_HAS_TBB 1
#include <tbb/task_group.h>
#endif
#endif
#ifndef THEMIS_FULL_SCAN_TEST_HAS_TBB
#define THEMIS_FULL_SCAN_TEST_HAS_TBB 0
#endif

namespace {
namespace fs = std::filesystem;
using namespace themis;
using namespace themis::query;

struct Probe {
    unsigned polls = 0;
    unsigned stop_at = 0;
};

bool stopOnce(const void* state) noexcept {
    auto& probe = *const_cast<Probe*>(static_cast<const Probe*>(state));
    return ++probe.polls == probe.stop_at;
}

#if THEMIS_FULL_SCAN_TEST_HAS_TBB
TEST(TaskGroupWatchdogTest, CompletedAndThrowingWaitJoinWithoutWaitingForDeadline) {
    std::atomic<bool> cancelled{false};
    {
        tbb::task_group group;
        group.run([] {});
        themis::query::detail::waitForTaskGroup(group, std::chrono::seconds(60), [&] {
            cancelled.store(true);
            group.cancel();
        });
    }
    EXPECT_FALSE(cancelled.load());
    {
        tbb::task_group group;
        group.run([] { throw std::runtime_error("task failed"); });
        EXPECT_THROW(themis::query::detail::waitForTaskGroup(group, std::chrono::seconds(60), [&] {
            cancelled.store(true);
            group.cancel();
        }), std::runtime_error);
    }
    EXPECT_FALSE(cancelled.load());
}

TEST(TaskGroupWatchdogTest, TimeoutCancelsRealTaskGroup) {
    std::atomic<bool> cancelled{false};
    tbb::task_group group;
    group.run([&] {
        while (!cancelled.load(std::memory_order_acquire)) std::this_thread::yield();
    });
    themis::query::detail::waitForTaskGroup(group, std::chrono::milliseconds(0), [&] {
        group.cancel();
        cancelled.store(true, std::memory_order_release);
    });
    EXPECT_TRUE(cancelled.load(std::memory_order_acquire));
}

TEST(TaskGroupWatchdogTest, ExceptionWaitsForInFlightCancellationBeforeGroupDestruction) {
    std::atomic<bool> cancelling{false};
    std::atomic<bool> task_throwing{false};
    std::atomic<bool> release{false};
    auto execution = std::async(std::launch::async, [&] {
        tbb::task_group group;
        group.run([&] {
            while (!cancelling.load(std::memory_order_acquire)) std::this_thread::yield();
            task_throwing.store(true, std::memory_order_release);
            throw std::runtime_error("task failed");
        });
        try {
            themis::query::detail::waitForTaskGroup(group, std::chrono::milliseconds(0), [&] {
                cancelling.store(true, std::memory_order_release);
                while (!release.load(std::memory_order_acquire)) std::this_thread::yield();
                group.cancel();
            });
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!task_throwing.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    const bool task_started_throwing = task_throwing.load(std::memory_order_acquire);
    const bool still_waiting = execution.wait_for(std::chrono::milliseconds(50)) ==
        std::future_status::timeout;
    release.store(true, std::memory_order_release);
    EXPECT_TRUE(task_started_throwing);
    EXPECT_TRUE(still_waiting);
    ASSERT_EQ(execution.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_TRUE(execution.get());
}
#endif

class FullScanStorageFailureTest : public ::testing::Test {
protected:
    void SetUp() override {
        path = fs::temp_directory_path() /
            ("themis_scan_fault_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        RocksDBWrapper::Config config;
        config.db_path = path.string();
        config.enable_blobdb = false;
        config.level0_file_num_compaction_trigger = 100;
        config.block_cache_size_mb = 8;
        db = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db->open());
        index = std::make_unique<SecondaryIndexManager>(*db);
        engine = std::make_unique<QueryEngine>(*db, *index);
    }

    void TearDown() override {
        engine.reset();
        index.reset();
        db.reset();
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    std::set<fs::path> sstFiles() const {
        std::set<fs::path> files;
        for (const auto& entry : fs::directory_iterator(path)) {
            if (entry.path().extension() == ".sst") files.insert(entry.path());
        }
        return files;
    }

    void put(const std::string& key, const std::string& payload = {},
             const std::string& match = "yes") {
        BaseEntity entity(key);
        entity.setField("unindexed", match);
        if (!payload.empty()) entity.setField("payload", payload);
        ASSERT_TRUE(db->put(KeySchema::makeRelationalKey("items", key), entity.serialize()));
    }

    void corruptSst(bool first_block = false) {
        uint32_t rng = 0x12345678;
        for (int i = 0; i < 256; ++i) {
            std::string payload(1024, ' ');
            for (auto& ch : payload) {
                rng ^= rng << 13;
                rng ^= rng >> 17;
                rng ^= rng << 5;
                ch = static_cast<char>('!' + rng % 90);
            }
            put("a" + std::to_string(1000 + i), payload);
        }
        db->flush();
        const auto files = sstFiles();
        ASSERT_EQ(files.size(), 1u);
        const auto file_path = *files.begin();
        const auto size = fs::file_size(file_path);
        ASSERT_GT(size, 100000u);
        db->close();
        std::fstream file(file_path, std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(file.is_open());
        char byte = 0;
        const auto offset = static_cast<std::streamoff>(first_block ? 0 : size / 2);
        file.seekg(offset);
        file.read(&byte, 1);
        ASSERT_TRUE(file.good());
        byte ^= 0x7f;
        file.seekp(offset);
        file.write(&byte, 1);
        file.close();
        ASSERT_TRUE(db->open());
    }

    fs::path path;
    std::unique_ptr<RocksDBWrapper> db;
    std::unique_ptr<SecondaryIndexManager> index;
    std::unique_ptr<QueryEngine> engine;
};

TEST_F(FullScanStorageFailureTest, CallbackStopAndClosedDatabaseAreDistinct) {
    put("a");
    put("b");
    int calls = 0;
    auto result = db->scanPrefix(KeySchema::makeRelationalKey("items", ""),
        [&](std::string_view, std::string_view) { ++calls; return false; });
    ASSERT_TRUE(result) << result.error().message();
    EXPECT_EQ(calls, 1);
    db->close();
    result = db->scanPrefix("items", [](std::string_view, std::string_view) { return true; });
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(FullScanStorageFailureTest, TerminalOutcomeClassifiesRealProviderFaults) {
    const auto unavailable = Error(
        errors::ErrorCode::ERR_STORAGE_NOT_OPEN, "closed provider");
    const auto storage_failure = Error(
        errors::ErrorCode::ERR_STORAGE_IO_ERROR, "read failed");
    const auto cancelled = Error(
        errors::ErrorCode::ERR_QUERY_CANCELLED, "cancelled");
    EXPECT_EQ(query::terminalOutcomeFromError(unavailable),
              query::TerminalOutcome::ProviderUnavailable);
    EXPECT_EQ(query::terminalOutcomeFromError(storage_failure),
              query::TerminalOutcome::StorageFailure);
    EXPECT_EQ(query::terminalOutcomeFromError(cancelled),
              query::TerminalOutcome::Cancelled);

    db->close();
    ConjunctiveQuery query;
    query.table = "items";
    query.pk_eq = "key";
    auto direct = engine->executeAndEntities(query);
    ASSERT_FALSE(direct);
    EXPECT_EQ(direct.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
    EXPECT_EQ(query::terminalOutcomeFromError(direct.error()),
              query::TerminalOutcome::ProviderUnavailable);

    auto aql = executeAql(
        "FOR item IN items RETURN item", *engine, query::RequestContext{});
    ASSERT_FALSE(aql);
    EXPECT_EQ(aql.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
    EXPECT_EQ(query::terminalOutcomeFromError(aql.error()),
              query::TerminalOutcome::ProviderUnavailable);
}

TEST_F(FullScanStorageFailureTest, TypedIndexStatusesSurviveAllEngineConsumers) {
    db->close();
    std::vector<ConjunctiveQuery> queries;

    ConjunctiveQuery equality;
    equality.table = "items";
    equality.predicates.push_back({"state", "active"});
    queries.emplace_back(std::move(equality));

    ConjunctiveQuery phrase;
    phrase.table = "items";
    phrase.phrasePredicate = PredicatePhrase{"body", "one two", 10};
    queries.emplace_back(std::move(phrase));

    ConjunctiveQuery fuzzy;
    fuzzy.table = "items";
    fuzzy.fuzzyPredicate = PredicateFuzzy{"body", "word", 2, 10};
    queries.emplace_back(std::move(fuzzy));

    ConjunctiveQuery range;
    range.table = "items";
    range.rangePredicates.push_back(
        PredicateRange{"rank", std::string("0"), std::nullopt, true, true});
    queries.emplace_back(std::move(range));

    for (const auto& query : queries) {
        auto keys = engine->executeAndKeys(query);
        ASSERT_FALSE(keys);
        EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN)
            << keys.error().context();
        EXPECT_EQ(query::terminalOutcomeFromError(keys.error()),
                  query::TerminalOutcome::ProviderUnavailable);
    }
}

TEST_F(FullScanStorageFailureTest, CorruptPrimaryKeyHydrationIsTerminal) {
    ASSERT_TRUE(db->put(
        KeySchema::makeRelationalKey("items", "corrupt"),
        std::vector<uint8_t>{0x01, 0x02, 0x03}));

    ConjunctiveQuery query;
    query.table = "items";
    query.pk_eq = "corrupt";

    auto entities = engine->executeAndEntities(query);
    ASSERT_FALSE(entities);
    EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);

    StopReason reason = StopReason::None;
    auto request_entities = engine->executeAndEntities(
        query, RequestContext{}, &reason);
    ASSERT_FALSE(request_entities);
    EXPECT_EQ(request_entities.error().code(),
              errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    EXPECT_EQ(reason, StopReason::None);
}

TEST_F(FullScanStorageFailureTest, MalformedEntityNeverReturnsPartialSuccess) {
    put("valid", {}, "yes");
    ASSERT_TRUE(db->put(
        KeySchema::makeRelationalKey("items", "malformed"),
        std::vector<uint8_t>{0x01, 0x02, 0x03}));

    ConjunctiveQuery query;
    query.table = "items";
    query.predicates.push_back({"unindexed", "yes"});

    auto keys = engine->executeAndKeysWithFallback(query, false);
    ASSERT_FALSE(keys);
    EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED);
    EXPECT_NE(keys.error().context().find("deserialization failed"), std::string::npos);

    auto entities = engine->executeAndEntitiesWithFallback(query, false);
    ASSERT_FALSE(entities);
    EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED);
}

TEST_F(FullScanStorageFailureTest, RealSstCorruptionDiscardsPartialResults) {
    corruptSst();
    ASSERT_FALSE(HasFatalFailure());
    size_t stopped_after = 0;
    auto early_stop = db->scanPrefix(KeySchema::makeRelationalKey("items", ""),
        [&](std::string_view, std::string_view) { ++stopped_after; return false; });
    ASSERT_TRUE(early_stop) << early_stop.error().message();
    EXPECT_EQ(stopped_after, 1u);
    size_t visited = 0;
    auto scan = db->scanPrefix(KeySchema::makeRelationalKey("items", ""),
        [&](std::string_view, std::string_view) { ++visited; return true; });
    ASSERT_FALSE(scan);
    EXPECT_GT(visited, 0u);
    EXPECT_EQ(scan.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    EXPECT_NE(scan.error().context().find("Prefix scan iterator:"), std::string::npos);

    RequestContext request;
    for (bool fallback : {false, true}) {
        ConjunctiveQuery query;
        query.table = "items";
        if (fallback) query.predicates.push_back({"unindexed", "yes"});
        for (bool optimize : {false, true}) {
            auto keys = engine->executeAndKeysWithFallback(query, optimize);
            ASSERT_FALSE(keys) << "fallback=" << fallback << " optimize=" << optimize;
            EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
            EXPECT_NE(keys.error().context().find("Corruption:"), std::string::npos);
            auto entities = engine->executeAndEntitiesWithFallback(query, optimize);
            ASSERT_FALSE(entities) << "fallback=" << fallback << " optimize=" << optimize;
            EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
            EXPECT_NE(entities.error().context().find("Corruption:"), std::string::npos);
        }
        for (bool output_reason : {false, true}) {
            StopReason reason = StopReason::Cancelled;
            auto keys = engine->executeAndKeysWithFallback(
                query, false, request, output_reason ? &reason : nullptr);
            ASSERT_FALSE(keys) << "fallback=" << fallback;
            EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
            if (output_reason) EXPECT_EQ(reason, StopReason::None);
            auto entities = engine->executeAndEntitiesWithFallback(
                query, false, request, output_reason ? &reason : nullptr);
            ASSERT_FALSE(entities);
            EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
            if (output_reason) EXPECT_EQ(reason, StopReason::None);
        }
        StopReason reason = StopReason::Cancelled;
        auto bounded = engine->executeAndKeysWithFallback(
            query, false, request.withFullScanEntryLimit(1), &reason);
        ASSERT_FALSE(bounded);
        EXPECT_EQ(bounded.error().code(), errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
        EXPECT_EQ(reason, StopReason::None);
        auto storage_error = engine->executeAndKeysWithFallback(
            query, false, request.withFullScanEntryLimit(1000), &reason);
        ASSERT_FALSE(storage_error);
        EXPECT_EQ(storage_error.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
        EXPECT_EQ(reason, StopReason::None);
    }
}

TEST_F(FullScanStorageFailureTest, SubqueryDeadlineStopsBeforeExecution) {
    auto subquery = std::make_shared<query::Query>();
    subquery->for_node = query::ForNode{"item", "items"};
    subquery->for_nodes = {subquery->for_node};
    subquery->return_node = std::make_shared<query::ReturnNode>(
        std::make_shared<query::VariableExpr>("item"));

    query::SubqueryExpr expr(subquery);
    query::SubqueryEvaluator evaluator;
    query::StopReason reason = query::StopReason::None;
    query::RequestContext request =
        query::RequestContext::withTimeout(std::chrono::milliseconds(0));
    auto result = evaluator.evaluateSubquery(
        expr, *engine, nlohmann::json::object(),
        &request,
        &reason);

    ASSERT_FALSE(result);
    EXPECT_EQ(reason, query::StopReason::DeadlineExceeded);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_QUERY_TIMEOUT);
}

TEST_F(FullScanStorageFailureTest, NestedJoinScanErrorDiscardsPartialResults) {
    corruptSst();
    ASSERT_FALSE(HasFatalFailure());

    std::vector<query::ForNode> for_nodes;
    for_nodes.push_back(query::ForNode{"left", "items"});
    for_nodes.push_back(query::ForNode{"right", "items"});
    std::vector<std::shared_ptr<query::FilterNode>> filters;
    std::vector<query::LetNode> let_nodes;
    auto return_node = std::make_shared<query::ReturnNode>(
        std::make_shared<query::VariableExpr>("left"));

    RequestContext request;
    StopReason reason = StopReason::None;
    auto result = engine->executeJoin(
        for_nodes, filters, let_nodes, return_node,
        nullptr, nullptr, request, &reason);

    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    EXPECT_EQ(reason, StopReason::None);
}

TEST_F(FullScanStorageFailureTest, NestedJoinDeadlineDiscardsPartialResults) {
    for (int i = 0; i < 128; ++i) put("a" + std::to_string(1000 + i));

    std::vector<query::ForNode> for_nodes;
    for_nodes.push_back(query::ForNode{"left", "items"});
    for_nodes.push_back(query::ForNode{"right", "items"});
    std::vector<std::shared_ptr<query::FilterNode>> filters;
    std::vector<query::LetNode> let_nodes;
    auto return_node = std::make_shared<query::ReturnNode>(
        std::make_shared<query::VariableExpr>("left"));

    StopReason reason = StopReason::None;
    auto result = engine->executeJoin(
        for_nodes, filters, let_nodes, return_node,
        nullptr, nullptr,
        RequestContext::withTimeout(std::chrono::milliseconds(0)), &reason);

    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_QUERY_TIMEOUT);
    EXPECT_EQ(reason, StopReason::DeadlineExceeded);
}

TEST_F(FullScanStorageFailureTest, RealSstCorruptionAtSeekReturnsError) {
    corruptSst(true);
    ASSERT_FALSE(HasFatalFailure());
    size_t visited = 0;
    auto scan = db->scanPrefix(KeySchema::makeRelationalKey("items", ""),
        [&](std::string_view, std::string_view) { ++visited; return true; });
    ASSERT_FALSE(scan);
    EXPECT_EQ(visited, 0u);
    ConjunctiveQuery query;
    query.table = "items";
    StopReason reason = StopReason::Cancelled;
    auto result = engine->executeAndKeysWithFallback(query, false, RequestContext{}, &reason);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    EXPECT_EQ(reason, StopReason::None);
    for (bool fallback : {false, true}) {
        query.predicates.clear();
        if (fallback) query.predicates.push_back({"unindexed", "yes"});
        auto keys = engine->executeAndKeysWithFallback(query, false);
        ASSERT_FALSE(keys) << "fallback=" << fallback;
        EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
        EXPECT_NE(keys.error().context().find("Corruption:"), std::string::npos);
        auto entities = engine->executeAndEntitiesWithFallback(query, false);
        ASSERT_FALSE(entities) << "fallback=" << fallback;
        EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
        EXPECT_NE(entities.error().context().find("Corruption:"), std::string::npos);
    }
}

TEST_F(FullScanStorageFailureTest, NonRequestHealthyFullScansPreserveResults) {
    put("a", "", "no");
    put("b", "", "yes");
    put("c", "", "yes");
    for (bool filtered : {false, true}) {
        ConjunctiveQuery query;
        query.table = "items";
        if (filtered) query.predicates.push_back({"unindexed", "yes"});
        const std::set<std::string> expected = filtered
            ? std::set<std::string>{"b", "c"}
            : std::set<std::string>{"a", "b", "c"};
        for (bool optimize : {false, true}) {
            auto keys = engine->executeAndKeysWithFallback(query, optimize);
            ASSERT_TRUE(keys) << keys.error().message();
            EXPECT_EQ(std::set<std::string>(keys->begin(), keys->end()), expected);
            EXPECT_EQ(keys->size(), expected.size());
            auto entities = engine->executeAndEntitiesWithFallback(query, optimize);
            ASSERT_TRUE(entities) << entities.error().message();
            std::set<std::string> entity_keys;
            for (const auto& entity : *entities) entity_keys.insert(entity.getPrimaryKey());
            EXPECT_EQ(entity_keys, expected);
            EXPECT_EQ(entities->size(), expected.size());
        }
    }
    ConjunctiveQuery empty;
    empty.table = "empty";
    auto keys = engine->executeAndKeysWithFallback(empty, false);
    ASSERT_TRUE(keys) << keys.error().message();
    EXPECT_TRUE(keys->empty());
    auto entities = engine->executeAndEntitiesWithFallback(empty, false);
    ASSERT_TRUE(entities) << entities.error().message();
    EXPECT_TRUE(entities->empty());
}

TEST_F(FullScanStorageFailureTest, NonRequestHealthyParallelFullScanPreservesResults) {
    const size_t count = ParallelScanConfig{}.parallel_threshold;
    for (size_t i = 0; i < count; ++i) {
        put("key" + std::to_string(i), "", i % 2 == 0 ? "yes" : "no");
        ASSERT_FALSE(HasFatalFailure());
    }
    ConjunctiveQuery query;
    query.table = "items";
    query.predicates.push_back({"unindexed", "yes"});
    auto keys = engine->executeAndKeysWithFallback(query, false);
    ASSERT_TRUE(keys) << keys.error().message();
    ASSERT_EQ(keys->size(), (count + 1) / 2);
    std::set<std::string> expected;
    for (size_t i = 0; i < count; i += 2) expected.insert("key" + std::to_string(i));
    EXPECT_EQ(std::set<std::string>(keys->begin(), keys->end()), expected);
    query.predicates[0].value = "absent";
    auto no_matches = engine->executeAndKeysWithFallback(query, false);
    ASSERT_TRUE(no_matches) << no_matches.error().message();
    EXPECT_TRUE(no_matches->empty());
}

TEST_F(FullScanStorageFailureTest, NonRequestParallelScanRejectsSkippedMorsels) {
#if THEMIS_FULL_SCAN_TEST_HAS_TBB
    for (size_t i = 0; i < ParallelScanConfig{}.parallel_threshold; ++i) {
        put("key" + std::to_string(i));
        ASSERT_FALSE(HasFatalFailure());
    }

    // A canceled parent deterministically cancels the bound child task group.
    // This exercises skipped morsels without depending on watchdog scheduling.
    for (bool filtered : {false, true}) {
        ConjunctiveQuery query;
        query.table = "items";
        if (filtered) query.predicates.push_back({"unindexed", "absent"});
        auto healthy = engine->executeAndKeysWithFallback(query, false);
        ASSERT_TRUE(healthy) << healthy.error().message();
        EXPECT_EQ(healthy->size(), filtered ? 0u : ParallelScanConfig{}.parallel_threshold);
        for (bool entities : {false, true}) {
            bool ran = false;
            bool failed = false;
            errors::ErrorCode code = errors::ErrorCode::ERR_UNKNOWN;
            std::string context;
            tbb::task_group_context parent;
            tbb::task_group group(parent);
            group.run_and_wait([&] {
                ran = true;
                parent.cancel_group_execution();
                if (entities) {
                    auto result = engine->executeAndEntitiesWithFallback(query, false);
                    failed = !result;
                    if (failed) {
                        code = result.error().code();
                        context = result.error().context();
                    }
                } else {
                    auto result = engine->executeAndKeysWithFallback(query, false);
                    failed = !result;
                    if (failed) {
                        code = result.error().code();
                        context = result.error().context();
                    }
                }
            });
            ASSERT_TRUE(ran);
            EXPECT_TRUE(failed) << "filtered=" << filtered << " entities=" << entities;
            EXPECT_EQ(code, errors::ErrorCode::ERR_QUERY_TIMEOUT);
            EXPECT_NE(context.find("Full scan parallel task did not complete"),
                      std::string::npos);
        }
    }
#else
    GTEST_SKIP() << "Inherited task-group cancellation requires oneTBB";
#endif
}

TEST_F(FullScanStorageFailureTest, VoidScanLogsFailureButNotCallbackStop) {
    corruptSst();
    ASSERT_FALSE(HasFatalFailure());
    std::ostringstream output;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
    auto logger = spdlog::default_logger();
    ASSERT_TRUE(logger);
    const auto previous_level = logger->level();
    logger->set_level(spdlog::level::err);
    logger->sinks().push_back(sink);
    struct RestoreLogger {
        std::shared_ptr<spdlog::logger> logger;
        std::shared_ptr<spdlog::sinks::sink> sink;
        spdlog::level::level_enum level;
        ~RestoreLogger() {
            auto& sinks = logger->sinks();
            sinks.erase(std::remove(sinks.begin(), sinks.end(), sink), sinks.end());
            logger->set_level(level);
        }
    } restore{logger, sink, previous_level};
    const auto prefix = KeySchema::makeRelationalKey("items", "");
    size_t visited = 0;
    auto stopped = db->scanPrefix(prefix, [&](std::string_view, std::string_view) {
        ++visited;
        return false;
    });
    ASSERT_TRUE(stopped);
    EXPECT_EQ(visited, 1u);
    EXPECT_EQ(output.str().find("scanPrefix failed:"), std::string::npos);
    auto corrupt = db->scanPrefix(
        prefix, [](std::string_view, std::string_view) { return true; });
    ASSERT_FALSE(corrupt);
    EXPECT_EQ(corrupt.error().code(), errors::ErrorCode::ERR_STORAGE_CORRUPTION);
    output.str("");
    output.clear();
    ASSERT_TRUE(db->close());
    auto closed = db->scanPrefix(
        prefix, [](std::string_view, std::string_view) { return true; });
    ASSERT_FALSE(closed);
    EXPECT_EQ(closed.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(FullScanStorageFailureTest, VoidScanReturnsCheckedClosedError) {
    ASSERT_TRUE(db->close());
    auto result = db->scanPrefix(
        "items", [](std::string_view, std::string_view) { return true; });
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_STORAGE_NOT_OPEN);
}

TEST_F(FullScanStorageFailureTest, ObservedCancellationIsNotAStorageFailure) {
    for (int i = 0; i < 128; ++i) put("a" + std::to_string(1000 + i));
    ConjunctiveQuery query;
    query.table = "items";
    for (bool output_reason : {false, true}) {
        Probe probe{0, 5};
        RequestContext request(nullptr, std::nullopt, stopOnce, &probe);
        StopReason reason = StopReason::None;
        auto keys = engine->executeAndKeysWithFallback(
            query, false, request, output_reason ? &reason : nullptr);
        ASSERT_FALSE(keys);
        EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_QUERY_CANCELLED);
        if (output_reason) EXPECT_EQ(reason, StopReason::Cancelled);

        Probe entity_probe{0, 5};
        RequestContext entity_request(
            nullptr, std::nullopt, stopOnce, &entity_probe);
        reason = StopReason::None;
        auto entities = engine->executeAndEntitiesWithFallback(
            query, false, entity_request, output_reason ? &reason : nullptr);
        ASSERT_FALSE(entities);
        EXPECT_EQ(entities.error().code(),
                  errors::ErrorCode::ERR_QUERY_CANCELLED);
        if (output_reason) EXPECT_EQ(reason, StopReason::Cancelled);
    }
}

TEST_F(FullScanStorageFailureTest, DeadlineIsNotAStorageFailure) {
    ConjunctiveQuery query;
    query.table = "items";
    auto request = RequestContext::withTimeout(std::chrono::milliseconds(0));
    StopReason reason = StopReason::None;
    auto keys = engine->executeAndKeysWithFallback(query, false, request, &reason);
    ASSERT_FALSE(keys);
    EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_QUERY_TIMEOUT);
    EXPECT_EQ(reason, StopReason::DeadlineExceeded);

    reason = StopReason::None;
    auto entities = engine->executeAndEntitiesWithFallback(
        query, false, request, &reason);
    ASSERT_FALSE(entities);
    EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_QUERY_TIMEOUT);
    EXPECT_EQ(reason, StopReason::DeadlineExceeded);
}

TEST_F(FullScanStorageFailureTest, ScanBudgetCountsEntriesBeforeFiltering) {
    put("a", "", "no");
    put("b", "", "no");
    put("c", "", "no");
    put("d", "", "yes");
    ConjunctiveQuery query;
    query.table = "items";
    RequestContext request;
    for (bool filtered : {false, true}) {
        query.predicates.clear();
        if (filtered) query.predicates.push_back({"unindexed", "yes"});
        const size_t expected = filtered ? 1u : 4u;
        auto unlimited = engine->executeAndKeysWithFallback(
            query, false, request.withFullScanEntryLimit(0));
        ASSERT_TRUE(unlimited);
        EXPECT_EQ(unlimited->size(), expected);
        auto exact = engine->executeAndEntitiesWithFallback(
            query, false, request.withFullScanEntryLimit(4));
        ASSERT_TRUE(exact);
        EXPECT_EQ(exact->size(), expected);
        for (bool output_reason : {false, true}) {
            StopReason reason = StopReason::Cancelled;
            auto keys = engine->executeAndKeysWithFallback(
                query, false, request.withFullScanEntryLimit(3),
                output_reason ? &reason : nullptr);
            ASSERT_FALSE(keys);
            EXPECT_EQ(keys.error().code(), errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            if (output_reason) EXPECT_EQ(reason, StopReason::None);
            auto entities = engine->executeAndEntitiesWithFallback(
                query, false, request.withFullScanEntryLimit(3),
                output_reason ? &reason : nullptr);
            ASSERT_FALSE(entities);
            EXPECT_EQ(entities.error().code(), errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED);
            if (output_reason) EXPECT_EQ(reason, StopReason::None);
        }
        auto non_request = engine->executeAndKeysWithFallback(query, false);
        ASSERT_TRUE(non_request);
        EXPECT_EQ(non_request->size(), expected);
    }
    query.table = "empty";
    auto empty = engine->executeAndKeysWithFallback(
        query, false, request.withFullScanEntryLimit(1));
    ASSERT_TRUE(empty);
    EXPECT_TRUE(empty->empty());
}

TEST_F(FullScanStorageFailureTest, ScanBudgetKeepsStopReasonsAndChildLimit) {
    put("a");
    put("b");
    auto bounded = RequestContext{}.withFullScanEntryLimit(1);
    EXPECT_EQ(bounded.withFullScanEntryLimit(0).fullScanEntryLimit(), 1u);
    EXPECT_EQ(bounded.withFullScanEntryLimit(2).fullScanEntryLimit(), 1u);
    EXPECT_EQ(bounded.child(std::chrono::seconds(1)).fullScanEntryLimit(), 1u);
    EXPECT_EQ(RequestContext{}.withFullScanEntryLimit(3)
                  .withFullScanEntryLimit(2).fullScanEntryLimit(), 2u);
    ConjunctiveQuery query;
    query.table = "items";
    Probe probe{0, 5}; // At the budget boundary, after one processed entry.
    RequestContext request(nullptr, std::nullopt, stopOnce, &probe);
    StopReason reason = StopReason::None;
    auto result = engine->executeAndKeysWithFallback(
        query, false, request.withFullScanEntryLimit(1), &reason);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_QUERY_CANCELLED);
    EXPECT_EQ(reason, StopReason::Cancelled);
    auto expired = RequestContext::withTimeout(std::chrono::milliseconds(0))
                       .withFullScanEntryLimit(1);
    result = engine->executeAndKeysWithFallback(query, false, expired, &reason);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(), errors::ErrorCode::ERR_QUERY_TIMEOUT);
    EXPECT_EQ(reason, StopReason::DeadlineExceeded);
}

} // namespace
