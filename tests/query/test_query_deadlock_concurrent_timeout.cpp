/**
 * @file test_query_deadlock_concurrent_timeout.cpp
 * @brief Regression tests for query module deadlock prevention via timeout-aware thread joins.
 * 
 * These tests verify that watchdog threads and parallel executors handle timeout
 * scenarios without deadlock, even when worker threads or watchdog threads are slow
 * to complete.
 */

#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#if defined(__has_include)
#if __has_include(<tbb/task_group.h>)
#define THEMIS_TEST_HAS_TBB 1
#else
#define THEMIS_TEST_HAS_TBB 0
#endif
#else
#define THEMIS_TEST_HAS_TBB 0
#endif

#include "query/parallel_executor.h"
#include "query/query_canceller.h"
#include "query/query_engine.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/expected.h"

using namespace themis;
using namespace themis::query;

// ════════════════════════════════════════════════════════════════════════════
// Helper: Create a test entity
// ════════════════════════════════════════════════════════════════════════════

static BaseEntity createTestEntity(const std::string& id, int value) {
    BaseEntity entity;
    entity.setPrimaryKey(id);
    entity.setField("value", static_cast<int64_t>(value));
    return entity;
}

// ════════════════════════════════════════════════════════════════════════════
// Parallel Executor Timeout Tests
// ════════════════════════════════════════════════════════════════════════════

class ParallelExecutorDeadlockTest : public ::testing::Test {
protected:
    ParallelExecutor::ParallelConfig defaultConfig() {
        ParallelExecutor::ParallelConfig cfg;
        cfg.enable_parallel_scan = true;
        cfg.enable_parallel_join = true;
        cfg.enable_parallel_aggregate = true;
        cfg.max_threads = 4;
        cfg.morsel_size = 100;
        return cfg;
    }
};

/**
 * @test ParallelExecutorDeadlockTest::ParallelScanWithQuickCompletion
 * @brief Verify parallel scan completes without deadlock when all tasks finish promptly.
 */
TEST_F(ParallelExecutorDeadlockTest, ParallelScanWithQuickCompletion) {
    ParallelExecutor executor(defaultConfig());
    
    // Create a moderately-sized input: 1000 entities
    ParallelExecutor::Table input;
    input.reserve(1000);
    for (int i = 0; i < 1000; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }

    // Filter: accept only even values
    auto filter = [](const BaseEntity& e) {
        const auto val = e.getFieldAsInt("value");
        return val.has_value() && ((*val % 2) == 0);
    };
    
    // Execute scan with 4 threads; should complete within 5 seconds
    auto start = std::chrono::steady_clock::now();
    auto result = executor.parallelScan(input, filter, 4);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    
    ASSERT_TRUE(result.has_value()) << "Parallel scan should succeed";
    EXPECT_EQ(result->size(), 500u) << "Should have 500 even values";
    EXPECT_LT(elapsed.count(), 5000) << "Should complete within 5 seconds (no timeout/deadlock)";
}

TEST_F(ParallelExecutorDeadlockTest, ThrowingParallelFilterDoesNotLeaveWatchdogRunning) {
    ParallelExecutor executor(defaultConfig());
    ParallelExecutor::Table input;
    for (int i = 0; i < 201; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }

    EXPECT_THROW(executor.parallelScan(input, [](const BaseEntity&) -> bool {
        throw std::runtime_error("filter failed");
    }, 4), std::runtime_error);
}

/**
 * @test ParallelExecutorDeadlockTest::ParallelScanWithSlowFilter
 * @brief Verify parallel scan completes even with slow filter functions.
 * This tests that watchdog timeout doesn't cause deadlock in the join operation.
 */
TEST_F(ParallelExecutorDeadlockTest, ParallelScanWithSlowFilter) {
    ParallelExecutor executor(defaultConfig());
    
    // Create input: 100 entities
    ParallelExecutor::Table input;
    input.reserve(100);
    for (int i = 0; i < 100; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }
    
    // Slow filter: each evaluation sleeps for 1ms
    auto slow_filter = [](const BaseEntity& e) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const auto val = e.getFieldAsInt("value");
        return val.has_value() && ((*val % 2) == 0);
    };
    
    // Execute scan with 2 threads; even though filter is slow, scan should
    // complete because watchdog doesn't deadlock on join.
    auto start = std::chrono::steady_clock::now();
    auto result = executor.parallelScan(input, slow_filter, 2);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    
    ASSERT_TRUE(result.has_value()) << "Parallel scan should succeed (no deadlock)";
    EXPECT_EQ(result->size(), 50u) << "Should have 50 even values";
    EXPECT_LT(elapsed.count(), 10000) << "Should complete within 10 seconds";
}

/**
 * @test ParallelExecutorDeadlockTest::ParallelScanTimeoutAvoidsDeadlock
 * @brief Verify timeout handling returns without hanging on long-running scan tasks.
 */
TEST_F(ParallelExecutorDeadlockTest, ParallelScanTimeoutAvoidsDeadlock) {
    ParallelExecutor::ParallelConfig cfg = defaultConfig();
    cfg.max_threads = 4;
    cfg.morsel_size = 200;
    ParallelExecutor executor(cfg);

    ParallelExecutor::Table input;
    input.reserve(4000);
    for (int i = 0; i < 4000; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }

    auto very_slow_filter = [](const BaseEntity&) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return true;
    };

    const auto start = std::chrono::steady_clock::now();
    auto result = executor.parallelScan(input, very_slow_filter, 4);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    ASSERT_TRUE(result.has_value()) << "Scan should return even when timeout path is exercised";
#if THEMIS_TEST_HAS_TBB
    constexpr auto kMaxExpectedMs = 12000;
#else
    constexpr auto kMaxExpectedMs = 50000;
#endif
    EXPECT_LT(elapsed.count(), kMaxExpectedMs)
        << "Timeout/cancellation path should avoid long blocking waits or deadlock "
        << "(TBB=" << THEMIS_TEST_HAS_TBB << ")";
}

/**
 * @test ParallelExecutorDeadlockTest::ParallelScanWithEmptyInput
 * @brief Verify parallel scan handles empty input correctly.
 * Tests the null guard on sequential fallback path.
 */
TEST_F(ParallelExecutorDeadlockTest, ParallelScanWithEmptyInput) {
    ParallelExecutor executor(defaultConfig());
    
    ParallelExecutor::Table input;  // Empty input
    
    auto filter = [](const BaseEntity& e) {
        (void)e;
        return true;
    };
    
    auto result = executor.parallelScan(input, filter, 4);
    ASSERT_TRUE(result.has_value()) << "Should handle empty input gracefully";
    EXPECT_EQ(result->size(), 0u) << "Empty input should produce empty output";
}

/**
 * @test ParallelExecutorDeadlockTest::SequentialFallbackPath
 * @brief Verify sequential path is used when parallelism is disabled.
 */
TEST_F(ParallelExecutorDeadlockTest, SequentialFallbackPath) {
    ParallelExecutor::ParallelConfig cfg = defaultConfig();
    cfg.enable_parallel_scan = false;  // Force sequential path
    ParallelExecutor executor(cfg);
    
    ParallelExecutor::Table input;
    input.reserve(100);
    for (int i = 0; i < 100; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }
    
    auto filter = [](const BaseEntity& e) {
        const auto val = e.getFieldAsInt("value");
        return val.has_value() && ((*val % 2) == 0);
    };
    
    auto result = executor.parallelScan(input, filter, 1);
    ASSERT_TRUE(result.has_value()) << "Sequential path should succeed";
    EXPECT_EQ(result->size(), 50u) << "Should have 50 even values";
}

/**
 * @test ParallelExecutorDeadlockTest::ConcurrentScansNoDeadlock
 * @brief Verify multiple concurrent parallel scans don't deadlock each other.
 * This is a stress test to catch lock-order or nested blocking issues.
 */
TEST_F(ParallelExecutorDeadlockTest, ConcurrentScansNoDeadlock) {
    ParallelExecutor executor(defaultConfig());

    // Create input for multiple concurrent requests using one executor.
    ParallelExecutor::Table input;
    input.reserve(500);
    for (int i = 0; i < 500; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }

    auto filter = [](const BaseEntity& e) {
        const auto val = e.getFieldAsInt("value");
        return val.has_value() && ((*val % 3) == 0);
    };

    std::vector<std::thread> threads;
    std::vector<std::atomic<bool>> results(4);
    for (auto& r : results) {
        r.store(false, std::memory_order_release);
    }

    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            auto result = executor.parallelScan(input, filter, 2);
            results[t].store(result.has_value() && result->size() > 0, std::memory_order_release);
        });
    }

    auto start = std::chrono::steady_clock::now();
    for (auto& thread : threads) {
        thread.join();
    }
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);

    for (int t = 0; t < 4; ++t) {
        EXPECT_TRUE(results[t].load(std::memory_order_acquire)) << "Concurrent scan " << t << " should succeed";
    }
    EXPECT_LT(elapsed.count(), 30000) << "All 4 concurrent scans should complete within 30 seconds";
}

TEST_F(ParallelExecutorDeadlockTest, ConcurrentScansWithTimeoutPressureDontBlock) {
    ParallelExecutor::ParallelConfig cfg = defaultConfig();
    cfg.max_threads = 2;
    cfg.morsel_size = 8;
    ParallelExecutor executor(cfg);

    ParallelExecutor::Table input;
    input.reserve(400);
    for (int i = 0; i < 400; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }

    const auto slow_filter = [](const BaseEntity&) {
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        return true;
    };

    auto scan_future = std::async(std::launch::async, [&]() {
        auto result = executor.parallelScan(input, slow_filter, 2);
        return result.has_value();
    });

    EXPECT_EQ(scan_future.wait_for(std::chrono::seconds(15)), std::future_status::ready)
        << "The timeout-pressure scan must complete without blocking forever";
    EXPECT_TRUE(scan_future.get());
}

TEST_F(ParallelExecutorDeadlockTest, ConcurrentConfigurationSnapshotsStayConsistent) {
    ParallelExecutor executor(defaultConfig());
    ParallelExecutor::Table input;
    input.reserve(400);
    for (int i = 0; i < 400; ++i) {
        input.push_back(createTestEntity("id_" + std::to_string(i), i));
    }

    const auto filter = [](const BaseEntity& entity) {
        return entity.getFieldAsInt("value").has_value();
    };
    std::atomic<bool> start{false};
    std::atomic<bool> scan_ok{true};
    std::thread reconfigurer([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (size_t iteration = 0; iteration < 500; ++iteration) {
            auto config = defaultConfig();
            config.max_threads = (iteration % 4) + 1;
            config.morsel_size = (iteration % 16) + 1;
            executor.setConfig(config);
            std::this_thread::yield();
        }
    });
    std::thread scanner([&] {
        start.store(true, std::memory_order_release);
        for (size_t iteration = 0; iteration < 100; ++iteration) {
            auto result = executor.parallelScan(input, filter);
            if (!result || result->empty()) {
                scan_ok.store(false, std::memory_order_release);
            }
        }
    });

    reconfigurer.join();
    scanner.join();

    EXPECT_TRUE(scan_ok.load(std::memory_order_acquire));
    EXPECT_GE(executor.getConfig().max_threads, 1u);
    EXPECT_GE(executor.getConfig().morsel_size, 1u);
}

/**
 * @test ParallelExecutorDeadlockTest::ParallelHashJoinNoDeadlock
 * @brief Verify parallel hash join doesn't deadlock on completion.
 */
TEST_F(ParallelExecutorDeadlockTest, ParallelHashJoinNoDeadlock) {
    ParallelExecutor executor(defaultConfig());
    
    // Create left table: 200 entities
    ParallelExecutor::Table left;
    left.reserve(200);
    for (int i = 0; i < 200; ++i) {
        BaseEntity e;
        e.setPrimaryKey("left_" + std::to_string(i));
        e.setField("key", static_cast<int64_t>(i % 50));
        e.setField("value", static_cast<int64_t>(i));
        left.push_back(e);
    }
    
    // Create right table: 300 entities
    ParallelExecutor::Table right;
    right.reserve(300);
    for (int i = 0; i < 300; ++i) {
        BaseEntity e;
        e.setPrimaryKey("right_" + std::to_string(i));
        e.setField("key", static_cast<int64_t>(i % 50));
        e.setField("value", static_cast<int64_t>(i + 1000));
        right.push_back(e);
    }
    
    ParallelExecutor::JoinSpec spec;
    spec.left_key = "key";
    spec.right_key = "key";
    
    auto start = std::chrono::steady_clock::now();
    auto result = executor.parallelHashJoin(left, right, spec, 4);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    
    ASSERT_TRUE(result.has_value()) << "Parallel hash join should succeed";
    EXPECT_GT(result->size(), 0u) << "Should produce join results";
    EXPECT_LT(elapsed.count(), 10000) << "Should complete within 10 seconds (no deadlock)";
}

/**
 * @test ParallelExecutorDeadlockTest::ParallelAggregateNoDeadlock
 * @brief Verify parallel aggregate doesn't deadlock on completion.
 */
TEST_F(ParallelExecutorDeadlockTest, ParallelAggregateNoDeadlock) {
    ParallelExecutor executor(defaultConfig());
    
    // Create input: 400 entities
    ParallelExecutor::Table input;
    input.reserve(400);
    for (int i = 0; i < 400; ++i) {
        BaseEntity e;
        e.setPrimaryKey("id_" + std::to_string(i));
        e.setField("group", static_cast<int64_t>(i % 5));
        e.setField("value", static_cast<double>(i));
        input.push_back(e);
    }
    
    ParallelExecutor::AggregateSpec spec;
    spec.field = "value";
    spec.function = ParallelExecutor::AggregateFunction::Sum;
    spec.group_by = {"group"};
    
    auto start = std::chrono::steady_clock::now();
    auto result = executor.parallelAggregate(input, spec, 4);
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    
    ASSERT_TRUE(result.has_value()) << "Parallel aggregate should succeed";
    EXPECT_EQ(result->size(), 5u) << "Should have 5 groups";
    EXPECT_LT(elapsed.count(), 10000) << "Should complete within 10 seconds (no deadlock)";
}

// ════════════════════════════════════════════════════════════════════════════
// Query Cancellation Timeout Tests
// ════════════════════════════════════════════════════════════════════════════

/**
 * @test QueryCancellerTimeoutTest::CancelledQueryDoesNotDeadlock
 * @brief Verify that query cancellation doesn't cause deadlock in concurrent scenarios.
 */
TEST(QueryCancellerTimeoutTest, CancelledQueryDoesNotDeadlock) {
    QueryCanceller canceller;
    
    // Register multiple queries
    std::vector<std::shared_ptr<QueryCancellationToken>> tokens;
    for (int i = 0; i < 10; ++i) {
        auto token = canceller.registerQuery("query_" + std::to_string(i));
        tokens.push_back(token);
    }
    
    // Cancel all queries from multiple threads
    std::vector<std::thread> threads;
    for (int i = 0; i < 5; ++i) {
        threads.emplace_back([&, i]() {
            for (int j = 0; j < 10; ++j) {
                canceller.cancel("query_" + std::to_string(j));
                std::this_thread::yield();
            }
        });
    }
    
    auto start = std::chrono::steady_clock::now();
    for (auto& thread : threads) {
        thread.join();
    }
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    
    EXPECT_LT(elapsed.count(), 5000) << "Concurrent cancellations should complete quickly";
    
    // Verify all tokens are cancelled
    for (const auto& token : tokens) {
        EXPECT_TRUE(token->isCancelled()) << "All tokens should be cancelled";
    }
}

TEST(QueryConfigurationDeadlockTest, AccessCheckerMayReconfigureEngine) {
    const auto db_path =
        std::filesystem::temp_directory_path() /
        ("themis_query_lock_reentry_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch().count()));
    RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);
    QueryEngine engine(db, index);

    engine.setCollectionAccessChecker(
        [&engine](const std::string&, const std::string&) {
            engine.setCollectionAccessChecker(
                [](const std::string&, const std::string&) { return false; },
                "replacement");
            return true;
        },
        "initial");

    ConjunctiveQuery query;
    query.table = "items";
    query.pk_eq = "missing";

    auto first = engine.executeAndKeys(query);
    ASSERT_TRUE(first);
    EXPECT_TRUE(first->empty());

    auto reconfigured = engine.executeAndKeys(query);
    EXPECT_FALSE(reconfigured);
    EXPECT_EQ(reconfigured.error().code(),
              errors::ErrorCode::ERR_QUERY_ACCESS_DENIED);

    db.close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(db_path, cleanup_error);
}

TEST(QueryConfigurationDeadlockTest, AccessCheckerCopyMayReconfigureEngine) {
    const auto db_path =
        std::filesystem::temp_directory_path() /
        ("themis_query_lock_copy_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch().count()));
    RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);
    QueryEngine engine(db, index);

    struct ReentrantCopyChecker {
        QueryEngine* engine;
        std::shared_ptr<std::atomic<bool>> armed;

        bool operator()(const std::string&, const std::string&) const {
            return true;
        }

        ReentrantCopyChecker(QueryEngine* target,
                             std::shared_ptr<std::atomic<bool>> state)
            : engine(target), armed(std::move(state)) {}

        ReentrantCopyChecker(const ReentrantCopyChecker& other)
            : engine(other.engine), armed(other.armed) {
            if (armed->exchange(false, std::memory_order_acq_rel)) {
                engine->setCollectionAccessChecker(
                    [](const std::string&, const std::string&) { return true; },
                    "copy-reconfigured");
            }
        }
    };

    auto armed = std::make_shared<std::atomic<bool>>(false);
    engine.setCollectionAccessChecker(
        ReentrantCopyChecker{&engine, armed}, "initial");
    armed->store(true, std::memory_order_release);

    ConjunctiveQuery query;
    query.table = "items";
    query.pk_eq = "missing";
    auto result = engine.executeAndKeys(query);
    ASSERT_TRUE(result);

    db.close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(db_path, cleanup_error);
}

TEST(QueryConfigurationDeadlockTest, AccessCheckerDestructionMayReconfigureEngine) {
    const auto db_path =
        std::filesystem::temp_directory_path() /
        ("themis_query_lock_destruction_" +
         std::to_string(std::chrono::steady_clock::now()
                            .time_since_epoch().count()));
    RocksDBWrapper::Config config;
    config.db_path = db_path.string();
    config.enable_blobdb = false;
    RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    SecondaryIndexManager index(db);
    QueryEngine engine(db, index);

    struct ReentrantDestructorChecker {
        QueryEngine* engine;
        std::shared_ptr<std::atomic<bool>> armed;

        bool operator()(const std::string&, const std::string&) const {
            return true;
        }

        ~ReentrantDestructorChecker() {
            if (armed && armed->exchange(false, std::memory_order_acq_rel)) {
                engine->setCollectionAccessChecker(
                    [](const std::string&, const std::string&) { return true; },
                    "destructor-reconfigured");
            }
        }
    };

    auto armed = std::make_shared<std::atomic<bool>>(false);
    engine.setCollectionAccessChecker(
        ReentrantDestructorChecker{&engine, armed}, "initial");
    armed->store(true, std::memory_order_release);
    engine.setCollectionAccessChecker(
        [](const std::string&, const std::string&) { return true; },
        "replacement");
    EXPECT_FALSE(armed->load(std::memory_order_acquire));

    db.close();
    std::error_code cleanup_error;
    std::filesystem::remove_all(db_path, cleanup_error);
}
