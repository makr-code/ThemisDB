#include <gtest/gtest.h>
#include <stdexcept>

#include "index/ann_index.h"
#include "index/vector_index.h"
#include "index/detail/vector_ownership_schema.h"
#include "query/request_context.h"
#include "security/encryption.h"
#include "security/mock_key_provider.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/logger.h"

#include <spdlog/sinks/ostream_sink.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <vector>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/utilities/transaction_db.h>

#ifdef THEMIS_HNSW_ENABLED
#include <hnswlib/hnswlib.h>
#endif

namespace {

using namespace themis;

BaseEntity vectorEntity(const char* pk, const std::vector<float>& values,
                        const char* field = "embedding") {
    BaseEntity result(pk);
    result.setField(field, values);
    result.setField("title", std::string("metadata"));
    return result;
}

#ifdef THEMIS_HNSW_ENABLED
// Construct the real old multi-file format using hnswlib, not the manager's
// now-rejected save path. These files deliberately have no generation binding.
void writeUnboundHnswSnapshot(const std::filesystem::path& directory,
                              const std::string& metric, bool encrypted,
                              const std::shared_ptr<FieldEncryption>& encryption) {
    std::filesystem::create_directories(directory);
    std::unique_ptr<hnswlib::SpaceInterface<float>> space;
    if (metric == "L2") space = std::make_unique<hnswlib::L2Space>(3);
    else space = std::make_unique<hnswlib::InnerProductSpace>(3);
    hnswlib::HierarchicalNSW<float> graph(space.get(), 10, 16, 200);
    const std::vector<float> value{1, 0, 0};
    graph.addPoint(value.data(), 0);
    const auto binary = directory / "index.bin";
    graph.saveIndex(binary.string());
    {
        std::ofstream meta(directory / "meta.txt", std::ios::binary);
        meta << "docs\n3\n" << metric << "\n64\n16\n200\n"
             << (encrypted ? "encrypted" : "plaintext") << "\n";
        if (!meta) throw std::runtime_error("cannot write test metadata");
    }
    {
        std::ofstream labels(directory / "labels.txt", std::ios::binary);
        labels << "one\n";
        if (!labels) throw std::runtime_error("cannot write test labels");
    }
    if (encrypted) {
        std::ifstream in(binary, std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
        if (!in.eof() && in.fail()) throw std::runtime_error("cannot read test graph");
        EncryptedField<std::vector<uint8_t>>::setFieldEncryption(encryption);
        struct Reset {
            ~Reset() { EncryptedField<std::vector<uint8_t>>::setFieldEncryption(nullptr); }
        } reset;
        EncryptedField<std::vector<uint8_t>> field;
        field.encrypt(bytes, "vector_embeddings");
        std::ofstream out(directory / "index.bin.encrypted", std::ios::binary);
        out << field.toBase64();
        if (!out) throw std::runtime_error("cannot write encrypted test graph");
        std::filesystem::remove(binary);
    }
}
#endif

// Failure injection is confined to this test key provider; encryption and
// storage use the real production implementations.
class FailSecondKeyLookup : public MockKeyProvider {
public:
    std::vector<uint8_t> getKey(const std::string& id) override {
        if (++lookups == 2) throw std::runtime_error("injected key lookup failure");
        return MockKeyProvider::getKey(id);
    }
    size_t lookups = 0;
};

class CloseDbOnKeyLookup : public MockKeyProvider {
public:
    explicit CloseDbOnKeyLookup(RocksDBWrapper& database) : db(database) {}
    std::vector<uint8_t> getKey(const std::string& id) override {
        auto key = MockKeyProvider::getKey(id);
        db.close();
        return key;
    }
private:
    RocksDBWrapper& db;
};

class BlockingKeyLookup : public MockKeyProvider {
public:
    BlockingKeyLookup() : resume(resumePromise.get_future().share()) {}
    std::vector<uint8_t> getKey(const std::string& id) override {
        auto key = MockKeyProvider::getKey(id);
        entered.set_value();
        resume.wait();
        return key;
    }
    std::promise<void> entered;
    std::promise<void> resumePromise;
private:
    std::shared_future<void> resume;
};

class VectorBatchEncryption : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        const auto parent = std::filesystem::temp_directory_path();
        const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 128; ++attempt) {
            const auto candidate = parent / ("themis-vector-batch-encryption-" +
                std::to_string(seed) + "-" +
                std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                path = candidate;
                break;
            }
            ASSERT_TRUE(!error || error == std::errc::file_exists) << error.message();
        }
        ASSERT_FALSE(path.empty()) << "Could not create an exclusive test directory";
        auto keys = std::make_shared<MockKeyProvider>();
        keys->createKey("vector_embeddings", 1);
        encryption = std::make_shared<FieldEncryption>(keys);
        EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
        RocksDBWrapper::Config config;
        config.db_path = path.string();
        db = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db->open());
        index = std::make_unique<VectorIndexManager>(*db);
        ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::L2).ok);
        index->setVectorEncryptionEnabled(true);
        ASSERT_TRUE(index->isVectorEncryptionEnabled());
    }

    void TearDown() override {
        index.reset();
        if (db) db->close();
        db.reset();
        EncryptedField<std::vector<float>>::setFieldEncryption(nullptr);
        if (!path.empty()) {
            std::error_code error;
            std::filesystem::remove_all(path, error);
            EXPECT_FALSE(error) << error.message();
        }
    }

    std::optional<std::vector<uint8_t>> stored(const char* pk) {
        return db->get(KeySchema::makeVectorKey("docs", pk));
    }

    void expectEncrypted(const char* pk, const char* field,
                         const std::vector<float>& expected) {
        auto bytes = stored(pk);
        ASSERT_TRUE(bytes);
        auto entity = BaseEntity::deserialize(pk, *bytes);
        EXPECT_FALSE(entity.hasField(field));
        EXPECT_FALSE(entity.hasField("embedding_q"));
        EXPECT_EQ(entity.getFieldString("title"), "metadata");
        auto encoded = entity.getFieldAsString("embedding_encrypted");
        ASSERT_TRUE(encoded);
        auto encrypted = EncryptedField<std::vector<float>>::fromBase64(*encoded);
        EXPECT_EQ(encrypted.decrypt(), expected);
    }

    std::filesystem::path path;
    std::shared_ptr<FieldEncryption> encryption;
    std::unique_ptr<RocksDBWrapper> db;
    std::unique_ptr<VectorIndexManager> index;
};

TEST_F(VectorBatchEncryption, CheckedStorageReadsDistinguishMissingErrorsAndCommits) {
    const std::string key("binary\0key", 10);
    auto missing = db->get(key);
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing.value());
    const std::vector<uint8_t> initial{0, 1, 255};
    ASSERT_TRUE(db->put(key, initial));
    auto present = db->get(key);
    ASSERT_TRUE(present);
    ASSERT_TRUE(present.value());
    EXPECT_EQ(*present.value(), initial);
    {
        auto transaction = db->beginTransaction();
        ASSERT_TRUE(transaction->isActive());
        ASSERT_TRUE(transaction->put(key, {9, 8}));
        auto staged = db->get(key);
        ASSERT_TRUE(staged);
        EXPECT_EQ(staged.value(), initial);
        ASSERT_TRUE(transaction->commit());
    }
    auto committed = db->get(key);
    ASSERT_TRUE(committed);
    EXPECT_EQ(committed.value(), (std::vector<uint8_t>{9, 8}));
    db->close();
    EXPECT_FALSE(db->get(key));
    ASSERT_TRUE(db->open());
}

TEST_F(VectorBatchEncryption, CheckedStorageReadsCanRaceWithClose) {
    ASSERT_TRUE(db->put("read-close", std::vector<uint8_t>{1, 2, 3}));
    std::atomic<bool> stop{false};
    std::atomic<bool> invalid{false};
    std::promise<void> started;
    auto ready = started.get_future();
    auto reader = std::async(std::launch::async, [&] {
        started.set_value();
        while (!stop.load()) {
            auto result = db->get("read-close");
            if (result && result.value() != std::vector<uint8_t>{1, 2, 3}) {
                invalid.store(true);
            }
        }
    });
    ready.wait();
    db->close();
    stop.store(true);
    reader.get();
    EXPECT_FALSE(invalid.load());
    EXPECT_FALSE(db->get("read-close"));
    ASSERT_TRUE(db->open());
}

TEST_F(VectorBatchEncryption, SnapshotIteratorExcludesPreparedWrites) {
    for (const auto policy : {RocksDBWrapper::Config::WritePolicy::WritePrepared,
                              RocksDBWrapper::Config::WritePolicy::WriteUnprepared}) {
        SCOPED_TRACE(static_cast<int>(policy));
        const auto subdir = path / ("policy-" + std::to_string(static_cast<int>(policy)));
        ASSERT_TRUE(std::filesystem::create_directory(subdir));
        RocksDBWrapper::Config config;
        config.db_path = subdir.string();
        config.write_policy = policy;
        RocksDBWrapper database(config);
        ASSERT_TRUE(database.open());
        ASSERT_TRUE(database.put("existing", std::string_view("old")));

        rocksdb::WriteOptions writeOptions;
        rocksdb::TransactionOptions txnOptions;
        txnOptions.skip_prepare = false;
        std::unique_ptr<rocksdb::Transaction> transaction(
            database.getRawDB()->BeginTransaction(writeOptions, txnOptions));
        ASSERT_TRUE(transaction);
        auto status = transaction->SetName("snapshot-prepared-test");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Put("existing", "new");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Put("inserted", "new");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Prepare();
        ASSERT_TRUE(status.ok()) << status.ToString();

        auto currentResult = database.newSafeIterator();
        ASSERT_TRUE(currentResult);
        auto current = std::move(currentResult.value());
        current.Seek("existing");
        ASSERT_TRUE(current.Valid());
        EXPECT_EQ(current.key(), "existing");
        EXPECT_EQ(current.value(), "old");
        current.Seek("inserted");
        EXPECT_TRUE(!current.Valid() || current.key() != "inserted");
        EXPECT_TRUE(current.statusMessage().empty()) << current.statusMessage();
        auto rawResult = database.newIterator();
        ASSERT_TRUE(rawResult);
        auto raw = std::move(rawResult.value());
        raw->Seek("existing");
        ASSERT_TRUE(raw->Valid());
        EXPECT_EQ(raw->value().ToString(), "old");
        raw->Seek("inserted");
        EXPECT_TRUE(!raw->Valid() || raw->key().ToString() != "inserted");
        EXPECT_TRUE(raw->status().ok()) << raw->status().ToString();
        auto asyncResult = database.newAsyncIterator();
        ASSERT_TRUE(asyncResult);
        auto asyncIterator = std::move(asyncResult.value());
        asyncIterator->Seek("existing");
        ASSERT_TRUE(asyncIterator->Valid());
        EXPECT_EQ(asyncIterator->value().ToString(), "old");
        asyncIterator->Seek("inserted");
        EXPECT_TRUE(!asyncIterator->Valid() || asyncIterator->key().ToString() != "inserted");
        EXPECT_TRUE(asyncIterator->status().ok()) << asyncIterator->status().ToString();

        for (int scan = 0; scan < 4; ++scan) {
            SCOPED_TRACE(scan);
            std::vector<std::pair<std::string, std::string>> entries;
            auto collect = [&](std::string_view key, std::string_view value) {
                entries.emplace_back(key, value);
                return true;
            };
            if (scan == 0) database.scanPrefix("e", collect);
            else if (scan == 1) database.scanRange("", "z", collect);
            else if (scan == 2) database.iterateRange("", "z", collect);
            else database.scanAll(collect);
            const std::vector<std::pair<std::string, std::string>> expected{{"existing", "old"}};
            EXPECT_EQ(entries, expected);
        }

        auto snapshotResult = database.createSnapshot();
        ASSERT_TRUE(snapshotResult);
        auto snapshot = std::move(snapshotResult.value());
        auto iteratorResult = database.newSafeIterator(snapshot);
        ASSERT_TRUE(iteratorResult);
        auto iterator = std::move(iteratorResult.value());
        const auto checkOldSnapshot = [&] {
            iterator.Seek("existing");
            EXPECT_TRUE(iterator.Valid());
            if (iterator.Valid()) {
                EXPECT_EQ(iterator.key(), "existing");
                EXPECT_EQ(iterator.value(), "old");
            }
            iterator.Seek("inserted");
            EXPECT_TRUE(!iterator.Valid() || iterator.key() != "inserted");
            EXPECT_TRUE(iterator.statusMessage().empty()) << iterator.statusMessage();
        };
        checkOldSnapshot();
        status = transaction->Commit();
        ASSERT_TRUE(status.ok()) << status.ToString();
        checkOldSnapshot();
        current.Seek("existing");
        ASSERT_TRUE(current.Valid());
        EXPECT_EQ(current.value(), "old");
        auto latestResult = database.newSafeIterator();
        ASSERT_TRUE(latestResult);
        auto latest = std::move(latestResult.value());
        latest.Seek("existing");
        ASSERT_TRUE(latest.Valid());
        EXPECT_EQ(latest.value(), "new");
        latest.Seek("inserted");
        ASSERT_TRUE(latest.Valid());
        EXPECT_EQ(latest.value(), "new");
        EXPECT_TRUE(latest.statusMessage().empty()) << latest.statusMessage();

        std::unique_ptr<rocksdb::Transaction> rollback(
            database.getRawDB()->BeginTransaction(writeOptions, txnOptions));
        ASSERT_TRUE(rollback);
        status = rollback->SetName("snapshot-rollback-test");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = rollback->Delete("existing");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = rollback->Put("rolled-back", "hidden");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = rollback->Prepare();
        ASSERT_TRUE(status.ok()) << status.ToString();
        auto beforeRollbackResult = database.newSafeIterator();
        ASSERT_TRUE(beforeRollbackResult);
        auto beforeRollback = std::move(beforeRollbackResult.value());
        beforeRollback.Seek("existing");
        ASSERT_TRUE(beforeRollback.Valid());
        EXPECT_EQ(beforeRollback.value(), "new");
        beforeRollback.Seek("rolled-back");
        EXPECT_TRUE(!beforeRollback.Valid() || beforeRollback.key() != "rolled-back");
        EXPECT_TRUE(beforeRollback.statusMessage().empty()) << beforeRollback.statusMessage();
        status = rollback->Rollback();
        ASSERT_TRUE(status.ok()) << status.ToString();
        auto afterRollbackResult = database.newSafeIterator();
        ASSERT_TRUE(afterRollbackResult);
        auto afterRollback = std::move(afterRollbackResult.value());
        afterRollback.Seek("existing");
        ASSERT_TRUE(afterRollback.Valid());
        EXPECT_EQ(afterRollback.value(), "new");
        afterRollback.Seek("rolled-back");
        EXPECT_TRUE(!afterRollback.Valid() || afterRollback.key() != "rolled-back");
        EXPECT_TRUE(afterRollback.statusMessage().empty()) << afterRollback.statusMessage();
    }
}

TEST_F(VectorBatchEncryption, SafeIteratorKeepsDatabaseOpenUntilDestroyed) {
    const auto subdir = path / "iterator-close";
    ASSERT_TRUE(std::filesystem::create_directory(subdir));
    RocksDBWrapper::Config config;
    config.db_path = subdir.string();
    RocksDBWrapper database(config);
    ASSERT_TRUE(database.open());
    ASSERT_TRUE(database.put("key", std::string_view("value")));
    auto result = database.newSafeIterator();
    ASSERT_TRUE(result);
    std::optional<RocksDBWrapper::SafeIterator> iterator(std::move(result.value()));
    iterator->Seek("key");
    ASSERT_TRUE(iterator->Valid());

    std::promise<void> started;
    auto ready = started.get_future();
    auto closing = std::async(std::launch::async, [&] {
        started.set_value();
        database.close();
    });
    ready.wait();
    const auto whileLive = closing.wait_for(std::chrono::milliseconds(100));
    iterator.reset();
    closing.get();
    EXPECT_EQ(whileLive, std::future_status::timeout);
}

TEST_F(VectorBatchEncryption, MultiReadsExcludePreparedWrites) {
    for (const auto policy : {RocksDBWrapper::Config::WritePolicy::WritePrepared,
                              RocksDBWrapper::Config::WritePolicy::WriteUnprepared}) {
        SCOPED_TRACE(static_cast<int>(policy));
        const auto subdir = path / ("multiread-" + std::to_string(static_cast<int>(policy)));
        ASSERT_TRUE(std::filesystem::create_directory(subdir));
        RocksDBWrapper::Config config;
        config.db_path = subdir.string();
        config.write_policy = policy;
        config.blob_streaming_threshold_bytes = 1;
        config.blob_chunk_size_bytes = 2;
        RocksDBWrapper database(config);
        ASSERT_TRUE(database.open());
        ASSERT_TRUE(database.put("existing", std::string_view("old")));
        ASSERT_TRUE(database.putBlob("blob", {'a', 'b', 'c', 'd'}));

        rocksdb::WriteOptions writeOptions;
        rocksdb::TransactionOptions txnOptions;
        txnOptions.skip_prepare = false;
        std::unique_ptr<rocksdb::Transaction> transaction(
            database.getRawDB()->BeginTransaction(writeOptions, txnOptions));
        ASSERT_TRUE(transaction);
        auto status = transaction->SetName("multiread-prepared-test");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Put("existing", "new");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Put("inserted", "new");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Put("__tmbs_c__:blob:000000", "xy");
        ASSERT_TRUE(status.ok()) << status.ToString();
        status = transaction->Prepare();
        ASSERT_TRUE(status.ok()) << status.ToString();

        const std::vector<std::string> keys{"existing", "inserted", "missing"};
        const auto expectMultiGet =
            [&keys](const RocksDBWrapper::MultiReadResult& read,
                    const std::vector<std::optional<std::vector<uint8_t>>>& expected) {
                ASSERT_TRUE(read);
                ASSERT_EQ(read.value().size(), keys.size());
                ASSERT_EQ(read.value().size(), expected.size());
                for (size_t i = 0; i < expected.size(); ++i) {
                    ASSERT_TRUE(read.value()[i]);
                    EXPECT_EQ(read.value()[i].value(), expected[i]);
                }
            };
        const std::vector<std::optional<std::vector<uint8_t>>> before{
            std::vector<uint8_t>{'o', 'l', 'd'}, std::nullopt, std::nullopt};
        expectMultiGet(database.multiGet(keys), before);
        expectMultiGet(database.multiGetWithAsyncIO(keys), before);
        auto blob = database.getBlob("blob");
        ASSERT_TRUE(blob);
        EXPECT_EQ(blob.value(), std::optional<std::vector<uint8_t>>(
            std::vector<uint8_t>{'a', 'b', 'c', 'd'}));

        status = transaction->Commit();
        ASSERT_TRUE(status.ok()) << status.ToString();
        const std::vector<std::optional<std::vector<uint8_t>>> after{
            std::vector<uint8_t>{'n', 'e', 'w'}, std::vector<uint8_t>{'n', 'e', 'w'},
            std::nullopt};
        expectMultiGet(database.multiGet(keys), after);
        expectMultiGet(database.multiGetWithAsyncIO(keys), after);
        blob = database.getBlob("blob");
        ASSERT_TRUE(blob);
        EXPECT_EQ(blob.value(), std::optional<std::vector<uint8_t>>(
            std::vector<uint8_t>{'x', 'y', 'c', 'd'}));
    }
}

TEST_F(VectorBatchEncryption, BlobReadsDoNotMixConcurrentVersions) {
    const auto subdir = path / "blob-snapshot";
    ASSERT_TRUE(std::filesystem::create_directory(subdir));
    RocksDBWrapper::Config config;
    config.db_path = subdir.string();
    config.blob_streaming_threshold_bytes = 1;
    config.blob_chunk_size_bytes = 16;
    config.blob_streaming_threads = 1;
    RocksDBWrapper database(config);
    ASSERT_TRUE(database.open());
    const std::vector<uint8_t> first(512, 'a');
    const std::vector<uint8_t> second(1024, 'b');
    ASSERT_TRUE(database.putBlob("blob", first));
    ASSERT_TRUE(database.put("plain", std::string_view("plain")));
    auto plain = database.getBlob("plain");
    ASSERT_TRUE(plain);
    EXPECT_EQ(plain.value(), std::optional<std::vector<uint8_t>>(
        std::vector<uint8_t>{'p', 'l', 'a', 'i', 'n'}));
    auto missing = database.getBlob("missing");
    ASSERT_TRUE(missing);
    EXPECT_FALSE(missing.value());
    ASSERT_TRUE(database.put("broken", std::string_view("stale")));
    ASSERT_TRUE(database.put("__tmbs_m__:broken", std::string_view("invalid")));
    auto broken = database.getBlob("broken");
    ASSERT_FALSE(broken);
    EXPECT_EQ(broken.error().code(),
              themis::errors::ErrorCode::ERR_STORAGE_CORRUPTION);

    std::promise<void> started;
    auto ready = started.get_future();
    std::atomic<bool> writeFailed{false};
    auto writer = std::async(std::launch::async, [&] {
        started.set_value();
        for (int i = 0; i < 500; ++i) {
            if (!database.putBlob("blob", i % 2 == 0 ? second : first)) {
                writeFailed.store(true);
                break;
            }
        }
    });
    ready.wait();
    bool mixed = false;
    for (int i = 0; i < 500; ++i) {
        const auto value = database.getBlob("blob");
        if (!value || !value.value() ||
            (*value.value() != first && *value.value() != second)) {
            mixed = true;
            break;
        }
    }
    writer.get();
    EXPECT_FALSE(writeFailed.load());
    EXPECT_FALSE(mixed);
}

TEST_F(VectorBatchEncryption, ScannOwnedBatchAndUpdatesAreSearchableWithoutDuplicates) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.scann_num_leaves = 2;
    config.scann_leaves_to_search = 2;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-batch", 3, VectorIndexManager::Metric::L2).ok);
    ann.setVectorEncryptionEnabled(false);
    ASSERT_TRUE(ann.addBatch({vectorEntity("one", {1, 0, 0}),
                              vectorEntity("two", {0, 1, 0})}).ok);
    auto [firstStatus, first] = ann.searchKnn({1, 0, 0}, 3);
    ASSERT_TRUE(firstStatus.ok) << firstStatus.message;
    ASSERT_EQ(first.size(), 2u);
    EXPECT_EQ(first.front().pk, "one");

    ASSERT_TRUE(ann.updateBatch({vectorEntity("one", {0, 0, 1})}).ok);
    auto [updatedStatus, updated] = ann.searchKnn({0, 0, 1}, 3);
    ASSERT_TRUE(updatedStatus.ok) << updatedStatus.message;
    ASSERT_EQ(updated.size(), 2u);
    EXPECT_EQ(updated.front().pk, "one");
    EXPECT_FLOAT_EQ(updated.front().distance, 0.0f);
    EXPECT_NE(updated[0].pk, updated[1].pk);
    EXPECT_EQ(ann.getVectorCount(), 2u);
    ASSERT_TRUE(ann.addBatch({vectorEntity("one", {0, 0, 2}),
                              vectorEntity("one", {0, 0, 3})}).ok);
    auto [duplicateStatus, duplicate] = ann.searchKnn({0, 0, 3}, 3);
    ASSERT_TRUE(duplicateStatus.ok) << duplicateStatus.message;
    ASSERT_EQ(duplicate.size(), 2u);
    EXPECT_EQ(duplicate.front().pk, "one");
    EXPECT_FLOAT_EQ(duplicate.front().distance, 0.0f);
    EXPECT_NE(duplicate[0].pk, duplicate[1].pk);
}

TEST_F(VectorBatchEncryption, ScannRejectsUnsupportedBatchMetricsBeforeCommit) {
    for (const auto metric : {VectorIndexManager::Metric::COSINE,
                              VectorIndexManager::Metric::DOT}) {
        SCOPED_TRACE(static_cast<int>(metric));
        VectorIndexManager ann(*db);
        VectorIndexManager::AdvancedIndexConfig config;
        config.enabled = true;
        config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
        config.pq_m = 1;
        ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
        ASSERT_TRUE(ann.init("scann-unsupported", 3, metric).ok);
        ann.setVectorEncryptionEnabled(false);
        const auto status = ann.addBatch({vectorEntity("one", {1, 0, 0})});
        EXPECT_FALSE(status.ok);
        EXPECT_FALSE(db->get(KeySchema::makeVectorKey("scann-unsupported", "one")));
    }
}

TEST_F(VectorBatchEncryption, ScannRejectsInvalidTrainingConfiguration) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.scann_num_leaves = 0;
    EXPECT_FALSE(ann.setAdvancedIndexConfig(config).ok);
    config.scann_num_leaves = 1;
    config.scann_leaves_to_search = 0;
    EXPECT_FALSE(ann.setAdvancedIndexConfig(config).ok);
    config.scann_leaves_to_search = 1;
    config.pq_m = 0;
    EXPECT_FALSE(ann.setAdvancedIndexConfig(config).ok);
    config.pq_m = 1;
    config.pq_nbits = 9;
    EXPECT_FALSE(ann.setAdvancedIndexConfig(config).ok);
    config.pq_nbits = 8;
    EXPECT_TRUE(ann.setAdvancedIndexConfig(config).ok);
}

TEST_F(VectorBatchEncryption, ScannRejectsUnboundSnapshotsAndExistingStorage) {
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.pq_m = 1;
    const auto directory = path / "scann-unbound";
    ASSERT_TRUE(std::filesystem::create_directory(directory));
    const auto snapshot = directory / "ann_backend.bin";
    themis::index::ScaNNConfig snapshotConfig;
    snapshotConfig.num_leaves = 1;
    snapshotConfig.pq_num_subspaces = 1;
    themis::index::ScaNN snapshotIndex(snapshotConfig);
    const float value[] = {1, 0, 0};
    const int64_t label = 0;
    ASSERT_TRUE(snapshotIndex.build(value, &label, 1, 3));
    ASSERT_TRUE(snapshotIndex.save(snapshot.string()));

    VectorIndexManager rejected(*db);
    ASSERT_TRUE(rejected.setAdvancedIndexConfig(config).ok);
    const auto status = rejected.init("scann-unbound", 3, VectorIndexManager::Metric::L2,
                                      16, 200, 64, directory.string());
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(std::filesystem::exists(snapshot));
    EXPECT_FALSE(rejected.addEntity(vectorEntity("one", {1, 0, 0})).ok);
    EXPECT_FALSE(db->get(KeySchema::makeVectorKey("scann-unbound", "one")));

    VectorIndexManager writer(*db);
    ASSERT_TRUE(writer.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(writer.init("scann-stored", 3, VectorIndexManager::Metric::L2).ok);
    writer.setVectorEncryptionEnabled(false);
    ASSERT_TRUE(writer.addEntity(vectorEntity("one", {1, 0, 0})).ok);
    VectorIndexManager reopened(*db);
    ASSERT_TRUE(reopened.setAdvancedIndexConfig(config).ok);
    EXPECT_FALSE(reopened.init("scann-stored", 3, VectorIndexManager::Metric::L2).ok);
    const auto [searchStatus, results] = writer.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(searchStatus.ok) << searchStatus.message;
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].pk, "one");
}

TEST_F(VectorBatchEncryption, ScannRejectsUnsafeReindexWithoutChangingSearchResults) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-reindex", 3, VectorIndexManager::Metric::L2).ok);
    ann.setVectorEncryptionEnabled(false);
    ASSERT_TRUE(ann.addEntity(vectorEntity("one", {1, 0, 0})).ok);
    EXPECT_FALSE(ann.rebuildFromStorage().ok);
    EXPECT_FALSE(ann.incrementalReindex().first.ok);
    const auto [status, results] = ann.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].pk, "one");
}

TEST_F(VectorBatchEncryption, ScannDirectEncryptedWriteIsCommittedBeforeSearch) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-direct", 3, VectorIndexManager::Metric::L2).ok);
    ann.setVectorEncryptionEnabled(true);
    ASSERT_TRUE(ann.addEntity(vectorEntity("one", {1, 0, 0})).ok);
    EXPECT_TRUE(db->get(KeySchema::makeVectorKey("scann-direct", "one")));
    const auto [status, hits] = ann.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(hits.size(), 1);
    EXPECT_EQ(hits[0].pk, "one");
}

TEST_F(VectorBatchEncryption, ScannExternalWritesAreRejectedWithoutStaging) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-external", 3, VectorIndexManager::Metric::L2).ok);
    ann.setVectorEncryptionEnabled(false);
    ASSERT_TRUE(ann.addBatch({vectorEntity("old", {1, 0, 0})}).ok);
    const auto key = KeySchema::makeVectorKey("scann-external", "old");
    const auto before = db->get(key);
    ASSERT_TRUE(before);

    auto batch = db->createWriteBatch();
    EXPECT_FALSE(ann.updateEntity(vectorEntity("old", {0, 1, 0}), *batch).ok);
    EXPECT_FALSE(ann.removeByPk("old", *batch).ok);
    EXPECT_TRUE(batch->commit());
    EXPECT_EQ(db->get(key), before);
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    EXPECT_FALSE(ann.updateEntity(vectorEntity("old", {0, 0, 1}), *txn).ok);
    EXPECT_FALSE(ann.removeByPk("old", *txn).ok);
    EXPECT_TRUE(txn->commit());
    EXPECT_EQ(db->get(key), before);
    const auto [status, results] = ann.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1);
    EXPECT_EQ(results[0].pk, "old");
}

TEST_F(VectorBatchEncryption, ScannDirectAndBatchRemovalUpdateSearch) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.scann_num_leaves = 2;
    config.scann_leaves_to_search = 2;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-remove", 3, VectorIndexManager::Metric::L2).ok);
    ann.setVectorEncryptionEnabled(false);
    ASSERT_TRUE(ann.addBatch({vectorEntity("one", {1, 0, 0}),
                              vectorEntity("two", {0, 1, 0})}).ok);
    ASSERT_TRUE(ann.removeByPk("one").ok);
    auto [firstStatus, first] = ann.searchKnn({1, 0, 0}, 2);
    ASSERT_TRUE(firstStatus.ok) << firstStatus.message;
    ASSERT_EQ(first.size(), 1);
    EXPECT_EQ(first[0].pk, "two");
    EXPECT_EQ(ann.getVectorCount(), 1);
    ASSERT_TRUE(ann.removeBatch({"two", "two"}).ok);
    auto [secondStatus, second] = ann.searchKnn({0, 1, 0}, 2);
    ASSERT_TRUE(secondStatus.ok) << secondStatus.message;
    EXPECT_TRUE(second.empty());
    EXPECT_EQ(ann.getVectorCount(), 0);
    ASSERT_TRUE(ann.addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto [lastStatus, last] = ann.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(lastStatus.ok) << lastStatus.message;
    ASSERT_EQ(last.size(), 1);
    EXPECT_EQ(last[0].pk, "one");
}

TEST_F(VectorBatchEncryption, ScannRefusesDeletionWhenStoredLabelIsUnknown) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-unmapped", 3, VectorIndexManager::Metric::L2).ok);
    const auto key = KeySchema::makeVectorKey("scann-unmapped", "unknown");
    const auto original = vectorEntity("unknown", {1, 0, 0}).serialize();
    ASSERT_TRUE(db->put(key, original));
    EXPECT_FALSE(ann.removeByPk("unknown").ok);
    EXPECT_FALSE(ann.removeBatch({"unknown"}).ok);
    EXPECT_EQ(db->get(key), original);
}

TEST_F(VectorBatchEncryption, ScannShutdownReportsUnsavedBufferedVectors) {
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.scann_num_leaves = 1;
    config.scann_leaves_to_search = 1;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    const auto snapshot = path / "scann-snapshot";
    ASSERT_TRUE(ann.init("scann-shutdown", 3, VectorIndexManager::Metric::L2,
                         16, 200, 64, snapshot.string()).ok);
    ann.setVectorEncryptionEnabled(false);
    ASSERT_TRUE(ann.addEntity(vectorEntity("one", {1, 0, 0})).ok);

    const auto failed = ann.shutdown();
    EXPECT_FALSE(failed.ok);
    EXPECT_NE(failed.message.find("ANN"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(snapshot / "ann_backend.bin"));

    const auto [searchStatus, results] = ann.searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(searchStatus.ok) << searchStatus.message;
    ASSERT_EQ(results.size(), 1);
    ASSERT_TRUE(ann.shutdown().ok);
    EXPECT_TRUE(std::filesystem::exists(snapshot / "ann_backend.bin"));
}

TEST_F(VectorBatchEncryption, ScannFailedTrainingDisablesSearchAndSave) {
    const auto directory = path / "scann-failed-training";
    VectorIndexManager ann(*db);
    VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type = VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
    config.scann_num_leaves = 1;
    config.scann_leaves_to_search = 1;
    config.pq_m = 1;
    ASSERT_TRUE(ann.setAdvancedIndexConfig(config).ok);
    ASSERT_TRUE(ann.init("scann-failed-training", 3, VectorIndexManager::Metric::L2,
                         16, 200, 64, directory.string()).ok);
    ann.setVectorEncryptionEnabled(false);
    const auto huge = std::numeric_limits<float>::max();
    ASSERT_TRUE(ann.addBatch({vectorEntity("one", {huge, 0, 0}),
                              vectorEntity("two", {huge, 0, 0})}).ok);
    EXPECT_TRUE(db->get(KeySchema::makeVectorKey("scann-failed-training", "one")));
    const auto [status, results] = ann.searchKnn({1, 0, 0}, 1);
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(results.empty());
    EXPECT_FALSE(ann.getStatistics().first.ok);
    EXPECT_FALSE(ann.getVectorByPk("one"));
    EXPECT_FALSE(ann.addBatch({vectorEntity("three", {0, 1, 0})}).ok);
    EXPECT_FALSE(db->get(KeySchema::makeVectorKey("scann-failed-training", "three")));
    EXPECT_FALSE(ann.saveIndex((path / "unsafe-save").string()).ok);
    EXPECT_FALSE(ann.shutdown().ok);
    EXPECT_FALSE(std::filesystem::exists(directory / "ann_backend.bin"));
}

TEST_F(VectorBatchEncryption, EmptyWhitelistNeverReturnsUnrestrictedResults) {
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0}),
                                 vectorEntity("two", {0, 1, 0})}).ok);
    const std::vector<std::string> empty;
    for (bool encrypted : {true, false}) {
        index->setVectorEncryptionEnabled(encrypted);
        const auto [allStatus, all] = index->searchKnn({1, 0, 0}, 2);
        ASSERT_TRUE(allStatus.ok) << allStatus.message;
        ASSERT_FALSE(all.empty());
        const auto [status, hits] = index->searchKnn({1, 0, 0}, 2, &empty);
        ASSERT_TRUE(status.ok) << status.message;
        EXPECT_TRUE(hits.empty());
        const themis::query::RequestContext request;
        themis::query::StopReason reason = themis::query::StopReason::None;
        const auto [requestStatus, requestHits] =
            index->searchKnn({1, 0, 0}, 2, &empty, request, &reason);
        ASSERT_TRUE(requestStatus.ok) << requestStatus.message;
        EXPECT_TRUE(requestHits.empty());
        EXPECT_EQ(reason, themis::query::StopReason::None);
        const auto [invalidStatus, ignored] = index->searchKnn({1, 0}, 2, &empty);
        EXPECT_FALSE(invalidStatus.ok);
        const auto [radiusStatus, radius] = index->searchKnnRadius({1, 0, 0}, 100, 2, &empty);
        ASSERT_TRUE(radiusStatus.ok) << radiusStatus.message;
        EXPECT_TRUE(radius.empty());
    }
}

TEST_F(VectorBatchEncryption, RadiusLimitReturnsClosestWhitelistedVector) {
    ASSERT_TRUE(index->addBatch({vectorEntity("far", {3, 0, 0}),
                                 vectorEntity("middle", {2, 0, 0}),
                                 vectorEntity("near", {1, 0, 0})}).ok);
    const std::vector<std::string> whitelist{"far", "middle", "near"};
    const auto [status, hits] = index->searchKnnRadius({1, 0, 0}, 10, 1, &whitelist);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "near");
    const auto [twoStatus, two] = index->searchKnnRadius({1, 0, 0}, 10, 2, &whitelist);
    ASSERT_TRUE(twoStatus.ok) << twoStatus.message;
    ASSERT_EQ(two.size(), 2u);
    EXPECT_EQ(two[0].pk, "near");
    EXPECT_EQ(two[1].pk, "middle");
    const auto [unlimitedStatus, unlimited] = index->searchKnnRadius({1, 0, 0}, 10, 0, &whitelist);
    ASSERT_TRUE(unlimitedStatus.ok) << unlimitedStatus.message;
    ASSERT_EQ(unlimited.size(), 3u);
    EXPECT_EQ(unlimited[2].pk, "far");
}

#ifdef THEMIS_HNSW_ENABLED
TEST_F(VectorBatchEncryption, HnswGrowingWhitelistSearchDoesNotDuplicateCandidates) {
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addBatch({vectorEntity("outside", {0, 0, 0}),
                                 vectorEntity("first", {1, 0, 0}),
                                 vectorEntity("second", {2, 0, 0})}).ok);
    ASSERT_TRUE(index->setEfSearch(1).ok);
    const std::string config =
        R"({"encryption_enabled":false,"whitelist_initial_factor":1,"whitelist_min_candidates":1,"whitelist_max_attempts":4,"whitelist_growth_factor":2.0})";
    ASSERT_TRUE(db->put("config:vector", std::string_view(config)));
    const std::vector<std::string> whitelist{"first", "second"};
    const auto [status, hits] = index->searchKnn({0, 0, 0}, 2, &whitelist);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(hits.size(), 2u);
    EXPECT_EQ(hits[0].pk, "first");
    EXPECT_EQ(hits[1].pk, "second");
}
#endif

TEST_F(VectorBatchEncryption, EncryptsEntireBatchBeforeCommitAndSurvivesReopen) {
    // Explicit quantization must not take precedence over encryption.
    const std::string config = R"({"encryption_enabled":true,"quantization":"sq8"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(config.begin(), config.end())));
    ASSERT_TRUE(index->addBatch({vectorEntity("one:part", {1, 0, 0}),
                                 vectorEntity("two", {0, 1, 0})}).ok);
    expectEncrypted("one:part", "embedding", {1, 0, 0});
    expectEncrypted("two", "embedding", {0, 1, 0});

    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    expectEncrypted("one:part", "embedding", {1, 0, 0});
    expectEncrypted("two", "embedding", {0, 1, 0});
}

TEST_F(VectorBatchEncryption, RejectsCustomVectorFieldBeforeWrite) {
    const auto custom = vectorEntity("custom", {0, 0, 1}, "features");
    const auto batch_status = index->addBatch({custom}, "features");
    EXPECT_FALSE(batch_status.ok);
    EXPECT_NE(batch_status.message.find("only the embedding field"),
              std::string::npos);
    EXPECT_FALSE(stored("custom"));
    EXPECT_EQ(index->getVectorCount(), 0u);

    const auto direct_status = index->addEntity(custom, "features");
    EXPECT_FALSE(direct_status.ok);
    EXPECT_NE(direct_status.message.find("only the embedding field"),
              std::string::npos);
    EXPECT_FALSE(stored("custom"));
    EXPECT_EQ(index->getVectorCount(), 0u);
}

TEST_F(VectorBatchEncryption, EncryptionErrorDoesNotWriteOrPublishBatch) {
    EncryptedField<std::vector<float>>::setFieldEncryption(nullptr);
    const auto status = index->addBatch({vectorEntity("one", {1, 0, 0}),
                                         vectorEntity("two", {0, 1, 0})});
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("encryption failed"), std::string::npos);
    EXPECT_FALSE(stored("one"));
    EXPECT_FALSE(stored("two"));
    EXPECT_EQ(index->getVectorCount(), 0u);
}

TEST_F(VectorBatchEncryption, LaterEncryptionErrorDoesNotCommitEarlierCiphertext) {
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {0, 0, 1})}).ok);
    const auto original = stored("one");
    ASSERT_TRUE(original);
    auto keys = std::make_shared<FailSecondKeyLookup>();
    keys->createKey("vector_embeddings", 1);
    EncryptedField<std::vector<float>>::setFieldEncryption(
        std::make_shared<FieldEncryption>(keys));
    const auto status = index->addBatch({vectorEntity("one", {1, 0, 0}),
                                         vectorEntity("two", {0, 1, 0})});
    EXPECT_EQ(keys->lookups, 2u);
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(stored("one"), original);
    EXPECT_FALSE(stored("two"));
    EXPECT_EQ(index->getVectorCount(), 1u);
}

TEST_F(VectorBatchEncryption, CommitFailureDoesNotPublishBatch) {
    db->close();
    const auto status = index->addBatch({vectorEntity("one", {1, 0, 0})});
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(index->getVectorCount(), 0u);
    ASSERT_TRUE(db->open());
    EXPECT_FALSE(stored("one"));
}

TEST_F(VectorBatchEncryption, VectorCountWaitsForInFlightManagerWrite) {
    auto keys = std::make_shared<BlockingKeyLookup>();
    keys->createKey("vector_embeddings", 1);
    auto entered = keys->entered.get_future();
    EncryptedField<std::vector<float>>::setFieldEncryption(
        std::make_shared<FieldEncryption>(keys));
    auto writer = std::async(std::launch::async, [&] {
        return index->addEntity(vectorEntity("one", {1, 0, 0}));
    });
    if (entered.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
        keys->resumePromise.set_value();
        writer.wait();
        FAIL() << "write did not enter encryption";
    }
    std::promise<void> readerStarted;
    auto started = readerStarted.get_future();
    auto reader = std::async(std::launch::async, [&] {
        readerStarted.set_value();
        return index->getVectorCount();
    });
    started.wait();
    const bool returnedEarly =
        reader.wait_for(std::chrono::milliseconds(200)) == std::future_status::ready;
    keys->resumePromise.set_value();
    const auto status = writer.get();
    const auto count = reader.get();
    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
    EXPECT_FALSE(returnedEarly);
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(count, 1u);
    // The mutex makes the read race-free, not commit-aware.
    EXPECT_FALSE(stored("one"));
}

TEST_F(VectorBatchEncryption, UpdateEncryptsAndRetainsOldValuesOnEncryptionFailure) {
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0}),
                                vectorEntity("two", {0, 1, 0})}).ok);
    const auto one = stored("one");
    const auto two = stored("two");
    auto keys = std::make_shared<FailSecondKeyLookup>();
    keys->createKey("vector_embeddings", 1);
    EncryptedField<std::vector<float>>::setFieldEncryption(
        std::make_shared<FieldEncryption>(keys));
    EXPECT_FALSE(index->updateBatch({vectorEntity("one", {0, 0, 1}),
                                     vectorEntity("two", {1, 1, 0})}).ok);
    EXPECT_EQ(keys->lookups, 2u);
    EXPECT_EQ(stored("one"), one);
    EXPECT_EQ(stored("two"), two);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_EQ(index->getVectorByPk("two"), (std::vector<float>{0, 1, 0}));

    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
    ASSERT_TRUE(index->updateBatch({vectorEntity("one", {0, 0, 1}),
                                    vectorEntity("two", {1, 1, 0})}).ok);
    expectEncrypted("one", "embedding", {0, 0, 1});
    expectEncrypted("two", "embedding", {1, 1, 0});
}

TEST_F(VectorBatchEncryption, FailedOwnedCommitsDoNotChangeCacheOrStorage) {
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0}),
                                vectorEntity("two", {0, 1, 0})}).ok);
    const auto one = stored("one");
    const auto two = stored("two");
    db->close();
    EXPECT_FALSE(index->updateBatch({vectorEntity("one", {0, 0, 1})}).ok);
    EXPECT_FALSE(index->removeBatch({"one", "two"}).ok);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_EQ(index->getVectorByPk("two"), (std::vector<float>{0, 1, 0}));
    ASSERT_TRUE(db->open());
    EXPECT_EQ(stored("one"), one);
    EXPECT_EQ(stored("two"), two);
}

TEST_F(VectorBatchEncryption, PendingOwnedWriteRejectsOwnerChangeBeforeFlush) {
    const auto ownerA = themis::index::detail::encodeVectorOwnership({
        themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
        "tenant-a", "collection-a", "pending-owned"});
    const auto ownerB = themis::index::detail::encodeVectorOwnership({
        themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
        "tenant-a", "collection-b", "pending-owned"});
    ASSERT_TRUE(ownerA);
    ASSERT_TRUE(ownerB);

    auto first = vectorEntity("pending-owned", {1, 0, 0});
    first.setField("vector_ownership", *ownerA);
    const auto firstStatus = index->addEntity(first);
    ASSERT_TRUE(firstStatus.ok) << firstStatus.message;
    EXPECT_FALSE(stored("pending-owned"));

    auto changedOwner = vectorEntity("pending-owned", {0, 1, 0});
    changedOwner.setField("vector_ownership", *ownerB);
    const auto rejected = index->addEntity(changedOwner);
    EXPECT_FALSE(rejected.ok);
    EXPECT_NE(rejected.message.find("ownership guard"), std::string::npos);
    EXPECT_EQ(index->getVectorByPk("pending-owned"),
              (std::vector<float>{1, 0, 0}));
    EXPECT_FALSE(stored("pending-owned"));

    auto sameOwnerUpdate = vectorEntity("pending-owned", {0, 0, 1});
    sameOwnerUpdate.setField("vector_ownership", *ownerA);
    ASSERT_TRUE(index->updateEntity(sameOwnerUpdate).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    const auto committed = stored("pending-owned");
    ASSERT_TRUE(committed);
    const auto persisted = BaseEntity::deserialize("pending-owned", *committed);
    EXPECT_EQ(persisted.getFieldAsString("vector_ownership"), ownerA);
    expectEncrypted("pending-owned", "embedding", {0, 0, 1});
}

TEST_F(VectorBatchEncryption, PersistedOwnershipGuardRejectsCrossOwnerOverwriteAfterReopen) {
    const auto owner_a = themis::index::detail::encodeVectorOwnership({
        themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
        "tenant-a", "collection-a", "reopened-owned"});
    const auto owner_b = themis::index::detail::encodeVectorOwnership({
        themis::index::detail::VectorOwnership::kCurrentSchemaVersion,
        "tenant-a", "collection-b", "reopened-owned"});
    ASSERT_TRUE(owner_a);
    ASSERT_TRUE(owner_b);

    auto original = vectorEntity("reopened-owned", {1, 0, 0});
    original.setField("vector_ownership", *owner_a);
    ASSERT_TRUE(index->addEntity(original).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    const auto original_bytes = stored("reopened-owned");
    ASSERT_TRUE(original_bytes);

    index.reset();
    db->close();
    db.reset();

    RocksDBWrapper::Config config;
    config.db_path = path.string();
    db = std::make_unique<RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::L2).ok);
    index->setVectorEncryptionEnabled(true);

    auto changed_owner = vectorEntity("reopened-owned", {0, 1, 0});
    changed_owner.setField("vector_ownership", *owner_b);
    const auto rejected = index->addEntity(changed_owner);
    EXPECT_FALSE(rejected.ok);
    EXPECT_NE(rejected.message.find("ownership guard"), std::string::npos);
    EXPECT_EQ(stored("reopened-owned"), original_bytes);

    auto same_owner = vectorEntity("reopened-owned", {0, 0, 1});
    same_owner.setField("vector_ownership", *owner_a);
    ASSERT_TRUE(index->addEntity(same_owner).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    const auto updated_bytes = stored("reopened-owned");
    ASSERT_TRUE(updated_bytes);
    const auto updated = BaseEntity::deserialize("reopened-owned", *updated_bytes);
    EXPECT_EQ(updated.getFieldAsString("vector_ownership"), owner_a.value());
    expectEncrypted("reopened-owned", "embedding", {0, 0, 1});
}

TEST_F(VectorBatchEncryption, PendingDirectAddsCannotOverwriteOwnedUpdateOrRemoval) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    EXPECT_FALSE(stored("one"));
    ASSERT_TRUE(index->updateBatch({vectorEntity("one", {0, 1, 0})}).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {0, 1, 0});

    ASSERT_TRUE(index->addEntity(vectorEntity("two", {0, 0, 1})).ok);
    EXPECT_FALSE(stored("two"));
    ASSERT_TRUE(index->removeBatch({"two"}).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    EXPECT_FALSE(stored("two"));
    EXPECT_FALSE(index->getVectorByPk("two"));
}

TEST_F(VectorBatchEncryption, FailedPendingCommitIsRetainedForRetry) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    auto keys = std::make_shared<CloseDbOnKeyLookup>(*db);
    keys->createKey("vector_embeddings", 1);
    EncryptedField<std::vector<float>>::setFieldEncryption(std::make_shared<FieldEncryption>(keys));
    const auto update = index->updateBatch({vectorEntity("one", {0, 1, 0})});
    const auto remove = index->removeBatch({"one"});
    EXPECT_FALSE(update.ok);
    EXPECT_FALSE(remove.ok);
    EXPECT_NE(update.message.find("pending encrypted"), std::string::npos);
    EXPECT_NE(remove.message.find("pending encrypted"), std::string::npos);
    ASSERT_TRUE(db->open());
    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, PendingDirectAddCannotOverwriteLaterOwnedAddBatch) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    EXPECT_FALSE(stored("one"));
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {0, 1, 0})}).ok);
    expectEncrypted("one", "embedding", {0, 1, 0});
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {0, 1, 0});
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{0, 1, 0}));
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    expectEncrypted("one", "embedding", {0, 1, 0});
}

TEST_F(VectorBatchEncryption, AddBatchRetainsPendingDirectWriteWhenCommitFails) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    auto keys = std::make_shared<CloseDbOnKeyLookup>(*db);
    keys->createKey("vector_embeddings", 1);
    EncryptedField<std::vector<float>>::setFieldEncryption(std::make_shared<FieldEncryption>(keys));
    const auto status = index->addBatch({vectorEntity("one", {0, 1, 0})});
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("pending encrypted"), std::string::npos);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    ASSERT_TRUE(db->open());
    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
    EXPECT_FALSE(stored("one"));
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, RejectedAddBatchDoesNotFlushPendingWrite) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    EXPECT_FALSE(index->addBatch({vectorEntity("one", {1, 2})}).ok);
    EXPECT_FALSE(stored("one"));
    EncryptedField<std::vector<float>>::setFieldEncryption(nullptr);
    EXPECT_FALSE(index->addBatch({vectorEntity("one", {0, 1, 0})}).ok);
    EXPECT_FALSE(stored("one"));
    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, PendingEncryptedAddPrecedesUnencryptedBatch) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    index->setVectorEncryptionEnabled(false);
    ASSERT_FALSE(index->isVectorEncryptionEnabled());
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {0, 1, 0})}).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    auto bytes = stored("one");
    ASSERT_TRUE(bytes);
    auto entity = BaseEntity::deserialize("one", *bytes);
    EXPECT_FALSE(entity.hasField("embedding_encrypted"));
    EXPECT_EQ(entity.extractVector("embedding"), (std::vector<float>{0, 1, 0}));
}

TEST_F(VectorBatchEncryption, PendingEncryptedAddPrecedesUnencryptedDirectAdd) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {0, 1, 0})).ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    auto bytes = stored("one");
    ASSERT_TRUE(bytes);
    EXPECT_EQ(BaseEntity::deserialize("one", *bytes).extractVector("embedding"),
              (std::vector<float>{0, 1, 0}));
}

TEST_F(VectorBatchEncryption, PendingDirectAddCannotResurrectDirectRemoval) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    ASSERT_TRUE(index->removeByPk("one").ok);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    EXPECT_FALSE(stored("one"));
    EXPECT_FALSE(index->getVectorByPk("one"));
}

TEST_F(VectorBatchEncryption, PublicFlushReportsFailureAndRetainsPendingForRetry) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    ASSERT_TRUE(index->addEntity(vectorEntity("two", {0, 1, 0})).ok);
    EXPECT_FALSE(stored("one"));
    EXPECT_FALSE(stored("two"));
    db->close();
    for (int attempt = 0; attempt < 2; ++attempt) {
        EXPECT_THROW(index->flushEncryptedWrites(), std::runtime_error);
        EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
        EXPECT_EQ(index->getVectorByPk("two"), (std::vector<float>{0, 1, 0}));
    }
    ASSERT_TRUE(db->open());
    EXPECT_FALSE(stored("one"));
    EXPECT_FALSE(stored("two"));
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {1, 0, 0});
    expectEncrypted("two", "embedding", {0, 1, 0});
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_EQ(index->getVectorByPk("two"), (std::vector<float>{0, 1, 0}));
    EXPECT_NO_THROW(index->flushEncryptedWrites());
}

TEST_F(VectorBatchEncryption, FailedShutdownRetainsPendingForRetry) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    db->close();
    const auto status = index->shutdown();
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("pending encrypted"), std::string::npos);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    ASSERT_TRUE(db->open());
    EXPECT_FALSE(stored("one"));
    ASSERT_TRUE(index->shutdown().ok);
    expectEncrypted("one", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, SaveReportsFlushFailureBeforeCreatingFiles) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto snapshot = path.parent_path() / (path.filename().string() + "-snapshot");
    db->close();
    const auto status = index->saveIndex(snapshot.string());
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("pending encrypted"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(snapshot));
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    ASSERT_TRUE(db->open());
    EXPECT_FALSE(stored("one"));
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("one", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, DestructorReportsUnrecoverablePendingWrite) {
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    auto logger = utils::Logger::get();
    ASSERT_TRUE(logger);
    std::ostringstream output;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
    const auto old_level = logger->level();
    logger->set_level(spdlog::level::info);
    logger->sinks().push_back(sink);
    db->close();
    index.reset();
    logger->flush();
    auto& sinks = logger->sinks();
    sinks.erase(std::remove(sinks.begin(), sinks.end(), sink), sinks.end());
    logger->set_level(old_level);
    EXPECT_NE(output.str().find("pending writes, if any, are lost"), std::string::npos);
    ASSERT_TRUE(db->open());
    EXPECT_FALSE(stored("one"));
}

TEST_F(VectorBatchEncryption, ThresholdCommitFailureDoesNotQueueFailedWrite) {
    for (int i = 0; i < 255; ++i) {
        const auto pk = "pending-" + std::to_string(i);
        ASSERT_TRUE(index->addEntity(vectorEntity(pk.c_str(), {1, 0, 0})).ok);
    }
    EXPECT_EQ(index->getVectorCount(), 255u);
    auto keys = std::make_shared<CloseDbOnKeyLookup>(*db);
    keys->createKey("vector_embeddings", 1);
    EncryptedField<std::vector<float>>::setFieldEncryption(
        std::make_shared<FieldEncryption>(keys));
    const auto status = index->addEntity(vectorEntity("failed", {0, 1, 0}));
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(index->getVectorCount(), 255u);
    ASSERT_TRUE(db->open());
    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
    EXPECT_FALSE(stored("failed"));
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    EXPECT_FALSE(stored("failed"));
    EXPECT_EQ(index->getVectorCount(), 255u);
    expectEncrypted("pending-0", "embedding", {1, 0, 0});
    expectEncrypted("pending-254", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, ThresholdTriggerCommitFailureAfterPendingCommitCanBeRetried) {
    ASSERT_TRUE(index->addBatch({vectorEntity("existing", {1, 0, 0})}).ok);
    const auto oldStored = stored("existing");
    ASSERT_TRUE(oldStored);
    for (int i = 0; i < 255; ++i) {
        const auto pk = "pending-" + std::to_string(i);
        ASSERT_TRUE(index->addEntity(vectorEntity(pk.c_str(), {0, 0, 1})).ok);
    }
    EXPECT_FALSE(stored("pending-0"));
    EXPECT_EQ(index->getVectorByPk("existing"), (std::vector<float>{1, 0, 0}));

    // Lock only the triggering key. RocksDB can commit the unrelated pending
    // batch, but its following real WriteBatch commit must time out on this key.
    auto lock = db->beginTransaction();
    ASSERT_TRUE(lock->isActive());
    ASSERT_TRUE(lock->getForUpdate(KeySchema::makeVectorKey("docs", "existing")));
    const auto failed = index->addEntity(vectorEntity("existing", {0, 1, 0}));
    EXPECT_FALSE(failed.ok);
    EXPECT_NE(failed.message.find("Encrypted batch commit failed"), std::string::npos);
    EXPECT_EQ(index->getVectorByPk("existing"), (std::vector<float>{1, 0, 0}));
    EXPECT_EQ(stored("existing"), oldStored);
    for (int i = 0; i < 255; ++i) {
        const auto pk = "pending-" + std::to_string(i);
        expectEncrypted(pk.c_str(), "embedding", {0, 0, 1});
        EXPECT_EQ(index->getVectorByPk(pk), (std::vector<float>{0, 0, 1}));
    }
    EXPECT_EQ(index->getVectorCount(), 256u);

    // A fresh snapshot can lock a key created by the pending commit. Both
    // batches would now conflict if a flush tried to replay either one.
    auto pendingLock = db->beginTransaction();
    ASSERT_TRUE(pendingLock->isActive());
    ASSERT_TRUE(pendingLock->getForUpdate(KeySchema::makeVectorKey("docs", "pending-0")));
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    EXPECT_EQ(stored("existing"), oldStored);
    pendingLock->rollback();
    pendingLock.reset();
    lock->rollback();
    lock.reset();
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    EXPECT_EQ(stored("existing"), oldStored);

    // Retry is a fresh buffered write, and becomes durable only after flush.
    ASSERT_TRUE(index->addEntity(vectorEntity("existing", {0, 1, 0})).ok);
    EXPECT_EQ(index->getVectorByPk("existing"), (std::vector<float>{0, 1, 0}));
    EXPECT_EQ(stored("existing"), oldStored);
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("existing", "embedding", {0, 1, 0});
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    expectEncrypted("existing", "embedding", {0, 1, 0});
    expectEncrypted("pending-0", "embedding", {0, 0, 1});
    expectEncrypted("pending-254", "embedding", {0, 0, 1});
}

TEST_F(VectorBatchEncryption, ThresholdSuccessCommitsTriggeringWrite) {
    for (int i = 0; i < 256; ++i) {
        const auto pk = "pending-" + std::to_string(i);
        ASSERT_TRUE(index->addEntity(vectorEntity(pk.c_str(), {1, 0, 0})).ok);
    }
    EXPECT_EQ(index->getVectorCount(), 256u);
    expectEncrypted("pending-0", "embedding", {1, 0, 0});
    expectEncrypted("pending-255", "embedding", {1, 0, 0});
}

TEST_F(VectorBatchEncryption, InvalidConfigRejectsWritersBeforeMutation) {
    ASSERT_TRUE(index->addBatch({vectorEntity("old", {1, 0, 0})}).ok);
    const auto original = stored("old");
    const std::string invalid = R"({"encryption_enabled":"true"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(invalid.begin(), invalid.end())));
    EXPECT_FALSE(index->addEntity(vectorEntity("new", {0, 1, 0})).ok);
    EXPECT_FALSE(index->updateEntity(vectorEntity("old", {0, 1, 0})).ok);
    EXPECT_FALSE(index->addBatch({vectorEntity("new2", {0, 1, 0})}).ok);
    EXPECT_FALSE(index->updateBatch({vectorEntity("old", {0, 1, 0})}).ok);
    auto batch = db->createWriteBatch();
    EXPECT_FALSE(index->addEntity(vectorEntity("new3", {0, 1, 0}), *batch).ok);
    EXPECT_FALSE(index->updateEntity(vectorEntity("old", {0, 1, 0}), *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    EXPECT_FALSE(index->addEntity(vectorEntity("new4", {0, 1, 0}), *txn).ok);
    EXPECT_FALSE(index->updateEntity(vectorEntity("old", {0, 1, 0}), *txn).ok);
    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(stored("old"), original);
    EXPECT_FALSE(stored("new"));
    EXPECT_FALSE(stored("new2"));
    EXPECT_FALSE(stored("new3"));
    EXPECT_FALSE(stored("new4"));
    EXPECT_EQ(index->getVectorByPk("old"), (std::vector<float>{1, 0, 0}));
}

TEST_F(VectorBatchEncryption, InvalidAndUnreadableConfigFailsClosed) {
    ASSERT_TRUE(index->addEntity(vectorEntity("pending", {1, 0, 0})).ok);
    for (const std::string invalid : {"{", "[]", R"({"encryption_enabled":null})"}) {
        ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(invalid.begin(), invalid.end())));
        EXPECT_FALSE(index->addBatch({vectorEntity("new", {0, 1, 0})}).ok);
        EXPECT_FALSE(index->updateBatch({vectorEntity("pending", {0, 1, 0})}).ok);
        EXPECT_FALSE(stored("pending"));
        EXPECT_FALSE(stored("new"));
    }
    db->close();
    EXPECT_FALSE(index->addEntity(vectorEntity("unreadable", {0, 0, 1})).ok);
    ASSERT_TRUE(db->open());
    ASSERT_NO_THROW(index->flushEncryptedWrites());
    expectEncrypted("pending", "embedding", {1, 0, 0});
    EXPECT_FALSE(stored("unreadable"));
}

TEST_F(VectorBatchEncryption, ConfigurationWriteFailureIsReportedWithoutSuccessLog) {
    ASSERT_NO_THROW(index->setVectorEncryptionEnabled(false));
    const auto original = db->get("config:vector");
    ASSERT_TRUE(original);
    auto lock = db->beginTransaction();
    ASSERT_TRUE(lock->isActive());
    ASSERT_TRUE(lock->getForUpdate("config:vector"));

    auto logger = utils::Logger::get();
    ASSERT_TRUE(logger);
    std::ostringstream output;
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
    const auto oldLevel = logger->level();
    logger->set_level(spdlog::level::info);
    logger->sinks().push_back(sink);
    EXPECT_THROW(index->setVectorEncryptionEnabled(true), std::runtime_error);
    logger->flush();
    auto& sinks = logger->sinks();
    sinks.erase(std::remove(sinks.begin(), sinks.end(), sink), sinks.end());
    logger->set_level(oldLevel);
    EXPECT_EQ(output.str().find("Vector encryption ENABLED"), std::string::npos);
    EXPECT_EQ(db->get("config:vector"), original);
    EXPECT_FALSE(index->isVectorEncryptionEnabled());
    lock->rollback();
    lock.reset();
    ASSERT_NO_THROW(index->setVectorEncryptionEnabled(true));
    EXPECT_TRUE(index->isVectorEncryptionEnabled());
}

TEST_F(VectorBatchEncryption, InvalidConfigurationIsExplicitAndNeverOverwrittenBySetter) {
    for (const std::string invalid : {"{", "[]", R"({"encryption_enabled":"true"})",
                                      R"({"encryption_enabled":null})"}) {
        const std::vector<uint8_t> bytes(invalid.begin(), invalid.end());
        ASSERT_TRUE(db->put("config:vector", bytes));
        EXPECT_THROW(index->isVectorEncryptionEnabled(), std::runtime_error);
        EXPECT_THROW(index->setVectorEncryptionEnabled(true), std::runtime_error);
        EXPECT_EQ(db->get("config:vector"), bytes);
    }
    db->close();
    EXPECT_THROW(index->isVectorEncryptionEnabled(), std::runtime_error);
    EXPECT_THROW(index->setVectorEncryptionEnabled(true), std::runtime_error);
    ASSERT_TRUE(db->open());
}

TEST_F(VectorBatchEncryption, ValidConfigurationTogglePreservesOtherSettings) {
    const std::string config = R"({"encryption_enabled":true,"quantization":"none","extra":42})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(config.begin(), config.end())));
    ASSERT_NO_THROW(index->setVectorEncryptionEnabled(false));
    EXPECT_FALSE(index->isVectorEncryptionEnabled());
    ASSERT_NO_THROW(index->setVectorEncryptionEnabled(true));
    EXPECT_TRUE(index->isVectorEncryptionEnabled());
    const auto storedConfig = db->get("config:vector");
    ASSERT_TRUE(storedConfig);
    const std::string result(storedConfig->begin(), storedConfig->end());
    EXPECT_NE(result.find("\"extra\":42"), std::string::npos);
    EXPECT_NE(result.find("\"quantization\":\"none\""), std::string::npos);
}

TEST_F(VectorBatchEncryption, AbsentConfigurationRetainsDisabledDefault) {
    ASSERT_TRUE(db->del("config:vector"));
    EXPECT_FALSE(index->isVectorEncryptionEnabled());
    ASSERT_NO_THROW(index->setVectorEncryptionEnabled(true));
    EXPECT_TRUE(index->isVectorEncryptionEnabled());
}

TEST_F(VectorBatchEncryption, InvalidConfigPropagatesThroughStatusApisWithoutCacheLoss) {
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::COSINE).ok);
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0}),
                                 vectorEntity("two", {0, 1, 0})}).ok);
    const auto one = index->getVectorByPk("one");
    const auto two = index->getVectorByPk("two");
    const std::string invalid = R"({"encryption_enabled":"yes"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(invalid.begin(), invalid.end())));
    EXPECT_FALSE(index->searchKnn({1, 0, 0}, 1).first.ok);
    const std::vector<VectorIndexManager::AttributeFilter> filters = {
        {"title", "metadata", VectorIndexManager::AttributeFilter::Op::EQUALS}};
    EXPECT_FALSE(index->searchKnnFiltered({1, 0, 0}, 1, filters).first.ok);
    EXPECT_FALSE(index->searchKnnRadius({1, 0, 0}, 1.0f).first.ok);
    EXPECT_FALSE(index->getStatistics().first.ok);
    EXPECT_FALSE(index->findOutliers(2.0f).first.ok);
    EXPECT_FALSE(index->rebuildFromStorage().ok);
    EXPECT_FALSE(index->incrementalReindex().first.ok);
    EXPECT_EQ(index->getVectorByPk("one"), one);
    EXPECT_EQ(index->getVectorByPk("two"), two);
    db->close();
    EXPECT_FALSE(index->searchKnn({1, 0, 0}, 1).first.ok);
    EXPECT_FALSE(index->rebuildFromStorage().ok);
    EXPECT_FALSE(index->incrementalReindex().first.ok);
    EXPECT_EQ(index->getVectorByPk("one"), one);
    EXPECT_EQ(index->getVectorByPk("two"), two);
    ASSERT_TRUE(db->open());
}

TEST_F(VectorBatchEncryption, ExternalWriteBatchWritesAreRejectedBeforeStaging) {
    ASSERT_TRUE(index->addBatch({vectorEntity("old", {1, 0, 0})}).ok);
    const auto original = stored("old");
    ASSERT_TRUE(original);
    auto batch = db->createWriteBatch();
    batch->put("sentinel:batch", std::vector<uint8_t>{'b'});
    for (const auto& status : {
             index->addEntity(vectorEntity("new", {0, 1, 0}), *batch),
             index->updateEntity(vectorEntity("old", {0, 0, 1}), *batch),
             index->removeByPk("old", *batch)}) {
        EXPECT_FALSE(status.ok);
        EXPECT_FALSE(status.write_staged);
        EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
    }
    ASSERT_TRUE(batch->commit());
    const auto batchSentinel = db->get("sentinel:batch");
    ASSERT_TRUE(batchSentinel);
    EXPECT_EQ(*batchSentinel, (std::vector<uint8_t>{'b'}));
    EXPECT_EQ(stored("old"), original);
    EXPECT_FALSE(stored("new"));
    EXPECT_FALSE(stored("rolled"));
    EXPECT_EQ(index->getVectorByPk("old"), (std::vector<float>{1, 0, 0}));
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1).first.ok);
}

TEST_F(VectorBatchEncryption, ExternalTransactionWritesAreRejectedBeforeStaging) {
    ASSERT_TRUE(index->addBatch({vectorEntity("old", {1, 0, 0})}).ok);
    const auto original = stored("old");
    ASSERT_TRUE(original);
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    ASSERT_TRUE(txn->put("sentinel:txn", std::vector<uint8_t>{'t'}));
    for (const auto& status : {
             index->addEntity(vectorEntity("new", {0, 1, 0}), *txn),
             index->updateEntity(vectorEntity("old", {0, 0, 1}), *txn),
             index->removeByPk("old", *txn)}) {
        EXPECT_FALSE(status.ok);
        EXPECT_FALSE(status.write_staged);
        EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
    }
    ASSERT_TRUE(txn->commit());
    const auto transactionSentinel = db->get("sentinel:txn");
    ASSERT_TRUE(transactionSentinel);
    EXPECT_EQ(*transactionSentinel, (std::vector<uint8_t>{'t'}));
    EXPECT_EQ(stored("old"), original);
    EXPECT_FALSE(stored("new"));
    EXPECT_FALSE(stored("rolled"));
    EXPECT_EQ(index->getVectorByPk("old"), (std::vector<float>{1, 0, 0}));
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1).first.ok);
}

TEST_F(VectorBatchEncryption, ExternalEncryptedWritesAreRejectedBeforeStaging) {
    ASSERT_TRUE(index->addBatch({vectorEntity("old", {1, 0, 0})}).ok);
    const auto original = stored("old");
    EncryptedField<std::vector<float>>::setFieldEncryption(nullptr);
    auto batch = db->createWriteBatch();
    EXPECT_FALSE(index->addEntity(vectorEntity("batch-new", {0, 1, 0}), *batch).ok);
    EXPECT_FALSE(index->updateEntity(vectorEntity("old", {0, 1, 0}), *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    EXPECT_FALSE(index->addEntity(vectorEntity("txn-new", {0, 1, 0}), *txn).ok);
    EXPECT_FALSE(index->updateEntity(vectorEntity("old", {0, 1, 0}), *txn).ok);
    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(stored("old"), original);
    EXPECT_FALSE(stored("batch-new"));
    EXPECT_FALSE(stored("txn-new"));
    EXPECT_EQ(index->getVectorByPk("old"), (std::vector<float>{1, 0, 0}));
    EncryptedField<std::vector<float>>::setFieldEncryption(encryption);
}

TEST_F(VectorBatchEncryption, EncryptedCosineStatisticsMatchSearchDistance) {
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::COSINE).ok);
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 2, 3}),
                                 vectorEntity("two", {2, 4, 6})}).ok);
    const auto [searchStatus, hits] = index->searchKnn({1, 2, 3}, 2);
    ASSERT_TRUE(searchStatus.ok) << searchStatus.message;
    ASSERT_EQ(hits.size(), 2u);
    EXPECT_NEAR(hits[0].distance, 0.0f, 1e-6f);
    EXPECT_NEAR(hits[1].distance, 0.0f, 1e-6f);
    const auto [statsStatus, stats] = index->getStatistics();
    ASSERT_TRUE(statsStatus.ok) << statsStatus.message;
    EXPECT_NEAR(stats.mean_distance, 0.0f, 1e-6f);
}

TEST_F(VectorBatchEncryption, EncryptedCosineRanksConstantQueryByAngle) {
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 128, VectorIndexManager::Metric::COSINE).ok);
    std::vector<BaseEntity> entities;
    for (int i = 0; i < 100; ++i) {
        std::vector<float> embedding(128);
        for (int j = 0; j < 128; ++j) {
            embedding[j] = static_cast<float>(i + j) / 1000.0f;
        }
        BaseEntity entity("doc" + std::to_string(i));
        entity.setField("embedding", embedding);
        entities.push_back(std::move(entity));
    }
    ASSERT_TRUE(index->addBatch(entities).ok);
    const auto [status, hits] = index->searchKnn(std::vector<float>(128, 0.05f), 10);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(hits.size(), 10u);
    EXPECT_EQ(hits.front().pk, "doc99");
}

TEST_F(VectorBatchEncryption, QuantizationPreservesOtherFieldsAcrossSupportedWritePaths) {
    const std::string config = R"({"encryption_enabled":false,"quantization":"sq8"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(config.begin(), config.end())));
    const auto entity = [](const char* pk) {
        auto value = vectorEntity(pk, {1, 2, 3});
        value.setField("custom", std::vector<float>{4, 5, 6});
        return value;
    };
    ASSERT_TRUE(index->addBatch({entity("owned")}).ok);
    ASSERT_TRUE(index->addEntity(entity("direct")).ok);
    auto batch = db->createWriteBatch();
    EXPECT_FALSE(index->addEntity(entity("external"), *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto transaction = db->beginTransaction();
    ASSERT_TRUE(transaction->isActive());
    EXPECT_FALSE(index->addEntity(entity("transaction"), *transaction).ok);
    ASSERT_TRUE(transaction->commit());
    for (const char* pk : {"owned", "direct"}) {
        SCOPED_TRACE(pk);
        auto bytes = stored(pk);
        ASSERT_TRUE(bytes);
        const auto saved = BaseEntity::deserialize(pk, *bytes);
        EXPECT_TRUE(saved.hasField("custom"));
        EXPECT_EQ(saved.extractVector("custom"),
                  (std::vector<float>{4, 5, 6}));
        EXPECT_FALSE(saved.hasField("embedding"));
        EXPECT_TRUE(saved.hasField("embedding_q"));
        EXPECT_TRUE(saved.hasField("embedding_scale"));
    }
    EXPECT_FALSE(stored("external"));
    EXPECT_FALSE(stored("transaction"));
}

TEST_F(VectorBatchEncryption, QuantizationRejectsSubnormalScalesAcrossWritePaths) {
    const std::string config = R"({"encryption_enabled":false,"quantization":"sq8"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(config.begin(), config.end())));
    const float tiny = std::numeric_limits<float>::denorm_min();
    ASSERT_EQ(std::bit_cast<std::uint32_t>(tiny), 1u);
    auto entity = [tiny](const char* pk) {
        return vectorEntity(pk, {tiny, -tiny, 0});
    };
    ASSERT_TRUE(index->addEntity(vectorEntity("old", {1, 0, 0})).ok);
    const auto original = stored("old");
    ASSERT_TRUE(original);
    auto status = index->addBatch({vectorEntity("owned-valid", {1, 0, 0}), entity("owned-tiny")});
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("subnormal"), std::string::npos);
    status = index->addEntity(entity("direct-tiny"));
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("subnormal"), std::string::npos);
    EXPECT_FALSE(index->updateEntity(entity("old")).ok);
    EXPECT_FALSE(index->updateBatch({vectorEntity("old", {0, 1, 0}), entity("owned-tiny")}).ok);
    const float minimumMagnitude = std::numeric_limits<float>::min() * 127.0f;
    const float belowMinimum = std::bit_cast<float>(std::bit_cast<std::uint32_t>(minimumMagnitude) - 1);
    status = index->addEntity(vectorEntity("below-minimum", {belowMinimum, 0, 0}));
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("subnormal"), std::string::npos);
    auto batch = db->createWriteBatch();
    status = index->addEntity(entity("batch-tiny"), *batch);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
    EXPECT_FALSE(index->updateEntity(entity("old"), *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    status = index->addEntity(entity("txn-tiny"), *txn);
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("commit-aware"), std::string::npos);
    EXPECT_FALSE(index->updateEntity(entity("old"), *txn).ok);
    ASSERT_TRUE(txn->commit());
    for (const char* pk : {"owned-valid", "owned-tiny", "direct-tiny", "below-minimum",
                           "batch-tiny", "txn-tiny"}) {
        SCOPED_TRACE(pk);
        EXPECT_FALSE(stored(pk));
    }
    EXPECT_EQ(stored("old"), original);
    EXPECT_EQ(index->getVectorByPk("old"), (std::vector<float>{1, 0, 0}));
}

TEST_F(VectorBatchEncryption, QuantizationPersistsReadableFiniteMaximumAcrossWritePaths) {
    const std::string config = R"({"encryption_enabled":false,"quantization":"sq8"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(config.begin(), config.end())));
    const float large = std::numeric_limits<float>::max();
    auto entity = [large](const char* pk) { return vectorEntity(pk, {large, -large, 0}); };
    const float minimumMagnitude = std::numeric_limits<float>::min() * 127.0f;
    ASSERT_TRUE(index->addBatch({entity("owned-large"), vectorEntity("zero", {0, 0, 0}),
                                 vectorEntity("minimum", {minimumMagnitude, -minimumMagnitude, 0})}).ok);
    ASSERT_TRUE(index->addEntity(entity("direct-large")).ok);
    auto batch = db->createWriteBatch();
    auto batchStatus = index->addEntity(entity("batch-large"), *batch);
    EXPECT_FALSE(batchStatus.ok);
    EXPECT_FALSE(batchStatus.write_staged);
    ASSERT_TRUE(batch->commit());
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    auto txnStatus = index->addEntity(entity("txn-large"), *txn);
    EXPECT_FALSE(txnStatus.ok);
    EXPECT_FALSE(txnStatus.write_staged);
    ASSERT_TRUE(txn->commit());

    for (const char* pk : {"owned-large", "direct-large", "zero", "minimum"}) {
        SCOPED_TRACE(pk);
        const auto bytes = stored(pk);
        ASSERT_TRUE(bytes);
        const auto saved = BaseEntity::deserialize(pk, *bytes);
        const auto codeField = saved.getField("embedding_q");
        const auto scaleField = saved.getFieldAsDouble("embedding_scale");
        ASSERT_TRUE(codeField);
        ASSERT_TRUE(scaleField);
        const auto* codes = std::get_if<std::vector<uint8_t>>(&*codeField);
        ASSERT_NE(codes, nullptr);
        ASSERT_EQ(codes->size(), 3u);
        const float scale = static_cast<float>(*scaleField);
        ASSERT_TRUE(std::isfinite(scale));
        ASSERT_GT(scale, 0.0f);
        const int positiveCode = (*codes)[0] < 128 ? (*codes)[0] : (*codes)[0] - 256;
        const int negativeCode = (*codes)[1] < 128 ? (*codes)[1] : (*codes)[1] - 256;
        const float positive = static_cast<float>(positiveCode) * scale;
        const float negative = static_cast<float>(negativeCode) * scale;
        ASSERT_TRUE(std::isfinite(positive));
        ASSERT_TRUE(std::isfinite(negative));
        const double expected = std::string_view(pk) == "zero" ? 0.0 :
                                std::string_view(pk) == "minimum" ? minimumMagnitude : large;
        const double tolerance = expected * 2 * std::numeric_limits<float>::epsilon();
        EXPECT_LE(std::fabs(static_cast<double>(positive) - expected), tolerance);
        EXPECT_LE(std::fabs(static_cast<double>(negative) + expected), tolerance);
    }
    EXPECT_FALSE(stored("batch-large"));
    EXPECT_FALSE(stored("txn-large"));
#ifndef THEMIS_HNSW_ENABLED
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::L2).ok);
    for (const char* pk : {"owned-large", "direct-large", "zero", "minimum"}) {
        SCOPED_TRACE(pk);
        const auto value = index->getVectorByPk(pk);
        ASSERT_TRUE(value);
        ASSERT_EQ(value->size(), 3u);
        const double expected = std::string_view(pk) == "zero" ? 0.0 :
                                std::string_view(pk) == "minimum" ? minimumMagnitude : large;
        const double tolerance = expected * 2 * std::numeric_limits<float>::epsilon();
        EXPECT_TRUE(std::isfinite((*value)[0]));
        EXPECT_TRUE(std::isfinite((*value)[1]));
        EXPECT_LE(std::fabs(static_cast<double>((*value)[0]) - expected), tolerance);
        EXPECT_LE(std::fabs(static_cast<double>((*value)[1]) + expected), tolerance);
    }
#endif
}

TEST(BaseEntityBinaryVectorStorage, RoundTripsEmptyAndNonemptyBlobs) {
    BaseEntity entity("binary");
    entity.setField("empty", std::vector<uint8_t>{});
    entity.setField("bytes", std::vector<uint8_t>{0, 127, 128, 255});
    entity.setField("name", std::string("preserved"));
    const auto restored = BaseEntity::deserialize("binary", entity.serialize());
    const auto empty = restored.getField("empty");
    const auto bytes = restored.getField("bytes");
    ASSERT_TRUE(empty);
    ASSERT_TRUE(bytes);
    ASSERT_TRUE(std::get_if<std::vector<uint8_t>>(&*empty));
    ASSERT_TRUE(std::get_if<std::vector<uint8_t>>(&*bytes));
    EXPECT_TRUE(std::get<std::vector<uint8_t>>(*empty).empty());
    EXPECT_EQ(std::get<std::vector<uint8_t>>(*bytes),
              (std::vector<uint8_t>{0, 127, 128, 255}));
    EXPECT_EQ(restored.getFieldAsString("name"), std::optional<std::string>("preserved"));
}

#ifndef THEMIS_HNSW_ENABLED
TEST_F(VectorBatchEncryption, WhitelistSearchDecodesStoredVectorsWithoutPopulatingCache) {
    ASSERT_TRUE(index->addBatch({vectorEntity("encrypted", {1, 2, 3})}).ok);
    const std::string config = R"({"encryption_enabled":false,"quantization":"sq8"})";
    ASSERT_TRUE(db->put("config:vector", std::string_view(config)));
    ASSERT_TRUE(index->addBatch({vectorEntity("quantized", {-1, 2, -3})}).ok);
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::L2).ok);

    const std::vector<std::string> whitelist{"encrypted", "quantized", "missing"};
    const auto [status, hits] = index->searchKnn({1, 2, 3}, 3, &whitelist);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(hits.size(), 2u);
    EXPECT_EQ(hits[0].pk, "encrypted");
    EXPECT_EQ(hits[1].pk, "quantized");
    const auto [radiusStatus, radius] = index->searchKnnRadius({1, 2, 3}, 100, 0, &whitelist);
    ASSERT_TRUE(radiusStatus.ok) << radiusStatus.message;
    ASSERT_EQ(radius.size(), 2u);
    EXPECT_EQ(radius[0].pk, "encrypted");
    EXPECT_EQ(radius[1].pk, "quantized");
    EXPECT_EQ(index->getVectorCount(), 0u);

    BaseEntity invalid("invalid");
    invalid.setField("embedding_q", std::vector<uint8_t>{1, 2, 3});
    invalid.setField("embedding_scale", 0.0);
    ASSERT_TRUE(db->put(KeySchema::makeVectorKey("docs", "invalid"), invalid.serialize()));
    const std::vector<std::string> corrupt{"encrypted", "invalid"};
    const auto [invalidStatus, invalidHits] = index->searchKnn({1, 2, 3}, 2, &corrupt);
    EXPECT_FALSE(invalidStatus.ok);
    EXPECT_TRUE(invalidHits.empty());
    const auto [invalidRadiusStatus, invalidRadius] = index->searchKnnRadius({1, 2, 3}, 100, 0, &corrupt);
    EXPECT_FALSE(invalidRadiusStatus.ok);
    EXPECT_TRUE(invalidRadius.empty());

    db->close();
    const auto [closedStatus, closedHits] = index->searchKnnRadius({1, 2, 3}, 100, 0, &whitelist);
    EXPECT_FALSE(closedStatus.ok);
    EXPECT_TRUE(closedHits.empty());
    ASSERT_TRUE(db->open());
}

TEST_F(VectorBatchEncryption, FlatRebuildRejectsUnverifiedStorageWithoutChangingCache) {
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto key = KeySchema::makeVectorKey("docs", "nested:other");
    ASSERT_EQ(key, KeySchema::makeVectorKey("docs:nested", "other"));
    ASSERT_TRUE(db->put(key, vectorEntity("other", {0, 1, 0}).serialize()));

    const auto status = index->rebuildFromStorage();
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(index->getVectorCount(), 1u);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    const auto [search, hits] = index->searchKnn({1, 0, 0}, 5);
    ASSERT_TRUE(search.ok) << search.message;
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "one");
}

TEST_F(VectorBatchEncryption, FlatReindexRejectsUnverifiedStorageWithoutChangingCache) {
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto key = KeySchema::makeVectorKey("docs", "nested:other");
    ASSERT_EQ(key, KeySchema::makeVectorKey("docs:nested", "other"));
    ASSERT_TRUE(db->put(key, vectorEntity("other", {0, 1, 0}).serialize()));

    const auto [status, stats] = index->incrementalReindex();
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(stats.total_scanned, 0u);
    EXPECT_EQ(index->getVectorCount(), 1u);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    const auto [search, hits] = index->searchKnn({1, 0, 0}, 5);
    ASSERT_TRUE(search.ok) << search.message;
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "one");
}

TEST_F(VectorBatchEncryption, PointReadsDecodeEncryptedAndQuantizedVectorsAfterReopen) {
    ASSERT_TRUE(index->addBatch({vectorEntity("encrypted", {1, 2, 3})}).ok);
    const std::string config = R"({"encryption_enabled":false,"quantization":"sq8"})";
    ASSERT_TRUE(db->put("config:vector", std::vector<uint8_t>(config.begin(), config.end())));
    const auto quantized = vectorEntity("quantized", {-1, 2, -3});
    ASSERT_TRUE(index->addBatch({quantized}).ok);

    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::L2).ok);
    const auto encryptedResult = index->getVectorByPk("encrypted");
    ASSERT_TRUE(encryptedResult);
    EXPECT_EQ(*encryptedResult, (std::vector<float>{1, 2, 3}));
    const auto quantizedResult = index->getVectorByPk("quantized");
    ASSERT_TRUE(quantizedResult);
    ASSERT_EQ(quantizedResult->size(), 3u);
    EXPECT_NEAR((*quantizedResult)[0], -1.0f, 0.02f);
    EXPECT_NEAR((*quantizedResult)[1], 2.0f, 0.02f);
    EXPECT_NEAR((*quantizedResult)[2], -3.0f, 0.02f);
    EXPECT_FALSE(index->getVectorByPk("missing"));
    EXPECT_EQ(index->getVectorCount(), 0u);

    BaseEntity invalid("invalid");
    invalid.setField("embedding_q", std::vector<uint8_t>{1, 2, 3});
    invalid.setField("embedding_scale", 0.0);
    ASSERT_TRUE(db->put(KeySchema::makeVectorKey("docs", "invalid"), invalid.serialize()));
    EXPECT_FALSE(index->getVectorByPk("invalid"));
}
#endif

#ifdef THEMIS_HNSW_ENABLED
TEST_F(VectorBatchEncryption, HnswOwnedWritesPublishAndReuseDeletedKeys) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0}),
                                 vectorEntity("two", {0, 1, 0})}).ok);
    ASSERT_TRUE(index->updateBatch({vectorEntity("one", {0, 0, 1}),
                                    vectorEntity("one", {2, 0, 0})}).ok);
    auto [updated, results] = index->searchKnn({2, 0, 0}, 1);
    ASSERT_TRUE(updated.ok) << updated.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");
    EXPECT_FLOAT_EQ(results[0].distance, 0.0f);
    ASSERT_TRUE(index->removeBatch({"one", "one"}).ok);
    EXPECT_EQ(index->getVectorCount(), 1u);
    ASSERT_TRUE(index->removeByPk("two").ok);
    EXPECT_EQ(index->getVectorCount(), 0u);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {0, 0, 1})).ok);
    auto [reinserted, hits] = index->searchKnn({0, 0, 1}, 1);
    ASSERT_TRUE(reinserted.ok);
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "one");
}

TEST_F(VectorBatchEncryption, HnswEncryptedCosineIsNormalizedAndSearchable) {
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::COSINE).ok);
    ASSERT_TRUE(index->isHnswEnabled());
    index->setHnswEncryptionEnabled(true);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {3, 0, 0})).ok);
    ASSERT_TRUE(index->addBatch({vectorEntity("two", {0, 2, 0})}).ok);
    auto [status, results] = index->searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");
    EXPECT_NEAR(results[0].distance, 0.0f, 1e-6f);
    expectEncrypted("one", "embedding", {3, 0, 0});
    expectEncrypted("two", "embedding", {0, 2, 0});
}

TEST_F(VectorBatchEncryption, HnswDotDistanceMatchesAcrossSearchPaths) {
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::DOT).ok);
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {3, 0, 0})}).ok);
    const std::string config = R"({"encryption_enabled":false,"whitelist_prefilter_enabled":false})";
    ASSERT_TRUE(db->put("config:vector", std::string_view(config)));
    const std::vector<std::string> whitelist{"one"};
    const std::vector<VectorIndexManager::AttributeFilter> filters{
        {"title", "metadata", VectorIndexManager::AttributeFilter::Op::EQUALS}};
    auto [knnStatus, knn] = index->searchKnn({2, 0, 0}, 1);
    auto [wlStatus, wl] = index->searchKnn({2, 0, 0}, 1, &whitelist);
    auto [filterStatus, filtered] = index->searchKnnFiltered({2, 0, 0}, 1, filters);
    auto [radiusStatus, radius] = index->searchKnnRadius({2, 0, 0}, -5.5f);
    ASSERT_TRUE(knnStatus.ok && wlStatus.ok && filterStatus.ok && radiusStatus.ok);
    ASSERT_EQ(knn.size(), 1u);
    ASSERT_EQ(wl.size(), 1u);
    ASSERT_EQ(filtered.size(), 1u);
    ASSERT_EQ(radius.size(), 1u);
    EXPECT_FLOAT_EQ(knn[0].distance, -6.0f);
    EXPECT_FLOAT_EQ(wl[0].distance, -6.0f);
    EXPECT_FLOAT_EQ(filtered[0].distance, -6.0f);
    EXPECT_FLOAT_EQ(radius[0].distance, -6.0f);
}

TEST_F(VectorBatchEncryption, HnswEncryptedWhitelistSurvivesRejectedRestore) {
    ASSERT_TRUE(index->isHnswEnabled());
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {3, 0, 0})}).ok);
    const auto snapshot = path / "snapshot";
    writeUnboundHnswSnapshot(snapshot, "L2", true, encryption);
    EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
    const std::string config = R"({"encryption_enabled":true,"whitelist_prefilter_enabled":false})";
    ASSERT_TRUE(db->put("config:vector", std::string_view(config)));
    const std::vector<std::string> whitelist{"one"};
    auto [status, results] = index->searchKnn({3, 0, 0}, 1, &whitelist);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");
    EXPECT_FLOAT_EQ(results[0].distance, 0.0f);
}

TEST_F(VectorBatchEncryption, HnswOwnedCommitFailuresPreserveOldSearchAndPermitRetry) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto original = stored("one");
    auto lock = db->beginTransaction();
    ASSERT_TRUE(lock->isActive());
    ASSERT_TRUE(lock->getForUpdate(KeySchema::makeVectorKey("docs", "one")));
    EXPECT_FALSE(index->updateBatch({vectorEntity("one", {0, 1, 0})}).ok);
    EXPECT_FALSE(index->removeBatch({"one"}).ok);
    EXPECT_EQ(stored("one"), original);
    auto [before, hits] = index->searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(before.ok);
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "one");
    EXPECT_FLOAT_EQ(hits[0].distance, 0.0f);
    lock->rollback();
    ASSERT_TRUE(index->updateBatch({vectorEntity("one", {0, 1, 0})}).ok);
    auto [updated, changed] = index->searchKnn({0, 1, 0}, 1);
    ASSERT_TRUE(updated.ok);
    ASSERT_EQ(changed.size(), 1u);
    EXPECT_FLOAT_EQ(changed[0].distance, 0.0f);
    ASSERT_TRUE(index->removeBatch({"one"}).ok);
    EXPECT_EQ(index->getVectorCount(), 0u);
}

TEST_F(VectorBatchEncryption, HnswReadReportsPendingCommitFailureAndRetries) {
    ASSERT_TRUE(index->isHnswEnabled());
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0})}).ok);
    auto lock = db->beginTransaction();
    ASSERT_TRUE(lock->isActive());
    ASSERT_TRUE(lock->getForUpdate(KeySchema::makeVectorKey("docs", "one")));
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {0, 1, 0})).ok);
    auto [failed, ignored] = index->searchKnn({0, 1, 0}, 1);
    EXPECT_FALSE(failed.ok);
    EXPECT_TRUE(ignored.empty());
    expectEncrypted("one", "embedding", {1, 0, 0});
    lock->rollback();
    auto [retried, results] = index->searchKnn({0, 1, 0}, 1);
    ASSERT_TRUE(retried.ok) << retried.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");
    EXPECT_FLOAT_EQ(results[0].distance, 0.0f);
    expectEncrypted("one", "embedding", {0, 1, 0});
}

TEST_F(VectorBatchEncryption, HnswDeletedLabelSlotsSurviveRejectedRestore) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0}),
                                 vectorEntity("two", {0, 1, 0})}).ok);
    ASSERT_TRUE(index->removeByPk("one").ok);
    const auto snapshot = path / "snapshot";
    writeUnboundHnswSnapshot(snapshot, "L2", false, encryption);
    EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
    EXPECT_EQ(index->getVectorCount(), 1u);
    auto [loaded, hits] = index->searchKnn({0, 1, 0}, 1);
    ASSERT_TRUE(loaded.ok);
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "two");
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {0, 0, 1})).ok);
    auto [added, again] = index->searchKnn({0, 0, 1}, 1);
    ASSERT_TRUE(added.ok);
    ASSERT_EQ(again.size(), 1u);
    EXPECT_EQ(again[0].pk, "one");
    EXPECT_EQ(index->getVectorCount(), 2u);
}

TEST_F(VectorBatchEncryption, HnswGrowsPastInitialCapacity) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    for (int i = 0; i <= 1000; ++i) {
        const auto pk = "capacity-" + std::to_string(i);
        const auto status = index->addEntity(vectorEntity(pk.c_str(), {static_cast<float>(i), 0, 0}));
        ASSERT_TRUE(status.ok) << i << ": " << status.message;
    }
    EXPECT_EQ(index->getVectorCount(), 1001u);
    auto [status, results] = index->searchKnn({1000, 0, 0}, 1);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "capacity-1000");
    EXPECT_FLOAT_EQ(results[0].distance, 0.0f);
}

TEST_F(VectorBatchEncryption, HnswCorruptLabelsRejectedBeforePublication) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto snapshot = path / "snapshot";
    writeUnboundHnswSnapshot(snapshot, "L2", false, encryption);
    {
        std::ofstream labels(snapshot / "labels.txt", std::ios::app);
        ASSERT_TRUE(labels);
        labels << "ghost\n";
    }
    ASSERT_TRUE(db->put(KeySchema::makeVectorKey("docs", "ghost"),
                        vectorEntity("ghost", {0, 1, 0}).serialize()));
    EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
    EXPECT_TRUE(stored("ghost"));
    const std::vector<std::string> whitelist{"one"};
    const std::vector<VectorIndexManager::AttributeFilter> filters{
        {"title", "metadata", VectorIndexManager::AttributeFilter::Op::EQUALS}};
    auto [knn, results] = index->searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(knn.ok);
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1, &whitelist).first.ok);
    EXPECT_TRUE(index->searchKnnFiltered({1, 0, 0}, 1, filters).first.ok);
    EXPECT_TRUE(index->searchKnnPreFiltered({1, 0, 0}, 1, {}, nullptr).first.ok);
    EXPECT_TRUE(index->searchKnnRadius({1, 0, 0}, 1).first.ok);
    EXPECT_TRUE(index->searchKnnRadiusPreFiltered({1, 0, 0}, 1, 1, {}, nullptr).first.ok);
    EXPECT_TRUE(index->searchKnnEvaluated({1, 0, 0}, 1, nullptr).first.ok);
    EXPECT_FALSE(index->saveIndex(snapshot.string()).ok);
    EXPECT_TRUE(index->addEntity(vectorEntity("new", {1, 0, 0})).ok);
}

TEST_F(VectorBatchEncryption, HnswTruncatedLabelsDoNotReplaceLiveIndex) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto snapshot = path / "snapshot";
    writeUnboundHnswSnapshot(snapshot, "L2", false, encryption);
    {
        std::ofstream labels(snapshot / "labels.txt", std::ios::trunc);
        ASSERT_TRUE(labels);
    }
    EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
    auto [first, results] = index->searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(first.ok);
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "one");
    EXPECT_TRUE(index->searchKnnRadius({1, 0, 0}, 1).first.ok);
    EXPECT_TRUE(index->addEntity(vectorEntity("two", {0, 1, 0})).ok);
}

TEST_F(VectorBatchEncryption, HnswUnboundStaleMetricAndEncryptedSnapshotsAreRejected) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {0, 1, 0})).ok);
    for (const auto& metric : {"L2", "COSINE", "DOT"}) {
        for (const bool encrypted : {false, true}) {
            const auto snapshot = path / (std::string(metric) + (encrypted ? "-enc" : "-plain"));
            writeUnboundHnswSnapshot(snapshot, metric, encrypted, encryption);
            const auto status = index->loadIndex(snapshot.string());
            EXPECT_FALSE(status.ok);
            EXPECT_NE(status.message.find("generation"), std::string::npos);
            EXPECT_EQ(index->getMetric(), VectorIndexManager::Metric::L2);
            EXPECT_EQ(index->getVectorCount(), 1u);
            auto [search, hits] = index->searchKnn({0, 1, 0}, 1);
            ASSERT_TRUE(search.ok) << search.message;
            ASSERT_EQ(hits.size(), 1u);
            EXPECT_EQ(hits[0].pk, "one");
            EXPECT_FLOAT_EQ(hits[0].distance, 0.0f);
            EXPECT_FALSE(std::filesystem::exists(snapshot / "index.bin.tmp"));
            {
                std::ofstream truncated(snapshot / (encrypted ? "index.bin.encrypted" : "index.bin"),
                                        std::ios::binary | std::ios::trunc);
                truncated << "truncated";
            }
            EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
            EXPECT_EQ(index->getVectorCount(), 1u);
        }
    }
}

TEST_F(VectorBatchEncryption, HnswDotContractIsUnchangedAfterRejectedRestore) {
    index.reset();
    index = std::make_unique<VectorIndexManager>(*db);
    ASSERT_TRUE(index->init("docs", 3, VectorIndexManager::Metric::DOT).ok);
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {3, 0, 0})).ok);
    for (const auto& metric : {"DOT", "COSINE", "L2"}) {
        const auto snapshot = path / (std::string("dot-") + metric);
        writeUnboundHnswSnapshot(snapshot, metric, false, encryption);
        EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
        EXPECT_EQ(index->getMetric(), VectorIndexManager::Metric::DOT);
        auto [status, results] = index->searchKnn({2, 0, 0}, 1);
        ASSERT_TRUE(status.ok);
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(results[0].pk, "one");
        EXPECT_FLOAT_EQ(results[0].distance, -6.0f);
    }
    const auto wrongDimension = path / "wrong-dimension";
    writeUnboundHnswSnapshot(wrongDimension, "DOT", false, encryption);
    {
        std::ofstream meta(wrongDimension / "meta.txt", std::ios::trunc);
        meta << "docs\n4\nDOT\n64\n16\n200\nplaintext\n";
    }
    EXPECT_FALSE(index->loadIndex(wrongDimension.string()).ok);
    EXPECT_EQ(index->getDimension(), 3);
    EXPECT_EQ(index->getMetric(), VectorIndexManager::Metric::DOT);
}

TEST_F(VectorBatchEncryption, HnswSaveRefusesWithoutModifyingExistingFiles) {
    ASSERT_TRUE(index->isHnswEnabled());
    ASSERT_TRUE(index->addBatch({vectorEntity("one", {1, 0, 0})}).ok);
    const auto snapshot = path / "snapshot";
    writeUnboundHnswSnapshot(snapshot, "L2", true, encryption);
    const auto contents = [](const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const auto metadata = contents(snapshot / "meta.txt");
    const auto labels = contents(snapshot / "labels.txt");
    const auto binary = contents(snapshot / "index.bin.encrypted");
    index->setHnswEncryptionEnabled(true);
    const auto status = index->saveIndex(snapshot.string());
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("generation"), std::string::npos);
    EXPECT_EQ(contents(snapshot / "meta.txt"), metadata);
    EXPECT_EQ(contents(snapshot / "labels.txt"), labels);
    EXPECT_EQ(contents(snapshot / "index.bin.encrypted"), binary);
    EXPECT_FALSE(std::filesystem::exists(snapshot / "index.bin.tmp"));
    const auto absent = path / "new-snapshot";
    EXPECT_FALSE(index->saveIndex(absent.string()).ok);
    EXPECT_FALSE(std::filesystem::exists(absent));
}

TEST_F(VectorBatchEncryption, HnswInterruptedArtifactsCannotAutoLoadOrReplaceState) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto originalPath = index->getSavePath();
    int number = 0;
    for (const auto* artifact : {"meta.txt", "labels.txt", "index.bin",
                                 "index.bin.encrypted", "index.bin.tmp", "fallback-index.json"}) {
        const auto snapshot = path / ("partial-" + std::to_string(number++));
        std::filesystem::create_directories(snapshot);
        {
            std::ofstream out(snapshot / artifact, std::ios::binary);
            out << "partial";
        }
        EXPECT_FALSE(index->loadIndex(snapshot.string()).ok);
        EXPECT_THROW(index->setAutoSavePath(snapshot.string(), true), std::runtime_error);
        EXPECT_EQ(index->getSavePath(), originalPath);
        auto [search, hits] = index->searchKnn({1, 0, 0}, 1);
        ASSERT_TRUE(search.ok);
        ASSERT_EQ(hits.size(), 1u);
        EXPECT_EQ(hits[0].pk, "one");
        VectorIndexManager fresh(*db);
        const auto status = fresh.init("docs", 3, VectorIndexManager::Metric::L2,
                                       16, 200, 64, snapshot.string());
        EXPECT_FALSE(status.ok);
        EXPECT_TRUE(fresh.getObjectName().empty());
        EXPECT_THROW(fresh.setAutoSavePath(snapshot.string(), true), std::runtime_error);
        EXPECT_TRUE(fresh.getSavePath().empty());
    }
}

TEST_F(VectorBatchEncryption, HnswReindexRejectsAmbiguousAndUnreadableStorageWithoutMutation) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    const auto ambiguous = KeySchema::makeVectorKey("docs", "nested:other");
    ASSERT_EQ(ambiguous, KeySchema::makeVectorKey("docs:nested", "other"));
    ASSERT_TRUE(db->put(ambiguous, vectorEntity("other", {0, 1, 0}).serialize()));
    ASSERT_TRUE(db->put(KeySchema::makeVectorKey("docs", "corrupt"), std::string_view("not-an-entity")));
    EXPECT_FALSE(index->rebuildFromStorage().ok);
    EXPECT_FALSE(index->incrementalReindex().first.ok);
    EXPECT_EQ(index->getVectorCount(), 1u);
    auto [search, hits] = index->searchKnn({1, 0, 0}, 1);
    ASSERT_TRUE(search.ok);
    ASSERT_EQ(hits.size(), 1u);
    EXPECT_EQ(hits[0].pk, "one");
    db->close();
    EXPECT_FALSE(index->rebuildFromStorage().ok);
    EXPECT_FALSE(index->incrementalReindex().first.ok);
    ASSERT_TRUE(db->open());
    EXPECT_EQ(index->getVectorCount(), 1u);
}

TEST_F(VectorBatchEncryption, HnswInitDoesNotPretendExistingStorageIsEmpty) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    {
        VectorIndexManager another(*db);
        const auto status = another.init("docs", 3, VectorIndexManager::Metric::L2);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("not empty"), std::string::npos);
        EXPECT_TRUE(another.getObjectName().empty());
    }
    {
        VectorIndexManager different(*db);
        EXPECT_TRUE(different.init("other", 3, VectorIndexManager::Metric::L2).ok);
    }
    index.reset();
    db->close();
    ASSERT_TRUE(db->open());
    VectorIndexManager reopened(*db);
    EXPECT_FALSE(reopened.init("docs", 3, VectorIndexManager::Metric::L2).ok);
    EXPECT_TRUE(reopened.getObjectName().empty());
    db->close();
    VectorIndexManager closed(*db);
    EXPECT_FALSE(closed.init("missing", 3, VectorIndexManager::Metric::L2).ok);
}

TEST_F(VectorBatchEncryption, HnswExternalWritesAreRejectedBeforeStaging) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    auto batch = db->createWriteBatch();
    const auto rejected = index->addEntity(vectorEntity("two", {0, 1, 0}), *batch);
    EXPECT_FALSE(rejected.ok);
    EXPECT_FALSE(rejected.write_staged);
    EXPECT_EQ(index->getVectorCount(), 1u);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_TRUE(index->getStatistics().first.ok);
    EXPECT_TRUE(index->computeCentroid().first.ok);
    EXPECT_TRUE(index->computeVariance().first.ok);
    EXPECT_TRUE(index->findOutliers().first.ok);
    batch->rollback();
    EXPECT_FALSE(stored("two"));
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1).first.ok);
    EXPECT_FALSE(index->getVectorByPk("two"));
    EXPECT_TRUE(index->getStatistics().first.ok);
    EXPECT_TRUE(index->addBatch({vectorEntity("three", {0, 0, 1})}).ok);
}

TEST_F(VectorBatchEncryption, HnswExternalTransactionWritesAreRejectedBeforeStaging) {
    ASSERT_TRUE(index->isHnswEnabled());
    index->setVectorEncryptionEnabled(false);
    ASSERT_TRUE(index->addEntity(vectorEntity("one", {1, 0, 0})).ok);
    auto txn = db->beginTransaction();
    ASSERT_TRUE(txn->isActive());
    const auto rejectedUpdate = index->updateEntity(vectorEntity("one", {0, 1, 0}), *txn);
    const auto rejectedDelete = index->removeByPk("one", *txn);
    EXPECT_FALSE(rejectedUpdate.ok);
    EXPECT_FALSE(rejectedDelete.ok);
    EXPECT_FALSE(rejectedUpdate.write_staged);
    EXPECT_FALSE(rejectedDelete.write_staged);
    ASSERT_TRUE(txn->commit());
    EXPECT_TRUE(index->searchKnn({1, 0, 0}, 1).first.ok);
    EXPECT_EQ(index->getVectorByPk("one"), (std::vector<float>{1, 0, 0}));
    EXPECT_TRUE(index->getStatistics().first.ok);
    EXPECT_TRUE(index->computeCentroid().first.ok);
    EXPECT_TRUE(index->computeVariance().first.ok);
    EXPECT_TRUE(index->findOutliers().first.ok);
    EXPECT_TRUE(index->removeByPk("one").ok);
}
#endif

} // namespace
