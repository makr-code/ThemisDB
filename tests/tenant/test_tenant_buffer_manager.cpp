/*
 * ThemisDB | File: test_tenant_buffer_manager.cpp | Version: 0.0.47
 * Maturity: 🟢 PRODUCTION-READY | Score: 100/100
 * Gap Summary: total=3; TODO=1, Stub=1, Unimpl=0, Mock=1, Sim=0, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

// Test: Tenant Buffer Manager and Isolation
// Tests for multi-tenant CDC with per-tenant buffers, metrics, and quotas

#include <gtest/gtest.h>
#include "cdc/tenant_buffer_manager.h"
#include "cdc/changefeed.h"
#include <rocksdb/utilities/transaction_db.h>
#include <filesystem>
#include <thread>
#include <future>
#include <atomic>
#include <chrono>

using namespace themis;
using namespace themis::cdc;

class TenantBufferManagerTest : public ::testing::Test {
protected:
    void SetUp() override {
        // Create temp directory for RocksDB
        test_db_path_ = (std::filesystem::temp_directory_path() /
                         ("themis_test_tenant_cdc_" +
                          std::to_string(std::chrono::steady_clock::now()
                                             .time_since_epoch().count())))
                            .string();
        std::filesystem::create_directories(test_db_path_);
        
        // Open RocksDB as a TransactionDB (required by Changefeed)
        rocksdb::Options options;
        options.create_if_missing = true;
        rocksdb::TransactionDBOptions txn_options;
        rocksdb::TransactionDB* db_ptr;
        auto status = rocksdb::TransactionDB::Open(options, txn_options, test_db_path_, &db_ptr);
        ASSERT_TRUE(status.ok()) << "Failed to open DB: " << status.ToString();
        db_.reset(db_ptr);
        
        // Create changefeed
        changefeed_ = std::make_unique<Changefeed>(db_.get());
    }
    
    void TearDown() override {
        changefeed_.reset();
        db_.reset();
        std::filesystem::remove_all(test_db_path_);
    }

    Changefeed::ChangeEvent make_event(const std::string& key) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = key;
        event.value = "{}";
        return event;
    }
    
    std::string test_db_path_;
    std::unique_ptr<rocksdb::TransactionDB> db_;
    std::unique_ptr<Changefeed> changefeed_;
};

// ===== Basic Tenant Operations =====

TEST_F(TenantBufferManagerTest, CreateManagerSuccessfully) {
    ChangefeedBufferConfig config;
    TenantBufferManager manager(changefeed_.get(), config);
    
    // Should start successfully
    manager.start();
    EXPECT_TRUE(manager.getActiveTenants().empty());
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, RecordEventCreatesNewTenant) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    Changefeed::ChangeEvent event;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = "test_key";
    event.value = "test_value";
    
    // Record event for tenant1 (auto-creates tenant)
    auto recorded = manager.recordEvent("tenant1", event);
    
    EXPECT_TRUE(manager.hasTenant("tenant1"));
    EXPECT_EQ(manager.getActiveTenants().size(), 1);
    EXPECT_EQ(manager.getActiveTenants()[0], "tenant1");
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, MultiTenantEventRecording) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Record events for 3 different tenants
    for (int tenant = 1; tenant <= 3; tenant++) {
        for (int i = 0; i < 10; i++) {
            Changefeed::ChangeEvent event;
            event.type = Changefeed::ChangeEventType::EVENT_PUT;
            event.key = "key_" + std::to_string(i);
            event.value = "value_" + std::to_string(i);
            
            manager.recordEvent("tenant" + std::to_string(tenant), event);
        }
    }
    
    // Verify all tenants created
    EXPECT_EQ(manager.getActiveTenants().size(), 3);
    EXPECT_TRUE(manager.hasTenant("tenant1"));
    EXPECT_TRUE(manager.hasTenant("tenant2"));
    EXPECT_TRUE(manager.hasTenant("tenant3"));
    
    // Verify stats
    auto stats1 = manager.getTenantStats("tenant1");
    ASSERT_TRUE(stats1.has_value());
    EXPECT_EQ(stats1->events_recorded, 10);
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, TenantIsolation) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Record 100 events for tenant1
    for (int i = 0; i < 100; i++) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "key_" + std::to_string(i);
        event.value = "value";
        manager.recordEvent("tenant1", event);
    }
    
    // Record 50 events for tenant2
    for (int i = 0; i < 50; i++) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "key_" + std::to_string(i);
        event.value = "value";
        manager.recordEvent("tenant2", event);
    }
    
    // Verify isolation
    auto stats1 = manager.getTenantStats("tenant1");
    auto stats2 = manager.getTenantStats("tenant2");
    
    ASSERT_TRUE(stats1.has_value());
    ASSERT_TRUE(stats2.has_value());
    
    EXPECT_EQ(stats1->events_recorded, 100);
    EXPECT_EQ(stats2->events_recorded, 50);
    
    // Stats should be independent
    EXPECT_NE(stats1->events_recorded, stats2->events_recorded);
    
    manager.stop();
}

// ===== Tenant Configuration =====

TEST_F(TenantBufferManagerTest, ConfigureTenant) {
    TenantBufferManager manager(changefeed_.get());
    
    TenantConfig config;
    config.tenant_id = "tenant1";
    config.enable_quotas = true;
    config.max_events_per_second = 5000;
    config.max_memory_bytes = 10 * 1024 * 1024;  // 10MB
    
    manager.configureTenant(config);
    
    auto retrieved_config = manager.getTenantConfig("tenant1");
    ASSERT_TRUE(retrieved_config.has_value());
    EXPECT_EQ(retrieved_config->tenant_id, "tenant1");
    EXPECT_TRUE(retrieved_config->enable_quotas);
    EXPECT_EQ(retrieved_config->max_events_per_second, 5000);
}

TEST_F(TenantBufferManagerTest, DisableAndEnableTenant) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Create tenant with event
    Changefeed::ChangeEvent event;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = "key1";
    event.value = "value1";
    manager.recordEvent("tenant1", event);
    
    // Disable tenant
    manager.disableTenant("tenant1");
    
    // Try to record event (should throw)
    EXPECT_THROW({
        manager.recordEvent("tenant1", event);
    }, CDCException);
    
    // Enable tenant
    manager.enableTenant("tenant1");
    
    // Should work now
    EXPECT_NO_THROW({
        manager.recordEvent("tenant1", event);
    });
    
    manager.stop();
}

// ===== Quota Enforcement =====

TEST_F(TenantBufferManagerTest, QuotaEnforcement) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Configure tenant with very low quota
    TenantConfig config;
    config.tenant_id = "tenant1";
    config.enable_quotas = true;
    config.max_buffered_events = 10;  // Very low limit
    config.buffer_config.async_flush = false;  // Disable async to control flush
    
    manager.configureTenant(config);
    
    // Record events up to quota
    for (int i = 0; i < 10; i++) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "key_" + std::to_string(i);
        event.value = "value";
        
        EXPECT_NO_THROW({
            manager.recordEvent("tenant1", event);
        });
    }
    
    // Next event should fail (quota exceeded)
    Changefeed::ChangeEvent event;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = "key_overflow";
    event.value = "value";
    
    EXPECT_THROW({
        manager.recordEvent("tenant1", event);
    }, CDCException);
    
    // Check quota violation stat
    auto stats = manager.getTenantStats("tenant1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_GT(stats->quota_violations, 0);
    
    manager.stop();
}

// ===== Flush Operations =====

TEST_F(TenantBufferManagerTest, FlushTenant) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Record events for tenant1
    for (int i = 0; i < 20; i++) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "key_" + std::to_string(i);
        event.value = "value";
        manager.recordEvent("tenant1", event);
    }
    
    // Flush tenant
    size_t flushed = manager.flushTenant("tenant1");
    EXPECT_GT(flushed, 0);
    
    // Check flush stats
    auto stats = manager.getTenantStats("tenant1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_GT(stats->events_flushed, 0);
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, FlushAll) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Record events for multiple tenants
    for (int tenant = 1; tenant <= 3; tenant++) {
        for (int i = 0; i < 10; i++) {
            Changefeed::ChangeEvent event;
            event.type = Changefeed::ChangeEventType::EVENT_PUT;
            event.key = "key_" + std::to_string(i);
            event.value = "value";
            manager.recordEvent("tenant" + std::to_string(tenant), event);
        }
    }
    
    // Flush all tenants
    size_t total_flushed = manager.flushAll();
    EXPECT_GT(total_flushed, 0);
    
    manager.stop();
}

// ===== Metrics =====

TEST_F(TenantBufferManagerTest, TenantMetrics) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Record events
    for (int i = 0; i < 50; i++) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "key_" + std::to_string(i);
        event.value = "value_" + std::to_string(i);
        manager.recordEvent("tenant1", event);
    }
    
    // Get tenant metrics
    auto metrics = manager.getTenantMetrics("tenant1");
    ASSERT_TRUE(metrics.has_value());
    EXPECT_EQ((*metrics)["counters"]["events_recorded"].get<uint64_t>(), 50);
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, GlobalMetricsAggregation) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Record events for multiple tenants
    for (int tenant = 1; tenant <= 3; tenant++) {
        for (int i = 0; i < 20; i++) {
            Changefeed::ChangeEvent event;
            event.type = Changefeed::ChangeEventType::EVENT_PUT;
            event.key = "key_" + std::to_string(i);
            event.value = "value";
            manager.recordEvent("tenant" + std::to_string(tenant), event);
        }
    }
    
    // Get global metrics
    auto global_metrics = manager.getGlobalMetrics();
    
    // Should aggregate across all tenants (3 * 20 = 60)
    EXPECT_EQ(global_metrics["events_recorded"].get<uint64_t>(), 60);
    
    manager.stop();
}

// ===== Tenant Management =====

TEST_F(TenantBufferManagerTest, RemoveTenant) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Create tenant
    Changefeed::ChangeEvent event;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = "key1";
    event.value = "value1";
    manager.recordEvent("tenant1", event);
    
    EXPECT_TRUE(manager.hasTenant("tenant1"));
    
    // Remove tenant
    manager.removeTenant("tenant1");
    
    EXPECT_FALSE(manager.hasTenant("tenant1"));
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, GetAllTenantStats) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    // Create multiple tenants
    for (int tenant = 1; tenant <= 5; tenant++) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "key1";
        event.value = "value1";
        manager.recordEvent("tenant" + std::to_string(tenant), event);
    }
    
    // Get all stats
    auto all_stats = manager.getAllTenantStats();
    
    EXPECT_EQ(all_stats.size(), 5);
    EXPECT_TRUE(all_stats.contains("tenant1"));
    EXPECT_TRUE(all_stats.contains("tenant5"));
    
    manager.stop();
}

// ===== Concurrent Access =====

TEST_F(TenantBufferManagerTest, ConcurrentMultiTenantAccess) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    const int num_tenants = 5;
    const int events_per_tenant = 100;
    
    std::vector<std::thread> threads;
    
    // Spawn threads for each tenant
    for (int tenant = 0; tenant < num_tenants; tenant++) {
        threads.emplace_back([&manager, tenant, events_per_tenant]() {
            std::string tenant_id = "tenant" + std::to_string(tenant);
            
            for (int i = 0; i < events_per_tenant; i++) {
                Changefeed::ChangeEvent event;
                event.type = Changefeed::ChangeEventType::EVENT_PUT;
                event.key = "key_" + std::to_string(i);
                event.value = "value_" + std::to_string(i);
                
                try {
                    manager.recordEvent(tenant_id, event);
                } catch (const std::exception&) {
                    // Ignore errors in concurrent test
                }
            }
        });
    }
    
    // Wait for all threads
    for (auto& thread : threads) {
        thread.join();
    }
    
    // Verify all tenants created
    EXPECT_EQ(manager.getActiveTenants().size(), num_tenants);
    
    // Verify each tenant has recorded events
    for (int tenant = 0; tenant < num_tenants; tenant++) {
        std::string tenant_id = "tenant" + std::to_string(tenant);
        auto stats = manager.getTenantStats(tenant_id);
        ASSERT_TRUE(stats.has_value());
        EXPECT_GT(stats->events_recorded, 0);
    }
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, ConcurrentTenantQuotaPreservesExactReservation) {
    constexpr size_t kQuota = 12;
    constexpr size_t kProducers = 6;
    constexpr size_t kAttempts = 20;

    ChangefeedBufferConfig default_config;
    default_config.async_flush = false;
    default_config.max_events_per_buffer = 1000;
    TenantBufferManager manager(changefeed_.get(), default_config);

    TenantConfig tenant;
    tenant.tenant_id = "bounded";
    tenant.enable_quotas = true;
    tenant.max_buffered_events = kQuota;
    tenant.max_memory_bytes = 4 * 1024 * 1024;
    tenant.buffer_config = default_config;
    manager.configureTenant(tenant);
    manager.start();

    std::atomic<size_t> admitted{0};
    std::atomic<size_t> rejected{0};
    std::vector<std::thread> producers;
    for (size_t producer = 0; producer < kProducers; ++producer) {
        producers.emplace_back([&, producer] {
            for (size_t i = 0; i < kAttempts; ++i) {
                try {
                    manager.recordEvent(
                        "bounded",
                        make_event("bounded_" + std::to_string(producer) + "_" +
                                   std::to_string(i)));
                    ++admitted;
                } catch (const CDCException& ex) {
                    if (ex.code() == ErrorCode::BUFFER_OVERFLOW ||
                        ex.code() == ErrorCode::TENANT_QUOTA_EXCEEDED) {
                        ++rejected;
                    } else {
                        throw;
                    }
                }
            }
        });
    }
    for (auto& producer : producers) {
        producer.join();
    }

    EXPECT_EQ(admitted.load(), kQuota);
    EXPECT_EQ(rejected.load(), kProducers * kAttempts - kQuota);
    const auto stats = manager.getTenantStats("bounded");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->current_buffer_size, kQuota);
    EXPECT_EQ(stats->events_recorded, kQuota);
}

TEST_F(TenantBufferManagerTest,
       FlushAllCompletesIndependentTenantWhileAnotherCallbackIsBlocked) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1000;
    TenantBufferManager manager(changefeed_.get(), cfg);
    manager.start();
    manager.recordEvent("slow", make_event("slow_callback"));
    manager.recordEvent("fast", make_event("fast_callback"));

    std::promise<void> slow_entered;
    std::promise<void> release_slow;
    std::promise<void> fast_completed;
    auto slow_entered_future = slow_entered.get_future();
    auto release_slow_future = release_slow.get_future();
    auto fast_completed_future = fast_completed.get_future();
    auto subscription = changefeed_->subscribe(
        {},
        [&](const Changefeed::ChangeEvent& event) {
            if (event.key == "slow_callback") {
                slow_entered.set_value();
                release_slow_future.wait();
            } else if (event.key == "fast_callback") {
                fast_completed.set_value();
            }
        });

    auto completion = std::async(std::launch::async, [&] {
        return manager.flushAll();
    });
    const bool slow_started =
        slow_entered_future.wait_for(std::chrono::seconds(2)) ==
        std::future_status::ready;
    const bool fast_finished =
        fast_completed_future.wait_for(std::chrono::milliseconds(250)) ==
        std::future_status::ready;
    release_slow.set_value();

    EXPECT_TRUE(slow_started);
    EXPECT_TRUE(fast_finished);
    EXPECT_EQ(completion.get(), 2u);

    const auto slow_stats = manager.getTenantStats("slow");
    const auto fast_stats = manager.getTenantStats("fast");
    ASSERT_TRUE(slow_stats.has_value());
    ASSERT_TRUE(fast_stats.has_value());
    EXPECT_EQ(slow_stats->events_flushed, 1u);
    EXPECT_EQ(fast_stats->events_flushed, 1u);
    EXPECT_EQ(slow_stats->current_buffer_size, 0u);
    EXPECT_EQ(fast_stats->current_buffer_size, 0u);
}

TEST_F(TenantBufferManagerTest, RetrySleepForOneTenantDoesNotBlockAnotherTenant) {
    ChangefeedBufferConfig default_config;
    default_config.async_flush = false;
    default_config.max_events_per_buffer = 100;
    TenantBufferManager manager(changefeed_.get(), default_config);

    TenantConfig slow;
    slow.tenant_id = "slow";
    slow.buffer_config = default_config;
    slow.buffer_config.max_events_per_buffer = 1;
    slow.buffer_config.max_retry_attempts = 1;
    slow.buffer_config.retry_backoff_ms = std::chrono::milliseconds(200);
    slow.buffer_config.exponential_backoff = false;
    manager.configureTenant(slow);

    TenantConfig fast;
    fast.tenant_id = "fast";
    fast.buffer_config = default_config;
    fast.buffer_config.max_events_per_buffer = 100;
    fast.buffer_config.max_retry_attempts = 0;
    manager.configureTenant(fast);
    manager.start();

    ChangefeedBuffer::TestHooks::failFeedWrites(true);

    std::promise<void> slow_started;
    auto slow_started_future = slow_started.get_future();
    std::thread slow_producer([&] {
        slow_started.set_value();
        try {
            manager.recordEvent("slow", make_event("slow_key"));
        } catch (const CDCException&) {
        }
    });
    slow_started_future.wait();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));

    const auto started = std::chrono::steady_clock::now();
    EXPECT_NO_THROW(manager.recordEvent("fast", make_event("fast_key")));
    const auto elapsed = std::chrono::steady_clock::now() - started;
    EXPECT_LT(elapsed, std::chrono::milliseconds(150));

    slow_producer.join();
    ChangefeedBuffer::TestHooks::failFeedWrites(false);
}

TEST_F(TenantBufferManagerTest, RemoveTenantIsSafeAgainstConcurrentProducer) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1000;
    cfg.max_total_events = 10000;
    TenantBufferManager manager(changefeed_.get(), cfg);
    manager.start();
    manager.recordEvent("removing", make_event("initial"));

    std::atomic<bool> start{false};
    std::thread producer([&] {
        start.wait(false);
        for (int i = 0; i < 200; ++i) {
            try {
                manager.recordEvent("removing", make_event("remove_" + std::to_string(i)));
            } catch (const CDCException&) {
                // Removal can close or replace the acquired tenant buffer.
            }
        }
    });
    start = true;
    start.notify_all();
    manager.removeTenant("removing");
    producer.join();

    EXPECT_FALSE(manager.hasTenant("removing"));
    EXPECT_THROW(
        manager.recordEvent("removing", make_event("late")),
        CDCException);
    manager.stop();
}

TEST_F(TenantBufferManagerTest, TenantRateLimitOverridesBufferConfig) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.enable_rate_limiting = false;
    cfg.rate_limit_window = std::chrono::milliseconds(100);
    TenantBufferManager manager(changefeed_.get(), cfg);
    manager.start();

    TenantConfig tenant;
    tenant.tenant_id = "rate-limited";
    tenant.enable_quotas = true;
    tenant.max_events_per_second = 1;
    tenant.buffer_config = cfg;
    manager.configureTenant(tenant);

    EXPECT_NO_THROW(
        manager.recordEvent(tenant.tenant_id, make_event("rate-1")));
    const auto started = std::chrono::steady_clock::now();
    EXPECT_NO_THROW(
        manager.recordEvent(tenant.tenant_id, make_event("rate-2")));
    const auto elapsed = std::chrono::steady_clock::now() - started;
    EXPECT_GE(elapsed, std::chrono::milliseconds(80));
}

TEST_F(TenantBufferManagerTest, ConfigureTenantRestartsEnabledBuffer) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    TenantBufferManager manager(changefeed_.get(), cfg);
    manager.start();

    TenantConfig tenant;
    tenant.tenant_id = "reconfigured";
    tenant.enabled = true;
    manager.configureTenant(tenant);
    manager.disableTenant(tenant.tenant_id);
    EXPECT_THROW(
        manager.recordEvent(tenant.tenant_id, make_event("disabled")),
        CDCException);

    EXPECT_NO_THROW(manager.configureTenant(tenant));
    EXPECT_NO_THROW(
        manager.recordEvent(tenant.tenant_id, make_event("enabled-again")));
}

TEST_F(TenantBufferManagerTest, RemoveTenantPreservesStateWhenFinalFlushFails) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_retry_attempts = 0;
    TenantBufferManager manager(changefeed_.get(), cfg);
    manager.start();
    manager.recordEvent("retained", make_event("remove_failure"));

    ChangefeedBuffer::TestHooks::failFeedWrites(true);
    EXPECT_THROW(manager.removeTenant("retained"), CDCException);
    ChangefeedBuffer::TestHooks::failFeedWrites(false);

    EXPECT_TRUE(manager.hasTenant("retained"));
    const auto stats = manager.getTenantStats("retained");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->current_buffer_size, 1u);
    EXPECT_GT(stats->current_memory_bytes, 0u);
}

TEST_F(TenantBufferManagerTest, StopIsSafeAgainstConcurrentProducers) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1000;
    cfg.max_total_events = 10000;
    TenantBufferManager manager(changefeed_.get(), cfg);
    manager.start();

    std::atomic<bool> start{false};
    std::vector<std::thread> producers;
    for (int tenant = 0; tenant < 4; ++tenant) {
        producers.emplace_back([&, tenant] {
            start.wait(false);
            for (int i = 0; i < 100; ++i) {
                try {
                    manager.recordEvent(
                        "stop_" + std::to_string(tenant),
                        make_event("key_" + std::to_string(i)));
                } catch (const CDCException&) {
                    // The stop linearization point rejects later producers.
                }
            }
        });
    }
    start = true;
    start.notify_all();
    manager.stop();
    for (auto& producer : producers) {
        producer.join();
    }

    SUCCEED();
}

// ===== Error Handling =====

TEST_F(TenantBufferManagerTest, EmptyTenantIdThrows) {
    TenantBufferManager manager(changefeed_.get());
    manager.start();
    
    Changefeed::ChangeEvent event;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = "key1";
    event.value = "value1";
    
    // Empty tenant ID should throw
    EXPECT_THROW({
        manager.recordEvent("", event);
    }, CDCException);
    
    manager.stop();
}

TEST_F(TenantBufferManagerTest, RecordWhenNotRunningThrows) {
    TenantBufferManager manager(changefeed_.get());
    // Don't start manager
    
    Changefeed::ChangeEvent event;
    event.type = Changefeed::ChangeEventType::EVENT_PUT;
    event.key = "key1";
    event.value = "value1";
    
    // Should throw when not running
    EXPECT_THROW({
        manager.recordEvent("tenant1", event);
    }, CDCException);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
