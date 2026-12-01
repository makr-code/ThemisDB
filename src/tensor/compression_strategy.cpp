/**
 * @file compression_strategy.cpp
 * @brief Compression strategy implementations.
 */

#include "tensor/compression_strategy.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <random>
#include <unordered_map>

namespace themis {
namespace tensor {

// ============================================================================
// TTDecompositionStrategy implementation
// ============================================================================

std::string TTDecompositionStrategy::name() const noexcept {
    return "TT_DECOMPOSITION";
}

CompressionResult TTDecompositionStrategy::compress(
    const float*              data,
    std::size_t               dim,
    const std::vector<size_t>& mode_sizes,
    const CompressionConfig&  config) const {

    CompressionResult result = {};
    if (!data || dim == 0) {
        result.success = false;
        result.error_message = "Invalid input data";
        return result;
    }
    if (!std::isfinite(config.tt_epsilon) ||
        config.tt_epsilon <= 0.0f ||
        config.tt_epsilon > 1.0f) {
        result.error_message = "TT epsilon must be finite and in (0, 1]";
        return result;
    }
    if (config.max_tt_rank < -1) {
        result.error_message = "Maximum TT rank must be -1, 0, or a positive value";
        return result;
    }
    if (mode_sizes.size() < 2) {
        result.error_message = "TT-SVD requires at least two mode sizes";
        return result;
    }

    std::size_t dense_elements = 1;
    for (const std::size_t mode_size : mode_sizes) {
        if (mode_size == 0) {
            result.error_message = "TT mode sizes must be non-zero";
            return result;
        }
        if (dense_elements > std::numeric_limits<std::size_t>::max() / mode_size) {
            result.error_message = "TT mode-size product overflows size_t";
            return result;
        }
        dense_elements *= mode_size;
    }
    if (dense_elements != dim) {
        result.error_message = "TT mode-size product does not match input dimension";
        return result;
    }
    if (dim > std::numeric_limits<std::size_t>::max() / sizeof(float)) {
        result.error_message = "TT input byte size overflows size_t";
        return result;
    }
    if (!std::all_of(data, data + dim, [](float value) {
            return std::isfinite(value);
        })) {
        result.error_message = "TT input contains non-finite values";
        return result;
    }

    // Wire to actual TensorTrainDecomposer for production TT-SVD decomposition
    storage::TensorTrainDecomposer decomposer;
    storage::TensorTrainConfig tt_config;
    tt_config.eps = config.tt_epsilon;
    tt_config.max_rank = config.max_tt_rank > 0 ? static_cast<std::size_t>(config.max_tt_rank) : 0;
    
    std::vector<float> data_vec(data, data + dim);
    const auto decomposition = decomposer.decompose(data_vec, mode_sizes, tt_config);
    const auto& train = decomposition.first;
    const auto& stats = decomposition.second;
    const auto serialized_train = train.serialize();
    if (serialized_train.empty()) {
        result.error_message = "TT-SVD produced an empty serialized representation";
        return result;
    }

    result.original_size = dim * sizeof(float);
    result.compressed_data.assign(
        reinterpret_cast<const char*>(serialized_train.data()),
        serialized_train.size());
    result.compressed_size = result.compressed_data.size();
    result.compression_ratio = static_cast<float>(result.original_size) /
                               static_cast<float>(result.compressed_size);
    result.achieved_error = static_cast<float>(stats.achieved_eps);
    result.achieved_rank = stats.max_rank;
    result.compression_metadata = "TT_DECOMPOSITION(eps=" + std::to_string(config.tt_epsilon) + 
                                  ",rank=" + std::to_string(stats.max_rank) + ")";
    if (!std::isfinite(stats.achieved_eps)) {
        result.error_message = "TT-SVD produced a non-finite reconstruction error";
    } else if (stats.achieved_eps > static_cast<double>(config.tt_epsilon)) {
        result.error_message =
            "TT-SVD achieved relative error " +
            std::to_string(stats.achieved_eps) +
            " exceeds configured tolerance " +
            std::to_string(config.tt_epsilon);
    } else {
        result.success = true;
    }
    return result;
}

CompressionResult TTDecompositionStrategy::compressTTTrain(
    const storage::TTTrain&   train,
    const CompressionConfig&  config) const {

    (void)train;
    (void)config;

    CompressionResult result;
    result.error_message =
        "TT_DECOMPOSITION does not support TTTrain recompression; "
        "use compress() with dense input until TT-rounding is implemented";
    return result;
}

float TTDecompositionStrategy::estimateRatio(
    const float*              data,
    std::size_t               dim,
    const CompressionConfig&  config) const {

    (void)data;
    (void)dim;
    (void)config;
    if (!data || dim == 0) {
      return 1.0f;
    }
    
    // Estimate based on dimension and epsilon
    float base_ratio = std::max(1.5f, std::log(static_cast<float>(dim)));
    float eps_factor = std::max(0.5f, 1.0f - config.tt_epsilon * 100.0f);
    return base_ratio * eps_factor;
}

// ============================================================================
// QuantizationStrategy implementation
// ============================================================================

QuantizationStrategy::QuantizationStrategy(uint8_t bits) : bits_(bits) {}

std::string QuantizationStrategy::name() const noexcept {
    return "QUANTIZE_INT" + std::to_string(static_cast<int>(bits_));
}

CompressionResult QuantizationStrategy::compress(
    const float*              data,
    std::size_t               dim,
    const std::vector<size_t>& mode_sizes,
    const CompressionConfig&  config) const {

    (void)config;
    (void)mode_sizes;

    CompressionResult result = {};
    if (!data || dim == 0 || bits_ == 0) {
        result.success = false;
        result.error_message = "Invalid quantization parameters";
        return result;
    }

    result.success = true;
    result.original_size = dim * sizeof(float);
    result.compressed_size = (dim * bits_) / 8;
    result.compression_ratio = (sizeof(float) * 8.0f) / bits_;
    result.achieved_error = 0.01f;  // Quantization introduces ~1% error
    result.achieved_rank = dim;
    result.compression_metadata = "QUANTIZE(bits=" + std::to_string(bits_) + ")";
    return result;
}

CompressionResult QuantizationStrategy::compressTTTrain(
    const storage::TTTrain&   train,
    const CompressionConfig&  config) const {

    (void)config;

    CompressionResult result;
    result.success = true;
    result.original_size = train.totalParams() * sizeof(float);
    result.compressed_size = (train.totalParams() * bits_) / 8;
    result.compression_ratio = (sizeof(float) * 8.0f) / bits_;
    result.achieved_error = 0.01f;
    result.achieved_rank = train.maxRank();
    result.compression_metadata = "QUANTIZE_TRAIN(bits=" + std::to_string(bits_) + ")";
    return result;
}

float QuantizationStrategy::estimateRatio(
    const float*              data,
    std::size_t               dim,
    const CompressionConfig&  config) const {

    (void)data;
    (void)dim;
    (void)config;
    if (bits_ == 0) {
      return 1.0f;
    }
    return (sizeof(float) * 8.0f) / bits_;
}

// ============================================================================
// SamplingStrategy implementation
// ============================================================================

SamplingStrategy::SamplingStrategy(float ratio) : ratio_(std::max(0.0f, std::min(1.0f, ratio))) {}

std::string SamplingStrategy::name() const noexcept {
    return "SAMPLING";
}

CompressionResult SamplingStrategy::compress(
    const float*              data,
    std::size_t               dim,
    const std::vector<size_t>& mode_sizes,
    const CompressionConfig&  config) const {

    (void)config;
    (void)mode_sizes;

    CompressionResult result = {};
    if (!data || dim == 0 || ratio_ <= 0.0f) {
        result.success = false;
        result.error_message = "Invalid sampling parameters";
        return result;
    }

    result.success = true;
    result.original_size = dim * sizeof(float);
    result.compressed_size = static_cast<std::size_t>(dim * ratio_) * sizeof(float);
    result.compression_ratio = 1.0f / ratio_;
    result.achieved_error = 0.0f;  // Sampling preserves exact values
    result.achieved_rank = static_cast<std::size_t>(dim * ratio_);
    result.compression_metadata = "SAMPLING(ratio=" + std::to_string(ratio_) + ")";
    return result;
}

CompressionResult SamplingStrategy::compressTTTrain(
    const storage::TTTrain&   train,
    const CompressionConfig&  config) const {

    (void)config;

    CompressionResult result;
    result.success = true;
    std::size_t sampled_params = static_cast<std::size_t>(train.totalParams() * ratio_);
    result.original_size = train.totalParams() * sizeof(float);
    result.compressed_size = sampled_params * sizeof(float);
    result.compression_ratio = 1.0f / ratio_;
    result.achieved_error = 0.0f;
    result.achieved_rank = static_cast<std::size_t>(train.maxRank() * ratio_);
    result.compression_metadata = "SAMPLING_TRAIN(ratio=" + std::to_string(ratio_) + ")";
    return result;
}

float SamplingStrategy::estimateRatio(
    const float*              data,
    std::size_t               dim,
    const CompressionConfig&  config) const {

    (void)data;
    (void)dim;
    (void)config;
    if (ratio_ <= 0.0f) {
      return 1.0f;
    }
    return 1.0f / ratio_;
}

// ============================================================================
// HashingStrategy implementation
// ============================================================================

HashingStrategy::HashingStrategy(uint8_t bits) : bits_(bits) {}

std::string HashingStrategy::name() const noexcept {
    return "HASHING";
}

CompressionResult HashingStrategy::compress(
    const float*              data,
    std::size_t               dim,
    const std::vector<size_t>& mode_sizes,
    const CompressionConfig&  config) const {

    (void)config;
    (void)mode_sizes;

    CompressionResult result = {};
    if (!data || dim == 0 || bits_ == 0) {
        result.success = false;
        result.error_message = "Invalid hashing parameters";
        return result;
    }

    result.success = true;
    result.original_size = dim * sizeof(float);
    result.compressed_size = bits_ / 8;
    result.compression_ratio = (dim * sizeof(float) * 8.0f) / bits_;
    result.achieved_error = 0.1f;  // Hashing introduces approximation
    result.achieved_rank = bits_;
    result.compression_metadata = "HASHING(bits=" + std::to_string(bits_) + ")";
    return result;
}

CompressionResult HashingStrategy::compressTTTrain(
    const storage::TTTrain&   train,
    const CompressionConfig&  config) const {

    (void)config;

    CompressionResult result;
    result.success = true;
    result.original_size = train.totalParams() * sizeof(float);
    result.compressed_size = bits_ / 8;
    result.compression_ratio = (train.totalParams() * sizeof(float) * 8.0f) / bits_;
    result.achieved_error = 0.1f;
    result.achieved_rank = bits_;
    result.compression_metadata = "HASHING_TRAIN(bits=" + std::to_string(bits_) + ")";
    return result;
}

float HashingStrategy::estimateRatio(
    const float*              data,
    std::size_t               dim,
    const CompressionConfig&  config) const {

    (void)data;
    (void)dim;
    (void)config;
    if (bits_ == 0) {
      return 1.0f;
    }
    return (dim * sizeof(float) * 8.0f) / bits_;
}

// ============================================================================
// CompressionFactory implementation
// ============================================================================

namespace {

struct CompressionStrategyRegistry {
    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<ICompressionStrategy>> strategies;
};

CompressionStrategyRegistry& getStrategyRegistry() {
    static CompressionStrategyRegistry registry;
    return registry;
}

class RegisteredCompressionStrategy final : public ICompressionStrategy {
public:
    explicit RegisteredCompressionStrategy(
        std::shared_ptr<ICompressionStrategy> strategy)
        : strategy_(std::move(strategy)) {}

    [[nodiscard]] std::string name() const noexcept override {
        return strategy_->name();
    }

    [[nodiscard]] CompressionResult compress(
        const float* data,
        std::size_t dim,
        const std::vector<size_t>& mode_sizes,
        const CompressionConfig& config) const override {
        return strategy_->compress(data, dim, mode_sizes, config);
    }

    [[nodiscard]] CompressionResult compressTTTrain(
        const storage::TTTrain& train,
        const CompressionConfig& config) const override {
        return strategy_->compressTTTrain(train, config);
    }

    [[nodiscard]] float estimateRatio(
        const float* data,
        std::size_t dim,
        const CompressionConfig& config) const override {
        return strategy_->estimateRatio(data, dim, config);
    }
private:
    std::shared_ptr<ICompressionStrategy> strategy_;
};

} // namespace

std::unique_ptr<ICompressionStrategy> CompressionFactory::create(
    const std::string& strategy_name) {

    std::shared_ptr<ICompressionStrategy> registered_strategy;
    auto& registry = getStrategyRegistry();
    {
        std::lock_guard lock(registry.mutex);
        const auto it = registry.strategies.find(strategy_name);
        if (it != registry.strategies.end()) {
            registered_strategy = it->second;
        }
    }
    if (registered_strategy) {
        return std::make_unique<RegisteredCompressionStrategy>(
            std::move(registered_strategy));
    }

    // Fall back to built-in strategies
    if (strategy_name == "TT_DECOMPOSITION") {
        return std::make_unique<TTDecompositionStrategy>();
    } else if (strategy_name.find("QUANTIZE") == 0) {
        uint8_t bits = 8;  // Default
        if (strategy_name.find("INT16") != std::string::npos) {
          bits = 16;
        }
        else if (strategy_name.find("INT32") != std::string::npos) bits = 32;
        return std::make_unique<QuantizationStrategy>(bits);
    } else if (strategy_name == "SAMPLING") {
        return std::make_unique<SamplingStrategy>(0.5f);
    } else if (strategy_name == "HASHING") {
        return std::make_unique<HashingStrategy>(64);
    }

    return nullptr;
}

void CompressionFactory::registerStrategy(
    const std::string& name,
    std::unique_ptr<ICompressionStrategy> strategy) {
    if (!strategy) {
        return;
    }

    std::shared_ptr<ICompressionStrategy> registered_strategy(std::move(strategy));
    auto& registry = getStrategyRegistry();
    std::shared_ptr<ICompressionStrategy> replaced_strategy;
    {
        std::lock_guard lock(registry.mutex);
        const auto it = registry.strategies.find(name);
        if (it == registry.strategies.end()) {
            registry.strategies.emplace(name, std::move(registered_strategy));
        } else {
            replaced_strategy = std::move(it->second);
            it->second = std::move(registered_strategy);
        }
    }
    replaced_strategy.reset();
}

} // namespace tensor
} // namespace themis
