// Test: ChangefeedBuffer Unit Tests
// Covers: start/stop lifecycle, recordEvent buffering, flush(), flushFor(),
//         getStats(), setConfig(), compression, async flush, DLQ integration,
//         rate limiting config, empty-key guard, multiple event types.

#include <gtest/gtest.h>
#include "cdc/changefeed_buffer.h"
#include "cdc/changefeed.h"
#include "cdc/cdc_error.h"
#include "cdc/dead_letter_queue.h"
#include <rocksdb/utilities/transaction_db.h>
#include <filesystem>
#include <thread>
#include <chrono>
#include <atomic>

namespace fs = std::filesystem;
using namespace themis;
using namespace themis::cdc;

// ---------------------------------------------------------------------------
// Test fixture
// ---------------------------------------------------------------------------
class ChangefeedBufferTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_db_path_ = (std::filesystem::temp_directory_path() /
                         ("themis_test_cfbuf_" +
                          std::to_string(std::chrono::steady_clock::now()
                                             .time_since_epoch()
                                             .count())))
                            .string();
        fs::create_directories(test_db_path_);

        rocksdb::Options opts;
        opts.create_if_missing = true;
        rocksdb::TransactionDBOptions txn_opts;
        rocksdb::TransactionDB* raw = nullptr;
        auto s = rocksdb::TransactionDB::Open(opts, txn_opts, test_db_path_, &raw);
        ASSERT_TRUE(s.ok()) << s.ToString();
        db_.reset(raw);

        Changefeed::RetentionPolicy rp;
        rp.enabled = false;
        changefeed_ = std::make_unique<Changefeed>(db_.get(), nullptr, rp);
    }

    void TearDown() override {
        changefeed_.reset();
        db_.reset();
        fs::remove_all(test_db_path_);
    }

    Changefeed::ChangeEvent makePut(const std::string& key,
                                    const std::string& value = "{}") {
        Changefeed::ChangeEvent ev;
        ev.type  = Changefeed::ChangeEventType::EVENT_PUT;
        ev.key   = key;
        ev.value = value;
        return ev;
    }

    Changefeed::ChangeEvent makeDelete(const std::string& key) {
        Changefeed::ChangeEvent ev;
        ev.type  = Changefeed::ChangeEventType::EVENT_DELETE;
        ev.key   = key;
        return ev;
    }

    std::string                       test_db_path_;
    std::unique_ptr<rocksdb::TransactionDB> db_;
    std::unique_ptr<Changefeed>       changefeed_;
};

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, NullChangefeedThrows) {
    EXPECT_THROW(ChangefeedBuffer(nullptr), std::invalid_argument);
}

TEST_F(ChangefeedBufferTest, ValidConstructionDoesNotThrow) {
    ChangefeedBufferConfig cfg;
    EXPECT_NO_THROW(ChangefeedBuffer(changefeed_.get(), cfg));
}

// ---------------------------------------------------------------------------
// Lifecycle: start / stop
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, StartAndStopLifecycle) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);

    EXPECT_FALSE(buf.isRunning());
    buf.start();
    EXPECT_TRUE(buf.isRunning());
    buf.stop();
    EXPECT_FALSE(buf.isRunning());
}

TEST_F(ChangefeedBufferTest, DoubleStartIsIdempotent) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);

    buf.start();
    EXPECT_NO_THROW(buf.start()); // second start should be a no-op
    EXPECT_TRUE(buf.isRunning());
    buf.stop();
}

TEST_F(ChangefeedBufferTest, DestructorStopsBuffer) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    {
        ChangefeedBuffer buf(changefeed_.get(), cfg);
        buf.start();
        EXPECT_TRUE(buf.isRunning());
        // destructor should call stop() without throwing
    }
    // If we get here, destructor did not crash
    SUCCEED();
}

// ---------------------------------------------------------------------------
// recordEvent
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, RecordEventReturnsSequenceZeroWhileBuffered) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100; // large so no auto-flush
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    auto result = buf.recordEvent(makePut("k1", "v1"));
    // Sequence 0 signals the event is buffered, not yet recorded to changefeed
    EXPECT_EQ(result.sequence, 0u);

    buf.stop();
}

TEST_F(ChangefeedBufferTest, AdmissionFailsBeforeStartAndAfterStop) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);

    for (const bool after_stop : {false, true}) {
        if (after_stop) {
            buf.start();
            buf.stop();
        }

        try {
            buf.recordEvent(makePut(after_stop ? "after_stop" : "before_start"));
            FAIL() << "admission outside the running lifecycle succeeded";
        } catch (const CDCException& ex) {
            EXPECT_EQ(ex.code(), ErrorCode::BUFFER_NOT_RUNNING);
        }
    }
    EXPECT_EQ(buf.getStats().current_buffer_size, 0u);
}

TEST_F(ChangefeedBufferTest, DisabledEnabledDisabledUsesCanonicalFeatureState) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.enabled = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    DeadLetterQueue dlq(db_.get(), nullptr);

    EXPECT_FALSE(buf.isEnabled());
    EXPECT_FALSE(buf.isRunning());
    EXPECT_THROW(buf.setDeadLetterQueue(&dlq), CDCException);
    EXPECT_THROW(buf.start(), CDCException);
    EXPECT_THROW(buf.flush(), CDCException);
    EXPECT_EQ(buf.getStats().current_buffer_size, 0u);
    EXPECT_TRUE(changefeed_->listEvents().empty());

    cfg.enabled = true;
    buf.setConfig(cfg);
    buf.start();
    buf.setDeadLetterQueue(&dlq);
    EXPECT_TRUE(buf.isEnabled());
    EXPECT_TRUE(buf.isRunning());
    EXPECT_EQ(buf.recordEvent(makePut("enabled")).sequence, 0u);
    buf.stop();
    EXPECT_FALSE(buf.isRunning());
    ASSERT_EQ(changefeed_->listEvents().size(), 1u);

    cfg.enabled = false;
    buf.setConfig(cfg);
    EXPECT_FALSE(buf.isEnabled());
    EXPECT_EQ(buf.getDeadLetterQueue(), nullptr);
    EXPECT_THROW(buf.start(), CDCException);
    EXPECT_THROW(buf.recordEvent(makePut("disabled_again")), CDCException);
    EXPECT_EQ(changefeed_->listEvents().size(), 1u);
}

TEST_F(ChangefeedBufferTest, FeatureStateCannotChangeWhileRunning) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    cfg.enabled = false;
    EXPECT_THROW(buf.setConfig(cfg), CDCException);
    EXPECT_TRUE(buf.isEnabled());
    EXPECT_TRUE(buf.isRunning());
    buf.stop();
}

TEST_F(ChangefeedBufferTest, DisableWithRetainedAcceptedEventFailsClosed) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();
    buf.recordEvent(makePut("retained-before-disable", "durable"));

    ChangefeedBuffer::TestHooks::failFeedWrites(true);
    EXPECT_THROW(buf.stop(), CDCException);
    ChangefeedBuffer::TestHooks::failFeedWrites(false);
    const auto retained = buf.getStats();
    ASSERT_EQ(retained.current_buffer_size, 1u);
    ASSERT_GT(retained.current_buffer_memory, 0u);

    cfg.enabled = false;
    EXPECT_THROW(buf.setConfig(cfg), CDCException);
    EXPECT_TRUE(buf.isEnabled());
    EXPECT_EQ(buf.getStats().current_buffer_size, 1u);

    buf.start();
    buf.stop();
    EXPECT_EQ(buf.getStats().current_buffer_size, 0u);
    ASSERT_EQ(changefeed_->listEvents().size(), 1u);
    EXPECT_EQ(changefeed_->listEvents().front().key, "retained-before-disable");
}

TEST_F(ChangefeedBufferTest, DestructionDurablyTransfersRetainedBatchInOrder) {
    DeadLetterQueue dlq(db_.get(), nullptr);
    {
        ChangefeedBufferConfig cfg;
        cfg.async_flush = false;
        cfg.max_events_per_buffer = 100;
        cfg.max_retry_attempts = 0;
        cfg.compress_payloads = false;
        ChangefeedBuffer buf(changefeed_.get(), cfg);
        buf.start();
        buf.recordEvent(makeDelete("teardown-first"));
        buf.recordEvent(makePut("teardown-second", "second-value"));
        ChangefeedBuffer::TestHooks::failFeedWrites(true);
        EXPECT_THROW(buf.stop(), CDCException);
    }
    ChangefeedBuffer::TestHooks::failFeedWrites(false);

    const auto entries = dlq.listEntries();
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries[0].event.sequence, 0u);
    EXPECT_EQ(entries[0].event.key, "teardown-first");
    EXPECT_FALSE(entries[0].event.value.has_value());
    EXPECT_EQ(entries[1].event.sequence, 0u);
    EXPECT_EQ(entries[1].event.key, "teardown-second");
    EXPECT_EQ(entries[1].event.value, std::optional<std::string>("second-value"));
    EXPECT_TRUE(changefeed_->listEvents().empty());
}

TEST_F(ChangefeedBufferTest, DestructionRejectsWhenPublicationAndDlqBothFail) {
    ASSERT_DEATH(
        {
            DeadLetterQueue dlq(db_.get(), nullptr);
            ChangefeedBufferConfig cfg;
            cfg.async_flush = false;
            cfg.max_events_per_buffer = 100;
            cfg.max_retry_attempts = 0;
            cfg.compress_payloads = false;
            ChangefeedBuffer buf(changefeed_.get(), cfg);
            dlq.setEnabled(false);
            buf.setDeadLetterQueue(&dlq);
            buf.start();
            buf.recordEvent(makePut("unresolved", "must-not-drop"));
            ChangefeedBuffer::TestHooks::failFeedWrites(true);
            DeadLetterQueue::TestHooks::failEnqueueBatches(true);
            try {
                buf.stop();
            } catch (...) {
            }
        },
        ".*");
    ChangefeedBuffer::TestHooks::failFeedWrites(false);
    DeadLetterQueue::TestHooks::failEnqueueBatches(false);
}

TEST_F(ChangefeedBufferTest, EmergencyDlqUsesChangefeedColumnFamily) {
    rocksdb::ColumnFamilyHandle* cf = nullptr;
    ASSERT_TRUE(db_->CreateColumnFamily(
        rocksdb::ColumnFamilyOptions{}, "buffer-emergency-dlq", &cf).ok());
    Changefeed cf_changefeed(db_.get(), cf);
    {
        ChangefeedBufferConfig cfg;
        cfg.async_flush = false;
        cfg.max_events_per_buffer = 100;
        cfg.max_retry_attempts = 0;
        cfg.compress_payloads = false;
        ChangefeedBuffer buffer(&cf_changefeed, cfg);
        buffer.start();
        buffer.recordEvent(makePut("cf-owned", "cf-value"));
        ChangefeedBuffer::TestHooks::failFeedWrites(true);
        EXPECT_THROW(buffer.stop(), CDCException);
    }
    ChangefeedBuffer::TestHooks::failFeedWrites(false);

    DeadLetterQueue cf_dlq(db_.get(), cf);
    DeadLetterQueue default_dlq(db_.get(), nullptr);
    ASSERT_EQ(cf_dlq.size(), 1u);
    EXPECT_EQ(cf_dlq.getEntry(1).event.key, "cf-owned");
    EXPECT_EQ(default_dlq.size(), 0u);
    ASSERT_TRUE(db_->DestroyColumnFamilyHandle(cf).ok());
}

TEST_F(ChangefeedBufferTest, EmergencyDlqOwnershipSurvivesRestart) {
    {
        ChangefeedBufferConfig cfg;
        cfg.async_flush = false;
        cfg.max_events_per_buffer = 100;
        cfg.max_retry_attempts = 0;
        cfg.compress_payloads = false;
        ChangefeedBuffer buffer(changefeed_.get(), cfg);
        buffer.start();
        buffer.recordEvent(makePut("restart-owned", "restart-value"));
        ChangefeedBuffer::TestHooks::failFeedWrites(true);
        EXPECT_THROW(buffer.stop(), CDCException);
    }
    ChangefeedBuffer::TestHooks::failFeedWrites(false);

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
    ASSERT_EQ(reopened_dlq.size(), 1u);
    EXPECT_EQ(reopened_dlq.getEntry(1).event.key, "restart-owned");
    EXPECT_EQ(reopened_dlq.getEntry(1).event.sequence, 0u);
}

TEST_F(ChangefeedBufferTest, EmptyKeyReturnsEventWithoutRecording) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    Changefeed::ChangeEvent ev;
    ev.type  = Changefeed::ChangeEventType::EVENT_PUT;
    ev.key   = ""; // intentionally empty
    ev.value = "ignored";

    EXPECT_NO_THROW({
        auto result = buf.recordEvent(ev);
        EXPECT_EQ(result.sequence, 0u);
    });

    buf.stop();
}

TEST_F(ChangefeedBufferTest, RecordMultipleEventsBeforeFlush) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    for (int i = 0; i < 10; i++) {
        buf.recordEvent(makePut("key_" + std::to_string(i)));
    }

    const auto& stats = buf.getStats();
    EXPECT_GE(stats.events_buffered.load(), 10u);

    buf.stop(); // stop performs final flush
}

TEST_F(ChangefeedBufferTest, AcceptsExactEventLimitAndRejectsLimitPlusOne) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 2;
    cfg.max_memory_bytes = 1024 * 1024;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    EXPECT_EQ(buf.recordEvent(makePut("limit_0")).sequence, 0u);
    EXPECT_EQ(buf.recordEvent(makePut("limit_1")).sequence, 0u);

    auto before = buf.getStats();
    EXPECT_EQ(before.current_buffer_size, 2u);

    try {
        buf.recordEvent(makePut("limit_2"));
        FAIL() << "limit+1 admission unexpectedly succeeded";
    } catch (const CDCException& ex) {
        EXPECT_EQ(ex.code(), ErrorCode::BUFFER_OVERFLOW);
    }

    auto after = buf.getStats();
    EXPECT_EQ(after.current_buffer_size, 2u);
    EXPECT_EQ(after.events_buffered.load(), 2u);
    EXPECT_EQ(after.buffer_overflow_count.load(), 1u);
}

TEST_F(ChangefeedBufferTest, RejectsSingleEventLargerThanMemoryLimit) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 100;
    cfg.max_memory_bytes = 64;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    EXPECT_THROW(
        {
            try {
                buf.recordEvent(makePut("oversized", std::string(256, 'x')));
            } catch (const CDCException& ex) {
                EXPECT_EQ(ex.code(), ErrorCode::BUFFER_OVERFLOW);
                throw;
            }
        },
        CDCException);

    auto stats = buf.getStats();
    EXPECT_EQ(stats.current_buffer_size, 0u);
    EXPECT_EQ(stats.current_buffer_memory, 0u);
    EXPECT_EQ(stats.events_buffered.load(), 0u);
}

TEST_F(ChangefeedBufferTest, ConcurrentAdmissionNeverExceedsSynchronousCap) {
    constexpr size_t kLimit = 32;
    constexpr size_t kThreads = 8;
    constexpr size_t kEventsPerThread = 64;

    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1000;
    cfg.max_total_events = kLimit;
    cfg.max_memory_bytes = 4 * 1024 * 1024;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    std::atomic<size_t> admitted{0};
    std::atomic<size_t> rejected{0};
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (size_t thread = 0; thread < kThreads; ++thread) {
        threads.emplace_back([&, thread] {
            for (size_t i = 0; i < kEventsPerThread; ++i) {
                try {
                    buf.recordEvent(makePut(
                        "concurrent_" + std::to_string(thread) + "_" +
                        std::to_string(i)));
                    ++admitted;
                } catch (const CDCException& ex) {
                    if (ex.code() == ErrorCode::BUFFER_OVERFLOW) {
                        ++rejected;
                    } else {
                        throw;
                    }
                }
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(admitted.load(), kLimit);
    EXPECT_EQ(rejected.load(), kThreads * kEventsPerThread - kLimit);
    auto stats = buf.getStats();
    EXPECT_EQ(stats.current_buffer_size, kLimit);
    EXPECT_LE(stats.current_buffer_memory, cfg.max_memory_bytes);
}

TEST_F(ChangefeedBufferTest, FlushFailureReturnsExplicitErrorAndRollsBackAdmissionState) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 1;
    cfg.max_memory_bytes = 1024;
    cfg.compress_payloads = false;
    cfg.max_retry_attempts = 0;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    auto corrupt = makePut("flush_failure", "not-zstd");
    corrupt.metadata["_compressed"] = true;
    EXPECT_EQ(buf.recordEvent(corrupt).sequence, 0u);

    try {
        buf.flush();
        FAIL() << "failed flush unexpectedly returned success";
    } catch (const CDCException& ex) {
        EXPECT_EQ(ex.code(), ErrorCode::BUFFER_FLUSH_FAILED);
    }

    auto stats = buf.getStats();
    EXPECT_EQ(stats.current_buffer_size, 1u);
    EXPECT_GT(stats.current_buffer_memory, 0u);
    EXPECT_EQ(stats.events_flushed.load(), 0u);
    EXPECT_GE(stats.flush_errors.load(), 1u);

    EXPECT_THROW(
        buf.recordEvent(makePut("still_full")),
        CDCException);
    EXPECT_EQ(buf.getStats().current_buffer_size, 1u);
}

TEST_F(ChangefeedBufferTest,
       ThresholdFlushFailureReturnsAcceptedEventAsPending) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1;
    cfg.max_retry_attempts = 0;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    ChangefeedBuffer::TestHooks::failFeedWrites(true);
    Changefeed::ChangeEvent admitted;
    EXPECT_NO_THROW(
        admitted = buf.recordEvent(makePut("threshold_pending", "canonical")));
    EXPECT_EQ(admitted.sequence, 0u);
    EXPECT_EQ(admitted.metadata.value("_cdc_flush_pending", false), true);
    const auto retained = buf.getStats();
    EXPECT_EQ(retained.current_buffer_size, 1u);
    EXPECT_GT(retained.current_buffer_memory, 0u);

    ChangefeedBuffer::TestHooks::failFeedWrites(false);
    buf.stop();
}

TEST_F(ChangefeedBufferTest, PartialFlushClearsOnlySuccessfulCountAndBytes) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 10;
    cfg.max_memory_bytes = 1024 * 1024;
    cfg.compress_payloads = false;
    cfg.max_retry_attempts = 0;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    buf.recordEvent(makePut("partial_success", "{}"));
    auto corrupt = makePut("partial_failure", "not-zstd");
    corrupt.metadata["_compressed"] = true;
    buf.recordEvent(corrupt);
    const auto admitted_bytes = buf.getStats().current_buffer_memory;

    EXPECT_THROW(buf.flush(), CDCException);
    auto stats = buf.getStats();
    EXPECT_EQ(stats.current_buffer_size, 1u);
    EXPECT_GT(stats.current_buffer_memory, 0u);
    EXPECT_LT(stats.current_buffer_memory, admitted_bytes);
    EXPECT_EQ(stats.events_flushed.load(), 1u);
    EXPECT_EQ(changefeed_->listEvents().size(), 1u);
}

TEST_F(ChangefeedBufferTest, DecompressionFailureRetainsEventWithoutDlqOwnershipTransfer) {
    DeadLetterQueue dlq(db_.get(), nullptr);
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 10;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.setDeadLetterQueue(&dlq);
    buf.start();

    auto corrupt = makePut("dlq_failure", "not-zstd");
    corrupt.metadata["_compressed"] = true;
    buf.recordEvent(corrupt);
    const auto admitted = buf.getStats();

    EXPECT_THROW(buf.flush(), CDCException);
    EXPECT_EQ(dlq.size(), 0u);
    auto retained = buf.getStats();
    EXPECT_EQ(retained.current_buffer_size, admitted.current_buffer_size);
    EXPECT_EQ(retained.current_buffer_memory, admitted.current_buffer_memory);
    EXPECT_EQ(retained.events_flushed.load(), 0u);
}

TEST_F(ChangefeedBufferTest, DlqEnqueueFailureStillRetainsExactReservation) {
    DeadLetterQueue dlq(db_.get(), nullptr);
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 10;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.setDeadLetterQueue(&dlq);
    buf.start();

    buf.recordEvent(makePut("dlq_enqueue_failure", "canonical"));
    const auto admitted = buf.getStats();
    ChangefeedBuffer::TestHooks::failFeedWrites(true);
    ChangefeedBuffer::TestHooks::failDlqEnqueue(true);

    EXPECT_THROW(buf.flush(), CDCException);
    ChangefeedBuffer::TestHooks::failFeedWrites(false);
    ChangefeedBuffer::TestHooks::failDlqEnqueue(false);
    auto retained = buf.getStats();
    EXPECT_EQ(retained.current_buffer_size, admitted.current_buffer_size);
    EXPECT_EQ(retained.current_buffer_memory, admitted.current_buffer_memory);
    EXPECT_EQ(retained.events_flushed.load(), 0u);
}

TEST_F(ChangefeedBufferTest,
       DlqHandoffFailureRetainsSequenceZeroTailInExactOrderAndBytes) {
    DeadLetterQueue dlq(db_.get(), nullptr);
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.setDeadLetterQueue(&dlq);
    buf.start();

    const std::vector<std::string> keys = {
        "handoff-put", "handoff-delete", "handoff-tail"};
    const std::vector<std::string> values = {
        std::string(7, 'a'), std::string(5, 'd'), std::string(11, 'z')};
    EXPECT_EQ(buf.recordEvent(makePut(keys[0], values[0])).sequence, 0u);
    EXPECT_EQ(buf.recordEvent(makeDelete(keys[1])).sequence, 0u);
    EXPECT_EQ(buf.recordEvent(makePut(keys[2], values[2])).sequence, 0u);
    const auto admitted = buf.getStats();
    ASSERT_EQ(admitted.current_buffer_size, 3u);

    ChangefeedBuffer::TestHooks::failFeedWrites(true);
    ChangefeedBuffer::TestHooks::failDlqEnqueue(true);
    EXPECT_THROW(buf.flush(), CDCException);
    ChangefeedBuffer::TestHooks::failFeedWrites(false);
    ChangefeedBuffer::TestHooks::failDlqEnqueue(false);

    const auto retained = buf.getStats();
    EXPECT_EQ(retained.current_buffer_size, admitted.current_buffer_size);
    EXPECT_EQ(retained.current_buffer_memory, admitted.current_buffer_memory);
    EXPECT_EQ(retained.events_flushed.load(), 0u);
    EXPECT_EQ(retained.events_dead_lettered.load(), 0u);
    EXPECT_EQ(dlq.size(), 0u);

    ASSERT_EQ(buf.flush(), 3u);
    const auto published = changefeed_->listEvents();
    ASSERT_EQ(published.size(), keys.size());
    for (size_t i = 0; i < published.size(); ++i) {
        EXPECT_EQ(published[i].key, keys[i]);
    }
    EXPECT_EQ(*published[0].value, values[0]);
    EXPECT_FALSE(published[1].value.has_value());
    EXPECT_EQ(*published[2].value, values[2]);
}

TEST_F(ChangefeedBufferTest, DlqHandoffClearsBufferAndReconcilesOwnershipStats) {
    DeadLetterQueue dlq(db_.get(), nullptr);
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.setDeadLetterQueue(&dlq);
    buf.start();
    buf.recordEvent(makePut("durable_handoff", "canonical"));
    ChangefeedBuffer::TestHooks::failFeedWrites(true);

    EXPECT_EQ(buf.flush(), 0u);
    ChangefeedBuffer::TestHooks::failFeedWrites(false);
    EXPECT_EQ(dlq.size(), 1u);
    const auto entry = dlq.getEntry(1);
    EXPECT_EQ(entry.event.key, "durable_handoff");
    EXPECT_EQ(*entry.event.value, "canonical");

    const auto stats = buf.getStats();
    EXPECT_EQ(stats.current_buffer_size, 0u);
    EXPECT_EQ(stats.current_buffer_memory, 0u);
    EXPECT_EQ(stats.events_dead_lettered.load(), 1u);
    EXPECT_EQ(stats.events_buffered.load(),
              stats.events_flushed.load() +
              stats.events_dead_lettered.load() +
              stats.current_buffer_size);
    buf.stop();
}

TEST_F(ChangefeedBufferTest, DlqHandoffPreservesUnpublishedOrderAndBytes) {
    DeadLetterQueue dlq(db_.get(), nullptr);
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.setDeadLetterQueue(&dlq);
    buf.start();

    auto first = makePut("dlq-order-1", "first-value");
    first.metadata = {{"ordinal", 1}};
    auto second = makeDelete("dlq-order-2");
    second.metadata = {{"ordinal", 2}};
    auto third = makePut("dlq-order-3", std::string(17, 'x'));
    third.metadata = {{"ordinal", 3}};
    EXPECT_EQ(buf.recordEvent(first).sequence, 0u);
    EXPECT_EQ(buf.recordEvent(second).sequence, 0u);
    EXPECT_EQ(buf.recordEvent(third).sequence, 0u);
    const auto admitted = buf.getStats();

    ChangefeedBuffer::TestHooks::failFeedWrites(true);
    EXPECT_EQ(buf.flush(), 0u);
    ChangefeedBuffer::TestHooks::failFeedWrites(false);

    const auto entries = dlq.listEntries();
    ASSERT_EQ(entries.size(), 3u);
    const std::vector<std::string> keys = {
        first.key, second.key, third.key};
    for (size_t i = 0; i < entries.size(); ++i) {
        EXPECT_EQ(entries[i].event.sequence, 0u);
        EXPECT_EQ(entries[i].event.key, keys[i]);
        EXPECT_EQ(entries[i].event.metadata.value("ordinal", 0), i + 1);
    }
    EXPECT_EQ(entries[0].event.value, first.value);
    EXPECT_FALSE(entries[1].event.value.has_value());
    EXPECT_EQ(entries[2].event.value, third.value);
    const auto handed_off = buf.getStats();
    EXPECT_EQ(handed_off.current_buffer_size, 0u);
    EXPECT_EQ(handed_off.current_buffer_memory, 0u);
    EXPECT_EQ(handed_off.events_dead_lettered.load(), 3u);
    EXPECT_EQ(handed_off.events_buffered.load(),
              admitted.events_buffered.load());
    EXPECT_TRUE(changefeed_->listEvents().empty());
}

TEST_F(ChangefeedBufferTest, StatsSnapshotsRemainStableAfterMutation) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_total_events = 10;
    cfg.max_memory_bytes = 1024 * 1024;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    EXPECT_EQ(buf.recordEvent(makePut("snapshot_0")).sequence, 0u);
    auto snapshot = buf.getStats();
    EXPECT_EQ(snapshot.current_buffer_size, 1u);

    EXPECT_EQ(buf.recordEvent(makePut("snapshot_1")).sequence, 0u);
    EXPECT_EQ(snapshot.current_buffer_size, 1u);
    EXPECT_EQ(snapshot.events_buffered.load(), 1u);
    EXPECT_EQ(buf.getStats().current_buffer_size, 2u);
}

TEST_F(ChangefeedBufferTest, ReentrantSubscriberCanEnqueueWithoutDeadlock) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1;
    cfg.max_total_events = 10;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    std::atomic<bool> callback_recorded{false};
    std::atomic<size_t> callback_count{0};
    auto subscription = changefeed_->subscribe(
        {},
        [&](const Changefeed::ChangeEvent& event) {
            ++callback_count;
            if (event.key == "outer" && !callback_recorded.exchange(true)) {
                buf.recordEvent(makePut("inner"));
            }
        });

    EXPECT_EQ(buf.recordEvent(makePut("outer")).sequence, 0u);
    EXPECT_GE(callback_count.load(), 2u);
    EXPECT_TRUE(callback_recorded.load());
    EXPECT_EQ(buf.getStats().current_buffer_size, 0u);
}

TEST_F(ChangefeedBufferTest, StopWaitsForConcurrentProducer) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 1000;
    cfg.max_total_events = 10000;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    std::atomic<size_t> attempts{0};
    std::atomic<bool> start{false};
    std::thread producer([&] {
        while (!start.load()) {
            std::this_thread::yield();
        }
        for (size_t i = 0; i < 200; ++i) {
            try {
                buf.recordEvent(makePut("stop_race_" + std::to_string(i)));
                ++attempts;
            } catch (const CDCException& ex) {
                if (ex.code() != ErrorCode::BUFFER_NOT_RUNNING) {
                    throw;
                }
            }
        }
    });

    start = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    buf.stop();
    producer.join();

    EXPECT_GT(attempts.load(), 0u);
    EXPECT_FALSE(buf.isRunning());
    EXPECT_EQ(buf.getStats().current_buffer_size, 0u);
}

// ---------------------------------------------------------------------------
// flush()
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, ExplicitFlushWritesToChangefeed) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    for (int i = 0; i < 5; i++) {
        buf.recordEvent(makePut("flush_key_" + std::to_string(i)));
    }

    size_t flushed = buf.flush();
    EXPECT_EQ(flushed, 5u);

    // Events should now be in the changefeed
    auto events = changefeed_->listEvents();
    EXPECT_EQ(events.size(), 5u);

    buf.stop();
}

TEST_F(ChangefeedBufferTest, SameKeyPutDeleteOrderIsAdmissionOrder) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    buf.recordEvent(makeDelete("ordered_key"));
    buf.recordEvent(makePut("ordered_key", "new-value"));
    EXPECT_EQ(buf.flush(), 2u);

    const auto events = changefeed_->listEvents();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].type, Changefeed::ChangeEventType::EVENT_DELETE);
    EXPECT_EQ(events[1].type, Changefeed::ChangeEventType::EVENT_PUT);
    EXPECT_EQ(events[1].key, events[0].key);
    EXPECT_EQ(*events[1].value, "new-value");
    buf.stop();
}

TEST_F(ChangefeedBufferTest, StopReportsPartialFlushAndPreservesUnresolvedTail) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    cfg.max_events_per_buffer = 100;
    cfg.max_retry_attempts = 0;
    cfg.compress_payloads = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    buf.recordEvent(makePut("published_before_stop", "ok"));
    auto corrupt = makePut("retained_at_stop", "not-zstd");
    corrupt.metadata["_compressed"] = true;
    buf.recordEvent(corrupt);

    EXPECT_THROW(buf.stop(), CDCException);
    EXPECT_FALSE(buf.isRunning());
    const auto stats = buf.getStats();
    EXPECT_EQ(stats.events_flushed.load(), 1u);
    EXPECT_EQ(stats.current_buffer_size, 1u);
    EXPECT_GT(stats.current_buffer_memory, 0u);
    ASSERT_EQ(changefeed_->listEvents().size(), 1u);
    EXPECT_EQ(changefeed_->listEvents().front().key, "published_before_stop");
}

TEST_F(ChangefeedBufferTest, FlushEmptyBufferReturnsZero) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    size_t flushed = buf.flush();
    EXPECT_EQ(flushed, 0u);

    buf.stop();
}

TEST_F(ChangefeedBufferTest, StopPerformsFinalFlush) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    for (int i = 0; i < 8; i++) {
        buf.recordEvent(makePut("stop_flush_" + std::to_string(i)));
    }

    buf.stop(); // must flush remaining buffered events

    auto events = changefeed_->listEvents();
    EXPECT_EQ(events.size(), 8u);
}

// ---------------------------------------------------------------------------
// flushFor(event_type)
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, FlushForSpecificEventType) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    // Buffer a mix of PUT and DELETE events
    buf.recordEvent(makePut("put_key_0"));
    buf.recordEvent(makePut("put_key_1"));
    buf.recordEvent(makeDelete("del_key_0"));

    // Flush only PUT events
    size_t flushed = buf.flushFor(Changefeed::ChangeEventType::EVENT_PUT);
    EXPECT_EQ(flushed, 2u);

    buf.stop();
}

TEST_F(ChangefeedBufferTest, FlushForUnknownTypeReturnsZero) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    // No DELETE events buffered
    size_t flushed = buf.flushFor(Changefeed::ChangeEventType::EVENT_DELETE);
    EXPECT_EQ(flushed, 0u);

    buf.stop();
}

// ---------------------------------------------------------------------------
// getStats()
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, StatsInitiallyZero) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);

    const auto& stats = buf.getStats();
    EXPECT_EQ(stats.events_buffered.load(), 0u);
    EXPECT_EQ(stats.events_flushed.load(),  0u);
    EXPECT_EQ(stats.flush_count.load(),     0u);
}

TEST_F(ChangefeedBufferTest, StatsTrackBufferedAndFlushedEvents) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    for (int i = 0; i < 6; i++) {
        buf.recordEvent(makePut("stats_key_" + std::to_string(i)));
    }

    EXPECT_GE(buf.getStats().events_buffered.load(), 6u);

    buf.flush();

    EXPECT_GE(buf.getStats().events_flushed.load(), 6u);
    EXPECT_GE(buf.getStats().flush_count.load(),    1u);

    buf.stop();
}

// ---------------------------------------------------------------------------
// setConfig()
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, SetConfigUpdatesFlushInterval) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    ChangefeedBufferConfig new_cfg;
    new_cfg.flush_interval = std::chrono::milliseconds(500);
    new_cfg.async_flush    = false;

    EXPECT_NO_THROW(buf.setConfig(new_cfg));

    buf.stop();
}

// ---------------------------------------------------------------------------
// Auto-flush on size threshold
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, AutoFlushWhenSizeThresholdReached) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 5; // flush every 5 events
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    // Record exactly max_events_per_buffer events — should trigger an auto-flush
    for (int i = 0; i < 5; i++) {
        buf.recordEvent(makePut("auto_" + std::to_string(i)));
    }

    // The in-process flush triggered by recordEvent should have written them
    auto events = changefeed_->listEvents();
    EXPECT_GE(events.size(), 5u);

    buf.stop();
}

// ---------------------------------------------------------------------------
// Compression
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, CompressionEnabledDoesNotDropEvents) {
    ChangefeedBufferConfig cfg;
    cfg.compress_payloads             = true;
    cfg.compression_threshold_bytes   = 10; // compress anything > 10 bytes
    cfg.max_events_per_buffer         = 100;
    cfg.async_flush                   = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    // A payload well above the threshold
    buf.recordEvent(makePut("comp_key", std::string(200, 'Z')));

    size_t flushed = buf.flush();
    EXPECT_EQ(flushed, 1u);

    // The event should be persisted and readable
    auto events = changefeed_->listEvents();
    EXPECT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].key, "comp_key");

    buf.stop();
}

TEST_F(ChangefeedBufferTest, CompressionDisabledStillFlushes) {
    ChangefeedBufferConfig cfg;
    cfg.compress_payloads     = false;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush           = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    buf.recordEvent(makePut("nocomp_key", std::string(200, 'A')));
    size_t flushed = buf.flush();
    EXPECT_EQ(flushed, 1u);

    buf.stop();
}

// ---------------------------------------------------------------------------
// Rate limiting config (just ensure no crash when enabled)
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, RateLimitingConfigDoesNotCrash) {
    ChangefeedBufferConfig cfg;
    cfg.enable_rate_limiting     = true;
    cfg.max_events_per_second    = 1000;
    cfg.rate_limit_window        = std::chrono::milliseconds(100);
    cfg.max_events_per_buffer    = 100;
    cfg.async_flush              = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    for (int i = 0; i < 3; i++) {
        EXPECT_NO_THROW(buf.recordEvent(makePut("rl_key_" + std::to_string(i))));
    }

    buf.stop();
}

// ---------------------------------------------------------------------------
// DLQ integration
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, SetDeadLetterQueueAttaches) {
    DeadLetterQueue dlq(db_.get(), nullptr);

    ChangefeedBufferConfig cfg;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);

    buf.setDeadLetterQueue(&dlq);
    EXPECT_EQ(buf.getDeadLetterQueue(), &dlq);

    buf.start();
    buf.stop();
}

// ---------------------------------------------------------------------------
// Async flush (brief smoke-test — just verify no crash or hang)
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, AsyncFlushThreadStartsAndStops) {
    ChangefeedBufferConfig cfg;
    cfg.async_flush    = true;
    cfg.flush_interval = std::chrono::milliseconds(50);
    ChangefeedBuffer buf(changefeed_.get(), cfg);

    buf.start();

    for (int i = 0; i < 5; i++) {
        buf.recordEvent(makePut("async_" + std::to_string(i)));
    }

    // Give the flush thread a chance to run
    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    buf.stop(); // must join flush thread

    // Verify events ended up in the changefeed
    auto events = changefeed_->listEvents();
    EXPECT_GE(events.size(), 5u);
}

// ---------------------------------------------------------------------------
// Multiple event-type buffers coexist
// ---------------------------------------------------------------------------

TEST_F(ChangefeedBufferTest, PutAndDeleteEventsBufferedSeparately) {
    ChangefeedBufferConfig cfg;
    cfg.max_events_per_buffer = 100;
    cfg.async_flush = false;
    ChangefeedBuffer buf(changefeed_.get(), cfg);
    buf.start();

    buf.recordEvent(makePut("key_a"));
    buf.recordEvent(makeDelete("key_b"));
    buf.recordEvent(makePut("key_c"));

    size_t flushed = buf.flush();
    EXPECT_EQ(flushed, 3u);

    auto events = changefeed_->listEvents();
    EXPECT_EQ(events.size(), 3u);

    buf.stop();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
