#include <gtest/gtest.h>

#include "llm/lora_framework/adapter_consistency_checker.h"
#include "llm/lora_framework/adapter_sync_manager.h"
#include "llm/lora_framework/lora_storage_service.h"
#include "sharding/shard_topology.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <system_error>

namespace {
namespace fs = std::filesystem;
using namespace themis::llm::lora;
using namespace themis::sharding;

class AdapterSyncTransport : public ::testing::TestWithParam<const char*> {};

TEST_P(AdapterSyncTransport, LocalPeerWithoutTransportIsNotSynced) {
    std::random_device random;
    const auto root = fs::temp_directory_path() /
        ("themis_adapter_sync_" + std::to_string(random()) + "_" + std::to_string(random()));
    ASSERT_TRUE(fs::create_directory(root));

    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            std::error_code ec;
            fs::remove(root / "test_adapter" / "weights.bin", ec);
            fs::remove(root / "test_adapter" / "metadata.json", ec);
            fs::remove(root / "test_adapter", ec);
            fs::remove(root, ec);
        }
    } cleanup{root};

    LoRAStorageService::Config storage_config;
    storage_config.backend = LoRAStorageService::Backend::FileSystem;
    storage_config.filesystem_path = root.string();
    storage_config.enable_versioning = false;
    auto storage = std::make_shared<LoRAStorageService>(storage_config);
    auto topology = std::make_shared<ShardTopology>(ShardTopology::Config{});
    ShardInfo shard;
    shard.shard_id = "local";
    shard.primary_endpoint = GetParam();
    shard.is_healthy = true;
    topology->addShard(shard);

    auto checker = std::make_shared<AdapterConsistencyChecker>();
    AdapterSyncManager::Config config;
    config.replication_factor = 1;
    config.enable_auto_sync = false;
    AdapterSyncManager manager(config, storage, topology, checker);

    AdapterWeights weights;
    weights.data = {1, 2, 3, 4};
    weights.size_bytes = weights.data.size();
    AdapterMetadata metadata;
    metadata.adapter_id = "test_adapter";
    metadata.base_model = "test_model";
    metadata.version = "1";
    metadata.updated_at = std::chrono::system_clock::now();
    metadata.checksum = checker->calculateChecksum(weights.data);
    ASSERT_TRUE(storage->saveAdapter(metadata.adapter_id, weights, metadata));
    ASSERT_EQ(manager.discoverPeers().size(), 1);

    EXPECT_FALSE(manager.syncAdapter(metadata.adapter_id));
    const auto status = manager.getSyncStatus(metadata.adapter_id);
    EXPECT_FALSE(status.is_synced);
    EXPECT_EQ(status.local_version, "1");
    EXPECT_EQ(status.sync_failure_count, 1);
    const auto stats = manager.getStats();
    EXPECT_EQ(stats["successful_syncs"].get<uint64_t>(), 0);
    EXPECT_EQ(stats["sync_failures"].get<uint64_t>(), 1);
}
INSTANTIATE_TEST_SUITE_P(LocalEndpoints, AdapterSyncTransport,
                         ::testing::Values("localhost:8081", "127.0.0.1:8082"));
}  // namespace
