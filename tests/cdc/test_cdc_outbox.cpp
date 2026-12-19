// Tests for CDC Outbox Pattern
// Covers: OutboxWriter::writeToOutbox, OutboxRelay::relayOnce, state transitions,
//         listRecords, removeRecord, purgePublished, error paths.

#include <gtest/gtest.h>
#include "cdc/outbox.h"
#include "cdc/changefeed.h"
#include "cdc/cdc_error.h"
#include "storage/rocksdb_wrapper.h"
#include <rocksdb/utilities/transaction_db.h>
#include <filesystem>
#include <chrono>
#include <thread>
#include <stdexcept>
#include <cstdio>
#include <atomic>
#include <mutex>
#include <set>

using namespace themis;
using namespace themis::cdc;
namespace fs = std::filesystem;

// ===== Test Fixture =====

class OutboxTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix = std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto candidate = fs::temp_directory_path() /
                ("test_outbox_" + suffix + "_" + std::to_string(attempt));
            std::error_code error;
            if (fs::create_directory(candidate, error)) {
                test_db_path_ = candidate.string();
                owns_test_db_path_ = true;
                break;
            }
            ASSERT_FALSE(error) << "Cannot create isolated test directory: " << error.message();
        }
        ASSERT_TRUE(owns_test_db_path_) << "Could not reserve an isolated test directory";

        openDatabaseAndComponents();
    }

    void openDatabaseAndComponents() {
        RocksDBWrapper::Config cfg;
        cfg.db_path              = test_db_path_;
        cfg.memtable_size_mb     = 16;
        cfg.block_cache_size_mb  = 32;

        db_   = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());

        raw_db_     = db_->getDB();
        ASSERT_NE(raw_db_, nullptr);

        changefeed_ = std::make_unique<Changefeed>(raw_db_, nullptr);
        writer_     = std::make_unique<OutboxWriter>(raw_db_, nullptr);

        OutboxRelayConfig relay_cfg;
        relay_cfg.poll_interval     = std::chrono::milliseconds(50);
        relay_cfg.batch_size        = 50;
        relay_cfg.max_relay_attempts = 3;
        relay_ = std::make_unique<OutboxRelay>(raw_db_, nullptr, *changefeed_, relay_cfg);
    }

    void reopenDatabaseAndComponents() {
        relay_.reset();
        writer_.reset();
        changefeed_.reset();
        db_->close();
        db_.reset();
        openDatabaseAndComponents();
    }

    void TearDown() override {
        relay_.reset();
        writer_.reset();
        changefeed_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        if (owns_test_db_path_) {
            fs::remove_all(test_db_path_);
        }
    }

    OutboxRecord makeRecord(const std::string& key,
                            const std::string& collection = "orders",
                            const std::string& value      = "{}") {
        OutboxRecord r;
        r.collection = collection;
        r.key        = key;
        r.value      = value;
        r.event_type = Changefeed::ChangeEventType::EVENT_PUT;
        return r;
    }

    std::string                    test_db_path_;
    bool                           owns_test_db_path_{false};
    std::unique_ptr<RocksDBWrapper> db_;
    rocksdb::TransactionDB*         raw_db_{nullptr};
    std::unique_ptr<Changefeed>     changefeed_;
    std::unique_ptr<OutboxWriter>   writer_;
    std::unique_ptr<OutboxRelay>    relay_;
};

// ===== OutboxWriter Tests =====

TEST_F(OutboxTest, WriteToOutboxAssignsSequence) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    ASSERT_NE(txn, nullptr);

    OutboxRecord rec = makeRecord("orders:1");
    writer_->writeToOutbox(txn, rec);

    EXPECT_GE(rec.outbox_sequence, uint64_t(1));
    EXPECT_EQ(rec.state, OutboxState::PENDING);
    EXPECT_GT(rec.created_at_ms, int64_t(0));
    EXPECT_EQ(rec.relay_attempts, 0);

    txn->Commit();
    delete txn;
}

TEST_F(OutboxTest, WriteToOutboxSequencesAreMonotonic) {
    rocksdb::WriteOptions wo;
    auto* txn1 = raw_db_->BeginTransaction(wo);
    auto* txn2 = raw_db_->BeginTransaction(wo);

    OutboxRecord r1 = makeRecord("orders:1");
    OutboxRecord r2 = makeRecord("orders:2");

    writer_->writeToOutbox(txn1, r1);
    txn1->Commit();
    delete txn1;

    writer_->writeToOutbox(txn2, r2);
    txn2->Commit();
    delete txn2;

    EXPECT_LT(r1.outbox_sequence, r2.outbox_sequence);
}

TEST_F(OutboxTest, SeparateWritersReserveDistinctSequencesConcurrently) {
    constexpr int writer_count = 8;
    constexpr int records_per_writer = 20;
    std::atomic<int> ready{0};
    std::atomic<bool> start{false};
    std::mutex result_mutex;
    std::vector<uint64_t> sequences;
    std::vector<std::string> errors;
    std::vector<std::thread> threads;
    for (int writer_id = 0; writer_id < writer_count; ++writer_id) {
        threads.emplace_back([&, writer_id] {
            OutboxWriter writer(raw_db_);
            ready.fetch_add(1);
            while (!start.load()) {
                std::this_thread::yield();
            }
            for (int i = 0; i < records_per_writer; ++i) {
                try {
                    std::unique_ptr<rocksdb::Transaction> txn(
                        raw_db_->BeginTransaction(rocksdb::WriteOptions{}));
                    if (!txn) {
                        throw std::runtime_error("transaction creation failed");
                    }
                    auto record = makeRecord(std::to_string(writer_id) + ":" + std::to_string(i));
                    writer.writeToOutbox(txn.get(), record);
                    const auto status = txn->Commit();
                    if (!status.ok()) {
                        throw std::runtime_error(status.ToString());
                    }
                    std::lock_guard lock(result_mutex);
                    sequences.push_back(record.outbox_sequence);
                } catch (const std::exception& error) {
                    std::lock_guard lock(result_mutex);
                    errors.emplace_back(error.what());
                }
            }
        });
    }
    while (ready.load() != writer_count) {
        std::this_thread::yield();
    }
    start.store(true);
    for (auto& thread : threads) {
        thread.join();
    }
    ASSERT_TRUE(errors.empty()) << (errors.empty() ? "" : errors.front());
    ASSERT_EQ(sequences.size(), writer_count * records_per_writer);
    const std::set<uint64_t> distinct(sequences.begin(), sequences.end());
    EXPECT_EQ(distinct.size(), sequences.size());
    EXPECT_EQ(relay_->listRecords(OutboxState::PENDING).size(), sequences.size());
}

TEST_F(OutboxTest, RawReservationCoordinatesWithWrappedTransaction) {
    auto wrapped = db_->beginTransaction();
    ASSERT_NE(wrapped, nullptr);
    auto wrapped_record = makeRecord("wrapped");
    writer_->writeToOutbox(*wrapped, wrapped_record);

    std::atomic<bool> started{false};
    std::string error;
    OutboxRecord raw_record = makeRecord("raw");
    std::thread raw_writer([&] {
        started.store(true);
        try {
            std::unique_ptr<rocksdb::Transaction> txn(
                raw_db_->BeginTransaction(rocksdb::WriteOptions{}));
            if (!txn) {
                throw std::runtime_error("transaction creation failed");
            }
            OutboxWriter other_writer(raw_db_);
            other_writer.writeToOutbox(txn.get(), raw_record);
            const auto status = txn->Commit();
            if (!status.ok()) {
                throw std::runtime_error(status.ToString());
            }
        } catch (const std::exception& exception) {
            error = exception.what();
        }
    });
    while (!started.load()) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const bool committed = wrapped->commit();
    raw_writer.join();

    ASSERT_TRUE(committed);
    ASSERT_TRUE(error.empty()) << error;
    EXPECT_NE(wrapped_record.outbox_sequence, raw_record.outbox_sequence);
    EXPECT_EQ(relay_->listRecords(OutboxState::PENDING).size(), 2u);
}

TEST_F(OutboxTest, WrappedWriterRejectsNonDefaultColumnFamilyBeforeStaging) {
    const auto cf = db_->getOrCreateColumnFamily("outbox-test");
    ASSERT_TRUE(cf.has_value());
    OutboxWriter writer(raw_db_, cf.value());
    auto txn = db_->beginTransaction();
    ASSERT_NE(txn, nullptr);
    auto record = makeRecord("rejected");
    EXPECT_THROW(writer.writeToOutbox(*txn, record), CDCException);
    ASSERT_TRUE(txn->commit());

    std::string value;
    EXPECT_TRUE(raw_db_->Get(rocksdb::ReadOptions{}, "cdc_outbox_sequence", &value).IsNotFound());
    EXPECT_TRUE(raw_db_->Get(rocksdb::ReadOptions{}, cf.value(), "cdc_outbox_sequence", &value).IsNotFound());
    EXPECT_TRUE(relay_->listAllRecords().empty());
}

TEST_F(OutboxTest, WriteToOutboxPersistsRecord) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);

    OutboxRecord rec = makeRecord("products:42");
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    // Verify the record is visible via relay scan
    auto records = relay_->listRecords(OutboxState::PENDING);
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].key, "products:42");
    EXPECT_EQ(records[0].collection, "orders");
    EXPECT_EQ(records[0].state, OutboxState::PENDING);
}

TEST_F(OutboxTest, WriteToOutboxNullTxnThrows) {
    OutboxRecord rec = makeRecord("orders:1");
    EXPECT_THROW(writer_->writeToOutbox(nullptr, rec), CDCException);
}

TEST_F(OutboxTest, WriteToOutboxEmptyKeyThrows) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);

    OutboxRecord rec = makeRecord("");
    EXPECT_THROW(writer_->writeToOutbox(txn, rec), CDCException);

    txn->Rollback();
    delete txn;
}

TEST_F(OutboxTest, InvalidSequenceCounterFailsClosedForBothWriterPaths) {
    for (const std::string value : {"", "-1", "1junk", "18446744073709551615",
                                    "18446744073709551616"}) {
        SCOPED_TRACE(value);
        ASSERT_TRUE(raw_db_->Put(rocksdb::WriteOptions{}, "cdc_outbox_sequence", value).ok());

        {
            std::unique_ptr<rocksdb::Transaction> txn(
                raw_db_->BeginTransaction(rocksdb::WriteOptions{}));
            ASSERT_NE(txn, nullptr);
            auto rec = makeRecord("raw");
            EXPECT_THROW(writer_->writeToOutbox(txn.get(), rec), CDCException);
            ASSERT_TRUE(txn->Rollback().ok());
        }

        std::string after_raw;
        ASSERT_TRUE(raw_db_->Get(rocksdb::ReadOptions{}, "cdc_outbox_sequence",
                                 &after_raw).ok());
        EXPECT_EQ(after_raw, value);

        {
            auto txn = db_->beginTransaction();
            ASSERT_NE(txn, nullptr);
            auto rec = makeRecord("wrapped");
            EXPECT_THROW(writer_->writeToOutbox(*txn, rec), CDCException);
            txn->rollback();
        }

        std::string after_wrapped;
        ASSERT_TRUE(raw_db_->Get(rocksdb::ReadOptions{}, "cdc_outbox_sequence",
                                 &after_wrapped).ok());
        EXPECT_EQ(after_wrapped, value);
        EXPECT_TRUE(relay_->listAllRecords().empty());
    }
}

TEST_F(OutboxTest, FinalSequenceCanBeReservedWithoutWrapping) {
    constexpr auto previous = "18446744073709551614";
    constexpr auto last = "18446744073709551615";
    ASSERT_TRUE(raw_db_->Put(rocksdb::WriteOptions{}, "cdc_outbox_sequence", previous).ok());
    {
        std::unique_ptr<rocksdb::Transaction> txn(
            raw_db_->BeginTransaction(rocksdb::WriteOptions{}));
        ASSERT_NE(txn, nullptr);
        auto rec = makeRecord("raw");
        ASSERT_NO_THROW(writer_->writeToOutbox(txn.get(), rec));
        EXPECT_EQ(std::to_string(rec.outbox_sequence), last);
        ASSERT_TRUE(txn->Rollback().ok());
    }

    ASSERT_TRUE(raw_db_->Put(rocksdb::WriteOptions{}, "cdc_outbox_sequence", previous).ok());
    {
        auto txn = db_->beginTransaction();
        ASSERT_NE(txn, nullptr);
        auto rec = makeRecord("wrapped");
        ASSERT_NO_THROW(writer_->writeToOutbox(*txn, rec));
        EXPECT_EQ(std::to_string(rec.outbox_sequence), last);
        txn->rollback();
    }
}

TEST_F(OutboxTest, SequenceRangeReservationIsContiguousAndRejectsZero) {
    EXPECT_THROW(writer_->reserveSequenceRange(0), CDCException);

    ASSERT_EQ(writer_->reserveSequenceRange(4), uint64_t{1});
    auto txn = db_->beginTransaction();
    ASSERT_NE(txn, nullptr);
    for (uint64_t offset = 0; offset < 4; ++offset) {
        auto record = makeRecord("range:" + std::to_string(offset));
        writer_->writeReservedToOutbox(*txn, record, 1 + offset);
        EXPECT_EQ(record.outbox_sequence, 1 + offset);
    }
    ASSERT_TRUE(txn->commit());

    const auto records = relay_->listAllRecords();
    ASSERT_EQ(records.size(), 4u);
    for (size_t i = 0; i < records.size(); ++i) {
        EXPECT_EQ(records[i].outbox_sequence, i + 1);
    }
}

TEST_F(OutboxTest, SequenceRangeReservationRejectsOverflowWithoutAdvancing) {
    constexpr auto previous = "18446744073709551614";
    ASSERT_TRUE(raw_db_->Put(
        rocksdb::WriteOptions{}, "cdc_outbox_sequence", previous).ok());

    EXPECT_THROW(writer_->reserveSequenceRange(2), CDCException);

    std::string value;
    ASSERT_TRUE(raw_db_->Get(
        rocksdb::ReadOptions{}, "cdc_outbox_sequence", &value).ok());
    EXPECT_EQ(value, previous);
}

TEST_F(OutboxTest, WriteToOutboxRollbackLeavesNoRecord) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);

    OutboxRecord rec = makeRecord("users:99");
    writer_->writeToOutbox(txn, rec);
    txn->Rollback();
    delete txn;

    // After rollback the outbox should be empty
    // (sequence counter was already advanced but the record was not committed)
    auto records = relay_->listAllRecords();
    bool found = false;
    for (const auto& r : records) {
        if (r.key == "users:99") { found = true; break; }
    }
    EXPECT_FALSE(found);
}

// ===== OutboxRelay Tests =====

TEST_F(OutboxTest, RelayOncePendingRecordBecomesPublished) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("items:1");
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    size_t published = relay_->relayOnce();
    EXPECT_EQ(published, 1u);

    auto published_records = relay_->listRecords(OutboxState::PUBLISHED);
    ASSERT_EQ(published_records.size(), 1u);
    EXPECT_EQ(published_records[0].key, "items:1");
    EXPECT_GT(published_records[0].published_at_ms, int64_t(0));
}

TEST_F(OutboxTest, RelayOnceForwardsEventToChangefeed) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("inventory:7", "inventory", R"({"qty":5})");
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    relay_->relayOnce();

    auto events = changefeed_->listEvents();
    ASSERT_GE(events.size(), 1u);
    bool found = false;
    for (const auto& e : events) {
        if (e.key == "inventory:7") { found = true; break; }
    }
    EXPECT_TRUE(found);
}

TEST_F(OutboxTest, RelayOnceEmptyOutboxReturnsZero) {
    size_t published = relay_->relayOnce();
    EXPECT_EQ(published, 0u);
}

TEST_F(OutboxTest, RelayOnceMultipleRecords) {
    rocksdb::WriteOptions wo;
    for (int i = 0; i < 5; ++i) {
        auto* txn = raw_db_->BeginTransaction(wo);
        OutboxRecord r = makeRecord("k:" + std::to_string(i));
        writer_->writeToOutbox(txn, r);
        txn->Commit();
        delete txn;
    }

    size_t published = relay_->relayOnce();
    EXPECT_EQ(published, 5u);
    EXPECT_EQ(relay_->totalRelayed(), uint64_t(5));
}

TEST_F(OutboxTest, RelayOnceDeleteEventType) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec;
    rec.collection = "orders";
    rec.key        = "orders:del";
    rec.event_type = Changefeed::ChangeEventType::EVENT_DELETE;
    // value is nullopt for DELETE
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    size_t published = relay_->relayOnce();
    EXPECT_EQ(published, 1u);

    auto events = changefeed_->listEvents();
    bool found = false;
    for (const auto& e : events) {
        if (e.key == "orders:del" &&
            e.type == Changefeed::ChangeEventType::EVENT_DELETE) {
            found = true; break;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(OutboxTest, TotalRelayedAndFailedCounters) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("a:1");
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    relay_->relayOnce();
    EXPECT_EQ(relay_->totalRelayed(), uint64_t(1));
    EXPECT_EQ(relay_->totalFailed(),  uint64_t(0));
}

TEST_F(OutboxTest, PendingRecordRecoversAfterDatabaseRestart) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("recovery:1");
    writer_->writeToOutbox(txn, rec);
    ASSERT_TRUE(txn->Commit().ok());
    delete txn;

    reopenDatabaseAndComponents();

    EXPECT_EQ(relay_->relayOnce(), 1u);
    EXPECT_EQ(relay_->relayOnce(), 0u);
    EXPECT_EQ(relay_->listRecords(OutboxState::PUBLISHED).size(), 1u);
    ASSERT_EQ(changefeed_->listEvents().size(), 1u);
}

TEST_F(OutboxTest, RetryAfterPersistedEventIsIdempotent) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("retry:1");
    writer_->writeToOutbox(txn, rec);
    ASSERT_TRUE(txn->Commit().ok());
    delete txn;

    Changefeed::ChangeEvent already_relayed;
    already_relayed.key = rec.key;
    already_relayed.value = rec.value;
    already_relayed.type = rec.event_type;
    already_relayed.metadata = {{"_cdc_outbox_sequence", rec.outbox_sequence}};
    changefeed_->recordEvent(already_relayed);

    EXPECT_EQ(relay_->relayOnce(), 1u);
    EXPECT_EQ(changefeed_->listEvents().size(), 1u);
    EXPECT_EQ(relay_->listRecords(OutboxState::PUBLISHED).size(), 1u);
}

TEST_F(OutboxTest, FailedRelayRetainsPendingRecordForRetry) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("retry:invalid-metadata");
    rec.metadata = "invalid";
    writer_->writeToOutbox(txn, rec);
    ASSERT_TRUE(txn->Commit().ok());
    delete txn;

    EXPECT_EQ(relay_->relayOnce(), 0u);
    auto pending = relay_->listRecords(OutboxState::PENDING);
    ASSERT_EQ(pending.size(), 1u);
    EXPECT_EQ(pending.front().relay_attempts, 1);
    EXPECT_FALSE(pending.front().failure_reason.empty());

    pending.front().metadata = nlohmann::json::object();
    char db_key[64];
    std::snprintf(db_key, sizeof(db_key), "cdc_outbox:%020llu",
                  static_cast<unsigned long long>(pending.front().outbox_sequence));
    ASSERT_TRUE(raw_db_->Put(rocksdb::WriteOptions{}, db_key,
                             pending.front().toJson().dump()).ok());

    EXPECT_EQ(relay_->relayOnce(), 1u);
    EXPECT_EQ(relay_->listRecords(OutboxState::PUBLISHED).size(), 1u);
}

// ===== Maintenance Tests =====

TEST_F(OutboxTest, RemoveRecordDeletesEntry) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("x:1");
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    relay_->relayOnce();

    auto published = relay_->listRecords(OutboxState::PUBLISHED);
    ASSERT_EQ(published.size(), 1u);
    uint64_t seq = published[0].outbox_sequence;

    bool removed = relay_->removeRecord(seq);
    EXPECT_TRUE(removed);

    auto after = relay_->listRecords(OutboxState::PUBLISHED);
    EXPECT_EQ(after.size(), 0u);
}

TEST_F(OutboxTest, PurgePublishedRemovesAllPublished) {
    rocksdb::WriteOptions wo;
    for (int i = 0; i < 3; ++i) {
        auto* txn = raw_db_->BeginTransaction(wo);
        OutboxRecord r = makeRecord("purge:" + std::to_string(i));
        writer_->writeToOutbox(txn, r);
        txn->Commit();
        delete txn;
    }

    relay_->relayOnce();
    ASSERT_EQ(relay_->listRecords(OutboxState::PUBLISHED).size(), 3u);

    size_t removed = relay_->purgePublished();
    EXPECT_EQ(removed, 3u);
    EXPECT_EQ(relay_->listRecords(OutboxState::PUBLISHED).size(), 0u);
}

TEST_F(OutboxTest, ListAllRecordsReturnsAllStates) {
    rocksdb::WriteOptions wo;

    // Write two records; relay one
    auto* txn1 = raw_db_->BeginTransaction(wo);
    OutboxRecord r1 = makeRecord("a:1");
    writer_->writeToOutbox(txn1, r1);
    txn1->Commit();
    delete txn1;

    auto* txn2 = raw_db_->BeginTransaction(wo);
    OutboxRecord r2 = makeRecord("a:2");
    writer_->writeToOutbox(txn2, r2);
    txn2->Commit();
    delete txn2;

    // relay only first batch of 1
    OutboxRelayConfig cfg;
    cfg.batch_size = 1;
    cfg.max_relay_attempts = 3;
    OutboxRelay relay1(raw_db_, nullptr, *changefeed_, cfg);
    relay1.relayOnce();

    auto all = relay1.listAllRecords();
    EXPECT_EQ(all.size(), 2u);
}

// ===== Background thread smoke test =====

TEST_F(OutboxTest, BackgroundRelayPublishesRecord) {
    rocksdb::WriteOptions wo;
    auto* txn = raw_db_->BeginTransaction(wo);
    OutboxRecord rec = makeRecord("bg:1");
    writer_->writeToOutbox(txn, rec);
    txn->Commit();
    delete txn;

    relay_->start();
    // Give background thread time to relay (poll_interval = 50 ms)
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    relay_->stop();

    auto published = relay_->listRecords(OutboxState::PUBLISHED);
    EXPECT_GE(published.size(), 1u);
}

// ===== JSON round-trip =====

TEST_F(OutboxTest, OutboxRecordJsonRoundTrip) {
    OutboxRecord r;
    r.outbox_sequence  = 42;
    r.collection       = "orders";
    r.key              = "orders:99";
    r.value            = R"({"amount":100})";
    r.event_type       = Changefeed::ChangeEventType::EVENT_PUT;
    r.state            = OutboxState::PUBLISHED;
    r.created_at_ms    = 1700000000000LL;
    r.published_at_ms  = 1700000001000LL;
    r.relay_attempts   = 1;
    r.failure_reason   = "";
    r.metadata         = {{"tx_id", "txn-123"}};

    nlohmann::json j = r.toJson();
    OutboxRecord r2  = OutboxRecord::fromJson(j);

    EXPECT_EQ(r2.outbox_sequence, r.outbox_sequence);
    EXPECT_EQ(r2.collection,      r.collection);
    EXPECT_EQ(r2.key,             r.key);
    ASSERT_TRUE(r2.value.has_value());
    EXPECT_EQ(*r2.value,          *r.value);
    EXPECT_EQ(r2.event_type,      r.event_type);
    EXPECT_EQ(r2.state,           r.state);
    EXPECT_EQ(r2.created_at_ms,   r.created_at_ms);
    EXPECT_EQ(r2.published_at_ms, r.published_at_ms);
    EXPECT_EQ(r2.relay_attempts,  r.relay_attempts);
}

TEST_F(OutboxTest, OutboxRecordJsonDeleteEventNullValue) {
    OutboxRecord r;
    r.outbox_sequence = 7;
    r.key             = "orders:del";
    r.event_type      = Changefeed::ChangeEventType::EVENT_DELETE;
    // value is nullopt

    nlohmann::json j = r.toJson();
    OutboxRecord r2  = OutboxRecord::fromJson(j);

    EXPECT_FALSE(r2.value.has_value());
    EXPECT_EQ(r2.event_type, Changefeed::ChangeEventType::EVENT_DELETE);
}
