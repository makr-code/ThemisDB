#include <gtest/gtest.h>

#include "storage/rocksdb_wrapper.h"
#include "storage/tensor_network_storage_engine.h"
#include "tensor/adapter_repository.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic<std::uint64_t> next_id{0};
        const auto tick = std::chrono::steady_clock::now()
                              .time_since_epoch()
                              .count();
        path_ = std::filesystem::temp_directory_path() /
                ("themis-adapter-snapshot-" + std::to_string(tick) + "-" +
                 std::to_string(next_id.fetch_add(1, std::memory_order_relaxed)));
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

class SnapshotCountingBackend final
    : public themis::storage::ITensorStorageBackend {
public:
    bool put(const std::string& key, const std::vector<uint8_t>& value) override {
        return backend_.put(key, value);
    }

    std::optional<std::vector<uint8_t>> get(const std::string& key) const override {
        ++get_calls_;
        return backend_.get(key);
    }

    bool del(const std::string& key) override {
        return backend_.del(key);
    }

    std::vector<std::string> listKeys(const std::string& prefix) const override {
        ++list_keys_calls_;
        return backend_.listKeys(prefix);
    }

    void visitPrefixSnapshot(
        const std::string& prefix,
        const themis::storage::PrefixSnapshotLimits& limits,
        const std::function<void(
            std::string_view, std::span<const uint8_t>)>& visitor) const override {
        ++snapshot_visits_;
        backend_.visitPrefixSnapshot(prefix, limits, visitor);
    }

    [[nodiscard]] std::size_t getCalls() const noexcept { return get_calls_; }
    [[nodiscard]] std::size_t listKeysCalls() const noexcept { return list_keys_calls_; }
    [[nodiscard]] std::size_t snapshotVisits() const noexcept { return snapshot_visits_; }

private:
    themis::storage::InMemoryTensorBackend backend_;
    mutable std::size_t get_calls_ = 0;
    mutable std::size_t list_keys_calls_ = 0;
    mutable std::size_t snapshot_visits_ = 0;
};

themis::storage::TTTrain makeTrain(float marker) {
    themis::storage::TTTrain train;
    themis::storage::TTCore core;
    core.r_left = 1;
    core.n = 2;
    core.r_right = 1;
    core.data = {marker, marker + 1.0f};
    train.cores.push_back(std::move(core));
    train.mode_sizes = {2};
    return train;
}

}  // namespace

TEST(AdapterRepositorySnapshot, GraphHydrationUsesBoundedAtomicSnapshot) {
    auto backend = std::make_shared<SnapshotCountingBackend>();
    themis::tensor::AdapterRepository repository(backend, "tenant-graph");
    const auto train = makeTrain(6.0f);
    const std::string key = "__adapters__:tenant-graph:legal:model-a";
    ASSERT_TRUE(backend->put(key, train.serialize()));
    auto graph = std::make_shared<themis::tensor::TensorFingerprintGraph>();

    ASSERT_NO_THROW(repository.setFingerprintGraph(graph));

    EXPECT_EQ(backend->snapshotVisits(), 1U);
    EXPECT_EQ(backend->listKeysCalls(), 0U);
    EXPECT_EQ(backend->getCalls(), 0U);
    const auto entry = graph->entry(key);
    ASSERT_TRUE(entry);
    EXPECT_EQ(entry->exact_train.mode_sizes, train.mode_sizes);
    ASSERT_EQ(entry->exact_train.cores.size(), train.cores.size());
    EXPECT_EQ(entry->exact_train.cores.front().data, train.cores.front().data);
    EXPECT_EQ(entry->exact_train.serialize(), train.serialize());

    const auto snapshot = repository.loadAdaptersSnapshot();
    ASSERT_EQ(snapshot.size(), 1U);
    EXPECT_EQ(snapshot.front().adapter_key, key);
    EXPECT_EQ(snapshot.front().domain, "legal");
    EXPECT_EQ(snapshot.front().base_model_id, "model-a");
}

TEST(AdapterRepositorySnapshot, NeverMixesAtomicUpdates) {
    constexpr std::size_t kAdapterCount = 128;
    constexpr std::size_t kSnapshotReads = 64;
    constexpr std::size_t kWriterCommits = 64;

    const TemporaryDirectory root;
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path() / "adapter-snapshot-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    const auto old_train = makeTrain(1.0f).serialize();
    const auto new_train = makeTrain(2.0f).serialize();
    std::vector<std::string> keys;
    keys.reserve(kAdapterCount);

    auto seed = db->beginTransaction();
    ASSERT_TRUE(seed && seed->isActive());
    for (std::size_t i = 0; i < kAdapterCount; ++i) {
        auto key = "__adapters__:tenant-snapshot:alpha:adapter-" +
                   std::to_string(i);
        keys.push_back(key);
        ASSERT_TRUE(seed->put(key, old_train));
    }
    ASSERT_TRUE(seed->commit());

    themis::tensor::AdapterRepository repository(backend, "tenant-snapshot");
    themis::tensor::AdapterRepository other_tenant(backend, "tenant-other");
    ASSERT_TRUE(other_tenant.store("alpha", "foreign", makeTrain(9.0f)));

    std::atomic<int> ready{0};
    std::atomic<bool> start{false};
    std::exception_ptr writer_error;
    std::exception_ptr reader_error;
    std::thread writer([&] {
        ready.fetch_add(1, std::memory_order_release);
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        try {
            for (std::size_t commit = 0; commit < kWriterCommits; ++commit) {
                auto transaction = db->beginTransaction();
                if (!transaction || !transaction->isActive()) {
                    throw std::runtime_error("could not start adapter update");
                }
                const auto& serialized = (commit % 2 == 0) ? new_train : old_train;
                for (const auto& key : keys) {
                    if (!transaction->put(key, serialized)) {
                        transaction->rollback();
                        throw std::runtime_error("could not stage adapter update");
                    }
                }
                if (!transaction->commit()) {
                    throw std::runtime_error("could not commit adapter update");
                }
            }
        } catch (...) {
            writer_error = std::current_exception();
        }
    });
    std::thread reader([&] {
        ready.fetch_add(1, std::memory_order_release);
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        try {
            for (std::size_t read = 0; read < kSnapshotReads; ++read) {
                const auto snapshot = repository.loadAdaptersSnapshot();
                if (snapshot.size() != kAdapterCount) {
                    throw std::runtime_error("snapshot returned an incomplete tenant set");
                }
                const auto& first = snapshot.front();
                if (!first.valid || first.train.cores.empty() ||
                    first.train.cores.front().data.empty()) {
                    throw std::runtime_error("snapshot returned an invalid adapter");
                }
                const float marker = first.train.cores.front().data.front();
                if (marker != 1.0f && marker != 2.0f) {
                    throw std::runtime_error("snapshot returned an unknown update marker");
                }
                for (const auto& adapter : snapshot) {
                    if (!adapter.valid || adapter.tenant_id != "tenant-snapshot" ||
                        adapter.train.cores.empty() ||
                        adapter.train.cores.front().data.empty() ||
                        adapter.train.cores.front().data.front() != marker) {
                        throw std::runtime_error(
                            "snapshot mixed updates or crossed tenant boundaries");
                    }
                }
            }
        } catch (...) {
            reader_error = std::current_exception();
        }
    });

    while (ready.load(std::memory_order_acquire) != 2) {
        std::this_thread::yield();
    }
    start.store(true, std::memory_order_release);
    writer.join();
    reader.join();

    if (writer_error) {
        std::rethrow_exception(writer_error);
    }
    if (reader_error) {
        std::rethrow_exception(reader_error);
    }
}

TEST(AdapterRepositorySnapshot, EnforcesExactRecordAndByteLimits) {
    const TemporaryDirectory root;
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path() / "adapter-snapshot-limits-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    themis::tensor::AdapterRepository repository(backend, "tenant-limits");
    ASSERT_TRUE(repository.store("legal", "adapter-a", makeTrain(1.0f)));
    ASSERT_TRUE(repository.store("legal", "adapter-b", makeTrain(2.0f)));

    const auto serialized = makeTrain(1.0f).serialize();
    const std::string first_key = "__adapters__:tenant-limits:legal:adapter-a";
    const std::string second_key = "__adapters__:tenant-limits:legal:adapter-b";
    const auto first_record_size = first_key.size() + serialized.size();
    const auto second_record_size = second_key.size() + serialized.size();

    themis::tensor::AdapterSnapshotLimits limits;
    limits.storage.max_records = 2;
    limits.storage.max_record_bytes =
        std::max(first_record_size, second_record_size);
    limits.storage.max_total_bytes = first_record_size + second_record_size;
    limits.storage.max_elapsed = std::chrono::seconds(5);

    std::size_t visited = 0;
    ASSERT_NO_THROW(repository.forEachAdapterSnapshot(
        limits, [&visited](themis::tensor::GgmlCoreDescriptor&& adapter) {
            EXPECT_TRUE(adapter.valid);
            ++visited;
        }));
    EXPECT_EQ(visited, 2U);

    limits.storage.max_records = 1;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [](themis::tensor::GgmlCoreDescriptor&&) {}),
                 std::runtime_error);
    limits.storage.max_records = 2;

    const auto exact_total_bytes = limits.storage.max_total_bytes;
    limits.storage.max_total_bytes = exact_total_bytes - 1;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [](themis::tensor::GgmlCoreDescriptor&&) {}),
                 std::runtime_error);
    limits.storage.max_total_bytes = exact_total_bytes;

    const auto exact_record_bytes = limits.storage.max_record_bytes;
    limits.storage.max_record_bytes = exact_record_bytes - 1;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [](themis::tensor::GgmlCoreDescriptor&&) {}),
                 std::runtime_error);
}

TEST(AdapterRepositorySnapshot, EnforcesDecodedTrainBudgetsBeforeVisiting) {
    const TemporaryDirectory root;
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path() / "adapter-decoded-snapshot-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    themis::tensor::AdapterRepository repository(backend, "tenant-decoded");
    const auto train = makeTrain(1.0f);
    const auto decoded_train_bytes = train.decodedStorageBytes();
    ASSERT_TRUE(decoded_train_bytes);
    ASSERT_GT(*decoded_train_bytes, sizeof(themis::storage::TTTrain));
    ASSERT_TRUE(repository.store("legal", "adapter-a", train));
    ASSERT_TRUE(repository.store("legal", "adapter-b", makeTrain(2.0f)));

    themis::tensor::AdapterSnapshotLimits limits;
    limits.storage.max_elapsed = std::chrono::seconds(5);
    limits.max_decoded_bytes = *decoded_train_bytes * 2;
    limits.max_decoded_record_bytes = *decoded_train_bytes;
    std::size_t visited = 0;
    ASSERT_NO_THROW(repository.forEachAdapterSnapshot(
        limits, [&visited](themis::tensor::GgmlCoreDescriptor&&) { ++visited; }));
    EXPECT_EQ(visited, 2U);

    limits.max_decoded_record_bytes = *decoded_train_bytes - 1;
    visited = 0;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [&visited](themis::tensor::GgmlCoreDescriptor&&) {
                         ++visited;
                     }),
                 std::runtime_error);
    EXPECT_EQ(visited, 0U);

    limits.max_decoded_record_bytes = *decoded_train_bytes;
    limits.max_decoded_bytes = *decoded_train_bytes * 2 - 1;
    visited = 0;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [&visited](themis::tensor::GgmlCoreDescriptor&&) {
                         ++visited;
                     }),
                 std::runtime_error);
    EXPECT_EQ(visited, 1U);

    limits.max_decoded_bytes = sizeof(themis::storage::TTTrain) - 1;
    limits.max_decoded_record_bytes = sizeof(themis::storage::TTTrain) - 1;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [](themis::tensor::GgmlCoreDescriptor&&) {}),
                 std::invalid_argument);
}

TEST(AdapterRepositorySnapshot, CancelsBetweenRecordCallbacks) {
    const TemporaryDirectory root;
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path() / "adapter-snapshot-cancel-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    themis::tensor::AdapterRepository repository(backend, "tenant-cancel");
    ASSERT_TRUE(repository.store("legal", "adapter-a", makeTrain(1.0f)));
    ASSERT_TRUE(repository.store("legal", "adapter-b", makeTrain(2.0f)));

    std::stop_source cancellation;
    themis::tensor::AdapterSnapshotLimits limits;
    limits.storage.stop_token = cancellation.get_token();
    limits.storage.max_elapsed = std::chrono::seconds(5);
    std::size_t visited = 0;
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [&cancellation, &visited](
                                 themis::tensor::GgmlCoreDescriptor&&) {
                         ++visited;
                         cancellation.request_stop();
                     }),
                 std::runtime_error);
    EXPECT_EQ(visited, 1U);
}

TEST(AdapterRepositorySnapshot, EnforcesElapsedTimeBetweenCallbacks) {
    const TemporaryDirectory root;
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path() / "adapter-snapshot-timeout-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    themis::tensor::AdapterRepository repository(backend, "tenant-timeout");
    ASSERT_TRUE(repository.store("legal", "adapter-a", makeTrain(1.0f)));

    themis::tensor::AdapterSnapshotLimits limits;
    limits.storage.max_elapsed = std::chrono::milliseconds(1);
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [](themis::tensor::GgmlCoreDescriptor&&) {
                         std::this_thread::sleep_for(std::chrono::milliseconds(5));
                     }),
                 std::runtime_error);
}

TEST(AdapterRepositorySnapshot, RejectsCorruptRecordWithoutReturningPartialSet) {
    const TemporaryDirectory root;
    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = (root.path() / "adapter-snapshot-corrupt-db").string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    themis::tensor::AdapterRepository repository(backend, "tenant-corrupt");
    ASSERT_TRUE(repository.store("legal", "adapter-valid", makeTrain(1.0f)));
    ASSERT_TRUE(db->put("__adapters__:tenant-corrupt:legal:adapter-corrupt",
                        "not-a-serialized-train"));

    std::size_t visited = 0;
    themis::tensor::AdapterSnapshotLimits limits;
    limits.storage.max_elapsed = std::chrono::seconds(5);
    EXPECT_THROW(repository.forEachAdapterSnapshot(
                     limits, [&visited](themis::tensor::GgmlCoreDescriptor&&) {
                         ++visited;
                     }),
                 std::runtime_error);
    EXPECT_EQ(visited, 0U);
}

TEST(AdapterRepositorySnapshot, PersistsAdapterForStartupPublisher) {
    const TemporaryDirectory root;
    const char* configured_db_path =
        std::getenv("THEMIS_E2E_ADAPTER_DB_PATH");
    const auto db_path = configured_db_path
        ? std::filesystem::path(configured_db_path)
        : root.path() / "adapter-publisher-db";
    if (configured_db_path && std::filesystem::exists(db_path) &&
        !std::filesystem::is_empty(db_path)) {
        FAIL() << "THEMIS_E2E_ADAPTER_DB_PATH must be a new or empty directory";
    }

    themis::RocksDBWrapper::Config db_config;
    db_config.db_path = db_path.string();
    auto db = std::make_shared<themis::RocksDBWrapper>(db_config);
    ASSERT_TRUE(db->open());

    auto backend = std::make_shared<themis::storage::RocksDBTensorBackend>(db);
    {
        themis::tensor::AdapterRepository repository(backend, "tenant-live");
        ASSERT_TRUE(repository.store("legal", "model-live", makeTrain(1.0f)));
        ASSERT_TRUE(repository.store("legal", "model-peer", makeTrain(1.0f)));
    }
    db->close();
    ASSERT_TRUE(db->open());

    themis::tensor::AdapterRepository reopened(backend, "tenant-live");
    const auto snapshot = reopened.loadAdaptersSnapshot();
    ASSERT_EQ(snapshot.size(), 2U);
    const auto query_adapter = std::find_if(
        snapshot.begin(), snapshot.end(),
        [](const auto& adapter) { return adapter.base_model_id == "model-live"; });
    ASSERT_NE(query_adapter, snapshot.end());
    EXPECT_TRUE(query_adapter->valid);
    EXPECT_EQ(query_adapter->tenant_id, "tenant-live");
    EXPECT_EQ(query_adapter->domain, "legal");
    ASSERT_EQ(query_adapter->train.cores.size(), 1U);
    EXPECT_EQ(query_adapter->train.cores.front().data,
              (std::vector<float>{1.0f, 2.0f}));
    EXPECT_TRUE(std::any_of(snapshot.begin(), snapshot.end(),
        [](const auto& adapter) {
            return adapter.valid && adapter.tenant_id == "tenant-live" &&
                   adapter.domain == "legal" && adapter.base_model_id == "model-peer";
        }));
}
