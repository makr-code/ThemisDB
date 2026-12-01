/**
 * @file compression_strategy.h
 * @brief Compression strategy abstractions for the tensor mid-layer.
 * 
 * Defines the compression interface and tensor strategy types. TT-SVD is
 * implemented; unsupported quantization, sampling, and hashing operations fail
 * explicitly until they can produce valid payloads.
 */

#pragma once

#include "storage/tensor_train_decomposer.h"
#include "tensor/tensor_compat.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace themis {
namespace tensor {

// ============================================================================
// CompressionConfig — configuration for compression strategies
// ============================================================================

/**
 * @brief Configuration for tensor compression operations.
 */
enum class CompressionAlgorithm : uint8_t {
    NONE = 0,
    TT_SVD = 1,
    AUTO = 2,
};

struct CompressionConfig {
    /// Tensor-Train reconstruction error tolerance (epsilon).
    float tt_epsilon = 0.01f;

    /// Maximum TT-rank (-1 = no limit).
    int32_t max_tt_rank = -1;

    /// Quantization bit-depth (0 = disabled, 8/16/32 = bits).
    uint8_t quantization_bits = 0;

    /// Sampling ratio for candidate reduction (0.0-1.0, 0 = no sampling).
    float sampling_ratio = 0.0f;

    /// Hash function output bits for fingerprinting (0 = disabled).
    uint8_t fingerprint_bits = 0;

    /// Whether to preserve exact values for critical dimensions.
    bool preserve_critical_dims = true;

    // Backwards-compatible fields (legacy tests expect these names)
    CompressionAlgorithm algorithm = CompressionAlgorithm::NONE;
    int32_t target_rank = -1;
};

// ============================================================================
// CompressionResult — output of compression operation
// ============================================================================

/**
 * @brief Result of a compression operation.
 */
struct CompressionResult {
    /// Whether compression succeeded.
    bool success = false;

    /// Human-readable error message if compression failed.
    std::string error_message;

    /// Original size in bytes (before compression).
    std::size_t original_size = 0;

    /// Compressed size in bytes (after compression).
    std::size_t compressed_size = 0;

    /// Compression ratio: original_size / compressed_size (> 1 = compressed).
    float compression_ratio = 1.0f;

    /// Estimated reconstruction error (L2 norm).
    float achieved_error = 0.0f;

    /// Actual rank achieved (for TT compression).
    std::size_t achieved_rank = 0;

    /// Optional compressed representation (format depends on strategy).
    std::string compressed_data;

    /// Metadata about the compression (strategy, parameters, etc.).
    std::string compression_metadata;
};

// ============================================================================
// ICompressionStrategy — interface for compression strategies
// ============================================================================

/**
 * @brief Abstract interface for candidate compression strategies.
 * 
 * Implementations provide specific compression algorithms (TT, quantization,
 * sampling, etc.) with standardized configuration and result reporting.
 */
class ICompressionStrategy {
public:
    virtual ~ICompressionStrategy() = default;

    /**
     * @brief Get the name of this compression strategy.
     * @return Human-readable strategy name (e.g., "TT_DECOMPOSITION", "QUANTIZE_INT8").
     */
    [[nodiscard]] virtual std::string name() const noexcept = 0;

    /**
     * @brief Compress a candidate represented as a flat vector.
     * 
     * @param data        Flat vector data (dim elements of float).
     * @param dim         Vector dimension.
     * @param mode_sizes  Tensor mode sizes (for reshape operations).
     * @param config      Compression configuration parameters.
     * @return Compression result with success flag and metrics.
     */
    [[nodiscard]] virtual CompressionResult compress(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const = 0;

    /**
     * @brief Compress a Tensor-Train representation.
     * 
     * @param train  TT-format candidate.
     * @param config Compression configuration parameters.
     * @return Compression result.
     */
    [[nodiscard]] virtual CompressionResult compressTTTrain(
        const storage::TTTrain&   train,
        const CompressionConfig&  config) const = 0;

    /**
     * @brief Estimate compression ratio without performing actual compression.
     * 
     * @param data       Sample data (may be partial).
     * @param dim        Vector dimension.
     * @param config     Compression configuration parameters.
     * @return Estimated compression ratio.
     */
    [[nodiscard]] virtual float estimateRatio(
        const float*              data,
        std::size_t               dim,
        const CompressionConfig&  config) const = 0;
};

// ============================================================================
// TTDecompositionStrategy — Tensor-Train decomposition compression
// ============================================================================

/**
 * @brief Tensor-Train decomposition compression strategy.
 * 
 * Converts flat vectors or structured tensors into low-rank TT representations,
 * achieving compression through rank reduction while preserving key information.
 */
class TTDecompositionStrategy : public ICompressionStrategy {
public:
    TTDecompositionStrategy() = default;

    std::string name() const noexcept override;

    /**
     * @brief Decompose dense input with TT-SVD and report measured results.
     * @param data Dense float input; must contain dim finite elements.
     * @param dim Number of input elements; must be non-zero.
     * @param mode_sizes At least two positive tensor dimensions whose product must equal dim.
     * @param config TT epsilon must be finite and in (0, 1]; max_tt_rank must be at least -1.
     * @return Compression metrics, measured relative error, and serialized TTTrain bytes
     *         in compressed_data. original_size and compressed_size count the dense
     *         input and complete serialized representation, respectively. success is
     *         false for invalid input or when the error is non-finite or exceeds
     *         tt_epsilon; measured payload and metrics are retained on tolerance failure.
     * @note A tolerance violation retains measured metrics and sets error_message; it is
     *       never hidden by clamping the reported error. The compression ratio includes
     *       TT serialization metadata rather than estimating core storage alone.
     * @throws std::bad_alloc if allocating the dense work buffer, TT cores, or
     *         serialized result fails.
     */
    CompressionResult compress(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const override;

    /**
     * @brief Reject TT-on-TT recompression because this strategy has no TT-rounding path.
     * @param train Existing TT representation; it is not modified.
     * @param config Requested tolerance and rank limit; neither is applied.
     * @return An unsuccessful result with an explanatory error and no compression metrics.
     * @note Use compress() for dense inputs. This method does not invent an achieved ratio.
     */
    CompressionResult compressTTTrain(
        const storage::TTTrain&   train,
        const CompressionConfig&  config) const override;

    float estimateRatio(
        const float*              data,
        std::size_t               dim,
        const CompressionConfig&  config) const override;
};

// ============================================================================
// QuantizationStrategy — unsupported quantization interface
// ============================================================================

/**
 * @brief Quantization compression strategy interface.
 * 
 * @note Dense and TTTrain compression are currently unsupported and return
 *       unsuccessful results without metrics or payloads. estimateRatio()
 *       remains an estimate only and does not imply an available encoder.
 *       Compression calls fail regardless of input validity until an encoder
 *       and serialized payload format are implemented.
 */
class QuantizationStrategy : public ICompressionStrategy {
public:
    QuantizationStrategy(uint8_t bits = 8);

    std::string name() const noexcept override;

    /**
     * @brief Reject dense quantization until a payload encoder is available.
     * @param data Dense float input; not read by this unsupported implementation.
     * @param dim Number of input elements.
     * @param mode_sizes Tensor shape.
     * @param config Quantization settings.
     * @return An unsuccessful result with no payload or compression metrics.
     * @note Fails regardless of the supplied arguments.
     */
    CompressionResult compress(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const override;

    /**
     * @brief Reject TTTrain quantization until a payload format is available.
     * @param train Existing TT representation; not modified.
     * @param config Quantization settings.
     * @return An unsuccessful result with no payload or compression metrics.
     * @note Fails regardless of the supplied arguments.
     */
    CompressionResult compressTTTrain(
        const storage::TTTrain&   train,
        const CompressionConfig&  config) const override;

    float estimateRatio(
        const float*              data,
        std::size_t               dim,
        const CompressionConfig&  config) const override;

private:
    uint8_t bits_;
};

// ============================================================================
// SamplingStrategy — unsupported sampling interface
// ============================================================================

/**
 * @brief Sampling compression strategy interface.
 * 
 * @note Dense and TTTrain sampling are currently unsupported and return
 *       unsuccessful results without metrics or payloads. estimateRatio()
 *       remains an estimate only and does not imply an available sampler.
 *       Compression calls fail regardless of input validity until a sampling
 *       and serialization contract is implemented.
 */
class SamplingStrategy : public ICompressionStrategy {
public:
    SamplingStrategy(float ratio = 0.5f);

    std::string name() const noexcept override;

    /**
     * @brief Reject dense sampling until sampled values can be serialized.
     * @param data Dense float input; not read by this unsupported implementation.
     * @param dim Number of input elements.
     * @param mode_sizes Tensor shape.
     * @param config Sampling settings.
     * @return An unsuccessful result with no payload or compression metrics.
     * @note Fails regardless of the supplied arguments.
     */
    CompressionResult compress(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const override;

    /**
     * @brief Reject TTTrain sampling until sampled cores can be serialized.
     * @param train Existing TT representation; not modified.
     * @param config Sampling settings.
     * @return An unsuccessful result with no payload or compression metrics.
     * @note Fails regardless of the supplied arguments.
     */
    CompressionResult compressTTTrain(
        const storage::TTTrain&   train,
        const CompressionConfig&  config) const override;

    float estimateRatio(
        const float*              data,
        std::size_t               dim,
        const CompressionConfig&  config) const override;

private:
    float ratio_;
};

// ============================================================================
// HashingStrategy — unsupported fingerprint/compression interface
// ============================================================================

/**
 * @brief Hash-based fingerprint strategy interface.
 * 
 * @note Dense and TTTrain hashing are currently unsupported and return
 *       unsuccessful results without metrics or payloads. A lossy fingerprint
 *       is not a reversible compression representation. Compression calls
 *       fail regardless of input validity until a separate fingerprint
 *       payload contract is defined.
 */
class HashingStrategy : public ICompressionStrategy {
public:
    HashingStrategy(uint8_t bits = 64);

    std::string name() const noexcept override;

    /**
     * @brief Reject hashing through the compression API until a payload contract exists.
     * @param data Dense float input; not read by this unsupported implementation.
     * @param dim Number of input elements.
     * @param mode_sizes Tensor shape.
     * @param config Compression settings.
     * @return An unsuccessful result with no payload or compression metrics.
     * @note Fails regardless of the supplied arguments.
     */
    CompressionResult compress(
        const float*              data,
        std::size_t               dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig&  config) const override;

    /**
     * @brief Reject TTTrain hashing through the compression API.
     * @param train Existing TT representation; not modified.
     * @param config Compression settings.
     * @return An unsuccessful result with no payload or compression metrics.
     * @note A fingerprint is not a replacement for the source TT representation.
     *       This method fails regardless of the supplied arguments.
     */
    CompressionResult compressTTTrain(
        const storage::TTTrain&   train,
        const CompressionConfig&  config) const override;

    float estimateRatio(
        const float*              data,
        std::size_t               dim,
        const CompressionConfig&  config) const override;

private:
    uint8_t bits_;
};

// ============================================================================
// CompressionFactory — factory for creating strategies
// ============================================================================

/**
 * @brief Factory for built-in and registered compression strategies.
 * @note Registry lookup and replacement are thread-safe. Each registered
 *       result is an independently owned forwarding handle that keeps its
 *       implementation alive; handles created before replacement remain valid.
 *       Calls through different handles share the registered implementation,
 *       so call concurrency follows that implementation's thread-safety contract.
 */
class CompressionFactory {
public:
    /**
     * @brief Create a compression strategy by name.
     * @param strategy_name Built-in or registered strategy name.
     * @return An owned strategy instance/handle, or nullptr if the name is
     *         unknown. Registered handles retain the implementation even if it
     *         is later replaced in the registry.
     * @note Registry access is synchronized; invoking a returned registered
     *       strategy is not serialized by the factory.
     */
    [[nodiscard]] static std::unique_ptr<ICompressionStrategy> create(
        const std::string& strategy_name);

    /**
     * @brief Register or replace a custom compression strategy.
     * @param name Strategy name for lookup; an empty name is permitted.
     * @param strategy Strategy implementation whose ownership is transferred;
     *        a null strategy is ignored.
     * @note Existing handles remain valid after replacement. New handles share
     *       the registered implementation through an owned forwarding object.
     *       Concurrent registration and lookup are synchronized.
     */
    static void registerStrategy(
        const std::string& name,
        std::unique_ptr<ICompressionStrategy> strategy);
};

} // namespace tensor
} // namespace themis
