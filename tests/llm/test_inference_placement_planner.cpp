#include "llm/inference_placement_planner.h"

#include "ggml.h"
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
#include <sstream>
#include <string>
#include <vector>

#include <openssl/evp.h>

namespace themis::llm {
namespace {

class GgufFixture {
public:
    GgufFixture() {
        path_ = std::filesystem::temp_directory_path() /
            ("themis-placement-" + std::to_string(
                reinterpret_cast<std::uintptr_t>(this)) + ".gguf");
        auto* ctx = gguf_init_empty();
        if (!ctx) throw std::runtime_error("gguf_init_empty failed");
        gguf_set_val_str(ctx, "general.architecture", "llama");
        gguf_set_val_str(ctx, "general.name", "placement-test");
        gguf_set_val_u32(ctx, "llama.context_length", 64);
        gguf_set_val_u32(ctx, "llama.embedding_length", 8);
        gguf_set_val_u32(ctx, "llama.block_count", 1);
        gguf_set_val_u32(ctx, "llama.feed_forward_length", 8);
        gguf_set_val_u32(ctx, "llama.attention.head_count", 1);
        gguf_set_val_u32(ctx, "llama.attention.head_count_kv", 1);
        gguf_set_val_f32(ctx, "llama.attention.layer_norm_rms_epsilon", 1.0e-5F);
        gguf_set_val_u32(ctx, "llama.rope.dimension_count", 8);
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

        ggml_init_params params{16 * 1024 * 1024, nullptr, false};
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
        add("token_embd.weight", 8, tokens.size());
        add("output_norm.weight", 8);
        add("blk.0.attn_norm.weight", 8);
        add("blk.0.attn_q.weight", 8, 8);
        add("blk.0.attn_k.weight", 8, 8);
        add("blk.0.attn_v.weight", 8, 8);
        add("blk.0.attn_output.weight", 8, 8);
        add("blk.0.ffn_norm.weight", 8);
        add("blk.0.ffn_gate.weight", 8, 8);
        add("blk.0.ffn_down.weight", 8, 8);
        add("blk.0.ffn_up.weight", 8, 8);
        add("output.weight", 8, tokens.size());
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
    request.host = {1, 11, 64 * 1024 * 1024, 0, 0, {"cpu"}, {} , {}};
    request.context_tokens = 248;
    request.output_tokens = 8;
    request.batch_size = 8;
    request.sequence_count = 1;
    request.use_mmap = false;
    return request;
}

TEST(InferencePlacementPlannerTest, CpuDominantUsesExactGgufAndNoAllocBytes) {
    GgufFixture fixture;
    const auto request = cpuRequest(fixture);
    const auto first = InferencePlacementPlanner::plan(request);
    const auto second = InferencePlacementPlanner::plan(request);
    EXPECT_EQ(first.schema_version, 2);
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
    EXPECT_NO_THROW((void)InferencePlacementPlanner::plan(request));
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

} // namespace
} // namespace themis::llm
