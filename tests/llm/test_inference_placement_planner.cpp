#include "llm/inference_placement_planner.h"

#include "ggml.h"
#include "ggml-backend.h"
#include "gguf.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <openssl/evp.h>

namespace themis::llm {
namespace {

class GgufFixture {
public:
    explicit GgufFixture(std::uint32_t block_count = 1,
                         std::int64_t width = 8,
                         std::uint32_t context_length = 64) {
        path_ = std::filesystem::temp_directory_path() /
            ("themis-placement-" + std::to_string(
                reinterpret_cast<std::uintptr_t>(this)) + ".gguf");
        auto* ctx = gguf_init_empty();
        if (!ctx) throw std::runtime_error("gguf_init_empty failed");
        gguf_set_val_str(ctx, "general.architecture", "llama");
        gguf_set_val_str(ctx, "general.name", "placement-test");
        gguf_set_val_u32(ctx, "llama.context_length", context_length);
        gguf_set_val_u32(ctx, "llama.embedding_length",
                         static_cast<std::uint32_t>(width));
        gguf_set_val_u32(ctx, "llama.block_count", block_count);
        gguf_set_val_u32(
            ctx, "llama.feed_forward_length",
            static_cast<std::uint32_t>(width));
        gguf_set_val_u32(ctx, "llama.attention.head_count", 1);
        gguf_set_val_u32(ctx, "llama.attention.head_count_kv", 1);
        gguf_set_val_f32(ctx, "llama.attention.layer_norm_rms_epsilon", 1.0e-5F);
        gguf_set_val_u32(ctx, "llama.rope.dimension_count",
                         static_cast<std::uint32_t>(width));
        gguf_set_val_str(ctx, "tokenizer.ggml.model", "llama");
        gguf_set_val_str(ctx, "tokenizer.ggml.pre", "default");
        const std::vector<std::string> tokens =
            {"<unk>", "<s>", "</s>", " ", "a", "b", "c", "d"};
        std::vector<const char*> token_ptrs;
        for (const auto& token : tokens) token_ptrs.push_back(token.c_str());
        gguf_set_arr_str(ctx, "tokenizer.ggml.tokens",
                        token_ptrs.data(), token_ptrs.size());
        std::vector<std::int32_t> token_types(tokens.size(), 0);
        token_types[1] = token_types[2] = 1;
        gguf_set_arr_data(ctx, "tokenizer.ggml.token_type",
                          GGUF_TYPE_INT32, token_types.data(), token_types.size());
        std::vector<float> scores(tokens.size(), 0.0F);
        gguf_set_arr_data(ctx, "tokenizer.ggml.scores",
                          GGUF_TYPE_FLOAT32, scores.data(), scores.size());
        gguf_set_val_u32(ctx, "tokenizer.ggml.unk_token_id", 0);
        gguf_set_val_u32(ctx, "tokenizer.ggml.bos_token_id", 1);
        gguf_set_val_u32(ctx, "tokenizer.ggml.eos_token_id", 2);
        gguf_set_val_u32(ctx, "tokenizer.ggml.pad_token_id", 0);
        gguf_set_val_bool(ctx, "tokenizer.ggml.add_bos_token", true);
        gguf_set_val_bool(ctx, "tokenizer.ggml.add_eos_token", false);

        // The 20-layer/512-wide 256K fixture owns over 180 tensor metadata
        // objects. Keep this builder limit separate from production memory
        // accounting; it covers only ggml's in-memory fixture construction.
        ggml_init_params params{512 * 1024 * 1024, nullptr, false};
        auto* tensors = ggml_init(params);
        if (!tensors) {
            gguf_free(ctx);
            throw std::runtime_error("ggml_init failed");
        }
        auto add = [&](const char* name, std::int64_t width, std::int64_t height = 0) {
            auto* tensor = height == 0
                ? ggml_new_tensor_1d(tensors, GGML_TYPE_F32, width)
                : ggml_new_tensor_2d(tensors, GGML_TYPE_F32, width, height);
            ggml_set_name(tensor, name);
            gguf_add_tensor(ctx, tensor);
        };
        add("token_embd.weight", width, tokens.size());
        add("output_norm.weight", width);
        for (std::uint32_t layer = 0; layer < block_count; ++layer) {
            const auto prefix =
                "blk." + std::to_string(layer) + ".";
            add((prefix + "attn_norm.weight").c_str(), width);
            add((prefix + "attn_q.weight").c_str(), width, width);
            add((prefix + "attn_k.weight").c_str(), width, width);
            add((prefix + "attn_v.weight").c_str(), width, width);
            add((prefix + "attn_output.weight").c_str(), width, width);
            add((prefix + "ffn_norm.weight").c_str(), width);
            add((prefix + "ffn_gate.weight").c_str(), width, width);
            add((prefix + "ffn_down.weight").c_str(), width, width);
            add((prefix + "ffn_up.weight").c_str(), width, width);
        }
        add("output.weight", width, tokens.size());
        if (!gguf_write_to_file(ctx, path_.string().c_str(), false)) {
            ggml_free(tensors);
            gguf_free(ctx);
            throw std::runtime_error("gguf_write_to_file failed");
        }
        ggml_free(tensors);
        gguf_free(ctx);
        digest_ = sha256(path_);
    }

    ~GgufFixture() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    const std::filesystem::path& path() const { return path_; }
    const std::string& digest() const { return digest_; }

private:
    static std::string sha256(const std::filesystem::path& path) {
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> md(
            EVP_MD_CTX_new(), EVP_MD_CTX_free);
        EVP_DigestInit_ex(md.get(), EVP_sha256(), nullptr);
        std::ifstream file(path, std::ios::binary);
        std::array<char, 4096> buffer{};
        while (file) {
            file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            EVP_DigestUpdate(md.get(), buffer.data(),
                             static_cast<std::size_t>(file.gcount()));
        }
        std::array<unsigned char, EVP_MAX_MD_SIZE> output{};
        unsigned int size = 0;
        EVP_DigestFinal_ex(md.get(), output.data(), &size);
        std::ostringstream hex;
        hex << std::hex << std::setfill('0');
        for (unsigned int i = 0; i < size; ++i)
            hex << std::setw(2) << static_cast<unsigned int>(output[i]);
        return hex.str();
    }

    std::filesystem::path path_;
    std::string digest_;
};

InferencePlacementRequest cpuRequest(const GgufFixture& fixture) {
    InferencePlacementRequest request;
    request.profile_id = "cpu-exact";
    request.model_id = "tiny";
    request.artifact_sha256 = fixture.digest();
    request.gguf_path = fixture.path();
    request.quantization = "F32";
    request.attention = "full";
    request.placement_profile = InferencePlacementProfile::CpuDominant;
    request.kv_residency = InferenceKvResidency::HostOnly;
    request.host = {1, 11, 64 * 1024 * 1024, 0, 0, {"cpu"}, {} , {}};
    request.context_tokens = 248;
    request.output_tokens = 8;
    request.batch_size = 8;
    request.sequence_count = 1;
    request.use_mmap = false;
    return request;
}

std::optional<InferenceDevicePlacement> firstAccelerator() {
    ggml_backend_load_all();
    for (std::size_t index = 0; index < ggml_backend_dev_count(); ++index) {
        auto* device = ggml_backend_dev_get(index);
        if (!device ||
            ggml_backend_dev_type(device) == GGML_BACKEND_DEVICE_TYPE_CPU) {
            continue;
        }
        const auto* backend =
            ggml_backend_reg_name(ggml_backend_dev_backend_reg(device));
        if (backend && ggml_backend_dev_name(device)) {
            return InferenceDevicePlacement{
                ggml_backend_dev_name(device), backend, 20};
        }
    }
    return std::nullopt;
}

std::vector<InferenceDevicePlacement> sameBackendAccelerators(
    std::size_t count) {
    ggml_backend_load_all();
    std::unordered_map<std::string, std::vector<InferenceDevicePlacement>>
        by_backend;
    for (std::size_t index = 0; index < ggml_backend_dev_count(); ++index) {
        auto* device = ggml_backend_dev_get(index);
        if (!device ||
            ggml_backend_dev_type(device) == GGML_BACKEND_DEVICE_TYPE_CPU) {
            continue;
        }
        const auto* backend_name =
            ggml_backend_reg_name(ggml_backend_dev_backend_reg(device));
        const auto* device_name = ggml_backend_dev_name(device);
        if (!backend_name || !device_name) continue;
        by_backend[backend_name].push_back(
            {device_name, backend_name, 1});
    }
    for (const auto& [backend, devices] : by_backend) {
        (void)backend;
        if (devices.size() >= count) {
            return std::vector<InferenceDevicePlacement>(
                devices.begin(), devices.begin() + count);
        }
    }
    return {};
}

InferencePlacementRequest gpu256KRequest(
    const GgufFixture& fixture,
    const InferenceDevicePlacement& device) {
    InferencePlacementRequest request;
    request.profile_id = "vulkan-256k-20-layer";
    request.model_id = "synthetic-256k";
    request.artifact_sha256 = fixture.digest();
    request.gguf_path = fixture.path();
    request.quantization = "F32";
    request.attention = "full";
    request.placement_profile = InferencePlacementProfile::Exact;
    request.kv_residency = InferenceKvResidency::GpuOnly;
    request.host = {
        1, 42, 64ULL * 1024 * 1024 * 1024,
        12ULL * 1024 * 1024 * 1024, 0, {device.backend}, {device.device},
        {{device.device, device.backend,
          12ULL * 1024 * 1024 * 1024}}};
    request.context_tokens = 256 * 1024;
    request.output_tokens = 0;
    request.batch_size = 1;
    request.sequence_count = 1;
    request.kv_cache_precision = "f16";
    request.devices = {device};
    request.use_mmap = false;
    return request;
}

InferencePlacementRequest multiGpuRequest(
    const GgufFixture& fixture,
    const std::vector<InferenceDevicePlacement>& devices) {
    InferencePlacementRequest request = cpuRequest(fixture);
    request.profile_id = "exact-two-gpu";
    request.placement_profile = InferencePlacementProfile::Exact;
    request.kv_residency = InferenceKvResidency::GpuOnly;
    request.context_tokens = 248;
    request.host.available_backends.clear();
    request.host.devices.clear();
    request.host.device_capacity.clear();
    request.host.available_vram_bytes = 0;
    request.devices = devices;
    request.use_mmap = false;
    for (const auto& device : devices) {
        if (std::find(request.host.available_backends.begin(),
                      request.host.available_backends.end(),
                      device.backend) ==
            request.host.available_backends.end()) {
            request.host.available_backends.push_back(device.backend);
        }
        request.host.devices.push_back(device.device);
        constexpr auto capacity =
            2ULL * 1024 * 1024 * 1024;
        request.host.device_capacity.push_back(
            {device.device, device.backend, capacity});
        request.host.available_vram_bytes += capacity;
    }
    return request;
}

TEST(InferencePlacementPlannerTest, CpuDominantUsesExactGgufAndNoAllocBytes) {
    GgufFixture fixture;
    const auto request = cpuRequest(fixture);
    const auto first = InferencePlacementPlanner::plan(request);
    const auto second = InferencePlacementPlanner::plan(request);
    EXPECT_EQ(first.schema_version, 4);
    EXPECT_EQ(first.artifact_sha256, fixture.digest());
    EXPECT_EQ(first.placement_profile, "cpu-dominant");
    EXPECT_GT(first.gguf_tensor_bytes, 0);
    EXPECT_GE(first.cpu_resident_bytes, first.model_resident_ram_bytes);
    EXPECT_EQ(first.expected_model_file_io_bytes, first.artifact_file_bytes);
    EXPECT_EQ(first.mmap_resident_bytes, 0);
    EXPECT_EQ(first.decision_digest, second.decision_digest);
    const auto params = InferencePlacementPlanner::toLlamaParameters(first, request);
    EXPECT_EQ(params.n_gpu_layers, 0);
    EXPECT_EQ(params.n_ctx, 256);
    EXPECT_FALSE(params.flash_attention);
    EXPECT_FALSE(params.offload_kqv);
    EXPECT_GT(first.kv_bytes_host, 0);
    EXPECT_TRUE(first.kv_bytes_per_device.empty());
    EXPECT_FALSE(first.runtime_slot_id.empty());
}

TEST(InferencePlacementPlannerTest, AlignsContextToLlamaBackendBoundary) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.context_tokens = 249;
    request.output_tokens = 8;
    const auto plan = InferencePlacementPlanner::plan(request);
    EXPECT_EQ(plan.maximum_kv_tokens, 512);
    EXPECT_EQ(InferencePlacementPlanner::toLlamaParameters(
                  plan, request).n_ctx,
              512);
}

TEST(InferencePlacementPlannerTest, RejectsArtifactIdentityMismatchBeforeLoading) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.artifact_sha256 = std::string(64, '0');
    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(),
                          InferencePlacementErrorCode::ArtifactDigestMismatch);
                throw;
            }
        },
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsImplicitCpuFallbackForGpuProfile) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.placement_profile = InferencePlacementProfile::Preferred;
    request.devices.clear();
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RequestedReducedContextIsExactAndNeverImplicit) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.placement_profile = InferencePlacementProfile::ReducedContext;
    request.devices.clear();
    request.reduced_context_tokens = 16;
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsIncompleteGpuInventory) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.placement_profile = InferencePlacementProfile::Exact;
    request.devices = {{"gpu0", "cuda", 1}};
    request.host.available_backends = {"cpu"};
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, ExactTwoGpuSplitProducesPinnedReservations) {
    const auto devices = sameBackendAccelerators(2);
    if (devices.size() != 2) GTEST_SKIP() << "two same-backend accelerators unavailable";
    GgufFixture fixture(4);
    const auto request = multiGpuRequest(fixture, devices);
    const auto plan = InferencePlacementPlanner::plan(request);
    const auto parameters =
        InferencePlacementPlanner::toLlamaParameters(plan, request);

    EXPECT_EQ(plan.effective_devices, (std::vector<std::string>{
        devices[0].device, devices[1].device}));
    EXPECT_EQ(plan.device_reservations.size(), 2);
    EXPECT_EQ(plan.gpu_layers_per_device.at(devices[0].device), 1);
    EXPECT_EQ(plan.gpu_layers_per_device.at(devices[1].device), 1);
    EXPECT_EQ(parameters.devices, (std::vector<std::string>{
        devices[0].device, devices[1].device}));
    EXPECT_EQ(parameters.n_gpu_layers, 2);
    EXPECT_EQ(parameters.split_mode, "layer");
    EXPECT_GE(parameters.tensor_split.size(), 2);
}

TEST(InferencePlacementPlannerTest, MultiGpuTensorSplitSumsExactlyToOne) {
    const auto devices = sameBackendAccelerators(2);
    if (devices.size() != 2) GTEST_SKIP() << "two same-backend accelerators unavailable";
    GgufFixture fixture(4);
    const auto request = multiGpuRequest(fixture, devices);
    const auto plan = InferencePlacementPlanner::plan(request);
    const auto parameters =
        InferencePlacementPlanner::toLlamaParameters(plan, request);
    double split_sum = 0.0;
    for (const float value : parameters.tensor_split) split_sum += value;
    EXPECT_DOUBLE_EQ(split_sum, 1.0);
    EXPECT_FLOAT_EQ(parameters.tensor_split[0], 0.5F);
    EXPECT_FLOAT_EQ(parameters.tensor_split[1], 0.5F);
}

TEST(InferencePlacementPlannerTest, RejectsDeviceBackendIdentityMismatch) {
    const auto device = firstAccelerator();
    if (!device) GTEST_SKIP() << "no real accelerator available";
    GgufFixture fixture(2);
    auto request = multiGpuRequest(fixture, {*device});
    request.host.available_backends = {"not-" + device->backend};
    request.devices.front().backend = "not-" + device->backend;
    request.host.device_capacity.front().backend = device->backend;
    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(),
                          InferencePlacementErrorCode::BackendUnavailable);
                throw;
            }
        },
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsExactDeviceOvercommit) {
    const auto device = firstAccelerator();
    if (!device) GTEST_SKIP() << "no real accelerator available";
    GgufFixture fixture(2);
    auto request = multiGpuRequest(fixture, {*device});
    request.host.available_vram_bytes = 1;
    request.host.device_capacity.front().available_vram_bytes = 1;
    EXPECT_THROW(
        (void)InferencePlacementPlanner::plan(request),
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, MultiGpuHostAndGpuKvPlacementAreExact) {
    const auto devices = sameBackendAccelerators(2);
    if (devices.size() != 2) GTEST_SKIP() << "two same-backend accelerators unavailable";
    GgufFixture fixture(4);
    auto request = multiGpuRequest(fixture, devices);

    const auto gpu = InferencePlacementPlanner::plan(request);
    EXPECT_TRUE(gpu.offload_kqv);
    EXPECT_GT(gpu.maximum_kv_bytes, 0);
    EXPECT_EQ(gpu.kv_bytes_host, 0);
    EXPECT_EQ(gpu.kv_bytes_per_device.size(), 2);

    request.kv_residency = InferenceKvResidency::HostOnly;
    const auto host = InferencePlacementPlanner::plan(request);
    EXPECT_FALSE(host.offload_kqv);
    EXPECT_GT(host.kv_bytes_host, 0);
    EXPECT_TRUE(host.kv_bytes_per_device.empty());
    EXPECT_EQ(host.maximum_kv_bytes, host.kv_bytes_host);
}

TEST(InferencePlacementPlannerTest,
     MultiGpuReservationsMatchModelAndComputeBreakdown) {
    const auto devices = sameBackendAccelerators(2);
    if (devices.size() != 2) GTEST_SKIP() << "two same-backend accelerators unavailable";
    GgufFixture fixture(4);
    const auto request = multiGpuRequest(fixture, devices);
    const auto plan = InferencePlacementPlanner::plan(request);
    ASSERT_EQ(plan.device_reservations.size(), 2);
    for (const auto& reservation : plan.device_reservations) {
        EXPECT_EQ(reservation.backend,
                  std::find_if(request.devices.begin(), request.devices.end(),
                               [&](const auto& item) {
                                   return item.device == reservation.device;
                               })->backend);
        EXPECT_EQ(reservation.model_bytes,
                  plan.model_bytes_per_device.at(reservation.device));
        EXPECT_EQ(reservation.context_bytes,
                  plan.kv_bytes_per_device.at(reservation.device));
        EXPECT_EQ(reservation.compute_bytes,
                  plan.compute_bytes_per_device.at(reservation.device));
        EXPECT_GT(reservation.model_bytes + reservation.context_bytes +
                      reservation.compute_bytes,
                  0);
    }
}

TEST(InferencePlacementPlannerTest, MmapAndMlockAccountingAreSeparateAndNotDoubleCounted) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.use_mmap = true;
    auto mapped = InferencePlacementPlanner::plan(request);
    EXPECT_GT(mapped.mmap_resident_bytes, 0);
    EXPECT_EQ(mapped.mlock_resident_bytes, 0);
    EXPECT_EQ(mapped.model_resident_ram_bytes, mapped.mmap_resident_bytes);

    request.use_mlock = true;
    auto locked = InferencePlacementPlanner::plan(request);
    EXPECT_EQ(locked.mmap_resident_bytes, locked.model_resident_ram_bytes);
    EXPECT_EQ(locked.mlock_resident_bytes, locked.model_resident_ram_bytes);
    EXPECT_LT(locked.cpu_resident_bytes, locked.model_resident_ram_bytes);

    const auto params = InferencePlacementPlanner::toLlamaParameters(locked, request);
    EXPECT_TRUE(params.use_mmap);
    EXPECT_TRUE(params.use_mlock);
}

TEST(InferencePlacementPlannerTest, SupportsMlockWithoutMmap) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.use_mmap = false;
    request.use_mlock = true;
    const auto plan = InferencePlacementPlanner::plan(request);
    EXPECT_EQ(plan.mmap_resident_bytes, 0);
    EXPECT_GT(plan.mlock_resident_bytes, 0);
    const auto params = InferencePlacementPlanner::toLlamaParameters(plan, request);
    EXPECT_FALSE(params.use_mmap);
    EXPECT_TRUE(params.use_mlock);
}

TEST(InferencePlacementPlannerTest, RejectsGpuLayersAboveModelBound) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.placement_profile = InferencePlacementProfile::Exact;
    request.devices = {{"CPU", "cpu", 2}};
    request.host.available_backends = {"cpu"};
    request.host.devices = {"CPU"};
    request.host.device_capacity = {{"CPU", "cpu", 64 * 1024 * 1024}};
    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(), InferencePlacementErrorCode::InvalidRequest);
                throw;
            }
        },
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsEveryLoadAffectingRequestMutation) {
    GgufFixture fixture;
    const auto original = cpuRequest(fixture);
    const auto plan = InferencePlacementPlanner::plan(original);
    const std::vector<std::function<void(InferencePlacementRequest&)>> mutations = {
        [](auto& r) { ++r.schema_version; },
        [](auto& r) { r.profile_id += "-changed"; },
        [](auto& r) { r.model_id += "-changed"; },
        [](auto& r) { r.artifact_sha256 = std::string(64, '0'); },
        [](auto& r) { r.gguf_path += "-changed"; },
        [](auto& r) { r.quantization = "F16"; },
        [](auto& r) { r.attention = "flash"; },
        [](auto& r) { r.draft_strategy = "native-multi-token"; },
        [](auto& r) { r.placement_profile = InferencePlacementProfile::Preferred; },
        [](auto& r) { ++r.host.generation; },
        [](auto& r) { ++r.host.available_ram_bytes; },
        [](auto& r) { ++r.host.available_vram_bytes; },
        [](auto& r) { ++r.host.disk_io_budget_bytes; },
        [](auto& r) { r.host.available_backends.push_back("changed"); },
        [](auto& r) { r.host.devices.push_back("changed"); },
        [](auto& r) { r.host.device_capacity.push_back({"changed", "cpu", 1}); },
        [](auto& r) { ++r.context_tokens; },
        [](auto& r) { ++r.output_tokens; },
        [](auto& r) { ++r.batch_size; },
        [](auto& r) { ++r.sequence_count; },
        [](auto& r) { r.reduced_context_tokens = 1; },
        [](auto& r) { ++r.safety_reserve_bytes; },
        [](auto& r) { ++r.draft_model_bytes; },
        [](auto& r) { ++r.lookup_table_bytes; },
        [](auto& r) { ++r.moe_resident_bytes; },
        [](auto& r) { ++r.resident_moe_experts; },
        [](auto& r) { r.kv_cache_precision = "q8_0"; },
        [](auto& r) {
            r.kv_residency =
                InferenceKvResidency::PreferGpuWithHostIfInfeasible;
        },
        [](auto& r) { r.devices.push_back({"changed", "cpu", 1}); },
        [](auto& r) { r.use_mmap = !r.use_mmap; },
        [](auto& r) { r.use_mlock = !r.use_mlock; }
    };
    for (const auto& mutate : mutations) {
        auto changed = original;
        mutate(changed);
        EXPECT_THROW(
            (void)InferencePlacementPlanner::toLlamaParameters(plan, changed),
            InferencePlacementError);
    }
}

TEST(InferencePlacementPlannerTest, RejectsTamperedPlanEvenWithMatchingRequest) {
    GgufFixture fixture;
    const auto request = cpuRequest(fixture);
    auto plan = InferencePlacementPlanner::plan(request);
    ++plan.cpu_resident_bytes;
    EXPECT_THROW(
        (void)InferencePlacementPlanner::toLlamaParameters(plan, request),
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsClosedDraftAndMoeInconsistencies) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.draft_strategy = "unknown";
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);

    request = cpuRequest(fixture);
    request.lookup_table_bytes = 1;
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);

    request = cpuRequest(fixture);
    request.moe_resident_bytes = 1;
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);

    request = cpuRequest(fixture);
    request.resident_moe_experts = 1;
    EXPECT_THROW((void)InferencePlacementPlanner::plan(request),
                 InferencePlacementError);

    request = cpuRequest(fixture);
    request.draft_strategy = "prompt-lookup";
    request.lookup_table_bytes = 32;
    request.moe_resident_bytes = 32;
    request.resident_moe_experts = 1;
    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(),
                          InferencePlacementErrorCode::UnsupportedCapability);
                throw;
            }
        },
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsUnverifiedNativeMtpModel) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.draft_strategy = "native-multi-token";
    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(),
                          InferencePlacementErrorCode::UnsupportedCapability);
                throw;
            }
        },
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, FlashUsesLlamaContextParameterAndVerifiedGraph) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.attention = "flash";
    const auto plan = InferencePlacementPlanner::plan(request);
    const auto params =
        InferencePlacementPlanner::toLlamaParameters(plan, request);
    EXPECT_TRUE(params.flash_attention);
    EXPECT_EQ(plan.attention, "flash");
}

TEST(InferencePlacementPlannerTest, ArithmeticOverflowRemainsTyped) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    request.context_tokens = std::numeric_limits<std::uint32_t>::max();
    request.output_tokens = 1;
    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(),
                          InferencePlacementErrorCode::ArithmeticOverflow);
                throw;
            }
        },
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest,
     KvPoliciesAreExactFor256KTwentyLayer12GiBDeviceAnd64GiBRam) {
    const auto device = firstAccelerator();
    if (!device) GTEST_SKIP() << "no real accelerator available";

    GgufFixture fixture(20, 512, 256 * 1024);
    auto request = gpu256KRequest(fixture, *device);
    constexpr auto reserve = 3ULL * 1024 * 1024 * 1024;
    request.safety_reserve_bytes = reserve;

    EXPECT_THROW(
        {
            try {
                (void)InferencePlacementPlanner::plan(request);
            } catch (const InferencePlacementError& error) {
                EXPECT_EQ(error.code(),
                          InferencePlacementErrorCode::PlacementInfeasible);
                throw;
            }
        },
        InferencePlacementError);

    request.kv_residency = InferenceKvResidency::HostOnly;
    const auto host = InferencePlacementPlanner::plan(request);
    EXPECT_FALSE(host.offload_kqv);
    EXPECT_EQ(host.kv_residency, "host-only");
    EXPECT_EQ(host.kv_placement_reason,
              InferenceKvPlacementReasonCode::ExplicitHost);
    EXPECT_FALSE(host.kv_host_fallback_used);
    EXPECT_GT(host.kv_bytes_host, 0);
    EXPECT_TRUE(host.kv_bytes_per_device.empty());
    EXPECT_LT(host.compute_bytes_host + host.kv_bytes_host + reserve,
              request.host.available_ram_bytes);

    request.kv_residency =
        InferenceKvResidency::PreferGpuWithHostIfInfeasible;
    const auto fallback = InferencePlacementPlanner::plan(request);
    EXPECT_FALSE(fallback.offload_kqv);
    EXPECT_TRUE(fallback.kv_host_fallback_used);
    EXPECT_EQ(fallback.kv_placement_reason,
              InferenceKvPlacementReasonCode::AuthorizedHostFallback);
}

TEST(InferencePlacementPlannerTest, HostReserveViolationIsFailClosed) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    const auto baseline = InferencePlacementPlanner::plan(request);
    request.safety_reserve_bytes = request.host.available_ram_bytes -
        baseline.cpu_resident_bytes - baseline.mlock_resident_bytes -
        baseline.compute_bytes_host - baseline.kv_bytes_host + 1;
    EXPECT_THROW(
        (void)InferencePlacementPlanner::plan(request),
        InferencePlacementError);
}

TEST(InferencePlacementPlannerTest, RejectsTamperedKvPlacementObservation) {
    GgufFixture fixture;
    auto request = cpuRequest(fixture);
    auto plan = InferencePlacementPlanner::plan(request);
    plan.offload_kqv = true;
    EXPECT_THROW(
        (void)InferencePlacementPlanner::toLlamaParameters(plan, request),
        InferencePlacementError);
}

} // namespace
} // namespace themis::llm
