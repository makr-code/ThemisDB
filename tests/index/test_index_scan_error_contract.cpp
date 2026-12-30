#include <gtest/gtest.h>
#include <rocksdb/env.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "index/index_manager.h"
#include "index/inverted_index.h"
#include "index/secondary_index.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

namespace themis {
namespace {

namespace fs = std::filesystem;

class IteratorFaultControl {
public:
    void failNow() {
        armed_.store(true, std::memory_order_release);
        entries_before_failure_.store(0, std::memory_order_release);
    }

    void failAfterEntries(std::size_t count) {
        entries_before_failure_.store(count, std::memory_order_release);
        armed_.store(false, std::memory_order_release);
        observing_entries_.store(true, std::memory_order_release);
    }

    void disarm() {
        armed_.store(false, std::memory_order_release);
        observing_entries_.store(false, std::memory_order_release);
    }

    void onIteration(std::string_view) {
        if (!observing_entries_.load(std::memory_order_acquire)) {
            return;
        }
        auto remaining =
            entries_before_failure_.load(std::memory_order_acquire);
        while (remaining != 0) {
            if (entries_before_failure_.compare_exchange_weak(
                    remaining, remaining - 1, std::memory_order_acq_rel)) {
                return;
            }
        }
        armed_.store(true, std::memory_order_release);
    }

    [[nodiscard]] bool shouldFail() const {
        return armed_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool wasTriggered() const {
        return failures_.load(std::memory_order_acquire) != 0;
    }

    void recordFailure() {
        failures_.fetch_add(1, std::memory_order_acq_rel);
    }

    void resetTrigger() {
        failures_.store(0, std::memory_order_release);
        disarm();
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> observing_entries_{false};
    std::atomic<std::size_t> entries_before_failure_{0};
    std::atomic<std::size_t> failures_{0};
};

class FaultingIndexFile final : public rocksdb::RandomAccessFile {
public:
    FaultingIndexFile(std::unique_ptr<rocksdb::RandomAccessFile> delegate,
                      std::shared_ptr<IteratorFaultControl> control)
        : delegate_(std::move(delegate)), control_(std::move(control)) {}

    rocksdb::Status Read(uint64_t offset, size_t bytes,
                         rocksdb::Slice* result, char* scratch) const override {
        if (control_->shouldFail()) {
            control_->recordFailure();
            return rocksdb::Status::IOError(
                "deterministic index iterator fault");
        }
        return delegate_->Read(offset, bytes, result, scratch);
    }

    rocksdb::Status MultiRead(rocksdb::ReadRequest* requests,
                              size_t count) override {
        if (!control_->shouldFail()) {
            return delegate_->MultiRead(requests, count);
        }
        control_->recordFailure();
        for (size_t index = 0; index < count; ++index) {
            requests[index].status = rocksdb::Status::IOError(
                "deterministic index iterator fault");
        }
        return rocksdb::Status::OK();
    }

    rocksdb::Status Prefetch(uint64_t offset, size_t length) override {
        return delegate_->Prefetch(offset, length);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> delegate_;
    std::shared_ptr<IteratorFaultControl> control_;
};

class IndexIteratorFaultEnv final : public rocksdb::EnvWrapper {
public:
    explicit IndexIteratorFaultEnv(
        std::shared_ptr<IteratorFaultControl> control)
        : EnvWrapper(rocksdb::Env::Default()), control_(std::move(control)) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& file_name,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status =
            target()->NewRandomAccessFile(file_name, result, options);
        if (!status.ok() ||
            fs::path(file_name).extension() != ".sst") {
            return status;
        }
        *result = std::make_unique<FaultingIndexFile>(
            std::move(*result), control_);
        return rocksdb::Status::OK();
    }

private:
    std::shared_ptr<IteratorFaultControl> control_;
};

class IndexScanErrorContractTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = fs::temp_directory_path() /
                ("themis-index-scan-contract-" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch().count()));
        control_ = std::make_shared<IteratorFaultControl>();
        env_ = std::make_unique<IndexIteratorFaultEnv>(control_);
        reopen();
    }

    void TearDown() override {
        index_.reset();
        inverted_.reset();
        if (db_) {
            (void)db_->close();
        }
        db_.reset();
        env_.reset();
        std::error_code error;
        fs::remove_all(path_, error);
    }

    void reopen() {
        index_.reset();
        inverted_.reset();
        if (db_) {
            ASSERT_TRUE(db_->close());
        }
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.env = env_.get();
        config.enable_blobdb = false;
        config.enable_statistics = false;
        config.block_cache_size_mb = 16;
        config.bloom_bits_per_key = 0;
        config.cache_index_and_filter_blocks = true;
        config.pin_l0_filter_and_index_blocks_in_cache = false;
        config.scan_iteration_hook =
            [control = control_](std::string_view key) {
                control->onIteration(key);
            };
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        index_ = std::make_unique<SecondaryIndexManager>(*db_);
        inverted_ = std::make_unique<InvertedIndex>(*db_);
    }

    void publishAndReopen() {
        db_->flush();
        reopen();
    }

    static std::string longPk(std::string_view prefix, std::size_t ordinal) {
        std::string result(prefix);
        result.push_back('-');
        result.append(std::to_string(ordinal));
        result.push_back('-');
        const std::string pattern =
            "0123456789abcdefghijklmnopqrstuvwxyz-ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        while (result.size() < 2048) {
            result.push_back(pattern[
                (ordinal * 17 + result.size() * 13) % pattern.size()]);
        }
        return result;
    }

    static BaseEntity entity(
        std::string pk, std::string value = "match") {
        BaseEntity result(std::move(pk));
        result.setField("value", std::move(value));
        result.setField("first", std::string("a"));
        result.setField("second", std::string("b"));
        result.setField("text", std::string("needle repeated phrase"));
        result.setField("location_lat", 52.5);
        result.setField("location_lon", 13.4);
        result.setField("active", std::string("yes"));
        return result;
    }

    SecondaryIndexManager::Status createUnique(
        std::string_view kind, std::string_view table) {
        if (kind == "regular") {
            return index_->createIndex(table, "value", true);
        }
        if (kind == "composite") {
            return index_->createCompositeIndex(
                table, {"first", "second"}, true);
        }
        if (kind == "sparse") {
            return index_->createSparseIndex(table, "value", true);
        }
        return index_->createPartialIndex(
            table, "value", "active = 'yes'", true);
    }

    bool hasUnique(std::string_view kind, std::string_view table) const {
        if (kind == "regular" || kind == "sparse") {
            return kind == "regular"
                ? index_->hasIndex(table, "value")
                : index_->hasSparseIndex(table, "value");
        }
        if (kind == "composite") {
            return index_->hasCompositeIndex(table, {"first", "second"});
        }
        return index_->hasPartialIndex(table, "value");
    }

    static std::string uniquePrefix(
        std::string_view kind, std::string_view table) {
        if (kind == "regular") {
            return "idx:" + std::string(table) + ":value:s%3Amatch:";
        }
        if (kind == "composite") {
            return "idx:" + std::string(table) +
                   ":first+second:s%3Aa:s%3Ab:";
        }
        if (kind == "sparse") {
            return "sidx:" + std::string(table) + ":value:s%3Amatch:";
        }
        return "pidx:" + std::string(table) + ":value:s%3Amatch:";
    }

    template <typename Status>
    void expectTypedIteratorFailure(
        const Status& status, std::size_t result_count) {
        EXPECT_FALSE(status.ok);
        EXPECT_EQ(result_count, 0u);
        EXPECT_EQ(status.outcome,
                  Status::Outcome::Unavailable);
        ASSERT_TRUE(status.storage_error);
        EXPECT_EQ(status.storage_error->code(),
                  errors::ErrorCode::ERR_STORAGE_IO_ERROR);
        EXPECT_NE(status.storage_error->context().find(
                      "deterministic index iterator fault"),
                  std::string::npos);
        EXPECT_TRUE(control_->wasTriggered());
    }

    template <typename WarmMetadata, typename Operation, typename ReopenCheck>
    void forBothFaultPositions(WarmMetadata warm_metadata,
                               Operation operation,
                               ReopenCheck reopen_check) {
        for (const bool mid_scan : {false, true}) {
            SCOPED_TRACE(mid_scan ? "mid-scan" : "iterator-creation");
            control_->resetTrigger();
            reopen();
            warm_metadata();
            if (mid_scan) {
                control_->failAfterEntries(1);
            } else {
                control_->failNow();
            }
            operation();
            control_->disarm();
            reopen_check();
        }
    }

    void makeRangeData() {
        ASSERT_TRUE(index_->createRangeIndex("range", "value").ok);
        publishAndReopen();
        ASSERT_TRUE(index_->hasRangeIndex("range", "value"));
        for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
            ASSERT_TRUE(index_->put(
                "range",
                entity(longPk("range", ordinal),
                       "v" + std::to_string(ordinal / 4))).ok);
        }
        db_->flush();
    }

    fs::path path_;
    std::shared_ptr<IteratorFaultControl> control_;
    std::unique_ptr<IndexIteratorFaultEnv> env_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<SecondaryIndexManager> index_;
    std::unique_ptr<InvertedIndex> inverted_;
};

TEST_F(IndexScanErrorContractTest,
       UniqueChecksPoisonBatchAndTransactionOnIteratorCreationFault) {
    for (const std::string kind :
         {"regular", "composite", "sparse", "partial"}) {
        SCOPED_TRACE(kind);
        const std::string table = "unique_" + kind;
        ASSERT_TRUE(createUnique(kind, table).ok);
        publishAndReopen();
        ASSERT_TRUE(hasUnique(kind, table));

        const auto prefix = uniquePrefix(kind, table);
        for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
            const auto pk = longPk("unique-entry-" + kind, ordinal);
            ASSERT_TRUE(db_->put(prefix + pk, std::vector<uint8_t>(
                                                      pk.begin(), pk.end())));
        }
        db_->flush();

        for (const bool transaction : {false, true}) {
            control_->resetTrigger();
            control_->failNow();
            if (transaction) {
                auto txn = db_->beginTransaction();
                ASSERT_TRUE(txn && txn->isActive());
                ASSERT_TRUE(txn->put(
                    KeySchema::makeRelationalKey(
                        table, longPk("candidate-txn-" + kind, 0)),
                    entity(longPk("candidate-txn-" + kind, 0), "old")
                        .serialize()));
                const auto status = index_->put(
                    table, entity(longPk("candidate-txn-" + kind, 0)), *txn);
                expectTypedIteratorFailure(status, 0);
                EXPECT_FALSE(txn->commit());
                txn->rollback();
            } else {
                auto batch = db_->createWriteBatch();
                ASSERT_TRUE(batch);
                batch->put(
                    KeySchema::makeRelationalKey(
                        table, longPk("candidate-batch-" + kind, 0)),
                    entity(longPk("candidate-batch-" + kind, 0), "old")
                        .serialize());
                const auto status = index_->put(
                    table, entity(longPk("candidate-batch-" + kind, 0)),
                    *batch);
                expectTypedIteratorFailure(status, 0);
                EXPECT_FALSE(batch->commit());
                batch->rollback();
            }
            control_->disarm();
        }

        const auto stored = db_->get(KeySchema::makeRelationalKey(
            table, longPk("candidate-batch-" + kind, 0)));
        ASSERT_TRUE(stored);
        EXPECT_FALSE(stored.value());
        publishAndReopen();
        ASSERT_TRUE(hasUnique(kind, table));
    }
}

TEST_F(IndexScanErrorContractTest,
       UniqueCheckMidScanFaultPoisonsConsumerHandle) {
    for (const std::string kind :
         {"regular", "composite", "sparse", "partial"}) {
        SCOPED_TRACE(kind);
        const std::string table = "unique_mid_" + kind;
        ASSERT_TRUE(createUnique(kind, table).ok);
        publishAndReopen();
        ASSERT_TRUE(hasUnique(kind, table));
        const auto prefix = uniquePrefix(kind, table);
        for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
            const auto pk = longPk("unique-mid-" + kind, ordinal);
            ASSERT_TRUE(db_->put(
                prefix + pk, std::vector<uint8_t>(pk.begin(), pk.end())));
        }
        db_->flush();

        control_->failAfterEntries(1);
        auto batch = db_->createWriteBatch();
        ASSERT_TRUE(batch);
        batch->put(
            KeySchema::makeRelationalKey(
                table, longPk("candidate-mid-" + kind, 0)),
            entity(longPk("candidate-mid-" + kind, 0), "old").serialize());
        const auto status = index_->put(
            table, entity(longPk("candidate-mid-" + kind, 0)), *batch);
        expectTypedIteratorFailure(status, 0);
        EXPECT_FALSE(batch->commit());
        batch->rollback();

        control_->disarm();
        publishAndReopen();
        ASSERT_TRUE(hasUnique(kind, table));
    }
}

TEST_F(IndexScanErrorContractTest,
       CompetingUniqueWritersCannotBypassTheCheckAndStageFence) {
    ASSERT_TRUE(index_->createIndex("unique_compete", "value", true).ok);
    auto competing = db_->createWriteBatch();
    auto retrying = db_->createWriteBatch();
    ASSERT_TRUE(retrying && competing);
    retrying->put(KeySchema::makeRelationalKey(
                      "unique_compete", "loser"),
                  entity("loser", "old").serialize());
    ASSERT_TRUE(index_->put(
        "unique_compete", entity("staged-winner", "same"), *retrying).ok);

    const auto competing_status = index_->put(
        "unique_compete", entity("staged-loser", "same"), *competing);
    EXPECT_FALSE(competing_status.ok);
    EXPECT_EQ(competing_status.outcome,
              SecondaryIndexManager::Status::Outcome::Failure);
    EXPECT_FALSE(competing->commit());
    competing->rollback();

    ASSERT_TRUE(retrying->commit());
    const auto duplicate = index_->put(
        "unique_compete", entity("later", "same"));
    EXPECT_FALSE(duplicate.ok);
    EXPECT_NE(duplicate.message.find("constraint violation"),
              std::string::npos);
}

TEST_F(IndexScanErrorContractTest,
       RangeAndAnchoredRangeDiscardPartialResultsOnFaults) {
    makeRangeData();
    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(index_->hasRangeIndex("range", "value"));
        },
        [this] {
            auto [status, results] = index_->scanKeysRange(
                "range", "value", std::nullopt, std::nullopt,
                true, true, 100, false);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] = index_->scanKeysRange(
                "range", "value", std::nullopt, std::nullopt,
                true, true, 100, false);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    reopen();
    ASSERT_TRUE(index_->hasRangeIndex("range", "value"));
    const std::optional<std::pair<std::string, std::string>> anchor{
        std::pair{std::string("v0"), longPk("range", 0)}};
    control_->resetTrigger();
    control_->failNow();
    auto [creation_status, creation_results] =
        index_->scanKeysRangeAnchored(
            "range", "value", std::nullopt, std::nullopt,
            true, true, 100, false, anchor);
    expectTypedIteratorFailure(creation_status, creation_results.size());

    control_->resetTrigger();
    control_->failAfterEntries(1);
    auto [mid_status, mid_results] =
        index_->scanKeysRangeAnchored(
            "range", "value", std::nullopt, std::nullopt,
            true, true, 100, false, anchor);
    expectTypedIteratorFailure(mid_status, mid_results.size());

    control_->disarm();
    reopen();
    auto [status, results] = index_->scanKeysRangeAnchored(
        "range", "value", std::nullopt, std::nullopt,
        true, true, 100, false, anchor);
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_FALSE(results.empty());
}

TEST_F(IndexScanErrorContractTest,
       GeoBoxAndRadiusDiscardPartialResultsOnFaults) {
    ASSERT_TRUE(index_->createGeoIndex("geo", "location").ok);
    publishAndReopen();
    ASSERT_TRUE(index_->hasGeoIndex("geo", "location"));
    for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
        ASSERT_TRUE(index_->put(
            "geo", entity(longPk("geo", ordinal))).ok);
    }
    db_->flush();

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(index_->hasGeoIndex("geo", "location"));
        },
        [this] {
            auto [status, results] =
                index_->scanGeoBox("geo", "location",
                                   0.0, 90.0, 0.0, 90.0, 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                index_->scanGeoBox("geo", "location",
                                   0.0, 90.0, 0.0, 90.0, 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(index_->hasGeoIndex("geo", "location"));
        },
        [this] {
            auto [status, results] =
                index_->scanGeoRadius(
                    "geo", "location", 52.5, 13.4, 10.0, 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                index_->scanGeoRadius(
                    "geo", "location", 52.5, 13.4, 10.0, 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    control_->disarm();
    reopen();
    auto [status, results] =
        index_->scanGeoRadius("geo", "location", 52.5, 13.4, 10.0, 100);
    ASSERT_TRUE(status.ok);
    EXPECT_EQ(results.size(), 32u);
}

TEST_F(IndexScanErrorContractTest,
       FulltextAndStandaloneInvertedDiscardPartialResultsOnFaults) {
    ASSERT_TRUE(index_->createFulltextIndex("fulltext", "text").ok);
    ASSERT_TRUE(inverted_->create("inverted", "text").ok);
    publishAndReopen();
    ASSERT_TRUE(index_->hasFulltextIndex("fulltext", "text"));
    ASSERT_TRUE(inverted_->exists("inverted", "text"));

    for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
        const auto fulltext_pk = longPk("fulltext", ordinal);
        ASSERT_TRUE(index_->put(
            "fulltext", entity(fulltext_pk)).ok);
        const auto inverted_pk = longPk("inverted", ordinal);
        ASSERT_TRUE(inverted_->index(
            "inverted", "text", inverted_pk,
            "needle repeated phrase").ok);
    }
    db_->flush();

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(index_->hasFulltextIndex("fulltext", "text"));
        },
        [this] {
            auto [status, results] =
                index_->scanFulltextWithScores(
                    "fulltext", "text", "needle", 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                index_->scanFulltextWithScores(
                    "fulltext", "text", "needle", 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(inverted_->exists("inverted", "text"));
        },
        [this] {
            auto [status, results] =
                inverted_->search("inverted", "text", "needle", 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                inverted_->search("inverted", "text", "needle", 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(index_->hasFulltextIndex("fulltext", "text"));
        },
        [this] {
            auto [status, results] =
                index_->scanFulltextPhrase(
                    "fulltext", "text", "needle repeated", 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                index_->scanFulltextPhrase(
                    "fulltext", "text", "needle repeated", 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(index_->hasFulltextIndex("fulltext", "text"));
        },
        [this] {
            auto [status, results] =
                index_->scanFulltextFuzzy(
                    "fulltext", "text", "needlz", 1, 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                index_->scanFulltextFuzzy(
                    "fulltext", "text", "needlz", 1, 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(inverted_->exists("inverted", "text"));
        },
        [this] {
            auto [status, results] =
                inverted_->searchPhrase(
                    "inverted", "text", "needle repeated", 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                inverted_->searchPhrase(
                    "inverted", "text", "needle repeated", 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    forBothFaultPositions(
        [this] {
            ASSERT_TRUE(inverted_->exists("inverted", "text"));
        },
        [this] {
            auto [status, results] =
                inverted_->searchFuzzy(
                    "inverted", "text", "needlz", 1, 100);
            expectTypedIteratorFailure(status, results.size());
        },
        [this] {
            reopen();
            auto [status, results] =
                inverted_->searchFuzzy(
                    "inverted", "text", "needlz", 1, 100);
            ASSERT_TRUE(status.ok);
            EXPECT_EQ(results.size(), 32u);
        });

    control_->disarm();
    reopen();
    auto [secondary_status, secondary_results] =
        index_->scanFulltextWithScores(
            "fulltext", "text", "needle", 100);
    ASSERT_TRUE(secondary_status.ok);
    EXPECT_EQ(secondary_results.size(), 32u);
    auto [inverted_status, inverted_results] =
        inverted_->search("inverted", "text", "needle", 100);
    ASSERT_TRUE(inverted_status.ok);
    EXPECT_EQ(inverted_results.size(), 32u);
}

TEST_F(IndexScanErrorContractTest,
       IndexManagerConsumerPreservesStorageFailureIdentity) {
    ASSERT_TRUE(index_->createIndex("consumer", "value").ok);
    publishAndReopen();
    ASSERT_TRUE(index_->hasIndex("consumer", "value"));
    for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
        ASSERT_TRUE(index_->put(
            "consumer", entity(longPk("consumer", ordinal))).ok);
    }
    db_->flush();

    auto db_owner = std::shared_ptr<RocksDBWrapper>(
        db_.get(), [](RocksDBWrapper*) {});
    IndexManager manager;
    manager.setRocksDB(std::move(db_owner));

    control_->failNow();
    auto result =
        manager.lookupSecondaryIndex("consumer", "value", "s:match");
    control_->disarm();
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code(),
              errors::ErrorCode::ERR_STORAGE_IO_ERROR);
    EXPECT_NE(result.error().context().find(
                  "deterministic index iterator fault"),
              std::string::npos);

    publishAndReopen();
    auto [status, keys] =
        index_->scanKeysEqual("consumer", "value", "s:match");
    ASSERT_TRUE(status.ok);
    EXPECT_EQ(keys.size(), 32u);
}

TEST_F(IndexScanErrorContractTest,
       SecondaryIndexAdapterConsumersPreserveTypedErrors) {
    auto db_owner = std::shared_ptr<RocksDBWrapper>(
        db_.get(), [](RocksDBWrapper*) {});
    IndexManager manager;
    manager.setRocksDB(std::move(db_owner));

    auto lookup_adapter_result =
        manager.createSecondaryIndex("adapter_lookup", "value");
    ASSERT_TRUE(lookup_adapter_result)
        << lookup_adapter_result.error().message();
    auto* lookup_adapter = *lookup_adapter_result;
    const std::string range_config = "range";
    auto range_adapter_result =
        manager.createSecondaryIndex(
            "adapter_range", "value", range_config);
    ASSERT_TRUE(range_adapter_result)
        << range_adapter_result.error().message();
    auto* range_adapter = *range_adapter_result;

    for (std::size_t ordinal = 0; ordinal < 32; ++ordinal) {
        ASSERT_TRUE(index_->put(
            "adapter_lookup",
            entity(longPk("adapter-lookup", ordinal))).ok);
        ASSERT_TRUE(index_->put(
            "adapter_range",
            entity(longPk("adapter-range", ordinal),
                   "v" + std::to_string(ordinal / 4))).ok);
    }
    db_->flush();

    for (const bool lookup : {true, false}) {
        SCOPED_TRACE(lookup ? "lookup" : "rangeScan");
        control_->resetTrigger();
        control_->failNow();
        auto result = lookup
            ? lookup_adapter->lookup("match")
            : range_adapter->rangeScan("v0", "v9");
        control_->disarm();
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code(),
                  errors::ErrorCode::ERR_STORAGE_IO_ERROR);
        EXPECT_NE(result.error().context().find(
                      "deterministic index iterator fault"),
                  std::string::npos);
        EXPECT_TRUE(control_->wasTriggered());
    }

    reopen();
    auto [lookup_status, lookup_keys] =
        index_->scanKeysEqual("adapter_lookup", "value", "s:match");
    ASSERT_TRUE(lookup_status.ok);
    EXPECT_EQ(lookup_keys.size(), 32u);
    auto [range_status, range_keys] = index_->scanKeysRange(
        "adapter_range", "value", "v0", "v9", true, false);
    ASSERT_TRUE(range_status.ok);
    EXPECT_EQ(range_keys.size(), 32u);
}

}  // namespace
}  // namespace themis
