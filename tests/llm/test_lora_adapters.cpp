/**
 * @file test_lora_adapters.cpp
 * @brief Comprehensive tests for LoRA adapter management
 * 
 * Tests LoRA adapter functionality:
 * - Adapter loading/unloading
 * - Adapter switching verification
 * - Concurrent adapter access
 * - Adapter state consistency
 * - Multi-adapter management
 * 
 * Best Practices Applied:
 * - Real adapter operations (when available)
 * - State consistency validation
 * - Resource management
 * - Concurrent access testing
 * 
 * @author ThemisDB Team
 * @date January 2026
 */

#include <gtest/gtest.h>
#include "../test_performance_helpers.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <thread>
#include <atomic>
#include <chrono>
#include <vector>
#include <fstream>
#include <limits>
#include <array>
#include <cstring>

// Conditional compilation for LLM support
#ifdef THEMIS_ENABLE_LLM
#include "llm/llm_plugin_interface.h"
#include "llm/multi_lora_manager.h"
#include "llm/model_loader.h"
#include "llm/gguf_loader.h"
#include "llm/llama_wrapper.h"
#include <ggml.h>
#include <gguf.h>
#include <llama.h>
using themis::llm::InferenceRequest;
using themis::llm::MultiLoRAManager;
using themis::llm::LoRASlot;
#endif

using namespace themis;

namespace fs = std::filesystem;

/**
 * Test fixture for LoRA adapter tests
 */
class LoRAAdapterTest : public ::testing::Test {
protected:
    void SetUp() override {
        test_dir_ = fs::temp_directory_path() / "themis_lora_test";
        fs::create_directories(test_dir_);
    }
    
    void TearDown() override {
        if (fs::exists(test_dir_)) {
            fs::remove_all(test_dir_);
        }
    }
    
    // Helper to create mock adapter file
    std::string createMockAdapter(const std::string& name, size_t size_bytes = 1024) {
        auto path = test_dir_ / (name + ".bin");
        std::ofstream file(path, std::ios::binary);
        
        for (size_t i = 0; i < size_bytes; ++i) {
            file.put(static_cast<char>(i % 256));
        }
        
        file.close();
        return path.string();
    }

#ifdef THEMIS_ENABLE_LLM
    std::unique_ptr<MultiLoRAManager> createManager(size_t max_slots = 16) const {
        MultiLoRAManager::Config config;
        config.max_lora_slots = max_slots;
        config.lora_base_dir = test_dir_.string();
        config.lora_ttl = std::chrono::seconds(0);
        config.multi_gpu.enabled = false;
        return std::make_unique<MultiLoRAManager>(config);
    }

    bool createCompatibleAdapter(const std::string& model_path, const std::string& adapter_path) const {
        ggml_context* model_tensors_raw = nullptr;
        std::unique_ptr<gguf_context, decltype(&gguf_free)> model_gguf(
            gguf_init_from_file(model_path.c_str(), {true, &model_tensors_raw}), gguf_free);
        std::unique_ptr<ggml_context, decltype(&ggml_free)> model_tensors(model_tensors_raw, ggml_free);
        if (!model_gguf || !model_tensors) return false;
        const auto arch_key = gguf_find_key(model_gguf.get(), "general.architecture");
        const auto* weight = ggml_get_tensor(model_tensors.get(), "blk.0.attn_q.weight");
        if (arch_key < 0 || gguf_get_kv_type(model_gguf.get(), arch_key) != GGUF_TYPE_STRING ||
            std::string(gguf_get_val_str(model_gguf.get(), arch_key)) != "llama" || !weight ||
            weight->ne[0] <= 0 || weight->ne[1] <= 0 ||
            weight->ne[0] > 1000000 || weight->ne[1] > 1000000) {
            return false;
        }

        const auto bytes = static_cast<size_t>(weight->ne[0] + weight->ne[1]) * sizeof(float);
        ggml_init_params params{bytes + 1024 * 1024, nullptr, false};
        std::unique_ptr<ggml_context, decltype(&ggml_free)> tensors(ggml_init(params), ggml_free);
        std::unique_ptr<gguf_context, decltype(&gguf_free)> adapter(gguf_init_empty(), gguf_free);
        if (!tensors || !adapter) return false;
        auto* a = ggml_new_tensor_2d(tensors.get(), GGML_TYPE_F32, weight->ne[0], 1);
        auto* b = ggml_new_tensor_2d(tensors.get(), GGML_TYPE_F32, 1, weight->ne[1]);
        if (!a || !b) return false;
        ggml_set_name(a, "blk.0.attn_q.weight.lora_a");
        ggml_set_name(b, "blk.0.attn_q.weight.lora_b");
        std::fill_n(static_cast<float*>(a->data), weight->ne[0], 0.01f);
        std::fill_n(static_cast<float*>(b->data), weight->ne[1], 0.01f);
        gguf_set_val_str(adapter.get(), "general.type", "adapter");
        gguf_set_val_str(adapter.get(), "general.architecture", "llama");
        gguf_set_val_str(adapter.get(), "adapter.type", "lora");
        gguf_set_val_f32(adapter.get(), "adapter.lora.alpha", 1.0f);
        gguf_add_tensor(adapter.get(), a);
        gguf_add_tensor(adapter.get(), b);
        return gguf_write_to_file(adapter.get(), adapter_path.c_str(), false);
    }
#endif
    
    fs::path test_dir_;
};

// ═══════════════════════════════════════════════════════════
// Adapter Loading Tests
// ═══════════════════════════════════════════════════════════

/**
 * Test basic adapter loading
 * Acceptance Criteria:
 * - Adapter loads successfully
 * - Adapter is registered in system
 * - Can be retrieved after loading
 */
TEST_F(LoRAAdapterTest, Loading_BasicLoad) {
    auto adapter_path = createMockAdapter("test_adapter");
    ASSERT_TRUE(fs::exists(adapter_path));
    
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    ASSERT_TRUE(manager->loadLoRA("test_adapter", adapter_path, "base_model", 1.0f));
    EXPECT_TRUE(manager->isLoRALoaded("test_adapter"));
    EXPECT_NE(manager->getLoRA("test_adapter"), nullptr);
#endif
}

/**
 * Test loading multiple adapters
 * Acceptance Criteria:
 * - Multiple adapters can be loaded
 * - Each adapter is tracked separately
 * - No conflicts between adapters
 */
TEST_F(LoRAAdapterTest, Loading_MultipleAdapters) {
    std::vector<std::string> adapters = {};

    for (int i = 0; i < 5; ++i) {
        adapters.push_back(createMockAdapter("adapter_" + std::to_string(i)));
    }
    
    for (const auto& adapter : adapters) {
        ASSERT_TRUE(fs::exists(adapter));
    }
    
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager(adapters.size());
    for (size_t i = 0; i < adapters.size(); ++i) {
        ASSERT_TRUE(manager->loadLoRA("adapter_" + std::to_string(i),
                                      adapters[i], "base_model", 1.0f));
    }

    EXPECT_EQ(manager->listLoRAs("base_model").size(), adapters.size());
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(manager->isLoRALoaded("adapter_" + std::to_string(i)));
    }
#endif
}

/**
 * Test adapter loading with invalid path
 * Acceptance Criteria:
 * - Invalid path is rejected gracefully
 * - Appropriate error returned
 * - System remains stable
 */
TEST_F(LoRAAdapterTest, Loading_InvalidPath) {
    std::string invalid_path = "/nonexistent/adapter.bin";
    
    EXPECT_FALSE(fs::exists(invalid_path));
    
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    EXPECT_FALSE(manager->loadLoRA("invalid", invalid_path, "base_model", 1.0f));
    EXPECT_FALSE(manager->isLoRALoaded("invalid"));
#endif
}

#ifdef THEMIS_ENABLE_LLM
TEST_F(LoRAAdapterTest, Loading_RejectsConflictingIdentity) {
    const auto path = createMockAdapter("identity");
    const auto other = createMockAdapter("other");
    auto manager = createManager();
    using themis::llm::GPUPlacement;

    EXPECT_FALSE(manager->loadLoRA("nonfinite", path, "model",
                                   std::numeric_limits<float>::infinity()));
    ASSERT_TRUE(manager->loadLoRA("id", path, "model", false, 1.0f));
    EXPECT_TRUE(manager->loadLoRA("id", path, "model", false, 1.0f));
    EXPECT_TRUE(manager->loadLoRA("id", (test_dir_ / "." / "identity.bin").string(),
                                  "model", false, 1.0f));
    EXPECT_FALSE(manager->loadLoRA("id", other, "model", false, 1.0f));
    EXPECT_FALSE(manager->loadLoRA("id", path, "other-model", false, 1.0f));
    EXPECT_FALSE(manager->loadLoRA("id", path, "model", false, 0.5f));
    EXPECT_FALSE(manager->loadLoRA("id", path, "model", true, 1.0f));
    EXPECT_FALSE(manager->loadLoRA("id", path, "model", false, GPUPlacement::MULTI_GPU, 1.0f));
    EXPECT_FALSE(manager->loadLoRA("id", path, "model",
                                   std::numeric_limits<float>::quiet_NaN()));

    // Same pathname, length and timestamp: metadata-only cache keys cannot detect this.
    const auto timestamp = fs::last_write_time(path);
    {
        std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
        ASSERT_TRUE(file.good());
        file.put(static_cast<char>(42));
        ASSERT_TRUE(file.good());
    }
    fs::last_write_time(path, timestamp);
    EXPECT_FALSE(manager->loadLoRA("id", path, "model", false, 1.0f));
    const auto info = manager->getLoRAInfo("id");
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->base_model_id, "model");
    EXPECT_FLOAT_EQ(info->scale, 1.0f);
    ASSERT_TRUE(manager->unloadLoRA("id"));
    EXPECT_TRUE(manager->loadLoRA("id", path, "model", false, 1.0f));
}

TEST_F(LoRAAdapterTest, Loading_ConcurrentConflictsRemainRejected) {
    const auto path = createMockAdapter("concurrent-identity");
    auto manager = createManager();
    ASSERT_TRUE(manager->loadLoRA("id", path, "model", false, 1.0f));
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 50; ++i) {
                if (!manager->loadLoRA("id", path, "model", false, 1.0f) ||
                    manager->loadLoRA("id", path, "other", false, 1.0f)) {
                    ++failures;
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();
    EXPECT_EQ(failures.load(), 0);
}

TEST_F(LoRAAdapterTest, Loading_ConcurrentSnapshotAndUnload) {
    const auto path = createMockAdapter("concurrent-snapshot");
    auto manager = createManager();
    ASSERT_TRUE(manager->loadLoRA("id", path, "model", false, 1.0f));
    std::atomic<int> failures{0};
    std::thread reader([&] {
        for (int i = 0; i < 200; ++i) {
            const auto info = manager->getLoRAInfo("id");
            if (info && (info->base_model_id != "model" || info->scale != 1.0f)) {
                ++failures;
            }
        }
    });
    for (int i = 0; i < 50; ++i) {
        if (!manager->unloadLoRA("id") ||
            !manager->loadLoRA("id", path, "model", false, 1.0f)) {
            ++failures;
        }
    }
    reader.join();
    EXPECT_EQ(failures.load(), 0);
}

TEST_F(LoRAAdapterTest, Loading_DefaultQuantizationUsesOneConcurrentConfigSnapshot) {
    // A real GGUF tensor lets the existing quantization path read actual tensor
    // bytes, rather than its size-based fallback for non-GGUF files.
    const auto adapter_path = (test_dir_ / "snapshot.gguf").string();
    {
        std::unique_ptr<gguf_context, decltype(&gguf_free)> gguf(gguf_init_empty(), gguf_free);
        ggml_init_params params{1024 * 1024, nullptr, false};
        std::unique_ptr<ggml_context, decltype(&ggml_free)> ggml(ggml_init(params), ggml_free);
        ASSERT_NE(gguf, nullptr);
        ASSERT_NE(ggml, nullptr);
        gguf_set_val_str(gguf.get(), "general.architecture", "llama");
        gguf_set_val_str(gguf.get(), "adapter.type", "lora");
        auto* tensor = ggml_new_tensor_2d(ggml.get(), GGML_TYPE_F32, 2, 2);
        ASSERT_NE(tensor, nullptr);
        ggml_set_name(tensor, "blk.0.attn_q.weight.lora_a");
        const std::array<float, 4> values{1.0f, 0.5f, -0.5f, -1.0f};
        std::memcpy(tensor->data, values.data(), sizeof(values));
        gguf_add_tensor(gguf.get(), tensor);
        ASSERT_TRUE(gguf_write_to_file(gguf.get(), adapter_path.c_str(), false));
    }
    {
        themis::llm::GGUFLoader loader;
        ASSERT_TRUE(loader.parseFile(adapter_path));
        ASSERT_FALSE(loader.getTensorData("blk.0.attn_q.weight.lora_a").empty());
    }

    MultiLoRAManager::Config config;
    config.lora_base_dir = test_dir_.string();
    config.lora_ttl = std::chrono::seconds(0);
    config.quantization.mode = themis::llm::QuantizationMode::NONE;
    config.quantization.calibration_samples = 31;
    MultiLoRAManager manager(config);
    std::atomic<bool> done{false};
    std::atomic<int> updates{0};
    std::thread setter([&] {
        auto quant = config.quantization;
        while (!done.load()) {
            quant.enabled = !quant.enabled;
            quant.calibration_samples = quant.enabled ? 73 : 31;
            manager.setQuantizationConfig(quant);
            ++updates;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });
    while (updates.load() == 0) std::this_thread::yield();
    int failures = 0;
    for (int i = 0; i < 8; ++i) {
        if (!manager.loadLoRA("id", adapter_path, "model", 1.0f)) {
            ++failures;
            break;
        }
        // The setter changes only configuration; this thread exclusively owns
        // slot access and lifecycle until it finishes inspecting the borrowed slot.
        const auto* slot = manager.getLoRA("id");
        if (!slot || slot->requested_quantization != slot->registration_quantization.enabled ||
            slot->registration_quantization.calibration_samples !=
                (slot->registration_quantization.enabled ? 73 : 31)) {
            ++failures;
        }
        if (!manager.unloadLoRA("id")) {
            ++failures;
            break;
        }
    }
    done.store(true);
    setter.join();
    EXPECT_EQ(failures, 0);
}

TEST_F(LoRAAdapterTest, StagedReplacementKeepsPreviousAdapterAdmitted) {
    const auto previous = (test_dir_ / "staged-previous.gguf").string();
    const auto replacement = (test_dir_ / "staged-replacement.gguf").string();
    const auto write_adapter = [](const std::string& path, float value) {
        std::unique_ptr<gguf_context, decltype(&gguf_free)>
            gguf(gguf_init_empty(), gguf_free);
        ggml_init_params params{1024 * 1024, nullptr, false};
        std::unique_ptr<ggml_context, decltype(&ggml_free)>
            ggml(ggml_init(params), ggml_free);
        if (!gguf || !ggml) {
            return false;
        }
        gguf_set_val_str(gguf.get(), "general.architecture", "llama");
        gguf_set_val_str(gguf.get(), "adapter.type", "lora");
        auto* tensor =
            ggml_new_tensor_2d(ggml.get(), GGML_TYPE_F32, 2, 2);
        if (!tensor) {
            return false;
        }
        ggml_set_name(tensor, "blk.0.attn_q.weight.lora_a");
        const std::array<float, 4> values{
            value, value, -value, -value};
        std::memcpy(tensor->data, values.data(), sizeof(values));
        gguf_add_tensor(gguf.get(), tensor);
        return gguf_write_to_file(
            gguf.get(), path.c_str(), false);
    };
    ASSERT_TRUE(write_adapter(previous, 0.5f));
    ASSERT_TRUE(write_adapter(replacement, 1.5f));
    auto manager = createManager();
    manager->setApplyAdapterFn(
        [](const LoRASlot&) { return true; });

    ASSERT_TRUE(manager->loadLoRA("adapter", previous, "model"));
    ASSERT_EQ(manager->getLoRAInfo("adapter")->path, previous);
    ASSERT_TRUE(manager->applyLoRA("adapter", nullptr));

    ASSERT_TRUE(manager->loadLoRAStaged("adapter", replacement, "model"));
    ASSERT_EQ(manager->getLoRAInfo("adapter")->path, previous)
        << "the active registry must continue to expose the prior version";
    EXPECT_TRUE(manager->applyLoRA("adapter", nullptr));

    ASSERT_TRUE(manager->discardStagedLoRA("adapter"));
    EXPECT_EQ(manager->getLoRAInfo("adapter")->path, previous);

    ASSERT_TRUE(manager->loadLoRAStaged("adapter", replacement, "model"));
    ASSERT_TRUE(manager->admitLoRA("adapter"));
    EXPECT_EQ(manager->getLoRAInfo("adapter")->path, replacement);
    EXPECT_TRUE(manager->applyLoRA("adapter", nullptr));
}

TEST_F(LoRAAdapterTest, MoveTransfersPendingStagedAdapter) {
    const auto path = createMockAdapter("staged-move");
    MultiLoRAManager::Config config;
    config.lora_base_dir = test_dir_.string();
    config.lora_ttl = std::chrono::seconds{0};
    MultiLoRAManager source(config);
    source.setApplyAdapterFn(
        [](const LoRASlot&) { return true; });
    ASSERT_TRUE(source.loadLoRAStaged("adapter", path, "model"));

    MultiLoRAManager destination(std::move(source));
    EXPECT_TRUE(destination.admitLoRA("adapter"));
    ASSERT_TRUE(destination.getLoRAInfo("adapter").has_value());
    EXPECT_EQ(destination.getLoRAInfo("adapter")->path, path);
}

TEST_F(LoRAAdapterTest, DiscardedNewStagingCannotBeAdmitted) {
    const auto path = createMockAdapter("staged-discard-new");
    MultiLoRAManager::Config config;
    config.lora_base_dir = test_dir_.string();
    config.lora_ttl = std::chrono::seconds{0};
    config.max_lora_slots = 2;
    MultiLoRAManager manager(config);
    ASSERT_TRUE(manager.loadLoRAStaged("new", path, "model"));
    ASSERT_TRUE(manager.discardStagedLoRA("new"));
    EXPECT_FALSE(manager.admitLoRA("new"));
    EXPECT_FALSE(manager.getLoRAInfo("new").has_value());
}

TEST_F(LoRAAdapterTest, Loading_RejectsReusedIdWithDifferentArtifactIdentity) {
    auto manager = createManager();
    const auto original_path = createMockAdapter("identity-original");
    const auto duplicate_path = createMockAdapter("identity-duplicate");

    ASSERT_TRUE(manager->loadLoRA("immutable-id", original_path, "base_model", 1.0f));
    EXPECT_TRUE(manager->loadLoRA("immutable-id", original_path, "base_model", 1.0f));
    EXPECT_FALSE(manager->loadLoRA("immutable-id", duplicate_path, "base_model", 1.0f));

    {
        std::ofstream changed_file(original_path, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(changed_file);
        changed_file << "different adapter bytes";
        changed_file.close();
        ASSERT_FALSE(changed_file.fail());
    }

    EXPECT_FALSE(manager->loadLoRA("immutable-id", original_path, "base_model", 1.0f));
}

TEST_F(LoRAAdapterTest, Binding_RejectsWrongModelContextAndActiveRebind) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path || !fs::exists(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a llama GGUF model";
    }
    const auto adapter_path = (test_dir_ / "binding.gguf").string();
    ASSERT_TRUE(createCompatibleAdapter(model_path, adapter_path));

    themis::llm::LazyModelLoader::Config model_config;
    model_config.max_models = 1;
    model_config.default_n_gpu_layers = 0;
    model_config.default_n_ctx = 512;
    model_config.prefer_custom_gguf_loader = false;
    themis::llm::LazyModelLoader loader_a(model_config);
    themis::llm::LazyModelLoader loader_b(model_config);
    const auto options = nlohmann::json{
        {"n_ctx", 512}, {"n_batch", 512}, {"n_threads", 1}, {"n_gpu_layers", 0}};
    const auto a = loader_a.getOrLoadModelShared("model-a", model_path, options);
    const auto b = loader_b.getOrLoadModelShared("model-b", model_path, options);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    auto* model_a = reinterpret_cast<llama_model*>(a->model_handle);
    auto* model_b = reinterpret_cast<llama_model*>(b->model_handle);
    auto* context_a = reinterpret_cast<llama_context*>(a->context_handle);
    auto* context_b = reinterpret_cast<llama_context*>(b->context_handle);
    ASSERT_NE(model_a, nullptr);
    ASSERT_NE(model_b, nullptr);
    ASSERT_NE(model_a, model_b);
    ASSERT_NE(context_a, nullptr);
    ASSERT_NE(context_b, nullptr);

    auto manager = createManager();
    ASSERT_TRUE(manager->loadLoRA("adapter", adapter_path, "base", 1.0f));
    ASSERT_TRUE(manager->initializeLoRAWithModel("adapter", model_a));
    EXPECT_FALSE(manager->applyLoRA("adapter", context_b));
    ASSERT_TRUE(manager->applyLoRA("adapter", context_a));
    EXPECT_FALSE(manager->applyLoRA("adapter", context_b));
    EXPECT_FALSE(manager->initializeLoRAWithModel("adapter", model_b));
    themis::llm::lora_gguf::BaseModelIdentity next_generation;
    next_generation.generation = 1;
    EXPECT_FALSE(manager->initializeLoRAWithModel("adapter", model_a, next_generation));
    const auto* slot = manager->getLoRA("adapter");
    ASSERT_NE(slot, nullptr);
    EXPECT_EQ(slot->bound_model, model_a);
    ASSERT_EQ(slot->applied_contexts.size(), 1u);
    EXPECT_EQ(slot->applied_contexts.front(), context_a);
    ASSERT_TRUE(manager->removeLoRA("adapter", context_a));
    ASSERT_TRUE(manager->initializeLoRAWithModel("adapter", model_b));
    ASSERT_TRUE(manager->applyLoRA("adapter", context_b));
    ASSERT_TRUE(manager->removeLoRA("adapter", context_b));
}

TEST_F(LoRAAdapterTest, Binding_ProtectsAppliedAdapterDuringRealDecode) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path || !fs::exists(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a llama GGUF model";
    }
    const auto adapter_path = (test_dir_ / "active.gguf").string();
    ASSERT_TRUE(createCompatibleAdapter(model_path, adapter_path));
    const auto other_path = createMockAdapter("other-capacity");

    themis::llm::LazyModelLoader::Config model_config;
    model_config.max_models = 1;
    model_config.default_n_gpu_layers = 0;
    model_config.default_n_ctx = 512;
    model_config.prefer_custom_gguf_loader = false;
    themis::llm::LazyModelLoader loader(model_config);
    auto cached = loader.getOrLoadModelShared(
        "active-model", model_path,
        {{"n_ctx", 512}, {"n_batch", 512}, {"n_threads", 1}, {"n_gpu_layers", 0}});
    ASSERT_NE(cached, nullptr);
    auto* model = reinterpret_cast<llama_model*>(cached->model_handle);
    auto* context = reinterpret_cast<llama_context*>(cached->context_handle);
    ASSERT_NE(model, nullptr);
    ASSERT_NE(context, nullptr);
    const auto* vocab = llama_model_get_vocab(model);
    ASSERT_NE(vocab, nullptr);
    const llama_token bos = llama_vocab_bos(vocab);
    ASSERT_GE(bos, 0);

    auto manager = createManager(1);
    ASSERT_TRUE(manager->loadLoRA("active", adapter_path, "base", 1.0f));
    ASSERT_TRUE(manager->initializeLoRAWithModel("active", model));
    ASSERT_TRUE(manager->applyLoRA("active", context));

    std::atomic<bool> started{false};
    std::atomic<bool> finish{false};
    std::atomic<int> decode_error{0};
    std::thread inference([&] {
        int iterations = 0;
        do {
            llama_token token = bos;
            auto batch = llama_batch_get_one(&token, 1);
            if (llama_decode(context, batch) != 0) {
                ++decode_error;
                started.store(true);
                break;
            }
            started.store(true);
            ++iterations;
        } while (!finish.load() && iterations < 256);
        llama_synchronize(context);
    });
    while (!started.load()) std::this_thread::yield();
    for (int i = 0; i < 8; ++i) {
        EXPECT_FALSE(manager->unloadLoRA("active", true));
        EXPECT_EQ(manager->evictLRU(), 0u);
        EXPECT_EQ(manager->evictResourceAware(), 0u);
        EXPECT_EQ(manager->evictExpired(), 0u);
        EXPECT_FALSE(manager->loadLoRA("other", other_path, "base", 1.0f));
        EXPECT_FALSE(manager->migrateLoRAToGPU("active", 1));
    }
    // The loader may drop its cache entry, but this request still owns the model/context.
    EXPECT_TRUE(loader.unloadModel("active-model", true));
    finish.store(true);
    inference.join();
    EXPECT_EQ(decode_error.load(), 0);
    EXPECT_TRUE(manager->isLoRALoaded("active"));
    ASSERT_TRUE(manager->removeLoRA("active", context));
    EXPECT_TRUE(manager->unloadLoRA("active", true));
    EXPECT_TRUE(manager->loadLoRA("other", other_path, "base", 1.0f));
}

TEST_F(LoRAAdapterTest, Wrapper_CancelledRequestReleasesNativeAttachment) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (!model_path || !fs::exists(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a llama GGUF model";
    }
    const auto adapter_path = (test_dir_ / "wrapper.gguf").string();
    ASSERT_TRUE(createCompatibleAdapter(model_path, adapter_path));
    themis::llm::LlamaWrapper::Config config;
    config.n_gpu_layers = 0;
    config.n_ctx = 512;
    config.n_batch = 512;
    config.n_threads = 1;
    config.use_kv_cache_reuse = false;
    config.enable_output_validation = false;
    config.lazy_loader_config.default_n_gpu_layers = 0;
    config.lazy_loader_config.default_n_ctx = 512;
    config.lazy_loader_config.prefer_custom_gguf_loader = false;
    config.multi_lora_config.lora_base_dir = test_dir_.string();
    config.multi_lora_config.lora_ttl = std::chrono::seconds(0);
    themis::llm::LlamaWrapper wrapper(config);
    ASSERT_TRUE(wrapper.loadModel(model_path));
    ASSERT_TRUE(wrapper.loadLoRA("adapter", adapter_path));

    auto stop = std::make_shared<std::atomic<bool>>(false);
    std::atomic<bool> in_callback{false};
    std::atomic<bool> release_callback{false};
    std::atomic<bool> done{false};
    InferenceRequest request;
    request.prompt = "Hello";
    request.max_tokens = 32;
    request.lora_adapter_id = "adapter";
    request.cancellation_token = stop;
    request.stream_callback = [&](const std::string&) {
        in_callback.store(true);
        while (!release_callback.load()) std::this_thread::yield();
    };
    themis::llm::InferenceResponse response;
    std::exception_ptr error;
    std::thread worker([&] {
        try {
            response = wrapper.generate(request);
        } catch (...) {
            error = std::current_exception();
        }
        done.store(true);
    });
    const auto wait_until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!in_callback.load() && !done.load() &&
           std::chrono::steady_clock::now() < wait_until) {
        std::this_thread::yield();
    }
    const bool observed_callback = in_callback.load();
    bool unloaded_during_request = false;
    if (observed_callback) {
        unloaded_during_request = wrapper.unloadLoRA("adapter");
        EXPECT_EQ(wrapper.loraManager()->evictResourceAware(), 0u);
    }
    stop->store(true);
    release_callback.store(true);
    worker.join();
    ASSERT_EQ(error, nullptr);
    ASSERT_TRUE(observed_callback);
    EXPECT_FALSE(unloaded_during_request);
    EXPECT_FALSE(response.success);
    EXPECT_EQ(response.error_message, "Request cancelled");
    EXPECT_TRUE(wrapper.unloadLoRA("adapter"));
}

TEST_F(LoRAAdapterTest, BatchInference_FailsClosedWhenAdapterApplicationFails) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    if (model_path == nullptr || !fs::exists(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a GGUF model to exercise batch inference";
    }

    themis::llm::LazyModelLoader::Config model_config;
    model_config.max_models = 1;
    model_config.default_n_gpu_layers = 0;
    model_config.default_n_ctx = 512;
    model_config.prefer_custom_gguf_loader = false;
    themis::llm::LazyModelLoader model_loader(model_config);
    const auto loaded_model = model_loader.getOrLoadModelShared(
        "batch-fail-closed-test",
        model_path,
        {{"n_ctx", 512}, {"n_batch", 512}, {"n_threads", 1}, {"n_gpu_layers", 0}});
    ASSERT_NE(loaded_model, nullptr);
    auto* context = reinterpret_cast<llama_context*>(loaded_model->context_handle);
    ASSERT_NE(context, nullptr);

    MultiLoRAManager::Config config;
    config.max_lora_slots = 16;
    config.lora_base_dir = test_dir_.string();
    config.lora_ttl = std::chrono::seconds(0);
    config.multi_gpu.enabled = false;
    config.enable_multi_lora_batch = true;
    auto manager = std::make_unique<MultiLoRAManager>(config);
    ASSERT_TRUE(manager->loadLoRA(
        "z-failing", createMockAdapter("z-failing"), "base_model", 1.0f));
    const auto initial_count = manager->getUsageHeatmap()[0]["use_count"].get<size_t>();

    InferenceRequest failing_request;
    failing_request.prompt = "must not be generated";
    failing_request.request_id = "failed-request";
    InferenceRequest missing_request;
    missing_request.prompt = "missing adapter";
    missing_request.request_id = "missing-request";
    InferenceRequest second_failing_request = failing_request;
    second_failing_request.request_id = "second-failed-request";

    const std::vector<std::pair<InferenceRequest, std::string>> requests = {
        {failing_request, "z-failing"},
        {missing_request, "a-missing"},
        {second_failing_request, "z-failing"},
    };
    const auto responses = manager->batchInferenceMultiLoRA(requests, context);

    ASSERT_EQ(responses.size(), requests.size());
    EXPECT_EQ(responses[0].request_id, "failed-request");
    EXPECT_FALSE(responses[0].success);
    EXPECT_TRUE(responses[0].text.empty());
    EXPECT_FALSE(responses[0].lora_used.has_value());
    EXPECT_NE(responses[0].error_message.find("Failed to apply LoRA"), std::string::npos);

    EXPECT_EQ(responses[1].request_id, "missing-request");
    EXPECT_FALSE(responses[1].success);
    EXPECT_TRUE(responses[1].text.empty());
    EXPECT_FALSE(responses[1].lora_used.has_value());
    EXPECT_NE(responses[1].error_message.find("LoRA not loaded"), std::string::npos);

    EXPECT_EQ(responses[2].request_id, "second-failed-request");
    EXPECT_FALSE(responses[2].success);
    EXPECT_TRUE(responses[2].text.empty());
    EXPECT_FALSE(responses[2].lora_used.has_value());
    EXPECT_NE(responses[2].error_message.find("Failed to apply LoRA"), std::string::npos);
    // One group lookup and one application attempt, but no per-request increments.
    EXPECT_EQ(manager->getUsageHeatmap()[0]["use_count"].get<size_t>(), initial_count + 2);
}

TEST_F(LoRAAdapterTest, BatchInference_AccountsForAppliedGroupAndRequests) {
    const char* model_path = std::getenv("THEMIS_TEST_MODEL_PATH");
    const char* adapter_path = std::getenv("THEMIS_TEST_LORA_PATH");
    if (!model_path || !fs::exists(model_path)) {
        GTEST_SKIP() << "Set THEMIS_TEST_MODEL_PATH to a GGUF model";
    }
    const auto generated_adapter = (test_dir_ / "batch-adapter.gguf").string();
    if (!adapter_path) {
        ASSERT_TRUE(createCompatibleAdapter(model_path, generated_adapter));
        adapter_path = generated_adapter.c_str();
    }
    ASSERT_TRUE(fs::exists(adapter_path));

    themis::llm::LazyModelLoader::Config model_config;
    model_config.max_models = 1;
    model_config.default_n_gpu_layers = 0;
    model_config.default_n_ctx = 512;
    model_config.prefer_custom_gguf_loader = false;
    themis::llm::LazyModelLoader model_loader(model_config);
    const auto loaded_model = model_loader.getOrLoadModelShared(
        "batch-usage-test", model_path,
        {{"n_ctx", 512}, {"n_batch", 512}, {"n_threads", 1}, {"n_gpu_layers", 0}});
    ASSERT_NE(loaded_model, nullptr);
    auto* context = reinterpret_cast<llama_context*>(loaded_model->context_handle);
    auto* model = reinterpret_cast<llama_model*>(loaded_model->model_handle);
    ASSERT_NE(context, nullptr);
    ASSERT_NE(model, nullptr);

    MultiLoRAManager::Config config;
    config.lora_base_dir = fs::path(adapter_path).parent_path().string();
    config.lora_ttl = std::chrono::seconds(0);
    config.enable_multi_lora_batch = true;
    MultiLoRAManager manager(config);
    ASSERT_TRUE(manager.loadLoRA("adapter", adapter_path, "base_model", 1.0f));
    ASSERT_TRUE(manager.initializeLoRAWithModel("adapter", model));
    const auto initial_count = manager.getUsageHeatmap()[0]["use_count"].get<size_t>();

    InferenceRequest request;
    request.prompt = "Hello";
    request.max_tokens = 1;
    const std::vector<std::pair<InferenceRequest, std::string>> requests = {
        {request, "adapter"}, {request, "adapter"}
    };
    const auto responses = manager.batchInferenceMultiLoRA(requests, context);
    ASSERT_EQ(responses.size(), requests.size());
    EXPECT_TRUE(responses[0].success);
    EXPECT_TRUE(responses[1].success);
    // One lookup, one application and two requests.
    EXPECT_EQ(manager.getUsageHeatmap()[0]["use_count"].get<size_t>(), initial_count + 4);

    InferenceRequest oversized;
    for (int i = 0; i < 2048; ++i) oversized.prompt += "hello ";
    oversized.max_tokens = 1;
    InferenceRequest cancelled;
    cancelled.prompt = "cancelled";
    cancelled.cancellation_token = std::make_shared<std::atomic<bool>>(true);
    InferenceRequest expired;
    expired.prompt = "expired";
    expired.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const auto failed = manager.batchInferenceMultiLoRA(
        {{oversized, "adapter"}, {cancelled, "adapter"}, {expired, "adapter"}}, context);
    ASSERT_EQ(failed.size(), 3u);
    EXPECT_FALSE(failed[0].success);
    EXPECT_EQ(failed[0].error_message, "Prompt token count exceeds context or batch limit");
    EXPECT_FALSE(failed[1].success);
    EXPECT_EQ(failed[1].error_message, "Request cancelled");
    EXPECT_FALSE(failed[2].success);
    EXPECT_EQ(failed[2].error_message, "Request deadline exceeded");

    auto stop = std::make_shared<std::atomic<bool>>(false);
    InferenceRequest running;
    running.prompt = "Hello";
    running.max_tokens = 128;
    running.cancellation_token = stop;
    std::vector<themis::llm::InferenceResponse> interrupted;
    std::atomic<bool> done{false};
    std::thread worker([&] {
        interrupted = manager.batchInferenceMultiLoRA({{running, "adapter"}}, context);
        done.store(true);
    });
    bool saw_attachment = false;
    const auto wait_until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < wait_until) {
        const auto heatmap = manager.getUsageHeatmap();
        if (!heatmap.empty() && heatmap[0]["is_active"].get<bool>()) {
            saw_attachment = true;
            break;
        }
        std::this_thread::yield();
    }
    stop->store(true);
    worker.join();
    EXPECT_TRUE(saw_attachment);
    ASSERT_EQ(interrupted.size(), 1u);
    EXPECT_FALSE(interrupted[0].success);
    EXPECT_EQ(interrupted[0].error_message, "Request cancelled");
    // Success, failure and cancellation must leave no active native attachment.
    EXPECT_TRUE(manager.unloadLoRA("adapter", true));
}
#endif

// ═══════════════════════════════════════════════════════════
// Adapter Unloading Tests
// ═══════════════════════════════════════════════════════════

/**
 * Test adapter unloading
 * Acceptance Criteria:
 * - Adapter can be unloaded
 * - Resources are freed
 * - Adapter is removed from registry
 */
TEST_F(LoRAAdapterTest, Unloading_BasicUnload) {
    auto adapter_path = createMockAdapter("unload_test");
    
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    ASSERT_TRUE(manager->loadLoRA("unload_test", adapter_path, "base_model", 1.0f));
    EXPECT_TRUE(manager->unloadLoRA("unload_test"));
    EXPECT_FALSE(manager->isLoRALoaded("unload_test"));
#endif
}

/**
 * Test unloading all adapters
 * Acceptance Criteria:
 * - All adapters can be unloaded at once
 * - System returns to clean state
 * - No resource leaks
 */
TEST_F(LoRAAdapterTest, Unloading_UnloadAll) {
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager(3);
    for (int i = 0; i < 3; ++i) {
        const auto id = "unload_all_" + std::to_string(i);
        const auto path = createMockAdapter(id);
        ASSERT_TRUE(manager->loadLoRA(id, path, "base_model", 1.0f));
    }

    const auto loaded_adapters = manager->listLoRAs();
    ASSERT_EQ(loaded_adapters.size(), 3u);
    for (const auto& adapter : loaded_adapters) {
        EXPECT_TRUE(manager->unloadLoRA(adapter.adapter_id));
    }
    EXPECT_TRUE(manager->listLoRAs().empty());
#endif
}

/**
 * Test manager-reported memory accounting after unload
 * Acceptance Criteria:
 * - Loading an adapter increases manager-reported VRAM usage
 * - Unloading restores manager-reported usage to baseline
 */
TEST_F(LoRAAdapterTest, Unloading_MemoryAccountingCleanup) {
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    const auto baseline_mb =
        manager->getMemoryStats().at("vram_used_mb").get<size_t>();
    const auto adapter_path = createMockAdapter("memory_cleanup", 1024);

    ASSERT_TRUE(manager->loadLoRA(
        "memory_cleanup", adapter_path, "base_model", 1.0f));
    const auto loaded_mb =
        manager->getMemoryStats().at("vram_used_mb").get<size_t>();
    EXPECT_GT(loaded_mb, baseline_mb);

    ASSERT_TRUE(manager->unloadLoRA("memory_cleanup"));
    EXPECT_EQ(manager->getMemoryStats().at("vram_used_mb").get<size_t>(),
              baseline_mb);
#endif
}

// ═══════════════════════════════════════════════════════════
// Adapter Switching Tests
// ═══════════════════════════════════════════════════════════

/**
 * Test switching between adapters
 * Acceptance Criteria:
 * - Can switch from one adapter to another
 * - Switching is fast (< 100ms)
 * - State is consistent after switch
 */
TEST_F(LoRAAdapterTest, Switching_BetweenAdapters) {
    auto adapter1 = createMockAdapter("adapter1");
    auto adapter2 = createMockAdapter("adapter2");

#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    ASSERT_TRUE(manager->loadLoRA("adapter1", adapter1, "base_model", 1.0f));
    ASSERT_TRUE(manager->loadLoRA("adapter2", adapter2, "base_model", 0.75f));

    std::atomic<int> apply_count{0};
    std::atomic<int> remove_count{0};
    manager->setApplyAdapterFn([&apply_count](const LoRASlot& slot) {
        if (slot.lora_id.empty()) {
            return false;
        }
        ++apply_count;
        return true;
    });
    manager->setRemoveAdapterFn([&remove_count](const LoRASlot& slot) {
        if (slot.lora_id.empty()) {
            return false;
        }
        ++remove_count;
        return true;
    });

    ASSERT_TRUE(manager->applyLoRA("adapter1", nullptr));
    ASSERT_TRUE(manager->getLoRA("adapter1")->is_active);
    ASSERT_TRUE(manager->removeLoRA("adapter1", nullptr));
    EXPECT_FALSE(manager->getLoRA("adapter1")->is_active);

    ASSERT_TRUE(manager->applyLoRA("adapter2", nullptr));
    EXPECT_TRUE(manager->getLoRA("adapter2")->is_active);
    EXPECT_EQ(apply_count.load(), 2);
    EXPECT_EQ(remove_count.load(), 1);
#endif
}

/**
 * Test rapid adapter switching
 * Acceptance Criteria:
 * - System handles rapid switches
 * - No corruption or errors
 * - Performance remains stable
 */
TEST_F(LoRAAdapterTest, Switching_RapidSwitching) {
    std::vector<std::string> adapters = {};

    for (int i = 0; i < 3; ++i) {
        adapters.push_back(createMockAdapter("rapid_" + std::to_string(i)));
    }
    
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager(adapters.size());
    for (size_t i = 0; i < adapters.size(); ++i) {
        ASSERT_TRUE(manager->loadLoRA("rapid_" + std::to_string(i),
                                      adapters[i], "base_model", 1.0f));
    }

    std::atomic<int> applied{0};
    std::atomic<int> removed{0};
    manager->setApplyAdapterFn([&applied](const LoRASlot&) {
        ++applied;
        return true;
    });
    manager->setRemoveAdapterFn([&removed](const LoRASlot&) {
        ++removed;
        return true;
    });

    constexpr int switches = 30;
    for (int i = 0; i < switches; ++i) {
        const auto current = "rapid_" + std::to_string(i % adapters.size());
        const auto previous = "rapid_" + std::to_string((i + adapters.size() - 1) % adapters.size());
        if (i > 0) {
            ASSERT_TRUE(manager->removeLoRA(previous, nullptr));
            EXPECT_FALSE(manager->getLoRA(previous)->is_active);
        }
        ASSERT_TRUE(manager->applyLoRA(current, nullptr));
        EXPECT_TRUE(manager->getLoRA(current)->is_active);
    }

    EXPECT_EQ(applied.load(), switches);
    EXPECT_EQ(removed.load(), switches - 1);
#endif
}

/**
 * Test switching verification
 * Acceptance Criteria:
 * - Active adapter is correctly identified
 * - Switching changes active adapter
 * - State tracking is accurate
 */
TEST_F(LoRAAdapterTest, Switching_VerifyActiveAdapter) {
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    const auto adapter_path = createMockAdapter("active_adapter");
    ASSERT_TRUE(manager->loadLoRA("active_adapter", adapter_path, "base_model", 0.5f));
    ASSERT_NE(manager->getLoRA("active_adapter"), nullptr);
    EXPECT_FALSE(manager->getLoRA("active_adapter")->is_active);

    manager->setApplyAdapterFn([](const LoRASlot& slot) {
        return slot.lora_id == "active_adapter";
    });
    ASSERT_TRUE(manager->applyLoRA("active_adapter", nullptr));
    EXPECT_TRUE(manager->getLoRA("active_adapter")->is_active);

    manager->setApplyAdapterFn([](const LoRASlot&) { return false; });
    EXPECT_FALSE(manager->applyLoRA("active_adapter", nullptr));
    EXPECT_TRUE(manager->getLoRA("active_adapter")->is_active);
#endif
}

// ═══════════════════════════════════════════════════════════
// Concurrent Access Tests
// ═══════════════════════════════════════════════════════════

/**
 * Test concurrent adapter access
 * Acceptance Criteria:
 * - Multiple threads can access adapters
 * - No race conditions
 * - Consistent results
 */
TEST_F(LoRAAdapterTest, Concurrent_MultipleAccess) {
    auto adapter = createMockAdapter("concurrent_test");

#ifdef THEMIS_ENABLE_LLM
    MultiLoRAManager::Config config;
    config.max_lora_slots = 16;
    config.lora_base_dir = test_dir_.string();
    config.lora_ttl = std::chrono::seconds(0);
    MultiLoRAManager manager(config);

    ASSERT_TRUE(manager.loadLoRA("concurrent_test", adapter, "base_model", 1.0f));

    const int num_threads = 10;
    constexpr int accesses_per_thread = 20;
    std::atomic<int> access_count{0};
    std::vector<std::thread> threads;

    for (int i = 0; i < num_threads; ++i) {
        threads.emplace_back([&manager, &access_count, &adapter, accesses_per_thread]() {
            for (int access = 0; access < accesses_per_thread; ++access) {
                if (manager.loadLoRA("concurrent_test", adapter, "base_model", 1.0f) &&
                    manager.isLoRALoaded("concurrent_test") &&
                    !manager.listLoRAs("base_model").empty()) {
                    ++access_count;
                }
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(access_count.load(), num_threads * accesses_per_thread);
    EXPECT_TRUE(manager.isLoRALoaded("concurrent_test"));
#endif
}

/**
 * Test concurrent load/unload operations
 * Acceptance Criteria:
 * - Concurrent load/unload handled safely
 * - No deadlocks
 * - State remains consistent
 */
TEST_F(LoRAAdapterTest, Concurrent_LoadUnload) {
#ifdef THEMIS_ENABLE_LLM
    constexpr int num_adapters = 5;
    constexpr int lifecycle_iterations = 10;
    std::vector<std::string> adapters;
    std::vector<std::string> adapter_paths;

    for (int i = 0; i < num_adapters; ++i) {
        adapters.push_back("concurrent_" + std::to_string(i));
        adapter_paths.push_back(createMockAdapter(adapters.back()));
    }

    MultiLoRAManager::Config config;
    config.max_lora_slots = num_adapters;
    config.lora_base_dir = test_dir_.string();
    config.lora_ttl = std::chrono::seconds(0);
    MultiLoRAManager manager(config);

    std::atomic<int> completed_lifecycles{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < num_adapters; ++i) {
        threads.emplace_back([&, i]() {
            for (int iteration = 0; iteration < lifecycle_iterations; ++iteration) {
                if (manager.loadLoRA(adapters[i], adapter_paths[i], "base_model", 1.0f) &&
                    manager.isLoRALoaded(adapters[i]) &&
                    manager.unloadLoRA(adapters[i])) {
                    ++completed_lifecycles;
                }
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(completed_lifecycles.load(), num_adapters * lifecycle_iterations);
    for (const auto& adapter : adapters) {
        EXPECT_FALSE(manager.isLoRALoaded(adapter));
    }
#endif
}

TEST_F(LoRAAdapterTest, Concurrent_SameAdapterLifecycleRemainsConsistent) {
#ifdef THEMIS_ENABLE_LLM
    const std::string adapter_id = "shared-lifecycle";
    const auto adapter_path = createMockAdapter(adapter_id);
    auto manager = createManager();

    constexpr int num_threads = 6;
    constexpr int lifecycle_iterations = 30;
    std::atomic<bool> start{false};
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(num_threads);

    for (int i = 0; i < num_threads; ++i) {
        threads.emplace_back([&, i] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (int iteration = 0; iteration < lifecycle_iterations; ++iteration) {
                const bool loaded = manager->loadLoRA(
                    adapter_id, adapter_path, "base_model", 1.0f);
                if (!loaded) {
                    ++failures;
                    continue;
                }
                const auto info = manager->getLoRAInfo(adapter_id);
                if (info &&
                    (info->id != adapter_id ||
                     info->base_model_id != "base_model" ||
                     info->scale != 1.0f)) {
                    ++failures;
                }
                if ((iteration + i) % 2 == 0 &&
                    manager->isLoRALoaded(adapter_id)) {
                    manager->unloadLoRA(adapter_id);
                }
            }
        });
    }

    start.store(true, std::memory_order_release);
    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(failures.load(), 0);
    EXPECT_TRUE(manager->loadLoRA(adapter_id, adapter_path, "base_model", 1.0f));
    EXPECT_TRUE(manager->isLoRALoaded(adapter_id));
    EXPECT_TRUE(manager->unloadLoRA(adapter_id));
    EXPECT_FALSE(manager->isLoRALoaded(adapter_id));
#endif
}

/**
 * Test thread-safe adapter registry reads during concurrent lifecycle changes
 * Acceptance Criteria:
 * - Registry queries remain consistent while adapters are loaded and unloaded
 * - Loaded adapter metadata remains visible to concurrent readers
 */
TEST_F(LoRAAdapterTest, Concurrent_RegistryThreadSafety) {
#ifdef THEMIS_ENABLE_LLM
    constexpr size_t num_adapters = 5;
    constexpr int lifecycle_iterations = 10;
    std::vector<std::string> adapter_ids;
    std::vector<std::string> adapter_paths;
    adapter_ids.reserve(num_adapters);
    adapter_paths.reserve(num_adapters);

    for (size_t i = 0; i < num_adapters; ++i) {
        adapter_ids.push_back("registry_" + std::to_string(i));
        adapter_paths.push_back(createMockAdapter(adapter_ids.back()));
    }

    auto manager = createManager(num_adapters);
    std::atomic<int> completed_lifecycles{0};
    std::vector<std::thread> threads;
    threads.reserve(num_adapters);

    for (size_t i = 0; i < num_adapters; ++i) {
        threads.emplace_back([&, i]() {
            for (int iteration = 0; iteration < lifecycle_iterations; ++iteration) {
                if (!manager->loadLoRA(adapter_ids[i], adapter_paths[i],
                                       "base_model", 1.0f)) {
                    continue;
                }

                const auto info = manager->getLoRAInfo(adapter_ids[i]);
                const auto listed = manager->listLoRAs("base_model");
                const bool registry_consistent =
                    manager->isLoRALoaded(adapter_ids[i]) &&
                    info.has_value() &&
                    info->id == adapter_ids[i] &&
                    info->is_loaded &&
                    !listed.empty();
                const bool unloaded = manager->unloadLoRA(adapter_ids[i]);

                if (registry_consistent && unloaded) {
                    ++completed_lifecycles;
                }
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(completed_lifecycles.load(),
              static_cast<int>(num_adapters) * lifecycle_iterations);
    EXPECT_TRUE(manager->listLoRAs().empty());
#endif
}

// ═══════════════════════════════════════════════════════════
// State Consistency Tests
// ═══════════════════════════════════════════════════════════

/**
 * Test adapter state consistency
 * Acceptance Criteria:
 * - Adapter state is tracked correctly
 * - State updates are atomic
 * - No inconsistent states
 */
TEST_F(LoRAAdapterTest, StateConsistency_StatusTracking) {
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    const auto adapter_path = createMockAdapter("status_tracking");

    EXPECT_FALSE(manager->isLoRALoaded("status_tracking"));
    EXPECT_TRUE(manager->listLoRAs().empty());
    ASSERT_TRUE(manager->loadLoRA("status_tracking", adapter_path, "base_model", 1.0f));

    EXPECT_TRUE(manager->isLoRALoaded("status_tracking"));
    const auto* slot = manager->getLoRA("status_tracking");
    ASSERT_NE(slot, nullptr);
    EXPECT_EQ(slot->lora_id, "status_tracking");
    EXPECT_EQ(slot->base_model_id, "base_model");
    EXPECT_EQ(manager->listLoRAs("base_model").size(), 1u);

    ASSERT_TRUE(manager->unloadLoRA("status_tracking"));
    EXPECT_FALSE(manager->isLoRALoaded("status_tracking"));
    EXPECT_TRUE(manager->listLoRAs().empty());
#endif
}

/**
 * Test adapter metadata consistency
 * Acceptance Criteria:
 * - Metadata is preserved correctly
 * - No data corruption
 * - Metadata accessible after operations
 */
TEST_F(LoRAAdapterTest, StateConsistency_MetadataIntegrity) {
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    const auto adapter_path = createMockAdapter("metadata_adapter", 2048);
    ASSERT_TRUE(manager->loadLoRA("metadata_adapter", adapter_path, "base_model", 0.625f));

    const auto info = manager->getLoRAInfo("metadata_adapter");
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->id, "metadata_adapter");
    EXPECT_EQ(info->adapter_id, "metadata_adapter");
    EXPECT_EQ(info->base_model_id, "base_model");
    EXPECT_EQ(info->path, adapter_path);
    EXPECT_FLOAT_EQ(info->scale, 0.625f);
    EXPECT_EQ(info->size_bytes, fs::file_size(adapter_path));
    EXPECT_TRUE(info->is_loaded);
#endif
}

/**
 * Test adapter usage tracking
 * Acceptance Criteria:
 * - Adapter application attempts increment the recorded usage count
 * - A failed application bridge does not change the active state
 */
TEST_F(LoRAAdapterTest, StateConsistency_UsageTracking) {
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager();
    const auto adapter_path = createMockAdapter("usage_tracking");
    ASSERT_TRUE(manager->loadLoRA("usage_tracking", adapter_path, "base_model", 1.0f));
    auto* const slot = manager->getLoRA("usage_tracking");
    ASSERT_NE(slot, nullptr);
    const auto initial_use_count = slot->use_count;

    manager->setApplyAdapterFn([](const LoRASlot& slot) {
        return slot.lora_id == "usage_tracking";
    });

    ASSERT_TRUE(manager->applyLoRA("usage_tracking", nullptr));
    EXPECT_EQ(slot->use_count, initial_use_count + 1);
    EXPECT_TRUE(slot->is_active);

    ASSERT_TRUE(manager->applyLoRA("usage_tracking", nullptr));
    EXPECT_EQ(slot->use_count, initial_use_count + 2);

    manager->setApplyAdapterFn([](const LoRASlot&) { return false; });
    EXPECT_FALSE(manager->applyLoRA("usage_tracking", nullptr));
    EXPECT_EQ(slot->use_count, initial_use_count + 3);
    EXPECT_TRUE(slot->is_active);
#endif
}

// ═══════════════════════════════════════════════════════════
// Multi-Adapter Management Tests
// ═══════════════════════════════════════════════════════════

/**
 * Test managing multiple adapters simultaneously
 * Acceptance Criteria:
 * - System handles multiple active adapters
 * - Resource limits respected
 * - Performance acceptable
 */
TEST_F(LoRAAdapterTest, MultiAdapter_SimultaneousManagement) {
    const int max_adapters = 8;
    std::vector<std::string> adapters;
    
    for (int i = 0; i < max_adapters; ++i) {
        adapters.push_back(createMockAdapter("multi_" + std::to_string(i)));
    }
    
#ifdef THEMIS_ENABLE_LLM
    auto manager = createManager(adapters.size());
    for (size_t i = 0; i < adapters.size(); ++i) {
        ASSERT_TRUE(manager->loadLoRA("multi_" + std::to_string(i),
                                      adapters[i], "base_model", 1.0f));
    }
    EXPECT_EQ(manager->listLoRAs("base_model").size(),
              static_cast<size_t>(max_adapters));
#endif
}

/**
 * Test pinning and unpinning behavior during slot-limit eviction
 * Acceptance Criteria:
 * - Pinned adapters are protected from automatic LRU eviction
 * - Unpinned adapters become eligible for later eviction
 */
#ifdef THEMIS_ENABLE_LLM
TEST_F(LoRAAdapterTest, MultiAdapter_PinAndUnpinEvictionProtection) {
    const auto pinned_path = createMockAdapter("pin_protected");
    const auto first_eviction_path = createMockAdapter("first_eviction");
    const auto second_eviction_path = createMockAdapter("second_eviction");
    const auto manager = createManager(2);

    ASSERT_TRUE(manager->loadLoRA(
        "pin_protected", pinned_path, "base_model", 1.0f));
    manager->pinLoRA("pin_protected");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    ASSERT_TRUE(manager->loadLoRA(
        "first_eviction", first_eviction_path, "base_model", 1.0f));

    ASSERT_TRUE(manager->loadLoRA(
        "second_eviction", second_eviction_path, "base_model", 1.0f));
    EXPECT_TRUE(manager->isLoRALoaded("pin_protected"));
    EXPECT_FALSE(manager->isLoRALoaded("first_eviction"));
    EXPECT_TRUE(manager->isLoRALoaded("second_eviction"));

    manager->unpinLoRA("pin_protected");
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    ASSERT_TRUE(manager->loadLoRA(
        "first_eviction", first_eviction_path, "base_model", 1.0f));
    EXPECT_FALSE(manager->isLoRALoaded("pin_protected"));
    EXPECT_TRUE(manager->isLoRALoaded("first_eviction"));
    EXPECT_EQ(manager->listLoRAs().size(), 2u);
}
#endif

/**
 * Test least-recently-used eviction at the configured slot limit
 * Acceptance Criteria:
 * - Loading beyond capacity evicts the least recently used unpinned adapter
 * - Recently accessed adapters remain registered
 * - The manager remains usable after eviction
 */
#ifdef THEMIS_ENABLE_LLM
TEST_F(LoRAAdapterTest, MultiAdapter_LRUEviction) {
    const auto oldest_path = createMockAdapter("lru_oldest");
    const auto recent_path = createMockAdapter("lru_recent");
    const auto incoming_path = createMockAdapter("lru_incoming");
    auto manager = createManager(2);

    ASSERT_TRUE(manager->loadLoRA(
        "lru_oldest", oldest_path, "base_model", 1.0f));
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    ASSERT_TRUE(manager->loadLoRA(
        "lru_recent", recent_path, "base_model", 1.0f));
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    ASSERT_TRUE(manager->loadLoRA(
        "lru_oldest", oldest_path, "base_model", 1.0f));

    ASSERT_TRUE(manager->loadLoRA(
        "lru_incoming", incoming_path, "base_model", 1.0f));

    EXPECT_FALSE(manager->isLoRALoaded("lru_recent"));
    EXPECT_TRUE(manager->isLoRALoaded("lru_oldest"));
    EXPECT_TRUE(manager->isLoRALoaded("lru_incoming"));
    EXPECT_EQ(manager->listLoRAs().size(), 2u);
}
#endif

// ═══════════════════════════════════════════════════════════
// Performance Tests
// ═══════════════════════════════════════════════════════════

/**
 * Measure manager-side registration latency for a small synthetic adapter fixture
 * Acceptance Criteria:
 * - Manager registration is measured and completes within the coarse 1-second test budget
 * - Registry metadata reflects the fixture size after registration
 * - The measurement does not claim model parsing, GPU transfer, or inference latency
 */
#ifdef THEMIS_ENABLE_LLM
TEST_F(LoRAAdapterTest, Performance_ManagerFixtureRegistrationLatency) {
    constexpr size_t fixture_size_bytes = 10 * 1024;
    const auto adapter = createMockAdapter("perf_test", fixture_size_bytes);
    auto manager = createManager();
    test::LatencyMeasurement timer;

    ASSERT_TRUE(manager->loadLoRA(
        "perf_test", adapter, "base_model", 1.0f));
    const auto registration_time_ms = timer.elapsedMs();
    const auto info = manager->getLoRAInfo("perf_test");

    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->size_bytes, fixture_size_bytes);
    EXPECT_LT(registration_time_ms, 1000.0)
        << "Synthetic fixture registration exceeded the coarse test budget";
    std::cout << "Registered " << info->size_bytes << " synthetic adapter bytes in "
              << registration_time_ms << "ms (manager-side setup only)" << std::endl;
}
#endif

/**
 * Test manager switching statistics
 * Acceptance Criteria:
 * - Successful adapter applications increment the switching counter
 * - Failed application callbacks do not increment the switching counter
 */
#ifdef THEMIS_ENABLE_LLM
TEST_F(LoRAAdapterTest, Switching_StatisticsTrackSuccessfulApplications) {
    auto manager = createManager();
    const auto adapter1_path = createMockAdapter("stats_adapter1");
    const auto adapter2_path = createMockAdapter("stats_adapter2");
    ASSERT_TRUE(manager->loadLoRA(
        "stats_adapter1", adapter1_path, "base_model", 1.0f));
    ASSERT_TRUE(manager->loadLoRA(
        "stats_adapter2", adapter2_path, "base_model", 1.0f));

    manager->setApplyAdapterFn([](const LoRASlot&) { return true; });
    manager->setRemoveAdapterFn([](const LoRASlot&) { return true; });
    const auto initial_switches = manager->getStatistics().switches;

    ASSERT_TRUE(manager->applyLoRA("stats_adapter1", nullptr));
    ASSERT_TRUE(manager->removeLoRA("stats_adapter1", nullptr));
    ASSERT_TRUE(manager->applyLoRA("stats_adapter2", nullptr));
    EXPECT_EQ(manager->getStatistics().switches, initial_switches + 2);

    manager->setApplyAdapterFn([](const LoRASlot&) { return false; });
    EXPECT_FALSE(manager->applyLoRA("stats_adapter2", nullptr));
    EXPECT_EQ(manager->getStatistics().switches, initial_switches + 2);
}
#endif

/**
 * Test manager-reported adapter VRAM accounting
 * Acceptance Criteria:
 * - Reported bytes equal the sum of loaded adapter size estimates
 * - Loaded adapter count matches the manager registry
 * - Unloading all fixtures restores the VRAM accounting baseline
 */
#ifdef THEMIS_ENABLE_LLM
TEST_F(LoRAAdapterTest, Performance_AdapterVRAMAccounting) {
    constexpr size_t adapter_count = 5;
    constexpr size_t adapter_size_bytes = 5 * 1024;
    std::vector<std::string> adapter_paths;
    adapter_paths.reserve(adapter_count);
    for (size_t i = 0; i < adapter_count; ++i) {
        adapter_paths.push_back(
            createMockAdapter("mem_" + std::to_string(i), adapter_size_bytes));
    }

    auto manager = createManager(adapter_count);
    size_t expected_bytes = 0;
    for (size_t i = 0; i < adapter_paths.size(); ++i) {
        const auto id = "mem_" + std::to_string(i);
        ASSERT_TRUE(manager->loadLoRA(id, adapter_paths[i], "base_model", 1.0f));
        const auto info = manager->getLoRAInfo(id);
        ASSERT_TRUE(info.has_value());
        EXPECT_EQ(info->size_bytes, fs::file_size(adapter_paths[i]));
        expected_bytes += info->size_bytes;
    }

    EXPECT_EQ(manager->getMemoryStats().at("loras_loaded").get<size_t>(),
              adapter_count);
    EXPECT_EQ(manager->getMemoryStats().at("vram_used_mb").get<size_t>(), 1u);
    size_t reported_bytes = 0;
    for (const auto& info : manager->listLoRAs()) {
        reported_bytes += info.size_bytes;
    }
    EXPECT_EQ(reported_bytes, expected_bytes);

    for (size_t i = 0; i < adapter_paths.size(); ++i) {
        EXPECT_TRUE(manager->unloadLoRA("mem_" + std::to_string(i)));
    }
    EXPECT_EQ(manager->getMemoryStats().at("vram_used_mb").get<size_t>(), 0u);
}
#endif
