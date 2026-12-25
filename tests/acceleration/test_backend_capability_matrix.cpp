#include <gtest/gtest.h>

#include "acceleration/compute_backend.h"
#include "acceleration/cpu_backend.h"

#include <memory>
#include <utility>

using namespace themis::acceleration;

namespace {

class MatrixVectorBackend final : public IVectorBackend {
public:
    MatrixVectorBackend(BackendType type, BackendCapabilities capabilities, bool available = true)
        : type_(type), capabilities_(std::move(capabilities)), available_(available) {}

    const char* name() const noexcept override { return "matrix test backend"; }
    BackendType type() const noexcept override { return type_; }
    bool isAvailable() const noexcept override { return available_; }
    bool initialize() override { return true; }
    void shutdown() override {}
    BackendCapabilities getCapabilities() const override { return capabilities_; }
    std::vector<float> computeDistances(
        const float*, size_t, size_t, const float*, size_t, bool) override { return {}; }
    std::vector<std::vector<std::pair<uint32_t, float>>> batchKnnSearch(
        const float*, size_t, size_t, const float*, size_t, size_t, bool) override { return {}; }

private:
    BackendType type_;
    BackendCapabilities capabilities_;
    bool available_;
};

class BackendCapabilityMatrix : public ::testing::Test {
protected:
    void SetUp() override { BackendRegistry::instance().shutdownAll(); }
    void TearDown() override { BackendRegistry::instance().shutdownAll(); }
};

} // namespace

TEST_F(BackendCapabilityMatrix, OptionalBackendsRespectCapabilitiesAndFallbackOrder) {
    auto& registry = BackendRegistry::instance();
    registry.registerBackend(std::make_unique<CPUVectorBackend>());

    BackendCapabilities cuda;
    cuda.supportsVectorOps = true;
    cuda.supportedPrecisions = PrecisionMode::FP32;
    cuda.supportedMetrics = metricBit(DistanceMetric::L2);

    BackendCapabilities vulkan = cuda;
    vulkan.supportsAsync = true;
    vulkan.supportedPrecisions = PrecisionMode::FP32 | PrecisionMode::FP16;
    vulkan.supportedMetrics |= metricBit(DistanceMetric::COSINE);

    BackendCapabilities hip = vulkan;
    hip.supportedPrecisions = hip.supportedPrecisions | PrecisionMode::BF16;
    registry.registerBackend(std::make_unique<MatrixVectorBackend>(BackendType::HIP, hip, false));
    EXPECT_EQ(registry.getBackend(BackendType::HIP), nullptr);
    registry.registerBackend(std::make_unique<MatrixVectorBackend>(BackendType::VULKAN, vulkan));
    registry.registerBackend(std::make_unique<MatrixVectorBackend>(BackendType::CUDA, cuda));

    BackendRegistry::CapabilityRequirements requirements;
    requirements.needsVectorOps = true;
    requirements.requiredPrecisions = PrecisionMode::FP32;
    requirements.requiredMetrics = metricBit(DistanceMetric::L2);
    auto* selected = registry.selectVectorBackendFor(requirements);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->type(), BackendType::CUDA);

    requirements.needsAsync = true;
    requirements.requiredPrecisions = PrecisionMode::FP32 | PrecisionMode::FP16;
    requirements.requiredMetrics |= metricBit(DistanceMetric::COSINE);
    selected = registry.selectVectorBackendFor(requirements);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->type(), BackendType::VULKAN);

    requirements.requiredPrecisions = requirements.requiredPrecisions | PrecisionMode::BF16;
    EXPECT_EQ(registry.selectVectorBackendFor(requirements), nullptr);

    registry.registerBackend(std::make_unique<MatrixVectorBackend>(BackendType::HIP, hip));
    selected = registry.selectVectorBackendFor(requirements);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->type(), BackendType::HIP);

    requirements.needsAsync = false;
    requirements.requiredPrecisions = PrecisionMode::FP32;
    requirements.requiredMetrics = metricBit(DistanceMetric::INNER_PRODUCT);
    selected = registry.selectVectorBackendFor(requirements);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->type(), BackendType::CPU);
}
