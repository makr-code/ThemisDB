// Test: CDC At-Least-Once Delivery Tracker
// Tests for DeliveryTracker: trackDelivery, acknowledge, acknowledgeUpTo,
// getPendingRedelivery, redelivery callback, expiry, and stats.

#include <gtest/gtest.h>
#include "cdc/delivery_tracker.h"
#include "storage/rocksdb_wrapper.h"
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/utilities/transaction_db.h>
#include <filesystem>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace themis;
using namespace themis::cdc;

namespace {

// Helper: make a ChangeEvent with the given sequence
Changefeed::ChangeEvent makeEvent(uint64_t seq, const std::string& key_prefix = "key") {
    Changefeed::ChangeEvent ev;
    ev.sequence = seq;
    ev.type = Changefeed::ChangeEventType::EVENT_PUT;
    ev.key = key_prefix + ":" + std::to_string(seq);
    ev.value = "val";
    ev.timestamp_ms = static_cast<int64_t>(seq) * 1000;
    return ev;
}

std::vector<Changefeed::ChangeEvent> makeEventRange(uint64_t from, uint64_t to) {
    std::vector<Changefeed::ChangeEvent> evs = {};

    for (uint64_t s = from; s <= to; ++s) {
        evs.push_back(makeEvent(s));
    }
    return evs;
}

std::string durableStateKey(const std::string& consumer_id) {
    return "cdc_delivery_state:v1:" +
        std::to_string(consumer_id.size()) + ":" + consumer_id;
}

std::string legacyAckKey(const std::string& consumer_id) {
    return "cdc_delivery_ack:v1:" +
        std::to_string(consumer_id.size()) + ":" + consumer_id;
}

std::string scopedConsumerId(
    const std::string& tenant_id,
    const std::string& principal,
    const std::string& collection,
    const std::string& consumer_id) {
    const auto append = [](std::string& result, const std::string& value) {
        result += std::to_string(value.size());
        result.push_back(':');
        result += value;
    };
    std::string result = "cdc-consumer:v1:";
    append(result, tenant_id);
    append(result, principal);
    append(result, collection);
    append(result, consumer_id);
    return result;
}

} // anonymous namespace

// ============================================================================
// Basic trackDelivery / acknowledge tests
// ============================================================================

TEST(DeliveryTrackerTest, TrackAndAcknowledge) {
    DeliveryTracker tracker;

    auto events = makeEventRange(1, 3);
    EXPECT_TRUE(tracker.trackDelivery("c1", events));

    auto stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->pending_count, 3u);
    EXPECT_EQ(stats->total_accepted, 3u);
    EXPECT_EQ(stats->total_delivered, 3u);
    EXPECT_EQ(stats->total_acknowledged, 0u);

    EXPECT_TRUE(tracker.acknowledge("c1", 2));
    EXPECT_FALSE(tracker.acknowledge("c1", 2)); // already acked

    stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->pending_count, 1u);
    EXPECT_EQ(stats->total_acknowledged, 2u);
}

TEST(DeliveryTrackerTest, AcknowledgeUnknownConsumer) {
    DeliveryTracker tracker;
    EXPECT_FALSE(tracker.acknowledge("unknown", 42));
}

TEST(DeliveryTrackerTest, AcknowledgeUnknownSequence) {
    DeliveryTracker tracker;
    tracker.trackDelivery("c1", makeEventRange(1, 2));
    EXPECT_FALSE(tracker.acknowledge("c1", 99)); // seq 99 not tracked
}

TEST(DeliveryTrackerTest, AcknowledgeUpTo) {
    DeliveryTracker tracker;
    tracker.trackDelivery("c1", makeEventRange(1, 5));

    size_t removed = tracker.acknowledgeUpTo("c1", 3);
    EXPECT_EQ(removed, 3u); // seq 1, 2, 3

    auto stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->pending_count, 2u); // seq 4, 5 remain
    EXPECT_EQ(stats->total_acknowledged, 3u);
}

TEST(DeliveryTrackerTest, AcknowledgeUpToCoversAll) {
    DeliveryTracker tracker;
    tracker.trackDelivery("c1", makeEventRange(10, 15));
    size_t removed = tracker.acknowledgeUpTo("c1", 15);
    EXPECT_EQ(removed, 6u);

    auto stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->pending_count, 0u);
}

TEST(DeliveryTrackerTest, AcknowledgeUpToUnknownConsumer) {
    DeliveryTracker tracker;
    EXPECT_THROW(
        tracker.acknowledgeUpTo("ghost", 10), std::invalid_argument);
}

// ============================================================================
// Consumer management
// ============================================================================

TEST(DeliveryTrackerTest, RemoveConsumer) {
    DeliveryTracker tracker;
    tracker.trackDelivery("c1", makeEventRange(1, 3));
    EXPECT_EQ(tracker.consumerCount(), 1u);

    tracker.removeConsumer("c1");
    EXPECT_EQ(tracker.consumerCount(), 0u);
    EXPECT_FALSE(tracker.getStats("c1").has_value());
}

TEST(DeliveryTrackerTest, RemoveUnknownConsumerIsNoop) {
    DeliveryTracker tracker;
    EXPECT_NO_THROW(tracker.removeConsumer("nobody"));
}

TEST(DeliveryTrackerTest, MultipleConsumers) {
    DeliveryTracker tracker;
    tracker.trackDelivery("c1", makeEventRange(1, 2));
    tracker.trackDelivery("c2", makeEventRange(3, 5));

    EXPECT_EQ(tracker.consumerCount(), 2u);

    auto all = tracker.getAllStats();
    EXPECT_EQ(all.size(), 2u);
}

// ============================================================================
// Pending limit
// ============================================================================

TEST(DeliveryTrackerTest, PendingLimitRejection) {
    DeliveryTrackerConfig cfg;
    cfg.max_pending_per_consumer = 3;
    DeliveryTracker tracker(cfg);

    EXPECT_TRUE(tracker.trackDelivery("c1", makeEventRange(1, 3)));
    // Adding 1 more would exceed the limit (3 + 1 > 3)
    EXPECT_FALSE(tracker.trackDelivery("c1", {makeEvent(4)}));

    // After acking one, there is room again
    tracker.acknowledge("c1", 1);
    EXPECT_TRUE(tracker.trackDelivery("c1", {makeEvent(4)}));
}

TEST(DeliveryTrackerTest, EmptyDeliveryAlwaysSucceeds) {
    DeliveryTrackerConfig cfg;
    cfg.max_pending_per_consumer = 1;
    DeliveryTracker tracker(cfg);

    EXPECT_TRUE(tracker.trackDelivery("c1", {}));
    EXPECT_EQ(tracker.consumerCount(), 0u); // consumer not created for empty delivery
}

// ============================================================================
// getPendingRedelivery — manual poll (no background thread)
// ============================================================================

TEST(DeliveryTrackerTest, NoPendingRedeliveryBeforeTimeout) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds{60000}; // very long timeout
    DeliveryTracker tracker(cfg);

    tracker.trackDelivery("c1", makeEventRange(1, 3));

    // Should return nothing because timeout hasn't elapsed
    auto pending = tracker.getPendingRedelivery("c1");
    EXPECT_TRUE(pending.empty());
}

TEST(DeliveryTrackerTest, PendingRedeliveryAfterTimeout) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds{0}; // immediate timeout for test
    DeliveryTracker tracker(cfg);

    tracker.trackDelivery("c1", makeEventRange(1, 3));

    // With timeout=0s every event is immediately eligible
    auto pending = tracker.getPendingRedelivery("c1");
    EXPECT_EQ(pending.size(), 3u);

    auto stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->total_redeliveries, 3u);
    EXPECT_EQ(stats->pending_count, 3u); // still pending (not acked)
}

TEST(DeliveryTrackerTest, PendingRedeliveryHonorsMaximumWithoutAdvancingRest) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds(0);
    DeliveryTracker tracker(cfg);
    ASSERT_TRUE(tracker.trackDelivery("bounded-redelivery", makeEventRange(1, 3)));

    auto first = tracker.getPendingRedelivery(
        "bounded-redelivery", std::chrono::milliseconds{0}, 1);
    ASSERT_EQ(first.size(), 1u);
    EXPECT_EQ(first.front().sequence, 1u);

    auto second = tracker.getPendingRedelivery(
        "bounded-redelivery", std::chrono::milliseconds{0}, 1);
    ASSERT_EQ(second.size(), 1u);
    EXPECT_EQ(second.front().sequence, 1u);

    auto stats = tracker.getStats("bounded-redelivery");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->total_redeliveries, 2u);
    const auto pending_sequences =
        tracker.getPendingSequences("bounded-redelivery");
    EXPECT_EQ(pending_sequences, (std::vector<uint64_t>{1u, 2u, 3u}));
}

TEST(DeliveryTrackerTest, PendingRedeliveryHonorsSerializedByteBudget) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds(0);
    DeliveryTracker tracker(cfg);
    std::vector<Changefeed::ChangeEvent> events;
    for (uint64_t sequence = 1; sequence <= 3; ++sequence) {
        auto event = makeEvent(sequence);
        event.value = std::string(1024, 'x');
        events.push_back(std::move(event));
    }
    ASSERT_TRUE(tracker.trackDelivery("bounded-bytes", events));

    const auto first =
        tracker.getPendingRedelivery(
            "bounded-bytes", std::chrono::milliseconds{0}, 3, 2048);
    ASSERT_EQ(first.size(), 1u);
    EXPECT_EQ(first.front().sequence, 1u);
    const auto pending =
        tracker.getPendingSequences("bounded-bytes");
    EXPECT_EQ(pending, (std::vector<uint64_t>{1u, 2u, 3u}));
}

TEST(DeliveryTrackerTest, PendingRedeliveryFitsDoesNotMutateRetryState) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds(0);
    DeliveryTracker tracker(cfg);
    ASSERT_TRUE(tracker.trackDelivery("fits-check", makeEventRange(1, 3)));

    EXPECT_FALSE(tracker.pendingRedeliveryFits(
        "fits-check", std::chrono::milliseconds{0}, 2,
        std::numeric_limits<size_t>::max()));
    const auto stats = tracker.getStats("fits-check");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->total_redeliveries, 0u);

    const auto all = tracker.getPendingRedelivery(
        "fits-check", std::chrono::milliseconds{0}, 3,
        std::numeric_limits<size_t>::max());
    EXPECT_EQ(all.size(), 3u);
}

TEST(DeliveryTrackerTest, AckedEventsNotRedelivered) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds{0}; // immediate timeout for test
    DeliveryTracker tracker(cfg);

    tracker.trackDelivery("c1", makeEventRange(1, 3));
    tracker.acknowledge("c1", 2); // ack seq 2

    auto pending = tracker.getPendingRedelivery("c1");
    EXPECT_EQ(pending.size(), 1u);
    for (const auto& ev : pending) {
        EXPECT_NE(ev.sequence, 2u); // seq 2 must not appear
    }
}

TEST(DeliveryTrackerTest, ExpiredEventsRemovedAfterMaxAttempts) {
    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds{0}; // immediate timeout for test
    cfg.max_redelivery_attempts = 2;
    DeliveryTracker tracker(cfg);

    tracker.trackDelivery("c1", {makeEvent(1)});

    // Attempt 1: returns event for redelivery
    auto r1 = tracker.getPendingRedelivery("c1");
    EXPECT_EQ(r1.size(), 1u);

    // Attempt 2 (attempt count == max): event expires and is removed
    auto r2 = tracker.getPendingRedelivery("c1");
    EXPECT_TRUE(r2.empty());

    auto stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->total_expired, 1u);
    EXPECT_EQ(stats->pending_count, 0u);
}

TEST(DeliveryTrackerTest, PendingRedeliveryUnknownConsumer) {
    DeliveryTracker tracker;
    auto result = tracker.getPendingRedelivery("nobody");
    EXPECT_TRUE(result.empty());
}

// ============================================================================
// Redelivery callback via background thread
// ============================================================================

TEST(DeliveryTrackerTest, RedeliveryCallbackInvokedByBackgroundThread) {
    std::atomic<int> callback_count{0};
    std::atomic<uint64_t> last_sequence{0};

    DeliveryTrackerConfig cfg;
    cfg.ack_timeout = std::chrono::milliseconds{0}; // immediate timeout for test
    cfg.recheck_interval = std::chrono::milliseconds{50};

    DeliveryTracker tracker(cfg, [&]([[maybe_unused]] const std::string& cid,
                                     const std::vector<Changefeed::ChangeEvent>& evts) {
        callback_count.fetch_add(static_cast<int>(evts.size()));
        for (const auto& ev : evts) {
            last_sequence.store(ev.sequence);
        }
    });

    tracker.start();
    tracker.trackDelivery("c1", {makeEvent(42)});

    // Wait up to 1 second for the background thread to fire the callback
    for (int i = 0; i < 100 && callback_count.load() == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }

    tracker.stop();

    EXPECT_GE(callback_count.load(), 1);
    EXPECT_EQ(last_sequence.load(), 42u);
}

TEST(DeliveryTrackerTest, StartStopIdempotent) {
    DeliveryTracker tracker;
    tracker.start();
    tracker.start(); // second start is a no-op
    tracker.stop();
    tracker.stop();  // second stop is a no-op
}

// ============================================================================
// Stats
// ============================================================================

TEST(DeliveryTrackerTest, StatsAllConsumers) {
    DeliveryTracker tracker;
    tracker.trackDelivery("c1", makeEventRange(1, 2));
    tracker.trackDelivery("c2", makeEventRange(10, 12));
    tracker.acknowledge("c1", 1);

    auto all = tracker.getAllStats();
    ASSERT_EQ(all.size(), 2u);

    // Find c1 stats
    ConsumerDeliveryStats* c1_stats = nullptr;
    for (auto& s : all) {
        if (s.consumer_id == "c1") {
          c1_stats = &s;
        }
    }
    ASSERT_NE(c1_stats, nullptr);
    EXPECT_EQ(c1_stats->total_delivered, 2u);
    EXPECT_EQ(c1_stats->total_acknowledged, 1u);
    EXPECT_EQ(c1_stats->pending_count, 1u);
}

TEST(DeliveryTrackerTest, StatsUnknownConsumer) {
    DeliveryTracker tracker;
    EXPECT_FALSE(tracker.getStats("nobody").has_value());
}

// ============================================================================
// Thread safety: concurrent trackDelivery + acknowledge
// ============================================================================

TEST(DeliveryTrackerTest, ConcurrentDeliveryAndAck) {
    DeliveryTracker tracker;

    constexpr int N = 200;
    std::atomic<int> ack_count{0};

    // Producer thread: deliver events
    std::thread producer([&] {
        for (int i = 1; i <= N; ++i) {
            tracker.trackDelivery("c1", {makeEvent(static_cast<uint64_t>(i))});
        }
    });

    // Consumer thread: acknowledge events
    std::thread consumer([&] {
        for (int i = 1; i <= N; ++i) {
            if (tracker.acknowledge("c1", static_cast<uint64_t>(i))) {
                ack_count++;
            }
        }
    });

    producer.join();
    consumer.join();

    // Some events may have been acked before they were tracked (race),
    // but the total_delivered should equal N once settled.
    auto stats = tracker.getStats("c1");
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->total_delivered, static_cast<uint64_t>(N));
}

TEST(DeliveryTrackerTest, DurableStateSurvivesRocksDBRestartAndReconnect) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_state_reopen_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = path;
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());

        DeliveryTracker tracker({}, nullptr, db.getRawDB());
        EXPECT_TRUE(tracker.trackDelivery("consumer-a",
                                          makeEventRange(1, 5)));
        EXPECT_EQ(tracker.acknowledgeUpTo("consumer-a", 3), 3u);
        db.close();
    }

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = path;
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());

        DeliveryTracker tracker({}, nullptr, db.getRawDB());
        EXPECT_EQ(tracker.getAcknowledgedUpTo("consumer-a"), 3u);
        EXPECT_EQ(
            tracker.getPendingSequences("consumer-a"),
            (std::vector<uint64_t>{4u, 5u}));
        auto stats = tracker.getStats("consumer-a");
        ASSERT_TRUE(stats.has_value());
        EXPECT_EQ(stats->pending_count, 2u);
        EXPECT_EQ(stats->total_delivered, 5u);
        EXPECT_EQ(stats->total_acknowledged, 3u);

        const auto redelivery = tracker.getPendingRedelivery(
            "consumer-a", std::chrono::milliseconds{0});
        ASSERT_EQ(redelivery.size(), 2u);
        stats = tracker.getStats("consumer-a");
        ASSERT_TRUE(stats.has_value());
        EXPECT_EQ(stats->total_redeliveries, 2u);
        db.close();
    }

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = path;
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());

        DeliveryTracker tracker({}, nullptr, db.getRawDB());
        EXPECT_EQ(
            tracker.getPendingSequences("consumer-a"),
            (std::vector<uint64_t>{4u, 5u}));
        auto stats = tracker.getStats("consumer-a");
        ASSERT_TRUE(stats.has_value());
        EXPECT_EQ(stats->total_delivered, 5u);
        EXPECT_EQ(stats->total_redeliveries, 2u);

        const auto redelivery = tracker.getPendingRedelivery(
            "consumer-a", std::chrono::milliseconds{0});
        EXPECT_EQ(redelivery.size(), 2u);
        stats = tracker.getStats("consumer-a");
        ASSERT_TRUE(stats.has_value());
        EXPECT_EQ(stats->total_redeliveries, 4u);
        db.close();
    }

    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

TEST(DeliveryTrackerTest, RetryAttemptsAndWallClockTimestampsSurviveRestart) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_retry_restart_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();

    DeliveryTrackerConfig tracker_config;
    tracker_config.ack_timeout = std::chrono::milliseconds{20};
    tracker_config.max_redelivery_attempts = 2;

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = path;
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());

        DeliveryTracker tracker(
            tracker_config, nullptr, db.getRawDB());
        ASSERT_TRUE(tracker.trackDelivery(
            "retry-restart", makeEventRange(1, 2)));
        std::this_thread::sleep_for(std::chrono::milliseconds{40});
        const auto first_claim = tracker.getPendingRedelivery(
            "retry-restart", std::nullopt, 1);
        ASSERT_EQ(first_claim.size(), 1u);
        EXPECT_EQ(first_claim.front().sequence, 1u);
        std::string durable;
        ASSERT_TRUE(db.getRawDB()->Get(
            rocksdb::ReadOptions{},
            durableStateKey("retry-restart"),
            &durable).ok());
        const auto state = nlohmann::json::parse(durable);
        for (const auto& pending : state.at("pending")) {
            ASSERT_TRUE(
                pending.at("delivered_at_unix_ms").is_number_integer());
            EXPECT_GT(
                pending.at("delivered_at_unix_ms").get<int64_t>(), 0);
        }
        db.close();
    }

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = path;
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());

        DeliveryTracker tracker(
            tracker_config, nullptr, db.getRawDB());
        const auto after_restart =
            tracker.getPendingRedelivery(
                "retry-restart", std::chrono::milliseconds{0});
        ASSERT_EQ(after_restart.size(), 1u);
        EXPECT_EQ(after_restart.front().sequence, 2u);

        const auto stats = tracker.getStats("retry-restart");
        ASSERT_TRUE(stats.has_value());
        EXPECT_EQ(stats->pending_count, 1u);
        EXPECT_EQ(stats->total_redeliveries, 2u);
        EXPECT_EQ(stats->total_expired, 1u);
        db.close();
    }

    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

TEST(DeliveryTrackerTest, LegacyAckOnlyStateMigratesWithoutBecomingAuthoritative) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_legacy_ack_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();
    const std::string consumer_id =
        scopedConsumerId(
            "tenant-a", "principal-a", "collection-a", "client");

    {
        themis::RocksDBWrapper::Config config;
        config.db_path = path;
        config.enable_wal = true;
        themis::RocksDBWrapper db(config);
        ASSERT_TRUE(db.open());
        ASSERT_TRUE(db.getRawDB()->Put(
            rocksdb::WriteOptions{},
            legacyAckKey(consumer_id),
            "7").ok());

        DeliveryTracker tracker({}, nullptr, db.getRawDB());
        ASSERT_TRUE(tracker.trackDelivery(
            consumer_id, makeEventRange(1, 9)));
        EXPECT_EQ(tracker.getAcknowledgedUpTo(consumer_id), 7u);
        EXPECT_EQ(
            tracker.getPendingSequences(consumer_id),
            (std::vector<uint64_t>{8u, 9u}));

        std::string durable;
        ASSERT_TRUE(db.getRawDB()->Get(
            rocksdb::ReadOptions{},
            durableStateKey(consumer_id),
            &durable).ok());
        const auto state = nlohmann::json::parse(durable);
        EXPECT_EQ(state.at("schema_version").get<uint64_t>(), 1u);
        EXPECT_EQ(
            state.at("highest_delivered_sequence").get<uint64_t>(), 9u);
        EXPECT_TRUE(state.at("pending").is_array());

        ASSERT_TRUE(db.getRawDB()->Put(
            rocksdb::WriteOptions{},
            legacyAckKey(consumer_id),
            "corrupt-migration-evidence").ok());

        DeliveryTracker authoritative_reader({}, nullptr, db.getRawDB());
        EXPECT_EQ(
            authoritative_reader.getPendingSequences(consumer_id),
            (std::vector<uint64_t>{8u, 9u}));
        EXPECT_EQ(
            authoritative_reader.getAcknowledgedUpTo(consumer_id), 7u);
        db.close();
    }

    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

TEST(DeliveryTrackerTest, DurableStateRejectsUnknownAndStaleScopedConsumers) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_scoped_identity_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();
    const std::string original = scopedConsumerId(
        "tenant-a", "principal-a", "collection-orders", "client");
    const std::string stale_tenant = scopedConsumerId(
        "tenant-b", "principal-a", "collection-orders", "client");
    const std::string stale_collection = scopedConsumerId(
        "tenant-a", "principal-a", "collection-payments", "client");

    themis::RocksDBWrapper::Config config;
    config.db_path = path;
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    {
        DeliveryTracker tracker({}, nullptr, db.getRawDB());
        ASSERT_TRUE(tracker.trackDelivery(original, makeEventRange(1, 3)));
        EXPECT_FALSE(tracker.acknowledge(stale_tenant, 1));
        EXPECT_FALSE(tracker.acknowledge(stale_collection, 1));
        EXPECT_FALSE(tracker.acknowledge(original, 99));
        EXPECT_THROW(
            tracker.acknowledgeUpTo(original, 99),
            std::invalid_argument);
        EXPECT_EQ(tracker.getAcknowledgedUpTo(original), 0u);
        EXPECT_EQ(tracker.getAcknowledgedUpTo(stale_tenant), 0u);
        EXPECT_EQ(
            tracker.getPendingSequences(original),
            (std::vector<uint64_t>{1u, 2u, 3u}));
    }
    {
        DeliveryTracker restarted({}, nullptr, db.getRawDB());
        EXPECT_FALSE(restarted.acknowledge(stale_tenant, 1));
        EXPECT_EQ(
            restarted.getPendingSequences(original),
            (std::vector<uint64_t>{1u, 2u, 3u}));
    }

    db.close();
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

TEST(DeliveryTrackerTest, PersistenceFailureDoesNotMutateDeliveryState) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_write_failure_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();
    const std::string consumer_id =
        scopedConsumerId(
            "tenant-a", "principal-a", "collection-a", "write-failure");

    themis::RocksDBWrapper::Config config;
    config.db_path = path;
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());

    DeliveryTrackerConfig tracker_config;
    tracker_config.ack_timeout = std::chrono::milliseconds{0};
    DeliveryTracker tracker(tracker_config, nullptr, db.getRawDB());
    ASSERT_TRUE(tracker.trackDelivery(
        consumer_id, makeEventRange(1, 3)));

    std::unique_ptr<rocksdb::Transaction> blocker(
        db.getRawDB()->BeginTransaction(rocksdb::WriteOptions{}));
    ASSERT_NE(blocker, nullptr);
    ASSERT_TRUE(blocker->Put(
        durableStateKey(consumer_id), "conflict").ok());

    EXPECT_FALSE(tracker.trackDelivery(consumer_id, {makeEvent(4)}));
    auto stats = tracker.getStats(consumer_id);
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->pending_count, 3u);
    EXPECT_EQ(stats->total_delivered, 3u);
    EXPECT_EQ(
        tracker.getPendingSequences(consumer_id),
        (std::vector<uint64_t>{1u, 2u, 3u}));
    ASSERT_TRUE(blocker->Rollback().ok());
    blocker.reset();

    ASSERT_TRUE(tracker.trackDelivery(consumer_id, {makeEvent(4)}));
    EXPECT_EQ(
        tracker.getPendingSequences(consumer_id),
        (std::vector<uint64_t>{1u, 2u, 3u, 4u}));

    db.close();
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

TEST(DeliveryTrackerTest, PersistenceFailuresLeaveClaimsAcksAndRemovalUnchanged) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_mutation_failures_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();
    const std::string consumer_id =
        scopedConsumerId(
            "tenant-a", "principal-a", "collection-a",
            "mutation-failure");

    themis::RocksDBWrapper::Config config;
    config.db_path = path;
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());

    DeliveryTrackerConfig tracker_config;
    tracker_config.ack_timeout = std::chrono::milliseconds{0};
    DeliveryTracker tracker(tracker_config, nullptr, db.getRawDB());
    ASSERT_TRUE(tracker.trackDelivery(
        consumer_id, makeEventRange(1, 3)));

    auto acquireStateConflict = [&db, &consumer_id]() {
        std::unique_ptr<rocksdb::Transaction> transaction(
            db.getRawDB()->BeginTransaction(rocksdb::WriteOptions{}));
        EXPECT_NE(transaction, nullptr);
        EXPECT_TRUE(transaction->Put(
            durableStateKey(consumer_id), "conflict").ok());
        return transaction;
    };

    auto blocker = acquireStateConflict();
    ASSERT_NE(blocker, nullptr);
    EXPECT_THROW(
        (void)tracker.getPendingRedelivery(
            consumer_id, std::chrono::milliseconds{0}),
        std::runtime_error);
    auto stats = tracker.getStats(consumer_id);
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->total_redeliveries, 0u);
    ASSERT_TRUE(blocker->Rollback().ok());
    blocker.reset();

    blocker = acquireStateConflict();
    ASSERT_NE(blocker, nullptr);
    EXPECT_FALSE(tracker.acknowledge(consumer_id, 1));
    EXPECT_EQ(tracker.getAcknowledgedUpTo(consumer_id), 0u);
    EXPECT_EQ(
        tracker.getPendingSequences(consumer_id),
        (std::vector<uint64_t>{1u, 2u, 3u}));
    ASSERT_TRUE(blocker->Rollback().ok());
    blocker.reset();

    blocker = acquireStateConflict();
    ASSERT_NE(blocker, nullptr);
    EXPECT_THROW(
        (void)tracker.acknowledgeUpTo(consumer_id, 2),
        std::runtime_error);
    EXPECT_EQ(tracker.getAcknowledgedUpTo(consumer_id), 0u);
    EXPECT_EQ(
        tracker.getPendingSequences(consumer_id),
        (std::vector<uint64_t>{1u, 2u, 3u}));
    ASSERT_TRUE(blocker->Rollback().ok());
    blocker.reset();

    blocker = acquireStateConflict();
    ASSERT_NE(blocker, nullptr);
    EXPECT_THROW(tracker.removeConsumer(consumer_id), std::runtime_error);
    stats = tracker.getStats(consumer_id);
    ASSERT_TRUE(stats.has_value());
    EXPECT_EQ(stats->pending_count, 3u);
    ASSERT_TRUE(blocker->Rollback().ok());
    blocker.reset();

    EXPECT_NO_THROW(tracker.removeConsumer(consumer_id));
    EXPECT_FALSE(tracker.getStats(consumer_id).has_value());
    std::string durable;
    EXPECT_TRUE(db.getRawDB()->Get(
        rocksdb::ReadOptions{},
        durableStateKey(consumer_id),
        &durable).IsNotFound());
    EXPECT_TRUE(db.getRawDB()->Get(
        rocksdb::ReadOptions{},
        legacyAckKey(consumer_id),
        &durable).IsNotFound());

    db.close();
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

TEST(DeliveryTrackerTest, MalformedAuthoritativeStateFailsWithoutAckFallback) {
    const auto path = (std::filesystem::temp_directory_path() /
        ("cdc_malformed_state_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count())))
        .string();
    const std::string consumer_id = "corrupt-scoped-consumer";

    themis::RocksDBWrapper::Config config;
    config.db_path = path;
    config.enable_wal = true;
    themis::RocksDBWrapper db(config);
    ASSERT_TRUE(db.open());
    ASSERT_TRUE(db.getRawDB()->Put(
        rocksdb::WriteOptions{},
        legacyAckKey(consumer_id),
        "12").ok());
    ASSERT_TRUE(db.getRawDB()->Put(
        rocksdb::WriteOptions{},
        durableStateKey(consumer_id),
        R"({"state_type":"cdc_delivery_state","schema_version":1})").ok());

    DeliveryTracker tracker({}, nullptr, db.getRawDB());
    EXPECT_THROW(
        (void)tracker.getAcknowledgedUpTo(consumer_id),
        std::runtime_error);
    EXPECT_FALSE(tracker.trackDelivery(
        consumer_id, {makeEvent(13)}));

    db.close();
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}
