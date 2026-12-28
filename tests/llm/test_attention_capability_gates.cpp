#include "llm/model_capability_manifest.h"
#include "llm/inference_placement_planner.h"

#include <gtest/gtest.h>

namespace themis::llm {
namespace {

InferencePlacementRequest closedRequest() {
    InferencePlacementRequest request;
    request.profile_id = "architecture-gate";
    request.model_id = "gate-model";
    request.artifact_sha256 = std::string(64, '0');
    request.gguf_path = "not-opened.gguf";
    request.quantization = "Q4_K_M";
    request.attention = "full";
    request.host = {1, 1, 1024, 1024, 1024, {"cpu"}, {}, {}};
    request.context_tokens = 1;
    request.batch_size = 1;
    request.sequence_count = 1;
    request.kv_cache_precision = "f16";
    request.kv_residency = InferenceKvResidency::HostOnly;
    return request;
}

TEST(AttentionCapabilityGates, ManifestDispositionsAreExplicit) {
    EXPECT_EQ(attentionCapabilityStatus(ModelAttention::Full),
              ModelCapabilityStatus::BackendNative);
    EXPECT_EQ(attentionCapabilityStatus(ModelAttention::Flash),
              ModelCapabilityStatus::BackendNative);
    EXPECT_EQ(attentionCapabilityStatus(ModelAttention::Sparse),
              ModelCapabilityStatus::Unsupported);
    EXPECT_EQ(attentionCapabilityStatus(ModelAttention::Linear),
              ModelCapabilityStatus::Unsupported);
}

TEST(AttentionCapabilityGates, SparseAndLinearFailBeforeBackendProbing) {
    for (const char* attention : {"sparse", "linear"}) {
        auto request = closedRequest();
        request.attention = attention;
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

TEST(AttentionCapabilityGates, LayerLoopHasNoHostExecutionPath) {
    auto request = closedRequest();
    request.layer_loop_count = 2;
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

} // namespace
} // namespace themis::llm
