#include <gtest/gtest.h>

#include "storage/rocksdb_wrapper.h"
#include "storage/tensor_network_storage_engine.h"
#include "tensor/adapter_repository.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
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
