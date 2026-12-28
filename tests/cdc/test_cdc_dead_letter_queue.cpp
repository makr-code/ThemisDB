// Test: CDC Dead-Letter Queue
// Tests for DeadLetterQueue: enqueue, list, replay, remove, drain

#include <gtest/gtest.h>
#include "cdc/dead_letter_queue.h"
#include "cdc/changefeed.h"
#include "cdc/changefeed_buffer.h"
#include "cdc/cdc_error.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/zstd_codec.h"
#include <rocksdb/utilities/transaction_db.h>
#include <filesystem>
#include <algorithm>
#include <future>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

using namespace themis;
using namespace themis::cdc;
namespace fs = std::filesystem;

// ===== Test Fixture =====

class DeadLetterQueueTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_db_path_ = (std::filesystem::temp_directory_path() /
                         ("test_dlq_" + std::to_string(
                             std::chrono::steady_clock::now()
                                 .time_since_epoch().count())))
                            .string();
        if (fs::exists(test_db_path_)) {
            fs::remove_all(test_db_path_);
        }

        rocksdb::Options options;
        options.create_if_missing = true;
        rocksdb::TransactionDBOptions transaction_options;
        rocksdb::TransactionDB* raw = nullptr;
        ASSERT_TRUE(rocksdb::TransactionDB::Open(
                        options, transaction_options, test_db_path_, &raw).ok());
        db_.reset(raw);

        changefeed_ = std::make_unique<Changefeed>(db_.get(), nullptr);
        dlq_        = std::make_unique<DeadLetterQueue>(db_.get(), nullptr);
    }

    void TearDown() override {
        dlq_.reset();
        changefeed_.reset();
        db_.reset();
        if (fs::exists(test_db_path_)) {
            fs::remove_all(test_db_path_);
        }
    }

    Changefeed::ChangeEvent makeEvent(const std::string& key,
                                      const std::string& value = "v") {
        Changefeed::ChangeEvent e;
        e.sequence    = 0;
        e.type        = Changefeed::ChangeEventType::EVENT_PUT;
        e.key         = key;
        e.value       = value;
        e.timestamp_ms = 0;
        return e;
    }

    std::string test_db_path_;
    std::unique_ptr<rocksdb::TransactionDB> db_;
    std::unique_ptr<Changefeed>       changefeed_;
    std::unique_ptr<DeadLetterQueue>  dlq_;
};

// ===== Enqueue Tests =====

TEST_F(DeadLetterQueueTest, EnqueueAssignsDlqSequence) {
    auto event = makeEvent("table:1");
    DLQEntry entry = dlq_->enqueue(event, "test error", 3);

    EXPECT_GE(entry.dlq_sequence, uint64_t(1));
    EXPECT_EQ(entry.event.key, "table:1");
    EXPECT_EQ(entry.failure_reason, "test error");
    EXPECT_EQ(entry.attempt_count, 3);
    EXPECT_GT(entry.enqueued_at_ms, int64_t(0));
}

TEST_F(DeadLetterQueueTest, DisabledEnabledDisabledHandoffState) {
    DeadLetterQueue queue(db_.get(), nullptr, false);
    EXPECT_FALSE(queue.isEnabled());
    EXPECT_THROW(
        queue.enqueue(makeEvent("disabled"), "disabled failure", 1),
        CDCException);
    EXPECT_TRUE(dlq_->isEnabled());
    EXPECT_EQ(queue.size(), 0u);

    queue.setEnabled(true);
    const auto entry =
        queue.enqueue(makeEvent("enabled"), "enabled failure", 1);
    EXPECT_EQ(queue.size(), 1u);

    queue.setEnabled(false);
    EXPECT_THROW(queue.replay(entry.dlq_sequence, *changefeed_), CDCException);
    EXPECT_EQ(queue.size(), 1u);
    EXPECT_TRUE(changefeed_->listEvents().empty());
}

TEST_F(DeadLetterQueueTest, DisableClosesAdmissionBeforeWaitingForActiveEnqueue) {
    DeadLetterQueue::TestHooks::pauseNextEnqueue();
    std::promise<DLQEntry> enqueue_result;
    auto enqueue_future = enqueue_result.get_future();
    std::thread enqueue_thread([&] {
        try {
            enqueue_result.set_value(
                dlq_->enqueue(makeEvent("active"), "active operation", 1));
        } catch (...) {
            enqueue_result.set_exception(std::current_exception());
        }
    });
    ASSERT_TRUE(DeadLetterQueue::TestHooks::waitForEnqueuePause(
        std::chrono::seconds(5)));

    std::promise<void> disable_completed;
    auto disable_future = disable_completed.get_future();
    std::thread disable_thread([&] {
        dlq_->setEnabled(false);
        disable_completed.set_value();
    });

    const auto disabling_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (dlq_->isEnabled() &&
           std::chrono::steady_clock::now() < disabling_deadline) {
        std::this_thread::yield();
    }
    EXPECT_FALSE(dlq_->isEnabled());
    EXPECT_THROW(
        dlq_->enqueue(makeEvent("must-reject"), "late operation", 1),
        CDCException);
    EXPECT_EQ(
        disable_future.wait_for(std::chrono::milliseconds(20)),
        std::future_status::timeout);

    DeadLetterQueue::TestHooks::resumeEnqueue();
    enqueue_thread.join();
    disable_thread.join();
    disable_future.wait();
    EXPECT_EQ(enqueue_future.get().event.key, "active");
    EXPECT_EQ(dlq_->size(), 1u);
    EXPECT_THROW(
        dlq_->enqueue(makeEvent("still-disabled"), "disabled", 1),
        CDCException);
}

TEST_F(DeadLetterQueueTest, EnqueueMultipleIncreasesSequence) {
    auto e1 = dlq_->enqueue(makeEvent("k1"), "err1", 1);
    auto e2 = dlq_->enqueue(makeEvent("k2"), "err2", 2);
    auto e3 = dlq_->enqueue(makeEvent("k3"), "err3", 3);

    EXPECT_LT(e1.dlq_sequence, e2.dlq_sequence);
    EXPECT_LT(e2.dlq_sequence, e3.dlq_sequence);
}

TEST_F(DeadLetterQueueTest, SeparateInstancesCoordinateDurableSequenceFence) {
    DeadLetterQueue first(db_.get(), nullptr);
    DeadLetterQueue second(db_.get(), nullptr);
    constexpr size_t thread_count = 12;
    constexpr size_t entries_per_thread = 8;
    std::atomic<bool> start{false};
    std::atomic<size_t> ready{0};
    std::mutex result_mutex;
    std::vector<uint64_t> sequences;
    std::vector<std::string> errors;
    std::vector<std::thread> threads;
    threads.reserve(thread_count);

    for (size_t thread = 0; thread < thread_count; ++thread) {
        threads.emplace_back([&, thread] {
            ready.fetch_add(1, std::memory_order_release);
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            auto& queue = thread % 2 == 0 ? first : second;
            for (size_t i = 0; i < entries_per_thread; ++i) {
                try {
                    const auto entry = queue.enqueue(
                        makeEvent(
                            "cross-instance-" + std::to_string(thread) +
                            "-" + std::to_string(i)),
                        "database fence", 1);
                    std::lock_guard<std::mutex> lock(result_mutex);
                    sequences.push_back(entry.dlq_sequence);
                } catch (const std::exception& error) {
                    std::lock_guard<std::mutex> lock(result_mutex);
                    errors.emplace_back(error.what());
                }
            }
        });
    }
    while (ready.load(std::memory_order_acquire) != thread_count) {
        std::this_thread::yield();
    }
    start.store(true, std::memory_order_release);
    for (auto& thread : threads) {
        thread.join();
    }

    ASSERT_TRUE(errors.empty()) << errors.front();
    std::sort(sequences.begin(), sequences.end());
    ASSERT_EQ(sequences.size(), thread_count * entries_per_thread);
    for (size_t i = 0; i < sequences.size(); ++i) {
        EXPECT_EQ(sequences[i], i + 1);
    }
    EXPECT_EQ(first.size(), sequences.size());
}

TEST_F(DeadLetterQueueTest, ExhaustedSequenceFailsWithoutWrappingOrWriting) {
    ASSERT_TRUE(db_->Put(
        rocksdb::WriteOptions{},
        "dlq_sequence",
        std::to_string(std::numeric_limits<uint64_t>::max())).ok());

    EXPECT_THROW(
        dlq_->enqueue(makeEvent("overflow"), "overflow", 1),
        CDCException);
    EXPECT_EQ(dlq_->size(), 0u);
    std::string persisted;
    ASSERT_TRUE(db_->Get(
        rocksdb::ReadOptions{}, "dlq_sequence", &persisted).ok());
    EXPECT_EQ(persisted, std::to_string(std::numeric_limits<uint64_t>::max()));
    EXPECT_TRUE(db_->Get(
        rocksdb::ReadOptions{},
        "dlq:00000000000000000000",
        &persisted).IsNotFound());
}

TEST_F(DeadLetterQueueTest, PersistedEntrySurvivesDatabaseRestart) {
    const auto entry = dlq_->enqueue(
        makeEvent("restart-key", "restart-value"), "restart failure", 2);
    dlq_.reset();
    changefeed_.reset();
    db_.reset();

    rocksdb::Options options;
    options.create_if_missing = false;
    rocksdb::TransactionDBOptions transaction_options;
    rocksdb::TransactionDB* reopened = nullptr;
    ASSERT_TRUE(rocksdb::TransactionDB::Open(
                    options, transaction_options, test_db_path_, &reopened).ok());
    db_.reset(reopened);
    DeadLetterQueue reopened_dlq(db_.get(), nullptr);
    EXPECT_EQ(reopened_dlq.size(), 1u);
    EXPECT_EQ(reopened_dlq.getEntry(entry.dlq_sequence).event.key,
              "restart-key");
}

// ===== List / Size Tests =====

TEST_F(DeadLetterQueueTest, SizeReflectsEnqueueCount) {
    EXPECT_EQ(dlq_->size(), size_t(0));

    dlq_->enqueue(makeEvent("k1"), "e", 1);
    EXPECT_EQ(dlq_->size(), size_t(1));

    dlq_->enqueue(makeEvent("k2"), "e", 1);
    EXPECT_EQ(dlq_->size(), size_t(2));
}

TEST_F(DeadLetterQueueTest, ListEntriesReturnsAll) {
    dlq_->enqueue(makeEvent("a"), "err-a", 1);
    dlq_->enqueue(makeEvent("b"), "err-b", 2);
    dlq_->enqueue(makeEvent("c"), "err-c", 3);

    auto entries = dlq_->listEntries();
    ASSERT_EQ(entries.size(), size_t(3));

    // Verify oldest-first ordering
    EXPECT_LT(entries[0].dlq_sequence, entries[1].dlq_sequence);
    EXPECT_LT(entries[1].dlq_sequence, entries[2].dlq_sequence);
}

TEST_F(DeadLetterQueueTest, ListEntriesRespectsLimit) {
    for (int i = 0; i < 5; ++i) {
        dlq_->enqueue(makeEvent("k" + std::to_string(i)), "e", 1);
    }

    auto entries = dlq_->listEntries(3);
    EXPECT_EQ(entries.size(), size_t(3));
}

// ===== GetEntry Tests =====

TEST_F(DeadLetterQueueTest, GetEntryRoundTrip) {
    auto orig  = dlq_->enqueue(makeEvent("orders:99", "{\"qty\":5}"), "db write failed", 4);
    auto found = dlq_->getEntry(orig.dlq_sequence);

    EXPECT_EQ(found.dlq_sequence,   orig.dlq_sequence);
    EXPECT_EQ(found.event.key,      "orders:99");
    EXPECT_EQ(found.failure_reason, "db write failed");
    EXPECT_EQ(found.attempt_count,  4);
    ASSERT_TRUE(found.event.value.has_value());
    EXPECT_EQ(*found.event.value,   "{\"qty\":5}");
}

TEST_F(DeadLetterQueueTest, GetEntryThrowsOnMissingSequence) {
    EXPECT_THROW(dlq_->getEntry(99999), CDCException);
}

// ===== Remove Tests =====

TEST_F(DeadLetterQueueTest, RemoveDecreasesSize) {
    auto entry = dlq_->enqueue(makeEvent("k1"), "e", 1);
    EXPECT_EQ(dlq_->size(), size_t(1));

    EXPECT_TRUE(dlq_->remove(entry.dlq_sequence));
    EXPECT_EQ(dlq_->size(), size_t(0));
}

TEST_F(DeadLetterQueueTest, RemoveReturnsFalseForMissing) {
    EXPECT_FALSE(dlq_->remove(99999));
}

// ===== Drain Tests =====

TEST_F(DeadLetterQueueTest, DrainRemovesAllEntries) {
    dlq_->enqueue(makeEvent("a"), "e", 1);
    dlq_->enqueue(makeEvent("b"), "e", 1);
    dlq_->enqueue(makeEvent("c"), "e", 1);

    size_t deleted = dlq_->drain();
    EXPECT_EQ(deleted, size_t(3));
    EXPECT_EQ(dlq_->size(), size_t(0));
}

TEST_F(DeadLetterQueueTest, DrainOnEmptyQueueReturnsZero) {
    EXPECT_EQ(dlq_->drain(), size_t(0));
}

// ===== Replay Tests =====

TEST_F(DeadLetterQueueTest, ReplayRerecordsEventAndRemovesEntry) {
    auto event = makeEvent("replay-key", "replay-value");
    auto entry = dlq_->enqueue(event, "simulated failure", 3);

    uint64_t initial_changefeed_seq = changefeed_->getLatestSequence();

    Changefeed::ChangeEvent recorded = dlq_->replay(entry.dlq_sequence, *changefeed_);

    // New sequence should be > previous latest
    EXPECT_GT(recorded.sequence, initial_changefeed_seq);
    EXPECT_EQ(recorded.key, "replay-key");
    ASSERT_TRUE(recorded.value.has_value());
    EXPECT_EQ(*recorded.value, "replay-value");

    // Entry should have been removed from DLQ
    EXPECT_EQ(dlq_->size(), size_t(0));
}

TEST_F(DeadLetterQueueTest, ReplayThrowsOnMissingEntry) {
    EXPECT_THROW(dlq_->replay(99999, *changefeed_), CDCException);
}

TEST_F(DeadLetterQueueTest, ReplayDecodesCompressedPayloadBeforePublication) {
    auto event = makeEvent("compressed-replay", "original-payload");
    const std::string original = *event.value;
    const auto compressed = themis::utils::zstd_compress(original, 3);
    ASSERT_FALSE(compressed.empty());
    event.value = std::string(compressed.begin(), compressed.end());
    event.metadata["_compressed"] = true;
    const auto entry = dlq_->enqueue(event, "compressed failure", 1);

    const auto replayed = dlq_->replay(entry.dlq_sequence, *changefeed_);
    ASSERT_TRUE(replayed.value.has_value());
    EXPECT_EQ(*replayed.value, original);
    EXPECT_FALSE(replayed.metadata.contains("_compressed"));
    EXPECT_EQ(dlq_->size(), 0u);
}

TEST_F(DeadLetterQueueTest, ReplayRemovalFailureKeepsDurableRetryOwnership) {
    const auto entry = dlq_->enqueue(
        makeEvent("remove-failure", "published-once"), "test", 1);
    DeadLetterQueue::TestHooks::failNextRemove();
    EXPECT_THROW(dlq_->replay(entry.dlq_sequence, *changefeed_), CDCException);
    EXPECT_EQ(dlq_->size(), 1u);
    EXPECT_EQ(dlq_->getEntry(entry.dlq_sequence).event.key,
              "remove-failure");
    EXPECT_EQ(changefeed_->listEvents().size(), 1u);
}

TEST_F(DeadLetterQueueTest, ReplaySubscriberCanDisableWithoutSelfDeadlock) {
    const auto entry = dlq_->enqueue(
        makeEvent("subscriber-disable", "disable"), "test", 1);
    std::promise<void> callback_completed;
    auto callback_future = callback_completed.get_future();
    auto subscription = changefeed_->subscribe(
        {},
        [&](const Changefeed::ChangeEvent&) {
            dlq_->setEnabled(false);
            callback_completed.set_value();
        });

    std::promise<Changefeed::ChangeEvent> replay_result;
    auto replay_future = replay_result.get_future();
    std::thread replay_thread([&] {
        try {
            replay_result.set_value(
                dlq_->replay(entry.dlq_sequence, *changefeed_));
        } catch (...) {
            replay_result.set_exception(std::current_exception());
        }
    });
    EXPECT_EQ(
        callback_future.wait_for(std::chrono::seconds(5)),
        std::future_status::ready);
    EXPECT_EQ(
        replay_future.wait_for(std::chrono::seconds(5)),
        std::future_status::ready);
    replay_thread.join();
    EXPECT_EQ(replay_future.get().key, "subscriber-disable");
    EXPECT_FALSE(dlq_->isEnabled());
    EXPECT_EQ(dlq_->size(), 0u);
}

// ===== DLQEntry JSON Serialization =====

TEST_F(DeadLetterQueueTest, DlqEntryRoundTripJson) {
    DLQEntry orig;
    orig.dlq_sequence   = 42;
    orig.event          = makeEvent("json-key", "json-value");
    orig.failure_reason = "round-trip test";
    orig.attempt_count  = 7;
    orig.enqueued_at_ms = 1700000000000LL;

    nlohmann::json j = orig.toJson();
    DLQEntry parsed  = DLQEntry::fromJson(j);

    EXPECT_EQ(parsed.dlq_sequence,   orig.dlq_sequence);
    EXPECT_EQ(parsed.event.key,      orig.event.key);
    EXPECT_EQ(parsed.failure_reason, orig.failure_reason);
    EXPECT_EQ(parsed.attempt_count,  orig.attempt_count);
    EXPECT_EQ(parsed.enqueued_at_ms, orig.enqueued_at_ms);
}

// ===== ChangefeedBuffer Integration =====

class DLQBufferIntegrationTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_db_path_ = "/tmp/test_dlq_buf_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
        if (fs::exists(test_db_path_)) {
            fs::remove_all(test_db_path_);
        }

        RocksDBWrapper::Config cfg;
        cfg.db_path = test_db_path_;
        cfg.memtable_size_mb   = 16;
        cfg.block_cache_size_mb = 32;

        db_ = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());
        auto* raw = db_->getDB();

        changefeed_ = std::make_unique<Changefeed>(raw, nullptr);
        dlq_        = std::make_unique<DeadLetterQueue>(raw, nullptr);
    }

    void TearDown() override {
        dlq_.reset();
        changefeed_.reset();
        EXPECT_TRUE(db_->close());
        db_.reset();
        if (fs::exists(test_db_path_)) {
            fs::remove_all(test_db_path_);
        }
    }

    std::string test_db_path_;
    std::unique_ptr<RocksDBWrapper>  db_;
    std::unique_ptr<Changefeed>      changefeed_;
    std::unique_ptr<DeadLetterQueue> dlq_;
};

TEST_F(DLQBufferIntegrationTest, GetAndSetDeadLetterQueue) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush        = false;
    cfg.max_retry_attempts = 0;

    ChangefeedBuffer buffer(changefeed_.get(), cfg);

    EXPECT_EQ(buffer.getDeadLetterQueue(), nullptr);

    buffer.setDeadLetterQueue(dlq_.get());
    EXPECT_EQ(buffer.getDeadLetterQueue(), dlq_.get());

    buffer.setDeadLetterQueue(nullptr);
    EXPECT_EQ(buffer.getDeadLetterQueue(), nullptr);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
