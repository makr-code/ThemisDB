#include "llm/inference_placement_planner.h"

#include <gtest/gtest.h>

#include <functional>
#include <limits>
#include <vector>

namespace themis::llm {
namespace {

InferencePlacementRequest moeRequest() {
    InferencePlacementRequest request;
    request.profile_id = "moe-contract";
    request.model_id = "moe-model";
    request.artifact_sha256 = std::string(64, '0');
    request.gguf_path = "not-opened.gguf";
    request.quantization = "Q4_K_M";
    request.attention = "full";
    request.host = {1, 1, 4096, 4096, 4096, {"cpu"}, {}, {}};
    request.context_tokens = 1;
    request.batch_size = 1;
    request.sequence_count = 1;
    request.kv_cache_precision = "f16";
    request.kv_residency = InferenceKvResidency::HostOnly;
    return request;
}

TEST(MoeResidencyContract, DeterministicExpertResidencyIsUnsupported) {
    const std::vector<std::function<void(InferencePlacementRequest&)>> mutations = {
        [](InferencePlacementRequest& request) {
            request.moe_resident_bytes = 1;
        },
        [](InferencePlacementRequest& request) {
            request.resident_moe_experts = 1;
        }
    };
    for (const auto& set_residency : mutations) {
        auto request = moeRequest();
        set_residency(request);
        EXPECT_THROW(
            {
                try {
                    (void)InferencePlacementPlanner::plan(request);
                } catch (const InferencePlacementError& error) {
                    EXPECT_EQ(
                        error.code(),
                        InferencePlacementErrorCode::UnsupportedCapability);
                    throw;
                }
            },
            InferencePlacementError);
    }
}

TEST(MoeResidencyContract, CacheControlsAreStrictlyBounded) {
    auto request = moeRequest();
    request.moe_cache_cpu_share =
        std::numeric_limits<float>::quiet_NaN();
    EXPECT_THROW(
        (void)InferencePlacementPlanner::plan(request),
        InferencePlacementError);

    request = moeRequest();
    request.moe_cache_cpu_share = 1.01F;
    EXPECT_THROW(
        (void)InferencePlacementPlanner::plan(request),
        InferencePlacementError);

    request = moeRequest();
    request.moe_cache_size_bytes = 4097;
    EXPECT_THROW(
        (void)InferencePlacementPlanner::plan(request),
        InferencePlacementError);
}

} // namespace
} // namespace themis::llm
