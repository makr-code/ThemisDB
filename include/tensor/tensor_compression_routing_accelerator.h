#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace themis::tensor {

struct TensorAccelerationStats {
    std::size_t gpu_compression_calls = 0;
    std::size_t gpu_routing_calls = 0;
    std::size_t cpu_fallback_calls = 0;
    std::size_t gpu_error_calls = 0;
};

/// @brief Per-call outcome for accelerator validation and execution.
enum class TensorAccelerationStatus : uint8_t {
    Success,
    InvalidArgument,
    BackendFailure,
};

/// @brief Checked int8 quantization outcome including degraded-state evidence.
struct TensorInt8AccelerationResult {
    std::vector<int8_t> data;
    TensorAccelerationStatus status = TensorAccelerationStatus::Success;
    bool degraded = false;
    std::string error_message;
};

/// @brief Checked routing-score outcome including degraded-state evidence.
struct TensorRoutingAccelerationResult {
    std::vector<float> data;
    TensorAccelerationStatus status = TensorAccelerationStatus::Success;
    bool degraded = false;
    std::string error_message;
};

/**
 * @brief Compression + routing score accelerator with CUDA dispatch and CPU fallback.
 */

/**
 * @file tensor_compression_routing_accelerator.h
 * @brief Hardware-accelerated routing for tensor compression operations.
 *
 * Declares TensorCompressionRoutingAccelerator, which selects the
 * optimal compression backend (CPU, CUDA, AVX-512) at runtime.
 */
/** @brief Tensor compression routing accelerator. */
class TensorCompressionRoutingAccelerator {
public:
    TensorCompressionRoutingAccelerator() = default;

    /**
     * @brief Compress finite float values to int8 with explicit outcome state.
     * @param input Finite input values. An empty input is valid and produces an
     *        empty successful result.
     * @param scale Finite, positive quantization scale.
     * @param force_cpu Skip CUDA dispatch when true.
     * @return Quantized values and per-call fallback/degradation state.
     * @note Non-finite values and invalid scales fail without a silent payload.
     */
    [[nodiscard]] TensorInt8AccelerationResult tryCompressToInt8(
        const std::vector<float>& input,
        float scale,
        bool force_cpu = false);

    /**
     * @brief Compute routing dot products with explicit validation and outcome state.
     * @param tensor Finite routing feature vector.
     * @param route_weights One finite weight vector per route; every vector must
     *        have the same length as @p tensor.
     * @param force_cpu Skip CUDA dispatch when true.
     * @return Scores and per-call fallback/degradation state. A
     *         BackendFailure is returned if arithmetic produces non-finite output.
     */
    [[nodiscard]] TensorRoutingAccelerationResult tryComputeRoutingScores(
        const std::vector<float>& tensor,
        const std::vector<std::vector<float>>& route_weights,
        bool force_cpu = false);

    /// @brief Convenience wrapper. Throws std::invalid_argument for invalid input.
    [[nodiscard]] std::vector<int8_t> compressToInt8(const std::vector<float>& input,
                                                     float scale,
                                                     bool force_cpu = false);

    /// @brief Convenience wrapper. Throws invalid_argument for invalid shape/input
    ///        and runtime_error for non-finite arithmetic output.
    [[nodiscard]] std::vector<float> computeRoutingScores(const std::vector<float>& tensor,
                                                          const std::vector<std::vector<float>>& route_weights,
                                                          bool force_cpu = false);

    [[nodiscard]] TensorAccelerationStats stats() const noexcept { return stats_; }

private:
    [[nodiscard]] std::vector<int8_t> compressToInt8Cpu(const std::vector<float>& input, float scale) const;
    [[nodiscard]] std::vector<float> computeRoutingScoresCpu(const std::vector<float>& tensor,
                                                             const std::vector<std::vector<float>>& route_weights) const;

    TensorAccelerationStats stats_{};
};

}  // namespace themis::tensor
