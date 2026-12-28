#include <gtest/gtest.h>

#include "llama_cpp/llama_cpp_plugin.h"
#include "llm/model_lease.h"

#include <filesystem>
#include <fstream>

namespace {

nlohmann::json cpuPlacement(const std::string& model_id,
                            std::string digest) {
    return {
        {"placement_request", {
            {"profile_id", "test-profile"},
            {"model_id", model_id},
            {"artifact_sha256", std::move(digest)},
            {"quantization", "f16"},
            {"attention", "full"},
            {"placement_profile", "cpu-dominant"},
            {"kv_residency", "host-only"},
            {"host", {
                {"schema_version", 1},
                {"generation", 1},
                {"available_ram_bytes", 1ULL << 30},
                {"available_vram_bytes", 0},
                {"disk_io_budget_bytes", 1ULL << 30},
                {"available_backends", nlohmann::json::array({"cpu"})},
                {"devices", nlohmann::json::array()},
                {"device_capacity", nlohmann::json::array()}}},
            {"context_tokens", 128},
            {"output_tokens", 1},
            {"batch_size", 1},
            {"sequence_count", 1},
            {"kv_cache_precision", "f16"},
            {"devices", nlohmann::json::array()},
            {"use_mmap", false},
            {"use_mlock", false}}}};
}

TEST(LlamaPlacementIntegration, PublicLoadRejectsMissingPlacement) {
    themis::llamacpp::LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel("missing.gguf", nlohmann::json::object()));
    EXPECT_FALSE(plugin.isModelLoaded());
}

TEST(LlamaPlacementIntegration, PublicLoadRejectsMissingKvResidencyPolicy) {
    auto config = cpuPlacement("missing-policy.gguf", std::string(64, '0'));
    config["placement_request"].erase("kv_residency");
    themis::llamacpp::LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel("missing-policy.gguf", config));
    EXPECT_FALSE(plugin.isModelLoaded());
}

TEST(LlamaPlacementIntegration, PublicLoadRejectsUnknownKvResidencyPolicy) {
    auto config = cpuPlacement("unknown-policy.gguf", std::string(64, '0'));
    config["placement_request"]["kv_residency"] = "auto";
    themis::llamacpp::LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel("unknown-policy.gguf", config));
    EXPECT_FALSE(plugin.isModelLoaded());
}

TEST(LlamaPlacementIntegration, DigestMismatchDoesNotAcquireOrLoad) {
    const auto path = std::filesystem::temp_directory_path() /
                      "themis-placement-mismatch.gguf";
    {
        std::ofstream file(path, std::ios::binary);
        file.write("GGUF", 4);
    }
    themis::llamacpp::LlamaCppPlugin plugin;
    EXPECT_FALSE(plugin.loadModel(
        path.string(), cpuPlacement(path.string(), std::string(64, '0'))));
    EXPECT_FALSE(plugin.isModelLoaded());
    std::filesystem::remove(path);
}

TEST(LlamaPlacementIntegration, LeaseRollbackLeavesCapacityAvailable) {
    themis::llm::ModelHostInventory inventory;
    inventory.generation = 7;
    inventory.available_ram_bytes = 100;
    themis::llm::ModelLeaseRegistry registry(inventory);
    const auto request = themis::llm::ModelLeaseRegistry::forAdmission(
        7, "rollback", 100, 0);
    {
        auto lease = registry.acquire(request);
        ASSERT_TRUE(lease.active());
    }
    EXPECT_EQ(registry.snapshot().kv_bytes, 0);
    EXPECT_EQ(registry.snapshot().active_leases, 0);
}

} // namespace
