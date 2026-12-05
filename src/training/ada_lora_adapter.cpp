/**
 * @file ada_lora_adapter.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.12
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#include "training/ada_lora_adapter.h"

#include <boost/multiprecision/cpp_int.hpp>

#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <unordered_map>

namespace themis {
namespace training {

// ============================================================================
// Kaiming uniform initialiser (same convention as lora_adapter.cpp)
// ============================================================================

namespace {

std::vector<float> kaimingUniform(size_t rows, size_t cols, uint32_t seed = 0) {
    const float bound = std::sqrt(2.0f / static_cast<float>(rows));
    /**
     * @brief Gen.
     * @param[in] seed Input parameter.
     * @return Return value.
     */
    std::mt19937 gen(seed);
    std::uniform_real_distribution<float> dist(-bound, bound);
    /**
     * @brief W.
     * @param[in,out] cols Input/output parameter.
     * @return Return value.
     */
    std::vector<float> w(rows * cols);
    for (auto& v : w) {
      v = dist(gen);
    }
    return w;
}

/**
 * @brief Zeros.
 * @param[in] count Input parameter.
 * @return Return value.
 * @details Implements zeros without additional internal calls.
 */
std::vector<float> zeros(size_t count) {
    return std::vector<float>(count, 0.0f);
}

} // anonymous namespace

// ============================================================================
// Impl
// ============================================================================

class AdaLoRAAdapter::Impl {
public:
    // Per-layer state
    struct Layer {
        std::string layer_name;
        size_t      in_dim    = 0;
        size_t      out_dim   = 0;
        size_t      max_rank  = 0;
        size_t      initial_rank = 0;
        size_t      active_rank = 0;
        float       alpha     = 8.0f;
        float       importance = 0.0f;
        std::vector<float> B; ///< Qᵀ: in_dim × max_rank
        std::vector<float> A; ///< Pᵀ: max_rank × out_dim
        std::vector<float> lambda;
        std::vector<uint8_t> mask;
        std::vector<float> score;
        std::vector<float> mean_B;
        std::vector<float> uncertainty_B;
        std::vector<float> mean_A;
        std::vector<float> uncertainty_A;
        std::vector<float> mean_lambda;
        std::vector<float> uncertainty_lambda;
    };

    /**
     * @brief Impl.
     * @param[in] default_rank Input parameter.
     * @param[in] default_alpha Input parameter.
     * @param[in] rank_budget Input parameter.
     * @return Return value.
     */
    explicit Impl(size_t default_rank, float default_alpha, size_t rank_budget)
        : default_rank_(default_rank > 0 ? default_rank : 4)
        , default_alpha_(default_alpha > 0.0f ? default_alpha : 8.0f)
        , rank_budget_(rank_budget > 0 ? rank_budget : 64)
    {}

    // -------------------------------------------------------------------------
    // Layer management
    // -------------------------------------------------------------------------

    /**
     * @brief Add Layer.
     * @param[in] name Input parameter.
     * @param[in] in_dim Input parameter.
     * @param[in] out_dim Input parameter.
     * @param[in] max_rank Input parameter.
     * @param[in] alpha Input parameter.
     * @throws std::invalid_argument if an error occurs.
     * @details Calls: empty(), count(), kaimingUniform(), zeros(), std::move(), push_back().
     */
    void addLayer(const std::string& name, size_t in_dim, size_t out_dim,
                  size_t max_rank, float alpha) {
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers are immutable");
        if (name.empty())
            throw std::invalid_argument("Layer name must not be empty");
        if (in_dim == 0 || out_dim == 0)
            throw std::invalid_argument("Dimensions must be > 0");
        if (layers_.count(name))
            throw std::invalid_argument("Layer '" + name + "' already exists");

        size_t r = (max_rank > 0) ? max_rank : default_rank_;
        float  a = (alpha > 0.0f)  ? alpha    : default_alpha_;
        (void)checkedFactorSize(in_dim, r);
        (void)checkedFactorSize(out_dim, r);
        if (schedule_.configured) {
            size_t current_capacity = r;
            for (const auto& layer_name : insertion_order_) {
                const size_t existing = layers_.at(layer_name).max_rank;
                if (existing > std::numeric_limits<size_t>::max() - current_capacity)
                    throw std::invalid_argument("AdaLoRAAdapter: rank capacity overflow");
                current_capacity += existing;
            }
            if (schedule_.target < insertion_order_.size() + 1 ||
                schedule_.initial > current_capacity ||
                schedule_.target > current_capacity)
                throw std::invalid_argument("AdaLoRAAdapter: schedule budget infeasible for layer layout");
        }

        Layer lay;
        lay.layer_name  = name;
        lay.in_dim      = in_dim;
        lay.out_dim     = out_dim;
        lay.max_rank    = r;
        lay.initial_rank = r;
        lay.active_rank = r;   // start fully active
        lay.alpha       = a;
        lay.importance  = 0.0f;
        // seed based on name hash for determinism
        uint32_t seed = static_cast<uint32_t>(std::hash<std::string>{}(name));
        lay.B = kaimingUniform(in_dim, r, seed);
        lay.A = zeros(r * out_dim);
        lay.lambda.assign(r, 1.0f);
        lay.mask.assign(r, 1);
        lay.score.assign(r, 0.0f);
        lay.mean_B.assign(lay.B.size(), 0.0f);
        lay.uncertainty_B.assign(lay.B.size(), 0.0f);
        lay.mean_A.assign(lay.A.size(), 0.0f);
        lay.uncertainty_A.assign(lay.A.size(), 0.0f);
        lay.mean_lambda.assign(r, 0.0f);
        lay.uncertainty_lambda.assign(r, 0.0f);

        layers_[name]       = std::move(lay);
        insertion_order_.push_back(name);
    }

    /**
     * @brief Remove Layer.
     * @param[in] name Input parameter.
     * @return True when the operation succeeds.
     * @details Calls: find(), end(), erase(), std::remove(), begin().
     */
    bool removeLayer(const std::string& name) {
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers are immutable");
        auto it = layers_.find(name);
        if (it == layers_.end()) {
          return false;
        }
        if (schedule_.configured && insertion_order_.size() > 1) {
            size_t remaining_capacity = 0;
            for (const auto& layer_name : insertion_order_) {
                if (layer_name == name) continue;
                const size_t rank = layers_.at(layer_name).max_rank;
                if (rank > std::numeric_limits<size_t>::max() - remaining_capacity)
                    throw std::invalid_argument("AdaLoRAAdapter: rank capacity overflow");
                remaining_capacity += rank;
            }
            if (schedule_.target < insertion_order_.size() - 1 ||
                schedule_.target > remaining_capacity ||
                schedule_.initial > remaining_capacity)
                throw std::invalid_argument("AdaLoRAAdapter: removal makes schedule infeasible");
        }
        layers_.erase(it);
        insertion_order_.erase(
            std::remove(insertion_order_.begin(), insertion_order_.end(), name),
            insertion_order_.end());
        return true;
    }

    bool hasLayer(const std::string& name) const {
        return layers_.count(name) > 0;
    }

    std::vector<std::string> layerNames() const {
        return insertion_order_;
    }

    size_t layerCount() const { return layers_.size(); }

    // -------------------------------------------------------------------------
    // Importance update
    // -------------------------------------------------------------------------

    /**
     * @brief Importance ≈ mean_i( ||B[:,i]||_F^2 * ||A[i,:]||_F^2 ) for i in active_rank.
     * @param[in] name Input parameter.
     * @details This is a rank-component outer-product approximation to the nuclear-norm importance used in the original AdaLoRA paper. Calls: getLayer().
     */
    void updateImportance(const std::string& name) {
        Layer& lay = getLayer(name);
        const size_t D_in  = lay.in_dim;
        const size_t D_out = lay.out_dim;
        double active_total = 0.0;
        size_t active_count = 0;
        for (size_t i = 0; i < lay.max_rank; ++i) {
            double norm_B = 0.0;
            for (size_t d = 0; d < D_in; ++d) {
                float v = lay.B[d * lay.max_rank + i];
                norm_B += v * v;
            }
            double norm_A = 0.0;
            for (size_t d = 0; d < D_out; ++d) {
                float v = lay.A[i * D_out + d];
                norm_A += v * v;
            }
            const double lambda = lay.lambda[i];
            const double score = lambda * lambda * norm_B * norm_A;
            if (!std::isfinite(score) || score > std::numeric_limits<float>::max())
                throw std::runtime_error("AdaLoRAAdapter: non-finite magnitude importance");
            lay.score[i] = static_cast<float>(score);
            if (lay.mask[i]) {
                active_total += score;
                ++active_count;
            }
        }
        const double mean_importance = active_count == 0
            ? 0.0 : active_total / static_cast<double>(active_count);
        if (!std::isfinite(mean_importance) ||
            mean_importance > std::numeric_limits<float>::max())
            throw std::runtime_error("AdaLoRAAdapter: magnitude importance overflow");
        lay.importance = static_cast<float>(mean_importance);
    }

    /**
     * @brief Update All Importances.
     * @details Calls: updateImportance().
     */
    void updateAllImportances() {
        for (const auto& name : insertion_order_) {
            updateImportance(name);
        }
    }

    void updateImportanceFromGradients(const std::string& name,
                                       const std::vector<float>& grad_P,
                                       const std::vector<float>& grad_lambda,
                                       const std::vector<float>& grad_Q) {
        Layer& layer = getLayer(name);
        const size_t p_count = checkedFactorSize(layer.max_rank, layer.out_dim);
        const size_t q_count = checkedFactorSize(layer.max_rank, layer.in_dim);
        const auto finite = [](const std::vector<float>& values) {
            return std::all_of(values.begin(), values.end(),
                               [](float value) { return std::isfinite(value); });
        };
        if (grad_P.size() != p_count || grad_lambda.size() != layer.max_rank ||
            grad_Q.size() != q_count || !finite(grad_P) ||
            !finite(grad_lambda) || !finite(grad_Q)) {
            throw std::invalid_argument("AdaLoRAAdapter: invalid sensitivity gradients");
        }

        auto mean_P = layer.mean_A;
        auto uncertainty_P = layer.uncertainty_A;
        auto mean_Q = layer.mean_B;
        auto uncertainty_Q = layer.uncertainty_B;
        auto mean_lambda = layer.mean_lambda;
        auto uncertainty_lambda = layer.uncertainty_lambda;
        auto scores = layer.score;
        double importance = 0.0;
        size_t active_count = 0;
        for (size_t component = 0; component < layer.max_rank; ++component) {
            double component_score = sensitivity(
                layer.lambda[component], grad_lambda[component],
                mean_lambda[component], uncertainty_lambda[component]);

            double p_score = 0.0;
            for (size_t output = 0; output < layer.out_dim; ++output) {
                const size_t factor_index = component * layer.out_dim + output;
                p_score += sensitivity(layer.A[factor_index],
                    grad_P[output * layer.max_rank + component],
                    mean_P[factor_index], uncertainty_P[factor_index]);
            }
            component_score += p_score / static_cast<double>(layer.out_dim);

            double q_score = 0.0;
            for (size_t input = 0; input < layer.in_dim; ++input) {
                const size_t internal_index = input * layer.max_rank + component;
                const size_t gradient_index = component * layer.in_dim + input;
                q_score += sensitivity(layer.B[internal_index], grad_Q[gradient_index],
                    mean_Q[internal_index], uncertainty_Q[internal_index]);
            }
            component_score += q_score / static_cast<double>(layer.in_dim);
            if (!std::isfinite(component_score) ||
                component_score > std::numeric_limits<float>::max()) {
                throw std::runtime_error("AdaLoRAAdapter: non-finite sensitivity score");
            }
            scores[component] = static_cast<float>(component_score);
            if (layer.mask[component]) {
                importance += component_score;
                ++active_count;
            }
        }
        const double mean_importance = active_count == 0
            ? 0.0 : importance / static_cast<double>(active_count);
        if (!std::isfinite(mean_importance) ||
            mean_importance > std::numeric_limits<float>::max())
            throw std::runtime_error("AdaLoRAAdapter: sensitivity importance overflow");
        layer.score = std::move(scores);
        layer.importance = static_cast<float>(mean_importance);
        layer.mean_A = std::move(mean_P);
        layer.uncertainty_A = std::move(uncertainty_P);
        layer.mean_B = std::move(mean_Q);
        layer.uncertainty_B = std::move(uncertainty_Q);
        layer.mean_lambda = std::move(mean_lambda);
        layer.uncertainty_lambda = std::move(uncertainty_lambda);
    }

    void setSensitivityBetas(float beta1, float beta2) {
        if (!std::isfinite(beta1) || !std::isfinite(beta2) ||
            beta1 < 0.0f || beta1 >= 1.0f || beta2 < 0.0f || beta2 >= 1.0f) {
            throw std::invalid_argument("AdaLoRAAdapter: sensitivity betas must be in [0,1)");
        }
        beta1_ = beta1;
        beta2_ = beta2;
    }

    std::pair<float, float> sensitivityBetas() const { return {beta1_, beta2_}; }

    std::vector<float> getTripletScores(const std::string& name) const {
        return getLayerConst(name).score;
    }

    // -------------------------------------------------------------------------
    // Rank reallocation
    // -------------------------------------------------------------------------

    /**
     * @brief Reallocate Ranks.
     * @param[in] total_budget Input parameter.
     * @return Return value.
     * @throws std::invalid_argument if an error occurs.
     * @details Calls: empty(), size(), std::min(), allocs(), at(), std::round().
     */
    ReallocResult reallocateRanks(size_t total_budget) {
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers cannot be reallocated");
        if (layers_.empty()) return {};
        size_t capacity = 0;
        for (const auto& name : insertion_order_) {
            const auto rank = layers_.at(name).max_rank;
            if (rank > std::numeric_limits<size_t>::max() - capacity)
                throw std::invalid_argument("AdaLoRAAdapter: total rank capacity overflow");
            capacity += rank;
        }
        if (total_budget == 0 || total_budget < insertion_order_.size() ||
            total_budget > capacity)
            throw std::invalid_argument("AdaLoRAAdapter: rank budget is outside feasible bounds");
        ReallocResult result = {};
        struct Candidate {
            size_t layer_index;
            size_t component;
            float score;
        };
        const auto better = [](const Candidate& left, const Candidate& right) {
            if (left.score != right.score) return left.score > right.score;
            if (left.component != right.component) return left.component < right.component;
            return left.layer_index < right.layer_index;
        };
        std::vector<Candidate> candidates;
        candidates.reserve(capacity);
        std::vector<std::vector<uint8_t>> new_masks;
        new_masks.reserve(insertion_order_.size());
        for (size_t layer_index = 0; layer_index < insertion_order_.size(); ++layer_index) {
            const auto& layer = layers_.at(insertion_order_[layer_index]);
            if (layer.max_rank == 0 || layer.score.size() != layer.max_rank)
                throw std::runtime_error("AdaLoRAAdapter: invalid rank score state");
            std::vector<uint8_t> mask(layer.max_rank, 0);
            size_t best = 0;
            for (size_t component = 1; component < layer.max_rank; ++component) {
                if (layer.score[component] > layer.score[best]) best = component;
            }
            mask[best] = 1;
            new_masks.push_back(std::move(mask));
            for (size_t component = 0; component < layer.max_rank; ++component) {
                if (component != best)
                    candidates.push_back({layer_index, component, layer.score[component]});
            }
        }
        std::sort(candidates.begin(), candidates.end(), better);
        size_t remaining = total_budget - insertion_order_.size();
        for (const auto& candidate : candidates) {
            if (remaining == 0) break;
            new_masks[candidate.layer_index][candidate.component] = 1;
            --remaining;
        }
        if (remaining != 0)
            throw std::logic_error("AdaLoRAAdapter: rank allocator failed to meet budget");
        for (size_t i = 0; i < insertion_order_.size(); ++i) {
            Layer& layer = layers_.at(insertion_order_[i]);
            const size_t old_rank = layer.active_rank;
            const size_t new_rank = static_cast<size_t>(
                std::count(new_masks[i].begin(), new_masks[i].end(), uint8_t{1}));
            if (new_rank < old_rank) ++result.layers_pruned;
            if (new_rank > old_rank) ++result.layers_expanded;
            layer.mask = std::move(new_masks[i]);
            layer.active_rank = new_rank;
            result.total_active_rank += new_rank;
        }
        return result;
    }

    // -------------------------------------------------------------------------
    // Accessors
    // -------------------------------------------------------------------------

    size_t getActiveRank(const std::string& name) const {
        return getLayerConst(name).active_rank;
    }

    size_t getMaxRank(const std::string& name) const {
        return getLayerConst(name).max_rank;
    }

    float getImportance(const std::string& name) const {
        return getLayerConst(name).importance;
    }

    std::vector<AdaLoRALayerStats> getLayerStats() const {
        std::vector<AdaLoRALayerStats> stats = {};

        stats.reserve(insertion_order_.size());
        for (const auto& name : insertion_order_) {
            const Layer& lay = layers_.at(name);
            AdaLoRALayerStats s;
            s.layer_name   = lay.layer_name;
            s.max_rank     = lay.max_rank;
            s.active_rank  = lay.active_rank;
            s.importance   = lay.importance;
            s.alpha        = lay.alpha;
            s.in_dim       = lay.in_dim;
            s.out_dim      = lay.out_dim;
            stats.push_back(s);
        }
        return stats;
    }

    bool matchesLayerLayout(const std::vector<AdaLoRALayerStats>& expected) const {
        if (expected.size() != insertion_order_.size())
            return false;
        for (size_t i = 0; i < expected.size(); ++i) {
            const auto& entry = expected[i];
            const auto& layer = layers_.at(insertion_order_[i]);
            if (entry.layer_name != layer.layer_name ||
                entry.in_dim != layer.in_dim || entry.out_dim != layer.out_dim ||
                entry.max_rank != layer.max_rank || entry.alpha != layer.alpha)
                return false;
        }
        return true;
    }

    size_t totalActiveParameterCount() const {
        size_t total = 0;
        for (const auto& [_, lay] : layers_)
            total += lay.active_rank * (lay.in_dim + lay.out_dim);
        return total;
    }

    /**
     * @brief Set Weights.
     * @param[in] name Input parameter.
     * @param[in] B Input parameter.
     * @param[in] A Input parameter.
     * @throws std::invalid_argument if an error occurs.
     * @details Calls: getLayer(), size().
     */
    void setWeights(const std::string& name,
                    const std::vector<float>& B,
                    const std::vector<float>& A) {
        Layer& lay = getLayer(name);
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers are immutable");
        if (B.size() != checkedFactorSize(lay.in_dim, lay.max_rank))
            throw std::invalid_argument("B size mismatch");
        if (A.size() != checkedFactorSize(lay.max_rank, lay.out_dim))
            throw std::invalid_argument("A size mismatch");
        const auto finite = [](const std::vector<float>& values) {
            return std::all_of(values.begin(), values.end(),
                               [](float value) { return std::isfinite(value); });
        };
        if (!finite(B) || !finite(A))
            throw std::invalid_argument("AdaLoRAAdapter: weights must be finite");
        lay.B = B;
        lay.A = A;
    }

    std::pair<std::vector<float>, std::vector<float>>
    getWeights(const std::string& name) const {
        const Layer& lay = getLayerConst(name);
        return {lay.B, lay.A};
    }

    // Both factors use all physical rank components, irrespective of active_rank.
    double orthogonality(const std::string& name,
                         std::vector<float>* grad_B,
                         std::vector<float>* grad_A) const {
        const Layer& lay = getLayerConst(name);
        for (const auto& factor : {&lay.B, &lay.A}) {
            for (float weight : *factor) {
                if (!std::isfinite(weight))
                    throw std::runtime_error("AdaLoRAAdapter: non-finite orthogonality weight");
            }
        }

        const size_t r = lay.max_rank;
        std::vector<double> b_grad, a_grad;
        if (grad_B) {
            b_grad.assign(lay.B.size(), 0.0);
            a_grad.assign(lay.A.size(), 0.0);
        }
        double penalty = 0.0;
        for (size_t i = 0; i < r; ++i) {
            for (size_t j = 0; j < r; ++j) {
                double b_gram = (i == j) ? -1.0 : 0.0;
                double a_gram = b_gram;
                for (size_t d = 0; d < lay.in_dim; ++d)
                    b_gram += static_cast<double>(lay.B[d * r + i]) * lay.B[d * r + j];
                for (size_t d = 0; d < lay.out_dim; ++d)
                    a_gram += static_cast<double>(lay.A[i * lay.out_dim + d]) *
                              lay.A[j * lay.out_dim + d];
                penalty += b_gram * b_gram + a_gram * a_gram;
                if (grad_B) {
                    for (size_t d = 0; d < lay.in_dim; ++d)
                        b_grad[d * r + i] += 4.0 * b_gram * lay.B[d * r + j];
                    for (size_t d = 0; d < lay.out_dim; ++d)
                        a_grad[i * lay.out_dim + d] +=
                            4.0 * a_gram * lay.A[j * lay.out_dim + d];
                }
            }
        }
        if (!std::isfinite(penalty))
            throw std::runtime_error("AdaLoRAAdapter: non-finite orthogonality penalty");
        if (grad_B) {
            const auto convert = [](const std::vector<double>& source) {
                std::vector<float> result;
                result.reserve(source.size());
                for (double value : source) {
                    if (!std::isfinite(value) ||
                        std::abs(value) > std::numeric_limits<float>::max())
                        throw std::runtime_error("AdaLoRAAdapter: invalid orthogonality gradient");
                    result.push_back(static_cast<float>(value));
                }
                return result;
            };
            *grad_B = convert(b_grad);
            *grad_A = convert(a_grad);
        }
        return penalty;
    }

    // -------------------------------------------------------------------------
    // Forward pass (active rank only)
    // -------------------------------------------------------------------------

    std::vector<float> forward(const std::string& name,
                               const std::vector<float>& input,
                               size_t batch_size) const {
        const Layer& lay = getLayerConst(name);
        const size_t D_in  = lay.in_dim;
        const size_t D_out = lay.out_dim;
        if (input.size() != batch_size * D_in)
            throw std::invalid_argument("Input size mismatch");

        const float scaling = lay.alpha /
            (static_cast<float>(lay.initial_rank) + 1.0e-5f);
        std::vector<float> output(batch_size * D_out, 0.0f);
        for (size_t b = 0; b < batch_size; ++b) {
            for (size_t d = 0; d < D_out; ++d) {
                double acc = 0.0;
                for (size_t i = 0; i < lay.max_rank; ++i) {
                    if (!lay.mask[i]) continue;
                    double hidden = 0.0;
                    for (size_t feature = 0; feature < D_in; ++feature) {
                        hidden += static_cast<double>(input[b * D_in + feature]) *
                                  lay.B[feature * lay.max_rank + i];
                    }
                    acc += hidden * lay.lambda[i] * lay.A[i * D_out + d];
                }
                const double value = acc * scaling;
                if (!std::isfinite(value) ||
                    std::abs(value) > std::numeric_limits<float>::max())
                    throw std::runtime_error("AdaLoRAAdapter::forward: non-finite output");
                output[b * D_out + d] = static_cast<float>(value);
            }
        }
        return output;
    }

    AdaLoRATrainStepResult trainBatch(const std::string& name,
                                      const std::vector<float>& input,
                                      const std::vector<float>& targets,
                                      size_t batch_size,
                                      float learning_rate) {
        Layer& lay = getLayer(name);
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers cannot be trained");
        if (batch_size == 0 || input.size() % batch_size != 0 ||
            input.size() / batch_size != lay.in_dim ||
            targets.size() % batch_size != 0 ||
            targets.size() / batch_size != lay.out_dim) {
            throw std::invalid_argument("AdaLoRAAdapter::trainBatch: activation or target shape mismatch");
        }
        if (!std::isfinite(learning_rate) || learning_rate <= 0.0f) {
            throw std::invalid_argument("AdaLoRAAdapter::trainBatch: learning_rate must be positive and finite");
        }
        const auto all_finite = [](const std::vector<float>& values) {
            return std::all_of(values.begin(), values.end(), [](float value) {
                return std::isfinite(value);
            });
        };
        if (!all_finite(input) || !all_finite(targets))
            throw std::invalid_argument("AdaLoRAAdapter::trainBatch: input and targets must be finite");

        const size_t sample_width = batch_size * lay.out_dim;
        const float scaling = lay.alpha /
            (static_cast<float>(lay.initial_rank) + 1.0e-5f);
        const float normalization = 1.0f / static_cast<float>(sample_width);
        std::vector<float> grad_a(lay.max_rank * lay.out_dim, 0.0f);
        std::vector<float> grad_b(lay.in_dim * lay.max_rank, 0.0f);
        std::vector<float> grad_lambda(lay.max_rank, 0.0f);
        std::vector<float> hidden(lay.max_rank, 0.0f);
        std::vector<float> grad_hidden(lay.max_rank, 0.0f);
        AdaLoRATrainStepResult result;
        result.sample_count = batch_size;

        for (size_t sample = 0; sample < batch_size; ++sample) {
            const float* sample_input = input.data() + sample * lay.in_dim;
            const float* sample_target = targets.data() + sample * lay.out_dim;
            std::fill(hidden.begin(), hidden.end(), 0.0f);
            std::fill(grad_hidden.begin(), grad_hidden.end(), 0.0f);
            for (size_t component = 0; component < lay.max_rank; ++component) {
                if (!lay.mask[component]) continue;
                for (size_t feature = 0; feature < lay.in_dim; ++feature) {
                    hidden[component] += sample_input[feature] * lay.B[feature * lay.max_rank + component];
                }
            }

            for (size_t output = 0; output < lay.out_dim; ++output) {
                float prediction = 0.0f;
                for (size_t component = 0; component < lay.max_rank; ++component) {
                    if (!lay.mask[component]) continue;
                    prediction += hidden[component] * lay.lambda[component] *
                                  lay.A[component * lay.out_dim + output];
                }
                const float error = (prediction * scaling) - sample_target[output];
                result.loss += 0.5f * error * error * normalization;
                const float scaled_error = error * scaling * normalization;
                for (size_t component = 0; component < lay.max_rank; ++component) {
                    if (!lay.mask[component]) continue;
                    grad_a[component * lay.out_dim + output] +=
                        hidden[component] * lay.lambda[component] * scaled_error;
                    grad_lambda[component] += hidden[component] *
                        lay.A[component * lay.out_dim + output] * scaled_error;
                    grad_hidden[component] += lay.lambda[component] *
                        lay.A[component * lay.out_dim + output] * scaled_error;
                }
            }

            for (size_t component = 0; component < lay.max_rank; ++component) {
                if (!lay.mask[component]) continue;
                for (size_t feature = 0; feature < lay.in_dim; ++feature) {
                    grad_b[feature * lay.max_rank + component] +=
                        sample_input[feature] * grad_hidden[component];
                }
            }
        }

        std::vector<float> grad_a_sensitivity(lay.max_rank * lay.out_dim);
        std::vector<float> grad_b_sensitivity(lay.max_rank * lay.in_dim);
        for (size_t component = 0; component < lay.max_rank; ++component) {
            for (size_t output = 0; output < lay.out_dim; ++output)
                grad_a_sensitivity[output * lay.max_rank + component] =
                    grad_a[component * lay.out_dim + output];
            for (size_t input_index = 0; input_index < lay.in_dim; ++input_index)
                grad_b_sensitivity[component * lay.in_dim + input_index] =
                    grad_b[input_index * lay.max_rank + component];
        }
        updateImportanceFromGradients(name, grad_a_sensitivity, grad_lambda,
                                      grad_b_sensitivity);

        if (orthogonality_reg_weight_ > 0.0f) {
            std::vector<float> regularization_a, regularization_b;
            const double penalty = orthogonality(name, &regularization_b, &regularization_a);
            result.loss += orthogonality_reg_weight_ * static_cast<float>(penalty);
            for (size_t component = 0; component < lay.max_rank; ++component) {
                for (size_t output = 0; output < lay.out_dim; ++output)
                    grad_a[component * lay.out_dim + output] +=
                        orthogonality_reg_weight_ *
                        regularization_a[component * lay.out_dim + output];
                for (size_t feature = 0; feature < lay.in_dim; ++feature)
                    grad_b[feature * lay.max_rank + component] +=
                        orthogonality_reg_weight_ *
                        regularization_b[feature * lay.max_rank + component];
            }
        }

        if (!std::isfinite(result.loss))
            throw std::runtime_error("AdaLoRAAdapter::trainBatch: non-finite regularized loss");
        double squared_gradient_norm = 0.0;
        for (size_t component = 0; component < lay.max_rank; ++component) {
            if (lay.mask[component]) {
                const double lambda_update = static_cast<double>(lay.lambda[component]) -
                    learning_rate * grad_lambda[component];
                if (!std::isfinite(lambda_update) ||
                    std::abs(lambda_update) > std::numeric_limits<float>::max())
                    throw std::runtime_error("AdaLoRAAdapter::trainBatch: non-finite Lambda update");
                squared_gradient_norm += static_cast<double>(grad_lambda[component]) *
                                         grad_lambda[component];
            }
            for (size_t output = 0; output < lay.out_dim; ++output) {
                const size_t index = component * lay.out_dim + output;
                squared_gradient_norm += static_cast<double>(grad_a[index]) * grad_a[index];
                const float updated = lay.A[index] - learning_rate * grad_a[index];
                if (!std::isfinite(updated))
                    throw std::runtime_error("AdaLoRAAdapter::trainBatch: non-finite P update");
            }
            for (size_t feature = 0; feature < lay.in_dim; ++feature) {
                const size_t index = feature * lay.max_rank + component;
                squared_gradient_norm += static_cast<double>(grad_b[index]) * grad_b[index];
                const float updated = lay.B[index] - learning_rate * grad_b[index];
                if (!std::isfinite(updated))
                    throw std::runtime_error("AdaLoRAAdapter::trainBatch: non-finite Q update");
            }
        }
        const double gradient_norm = std::sqrt(squared_gradient_norm);
        if (!std::isfinite(gradient_norm) ||
            gradient_norm > std::numeric_limits<float>::max())
            throw std::runtime_error("AdaLoRAAdapter::trainBatch: non-finite gradient norm");
        result.gradient_norm = static_cast<float>(gradient_norm);
        for (size_t component = 0; component < lay.max_rank; ++component) {
            if (lay.mask[component])
                lay.lambda[component] -= learning_rate * grad_lambda[component];
            for (size_t output = 0; output < lay.out_dim; ++output) {
                const size_t index = component * lay.out_dim + output;
                lay.A[index] -= learning_rate * grad_a[index];
            }
            for (size_t feature = 0; feature < lay.in_dim; ++feature) {
                const size_t index = feature * lay.max_rank + component;
                lay.B[index] -= learning_rate * grad_b[index];
            }
        }
        finishOptimizerStep();
        return result;
    }

    AdaLoRATrainStepResult trainCausalLmBatch(
        const std::vector<float>& input,
        const std::vector<float>& base_logits,
        const std::vector<size_t>& target_token_ids,
        const std::vector<float>& sample_weights,
        size_t batch_size,
        float learning_rate,
        float max_gradient_norm) {
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers cannot be trained");
        if (insertion_order_.empty()) {
            throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: no output shards registered");
        }
        if (batch_size == 0 || !std::isfinite(learning_rate) || learning_rate <= 0.0f ||
            !std::isfinite(max_gradient_norm) || max_gradient_norm <= 0.0f) {
            throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: invalid batch or optimizer values");
        }

        const size_t input_dim = layers_.at(insertion_order_.front()).in_dim;
        size_t vocabulary_size = 0;
        for (const auto& name : insertion_order_) {
            const auto& layer = layers_.at(name);
            if (layer.in_dim != input_dim || layer.active_rank == 0 ||
                vocabulary_size > std::numeric_limits<size_t>::max() - layer.out_dim) {
                throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: incompatible output shards");
            }
            vocabulary_size += layer.out_dim;
        }
        if (batch_size > std::numeric_limits<size_t>::max() / input_dim ||
            batch_size > std::numeric_limits<size_t>::max() / vocabulary_size ||
            input.size() != batch_size * input_dim ||
            base_logits.size() != batch_size * vocabulary_size ||
            target_token_ids.size() != batch_size ||
            (!sample_weights.empty() && sample_weights.size() != batch_size)) {
            throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: batch shape mismatch");
        }
        const auto all_finite = [](const std::vector<float>& values) {
            return std::all_of(values.begin(), values.end(), [](float value) {
                return std::isfinite(value);
            });
        };
        if (!all_finite(input) || !all_finite(base_logits)) {
            throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: inputs must be finite");
        }
        if (std::any_of(target_token_ids.begin(), target_token_ids.end(),
                        [vocabulary_size](size_t token) { return token >= vocabulary_size; })) {
            throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: target token is outside vocabulary");
        }
        double weight_sum = 0.0;
        if (sample_weights.empty()) {
            weight_sum = static_cast<double>(batch_size);
        } else {
            for (const float weight : sample_weights) {
                if (!std::isfinite(weight) || weight <= 0.0f) {
                    throw std::invalid_argument("AdaLoRAAdapter::trainCausalLmBatch: sample weights must be positive and finite");
                }
                weight_sum += weight;
            }
        }

        std::vector<std::vector<float>> grad_a;
        std::vector<std::vector<float>> grad_b;
        std::vector<std::vector<float>> grad_lambda;
        grad_a.reserve(insertion_order_.size());
        grad_b.reserve(insertion_order_.size());
        grad_lambda.reserve(insertion_order_.size());
        for (const auto& name : insertion_order_) {
            const auto& layer = layers_.at(name);
            grad_a.emplace_back(layer.max_rank * layer.out_dim, 0.0f);
            grad_b.emplace_back(layer.in_dim * layer.max_rank, 0.0f);
            grad_lambda.emplace_back(layer.max_rank, 0.0f);
        }

        AdaLoRATrainStepResult result;
        result.sample_count = batch_size;
        std::vector<float> logits(vocabulary_size);
        std::vector<std::vector<float>> hidden(insertion_order_.size());
        std::vector<size_t> shard_offsets(insertion_order_.size());
        size_t offset = 0;
        for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
            shard_offsets[shard] = offset;
            offset += layers_.at(insertion_order_[shard]).out_dim;
        }

        for (size_t row = 0; row < batch_size; ++row) {
            std::copy_n(base_logits.data() + row * vocabulary_size, vocabulary_size, logits.begin());
            const float* features = input.data() + row * input_dim;
            for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
                auto& layer = layers_.at(insertion_order_[shard]);
                auto& shard_hidden = hidden[shard];
                shard_hidden.assign(layer.max_rank, 0.0f);
                const float scaling = layer.alpha /
                    (static_cast<float>(layer.initial_rank) + 1.0e-5f);
                for (size_t component = 0; component < layer.max_rank; ++component) {
                    if (!layer.mask[component]) continue;
                    for (size_t feature = 0; feature < input_dim; ++feature) {
                        shard_hidden[component] += features[feature] *
                            layer.B[feature * layer.max_rank + component];
                    }
                }
                for (size_t output = 0; output < layer.out_dim; ++output) {
                    float residual = 0.0f;
                    for (size_t component = 0; component < layer.max_rank; ++component) {
                        if (!layer.mask[component]) continue;
                        residual += shard_hidden[component] * layer.lambda[component] *
                            layer.A[component * layer.out_dim + output];
                    }
                    logits[shard_offsets[shard] + output] += residual * scaling;
                }
            }

            if (!all_finite(logits)) {
                throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite logits");
            }
            const float max_logit = *std::max_element(logits.begin(), logits.end());
            const float row_weight = sample_weights.empty() ? 1.0f : sample_weights[row];
            const float batch_scale = static_cast<float>(static_cast<double>(row_weight) / weight_sum);
            double exp_sum = 0.0;
            for (const float logit : logits) {
                exp_sum += std::exp(static_cast<double>(logit) - max_logit);
            }
            if (!std::isfinite(exp_sum) || exp_sum <= 0.0) {
                throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: invalid softmax normalization");
            }
            const size_t target = target_token_ids[row];
            const double row_loss =
                (static_cast<double>(max_logit) + std::log(exp_sum) - logits[target]) * batch_scale;
            const double total_loss = static_cast<double>(result.loss) + row_loss;
            if (!std::isfinite(total_loss) || total_loss > std::numeric_limits<float>::max()) {
                throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite loss");
            }
            result.loss = static_cast<float>(total_loss);

            for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
                auto& layer = layers_.at(insertion_order_[shard]);
                const size_t shard_offset = shard_offsets[shard];
                const float scaling = layer.alpha /
                    (static_cast<float>(layer.initial_rank) + 1.0e-5f);
                std::vector<float> grad_hidden(layer.max_rank, 0.0f);
                for (size_t output = 0; output < layer.out_dim; ++output) {
                    const size_t token = shard_offset + output;
                    const double probability =
                        std::exp(static_cast<double>(logits[token]) - max_logit) / exp_sum;
                    const float grad_logit = static_cast<float>(
                        (probability - (token == target ? 1.0 : 0.0)) * batch_scale);
                    for (size_t component = 0; component < layer.max_rank; ++component) {
                        if (!layer.mask[component]) continue;
                        grad_a[shard][component * layer.out_dim + output] +=
                            hidden[shard][component] * layer.lambda[component] *
                            grad_logit * scaling;
                        grad_lambda[shard][component] +=
                            hidden[shard][component] *
                            layer.A[component * layer.out_dim + output] *
                            grad_logit * scaling;
                        grad_hidden[component] += layer.lambda[component] *
                            layer.A[component * layer.out_dim + output] *
                            grad_logit * scaling;
                    }
                }
                for (size_t component = 0; component < layer.max_rank; ++component) {
                    if (!layer.mask[component]) continue;
                    for (size_t feature = 0; feature < input_dim; ++feature) {
                        grad_b[shard][feature * layer.max_rank + component] +=
                            features[feature] * grad_hidden[component];
                    }
                }
            }
        }

        for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
            auto& layer = layers_.at(insertion_order_[shard]);
            std::vector<float> grad_p(layer.max_rank * layer.out_dim);
            std::vector<float> grad_q(layer.max_rank * input_dim);
            for (size_t component = 0; component < layer.max_rank; ++component) {
                for (size_t output = 0; output < layer.out_dim; ++output)
                    grad_p[output * layer.max_rank + component] =
                        grad_a[shard][component * layer.out_dim + output];
                for (size_t feature = 0; feature < input_dim; ++feature)
                    grad_q[component * input_dim + feature] =
                        grad_b[shard][feature * layer.max_rank + component];
            }
            updateImportanceFromGradients(insertion_order_[shard], grad_p,
                grad_lambda[shard], grad_q);
            if (orthogonality_reg_weight_ > 0.0f) {
                std::vector<float> regularization_a, regularization_b;
                (void)orthogonality(insertion_order_[shard],
                    &regularization_b, &regularization_a);
                for (size_t component = 0; component < layer.max_rank; ++component) {
                    for (size_t output = 0; output < layer.out_dim; ++output)
                        grad_a[shard][component * layer.out_dim + output] +=
                            orthogonality_reg_weight_ *
                            regularization_a[component * layer.out_dim + output];
                    for (size_t feature = 0; feature < input_dim; ++feature)
                        grad_b[shard][feature * layer.max_rank + component] +=
                            orthogonality_reg_weight_ *
                            regularization_b[feature * layer.max_rank + component];
                }
                result.loss += orthogonality_reg_weight_ *
                    static_cast<float>(orthogonality(insertion_order_[shard], nullptr, nullptr));
            }
        }

        double squared_norm = 0.0;
        for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
            const auto& layer = layers_.at(insertion_order_[shard]);
            for (size_t component = 0; component < layer.max_rank; ++component) {
                for (size_t output = 0; output < layer.out_dim; ++output) {
                    const float gradient = grad_a[shard][component * layer.out_dim + output];
                    squared_norm += static_cast<double>(gradient) * gradient;
                }
                for (size_t feature = 0; feature < input_dim; ++feature) {
                    const float gradient = grad_b[shard][feature * layer.max_rank + component];
                    squared_norm += static_cast<double>(gradient) * gradient;
                }
                if (layer.mask[component]) {
                    squared_norm += static_cast<double>(grad_lambda[shard][component]) *
                                    grad_lambda[shard][component];
                }
            }
        }
        const double gradient_norm = std::sqrt(squared_norm);
        if (!std::isfinite(gradient_norm) ||
            gradient_norm > std::numeric_limits<float>::max()) {
            throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite gradient norm");
        }
        result.gradient_norm = static_cast<float>(gradient_norm);
        const float clip_scale = result.gradient_norm > max_gradient_norm
            ? max_gradient_norm / result.gradient_norm
            : 1.0f;
        const auto updatedWeight = [learning_rate, clip_scale](float weight, float gradient) {
            return weight - learning_rate * clip_scale * gradient;
        };
        for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
            const auto& layer = layers_.at(insertion_order_[shard]);
            for (size_t component = 0; component < layer.max_rank; ++component) {
                if (layer.mask[component] && !std::isfinite(updatedWeight(
                        layer.lambda[component], grad_lambda[shard][component])))
                    throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite Lambda update");
                for (size_t output = 0; output < layer.out_dim; ++output) {
                    const size_t index = component * layer.out_dim + output;
                    if (!std::isfinite(updatedWeight(layer.A[index], grad_a[shard][index])))
                        throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite P update");
                }
                for (size_t feature = 0; feature < input_dim; ++feature) {
                    const size_t index = feature * layer.max_rank + component;
                    if (!std::isfinite(updatedWeight(layer.B[index], grad_b[shard][index])))
                        throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite Q update");
                }
            }
        }
        if (!std::isfinite(result.loss))
            throw std::runtime_error("AdaLoRAAdapter::trainCausalLmBatch: non-finite regularized loss");
        for (size_t shard = 0; shard < insertion_order_.size(); ++shard) {
            auto& layer = layers_.at(insertion_order_[shard]);
            for (size_t component = 0; component < layer.max_rank; ++component) {
                if (layer.mask[component])
                    layer.lambda[component] =
                        updatedWeight(layer.lambda[component], grad_lambda[shard][component]);
                for (size_t output = 0; output < layer.out_dim; ++output) {
                    const size_t index = component * layer.out_dim + output;
                    layer.A[index] = updatedWeight(layer.A[index], grad_a[shard][index]);
                }
                for (size_t feature = 0; feature < input_dim; ++feature) {
                    const size_t index = feature * layer.max_rank + component;
                    layer.B[index] = updatedWeight(layer.B[index], grad_b[shard][index]);
                }
            }
        }
        finishOptimizerStep();
        return result;
    }

    size_t rankBudget() const { return rank_budget_; }
    void setBudgetSchedule(size_t initial, size_t target, size_t warmup, size_t final,
                           size_t total_steps, size_t delta_t) {
        if (target == 0 || initial < target)
            throw std::invalid_argument("AdaLoRAAdapter: invalid budget schedule");
        if ((total_steps == 0) != (delta_t == 0) ||
            (total_steps != 0 &&
             (warmup > total_steps || final >= total_steps - warmup ||
              total_steps <= warmup + final))) {
            throw std::invalid_argument("AdaLoRAAdapter: invalid training horizon or interval");
        }
        size_t capacity = 0;
        for (const auto& name : insertion_order_) {
            const size_t rank = layers_.at(name).max_rank;
            if (rank > std::numeric_limits<size_t>::max() - capacity)
                throw std::invalid_argument("AdaLoRAAdapter: rank capacity overflow");
            capacity += rank;
        }
        if (!insertion_order_.empty() &&
            (target < insertion_order_.size() || target > capacity || initial > capacity))
            throw std::invalid_argument("AdaLoRAAdapter: schedule budget infeasible for layer layout");
        schedule_ = {initial, target, warmup, final, total_steps, delta_t, true};
    }

    size_t budgetAt(size_t step, size_t total_steps) const {
        if (!schedule_.configured)
            throw std::logic_error("AdaLoRAAdapter: budget schedule not configured");
        if (schedule_.warmup >= total_steps ||
            schedule_.final >= total_steps - schedule_.warmup)
            throw std::invalid_argument("AdaLoRAAdapter: invalid schedule duration");
        if (step < schedule_.warmup)
            return schedule_.initial;
        const size_t decay_end = total_steps - schedule_.final;
        if (step >= decay_end)
            return schedule_.target;

        // Compute floor((b0-bT)*(remaining/duration)^3) exactly. Four
        // size_t factors fit in 256 bits on the supported <=64-bit platforms.
        static_assert(std::numeric_limits<size_t>::digits <= 64,
                      "budget schedule requires size_t of at most 64 bits");
        using boost::multiprecision::uint256_t;
        const uint256_t remaining = decay_end - step;
        const uint256_t duration = decay_end - schedule_.warmup;
        const uint256_t numerator = uint256_t(schedule_.initial - schedule_.target) *
                                    remaining * remaining * remaining;
        const uint256_t denominator = duration * duration * duration;
        return schedule_.target + (numerator / denominator).convert_to<size_t>();
    }

    void setOrthogonalityRegWeight(float weight) {
        if (!std::isfinite(weight) || weight < 0.0f)
            throw std::invalid_argument("AdaLoRAAdapter: orthogonality weight must be finite and non-negative");
        orthogonality_reg_weight_ = weight;
    }

    float orthogonalityRegWeight() const { return orthogonality_reg_weight_; }
    uint64_t stepCount() const { return step_count_; }

    std::vector<std::pair<std::string, size_t>> finalize() {
        if (finalized_) {
            std::vector<std::pair<std::string, size_t>> ranks;
            ranks.reserve(insertion_order_.size());
            for (const auto& name : insertion_order_)
                ranks.emplace_back(name, layers_.at(name).active_rank);
            return ranks;
        }
        std::vector<std::pair<std::string, Layer>> compacted;
        compacted.reserve(insertion_order_.size());
        std::vector<std::pair<std::string, size_t>> ranks;
        ranks.reserve(insertion_order_.size());
        for (const auto& name : insertion_order_) {
            const Layer& source = layers_.at(name);
            Layer target = source;
            const size_t rank = source.active_rank;
            target.B.assign(source.in_dim * rank, 0.0f);
            target.A.assign(rank * source.out_dim, 0.0f);
            target.lambda.assign(rank, 0.0f);
            target.mask.assign(rank, 1);
            target.score.assign(rank, 0.0f);
            target.mean_B.assign(target.B.size(), 0.0f);
            target.uncertainty_B.assign(target.B.size(), 0.0f);
            target.mean_A.assign(target.A.size(), 0.0f);
            target.uncertainty_A.assign(target.A.size(), 0.0f);
            target.mean_lambda.assign(rank, 0.0f);
            target.uncertainty_lambda.assign(rank, 0.0f);
            size_t destination_rank = 0;
            for (size_t component = 0; component < source.max_rank; ++component) {
                if (!source.mask[component]) continue;
                target.lambda[destination_rank] = source.lambda[component];
                target.score[destination_rank] = source.score[component];
                target.mean_lambda[destination_rank] = source.mean_lambda[component];
                target.uncertainty_lambda[destination_rank] =
                    source.uncertainty_lambda[component];
                for (size_t input = 0; input < source.in_dim; ++input) {
                    const size_t old_index = input * source.max_rank + component;
                    const size_t new_index = input * rank + destination_rank;
                    target.B[new_index] = source.B[old_index];
                    target.mean_B[new_index] = source.mean_B[old_index];
                    target.uncertainty_B[new_index] = source.uncertainty_B[old_index];
                }
                for (size_t output = 0; output < source.out_dim; ++output) {
                    const size_t old_index = component * source.out_dim + output;
                    const size_t new_index = destination_rank * source.out_dim + output;
                    target.A[new_index] = source.A[old_index];
                    target.mean_A[new_index] = source.mean_A[old_index];
                    target.uncertainty_A[new_index] = source.uncertainty_A[old_index];
                }
                ++destination_rank;
            }
            target.max_rank = rank;
            target.active_rank = rank;
            compacted.emplace_back(name, std::move(target));
            ranks.emplace_back(name, rank);
        }
        for (auto& [name, layer] : compacted)
            layers_.at(name) = std::move(layer);
        finalized_ = true;
        return ranks;
    }

    std::vector<AdaLoRAExportLayer> exportToLoRA(float target_alpha) const {
        if (!std::isfinite(target_alpha) || target_alpha <= 0.0f)
            throw std::invalid_argument("AdaLoRAAdapter: target alpha must be positive and finite");
        std::vector<AdaLoRAExportLayer> exported;
        exported.reserve(insertion_order_.size());
        for (const auto& name : insertion_order_) {
            const Layer& source = layers_.at(name);
            AdaLoRAExportLayer layer;
            layer.layer_name = name;
            layer.in_dim = source.in_dim;
            layer.out_dim = source.out_dim;
            layer.rank = source.active_rank;
            layer.alpha = target_alpha;
            layer.lora_a.resize(layer.rank * source.in_dim);
            layer.lora_b.resize(source.out_dim * layer.rank);
            const double target_scale = static_cast<double>(target_alpha) /
                                        static_cast<double>(layer.rank);
            const double factor_scale = (static_cast<double>(source.alpha) /
                (static_cast<double>(source.initial_rank) + 1.0e-5)) / target_scale;
            size_t compact_rank = 0;
            for (size_t component = 0; component < source.max_rank; ++component) {
                if (!source.mask[component]) continue;
                for (size_t input = 0; input < source.in_dim; ++input)
                    layer.lora_a[compact_rank * source.in_dim + input] =
                        source.B[input * source.max_rank + component];
                for (size_t output = 0; output < source.out_dim; ++output) {
                    const double value = factor_scale * source.lambda[component] *
                        source.A[component * source.out_dim + output];
                    if (!std::isfinite(value) ||
                        std::abs(value) > std::numeric_limits<float>::max())
                        throw std::runtime_error("AdaLoRAAdapter: non-finite folded LoRA factor");
                    layer.lora_b[output * layer.rank + compact_rank] =
                        static_cast<float>(value);
                }
                ++compact_rank;
            }
            exported.push_back(std::move(layer));
        }
        return exported;
    }

    void finishOptimizerStep() {
        if (finalized_)
            throw std::logic_error("AdaLoRAAdapter: finalized layers cannot be trained");
        if (step_count_ == std::numeric_limits<uint64_t>::max())
            throw std::overflow_error("AdaLoRAAdapter: training step counter overflow");
        ++step_count_;
        if (schedule_.configured && schedule_.total_steps != 0 &&
            step_count_ > schedule_.warmup &&
            step_count_ < schedule_.total_steps - schedule_.final &&
            (step_count_ - schedule_.warmup) % schedule_.delta_t == 0) {
            (void)reallocateRanks(budgetAt(
                static_cast<size_t>(step_count_), schedule_.total_steps));
        }
    }

    /**
     * @brief Set Rank Budget.
     * @param[in] b Input parameter.
     * @details Implements setRankBudget without additional internal calls.
     */
    void setRankBudget(size_t b) { rank_budget_ = b; }

private:
    friend class AdaLoRAAdapter;
    static size_t checkedFactorSize(size_t rank, size_t dimension) {
        if (rank != 0 && dimension > std::numeric_limits<size_t>::max() / rank)
            throw std::invalid_argument("AdaLoRAAdapter: factor size overflow");
        return rank * dimension;
    }

    double sensitivity(float weight, float gradient,
                       float& mean, float& uncertainty) const {
        const double raw = std::abs(static_cast<double>(weight) * gradient);
        const double updated_mean = static_cast<double>(beta1_) * mean +
            (1.0 - static_cast<double>(beta1_)) * raw;
        const double updated_uncertainty =
            static_cast<double>(beta2_) * uncertainty +
            (1.0 - static_cast<double>(beta2_)) * std::abs(raw - updated_mean);
        if (!std::isfinite(updated_mean) || !std::isfinite(updated_uncertainty) ||
            updated_mean > std::numeric_limits<float>::max() ||
            updated_uncertainty > std::numeric_limits<float>::max()) {
            throw std::runtime_error("AdaLoRAAdapter: sensitivity EMA overflow");
        }
        mean = static_cast<float>(updated_mean);
        uncertainty = static_cast<float>(updated_uncertainty);
        return updated_mean * updated_uncertainty;
    }

    size_t default_rank_ = {};
    float  default_alpha_ = {};
    size_t rank_budget_ = {};
    float beta1_ = 0.85f;
    float beta2_ = 0.85f;
    float orthogonality_reg_weight_ = 0.0f;
    uint64_t step_count_ = 0;
    bool finalized_ = false;
    struct BudgetSchedule {
        size_t initial = 0;
        size_t target = 0;
        size_t warmup = 0;
        size_t final = 0;
        size_t total_steps = 0;
        size_t delta_t = 0;
        bool configured = false;
    } schedule_;

    std::unordered_map<std::string, Layer> layers_;
    std::vector<std::string> insertion_order_;

    /**
     * @brief Get Layer.
     * @param[in] name Input parameter.
     * @return Return value.
     * @throws std::out_of_range if an error occurs.
     * @details Calls: find(), end().
     */
    Layer& getLayer(const std::string& name) {
        auto it = layers_.find(name);
        if (it == layers_.end())
            throw std::out_of_range("AdaLoRAAdapter: unknown layer '" + name + "'");
        return it->second;
    }

    const Layer& getLayerConst(const std::string& name) const {
        auto it = layers_.find(name);
        if (it == layers_.end())
            throw std::out_of_range("AdaLoRAAdapter: unknown layer '" + name + "'");
        return it->second;
    }
};

// ============================================================================
// Public API implementation
// ============================================================================

AdaLoRAAdapter::AdaLoRAAdapter(size_t default_rank, float default_alpha, size_t rank_budget)
    : impl_(std::make_unique<Impl>(default_rank, default_alpha, rank_budget))
{}

AdaLoRAAdapter::~AdaLoRAAdapter() = default;
AdaLoRAAdapter::AdaLoRAAdapter(AdaLoRAAdapter&&) noexcept = default;
AdaLoRAAdapter& AdaLoRAAdapter::operator=(AdaLoRAAdapter&&) noexcept = default;

/**
 * @brief Add Layer.
 * @param[in] layer_name Name of the layer.
 * @param[in] in_dim Input parameter.
 * @param[in] out_dim Input parameter.
 * @param[in] max_rank Input parameter.
 * @param[in] alpha Input parameter.
 * @details Implements addLayer without additional internal calls.
 */
void AdaLoRAAdapter::addLayer(const std::string& layer_name,
                              size_t in_dim, size_t out_dim,
                              size_t max_rank, float alpha) {
    impl_->addLayer(layer_name, in_dim, out_dim, max_rank, alpha);
}

/**
 * @brief Remove Layer.
 * @param[in] layer_name Name of the layer.
 * @return True when the operation succeeds.
 * @details Implements removeLayer without additional internal calls.
 */
bool AdaLoRAAdapter::removeLayer(const std::string& layer_name) {
    return impl_->removeLayer(layer_name);
}

bool AdaLoRAAdapter::hasLayer(const std::string& layer_name) const {
    return impl_->hasLayer(layer_name);
}

std::vector<std::string> AdaLoRAAdapter::layerNames() const {
    return impl_->layerNames();
}

size_t AdaLoRAAdapter::layerCount() const {
    return impl_->layerCount();
}

/**
 * @brief Update Importance.
 * @param[in] layer_name Name of the layer.
 * @details Implements updateImportance without additional internal calls.
 */
void AdaLoRAAdapter::updateImportance(const std::string& layer_name) {
    impl_->updateImportance(layer_name);
}

/**
 * @brief Update All Importances.
 * @details Implements updateAllImportances without additional internal calls.
 */
void AdaLoRAAdapter::updateAllImportances() {
    impl_->updateAllImportances();
}

void AdaLoRAAdapter::updateImportanceFromGradients(
    const std::string& layer_name,
    const std::vector<float>& grad_P,
    const std::vector<float>& grad_lambda,
    const std::vector<float>& grad_Q) {
    impl_->updateImportanceFromGradients(
        layer_name, grad_P, grad_lambda, grad_Q);
}

void AdaLoRAAdapter::setSensitivityBetas(float beta1, float beta2) {
    impl_->setSensitivityBetas(beta1, beta2);
}

std::pair<float, float> AdaLoRAAdapter::sensitivityBetas() const {
    return impl_->sensitivityBetas();
}

std::vector<float> AdaLoRAAdapter::getTripletScores(
    const std::string& layer_name) const {
    return impl_->getTripletScores(layer_name);
}

void AdaLoRAAdapter::setBudgetSchedule(size_t initial_budget, size_t target_budget,
                                       size_t warmup_steps, size_t final_steps,
                                       size_t total_steps, size_t delta_t) {
    impl_->setBudgetSchedule(initial_budget, target_budget, warmup_steps,
                             final_steps, total_steps, delta_t);
}

size_t AdaLoRAAdapter::budgetAt(size_t step, size_t total_steps) const {
    return impl_->budgetAt(step, total_steps);
}

void AdaLoRAAdapter::setOrthogonalityRegWeight(float weight) {
    impl_->setOrthogonalityRegWeight(weight);
}

float AdaLoRAAdapter::orthogonalityRegWeight() const {
    return impl_->orthogonalityRegWeight();
}

uint64_t AdaLoRAAdapter::stepCount() const {
    return impl_->stepCount();
}

std::vector<std::pair<std::string, size_t>> AdaLoRAAdapter::finalize() {
    return impl_->finalize();
}

std::vector<AdaLoRAExportLayer> AdaLoRAAdapter::exportToLoRA(
    float target_alpha) const {
    return impl_->exportToLoRA(target_alpha);
}

double AdaLoRAAdapter::orthogonalityPenalty(const std::string& layer_name) const {
    return impl_->orthogonality(layer_name, nullptr, nullptr);
}

std::pair<std::vector<float>, std::vector<float>>
AdaLoRAAdapter::orthogonalityPenaltyGradients(const std::string& layer_name) const {
    std::pair<std::vector<float>, std::vector<float>> gradients;
    impl_->orthogonality(layer_name, &gradients.first, &gradients.second);
    return gradients;
}

/**
 * @brief Reallocate Ranks.
 * @param[in] total_budget Input parameter.
 * @return Return value.
 * @details Implements reallocateRanks without additional internal calls.
 */
ReallocResult AdaLoRAAdapter::reallocateRanks(size_t total_budget) {
    return impl_->reallocateRanks(total_budget);
}

/**
 * @brief Reallocate Ranks.
 * @return Return value.
 * @details Calls: rankBudget().
 */
ReallocResult AdaLoRAAdapter::reallocateRanks() {
    return impl_->reallocateRanks(impl_->rankBudget());
}

size_t AdaLoRAAdapter::getActiveRank(const std::string& layer_name) const {
    return impl_->getActiveRank(layer_name);
}

size_t AdaLoRAAdapter::getMaxRank(const std::string& layer_name) const {
    return impl_->getMaxRank(layer_name);
}

float AdaLoRAAdapter::getImportance(const std::string& layer_name) const {
    return impl_->getImportance(layer_name);
}

std::vector<AdaLoRALayerStats> AdaLoRAAdapter::getLayerStats() const {
    return impl_->getLayerStats();
}

bool AdaLoRAAdapter::matchesLayerLayout(
    const std::vector<AdaLoRALayerStats>& expected) const {
    return impl_->matchesLayerLayout(expected);
}

size_t AdaLoRAAdapter::totalActiveParameterCount() const {
    return impl_->totalActiveParameterCount();
}

/**
 * @brief Set Weights.
 * @param[in] layer_name Name of the layer.
 * @param[in] B Input parameter.
 * @param[in] A Input parameter.
 * @details Implements setWeights without additional internal calls.
 */
void AdaLoRAAdapter::setWeights(const std::string& layer_name,
                                const std::vector<float>& B,
                                const std::vector<float>& A) {
    impl_->setWeights(layer_name, B, A);
}

std::pair<std::vector<float>, std::vector<float>>
AdaLoRAAdapter::getWeights(const std::string& layer_name) const {
    return impl_->getWeights(layer_name);
}

std::vector<float> AdaLoRAAdapter::forward(const std::string& layer_name,
                                           const std::vector<float>& input,
                                           size_t batch_size) const {
    return impl_->forward(layer_name, input, batch_size);
}

AdaLoRATrainStepResult AdaLoRAAdapter::trainBatch(
    const std::string& layer_name,
    const std::vector<float>& input,
    const std::vector<float>& targets,
    size_t batch_size,
    float learning_rate) {
    return impl_->trainBatch(layer_name, input, targets, batch_size, learning_rate);
}

AdaLoRATrainStepResult AdaLoRAAdapter::trainCausalLmBatch(
    const std::vector<float>& input,
    const std::vector<float>& base_logits,
    const std::vector<size_t>& target_token_ids,
    size_t batch_size,
    float learning_rate,
    float max_gradient_norm) {
    return impl_->trainCausalLmBatch(
        input, base_logits, target_token_ids, {}, batch_size, learning_rate, max_gradient_norm);
}

AdaLoRATrainStepResult AdaLoRAAdapter::trainCausalLmBatch(
    const std::vector<float>& input,
    const std::vector<float>& base_logits,
    const std::vector<size_t>& target_token_ids,
    const std::vector<float>& sample_weights,
    size_t batch_size,
    float learning_rate,
    float max_gradient_norm) {
    return impl_->trainCausalLmBatch(
        input, base_logits, target_token_ids, sample_weights,
        batch_size, learning_rate, max_gradient_norm);
}

size_t AdaLoRAAdapter::rankBudget() const {
    return impl_->rankBudget();
}

/**
 * @brief Set Rank Budget.
 * @param[in] budget Input parameter.
 * @details Implements setRankBudget without additional internal calls.
 */
void AdaLoRAAdapter::setRankBudget(size_t budget) {
    impl_->setRankBudget(budget);
}

// ============================================================================
// Persistence helpers — binary checkpoint format
// ============================================================================

namespace {

// File format constants
constexpr std::array<char, 8> kMagic = {'A','D','A','L','O','R','A','\0'};
constexpr uint32_t kFormatVersion = 3;
constexpr size_t   kFingerprintBytes = 64; // 64-char hex SHA-256 + NUL-pad
constexpr uint64_t kMaxCheckpointBytes = 256ull * 1024 * 1024;
constexpr uint32_t kMaxLayers = 65536;
constexpr uint32_t kMaxNameBytes = 4096;

void addSize(uint64_t& total, uint64_t count) {
    if (count > kMaxCheckpointBytes - total)
        throw std::runtime_error("AdaLoRA checkpoint: size limit exceeded");
    total += count;
}

bool finiteFloat(float value) {
    static_assert(sizeof(float) == sizeof(uint32_t), "checkpoint requires 32-bit floats");
    static_assert(std::numeric_limits<float>::is_iec559, "checkpoint requires IEEE-754 floats");
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return (bits & 0x7f800000u) != 0x7f800000u;
}

bool validFloats(const std::vector<float>& values) {
    return std::all_of(values.begin(), values.end(),
                       [](float x) { return finiteFloat(x); });
}

bool validNonNegativeFloats(const std::vector<float>& values) {
    return std::all_of(values.begin(), values.end(), [](float value) {
        return finiteFloat(value) && value >= 0.0f;
    });
}

size_t checkedSize(uint64_t value) {
    if (value > std::numeric_limits<size_t>::max())
        throw std::runtime_error("AdaLoRA checkpoint: size is not representable");
    return static_cast<size_t>(value);
}

size_t checkedProduct(size_t a, size_t b) {
    if (a == 0 || b == 0 || a > std::numeric_limits<size_t>::max() / b)
        throw std::runtime_error("AdaLoRA checkpoint: invalid dimensions");
    return a * b;
}

// FNV-1a detects accidental corruption, not malicious tampering.
uint64_t updateChecksum(uint64_t hash, const char* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        hash ^= static_cast<unsigned char>(data[i]);
        hash *= 1099511628211ull;
    }
    return hash;
}

class CheckpointWriter {
public:
    explicit CheckpointWriter(std::ostream& stream) : stream_(stream) {}
    void write(const char* data, size_t bytes) {
        stream_.write(data, static_cast<std::streamsize>(bytes));
        if (!stream_) throw std::runtime_error("AdaLoRA checkpoint: write error");
        hash_ = updateChecksum(hash_, data, bytes);
    }
    template <typename T> void value(T value) {
        write(reinterpret_cast<const char*>(&value), sizeof(value));
    }
    void floats(const std::vector<float>& values) {
        if (!values.empty())
            write(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float));
    }
    uint64_t hash() const { return hash_; }
private:
    std::ostream& stream_;
    uint64_t hash_ = 14695981039346656037ull;
};

class CheckpointReader {
public:
    CheckpointReader(std::istream& stream, uint64_t bytes)
        : stream_(stream), remaining_(bytes) {}

    void require(uint64_t bytes) const {
        if (bytes > remaining_)
            throw std::runtime_error("AdaLoRA checkpoint: truncated or invalid data");
    }

    void read(char* destination, size_t bytes) {
        require(bytes);
        stream_.read(destination, static_cast<std::streamsize>(bytes));
        if (!stream_) throw std::runtime_error("AdaLoRA checkpoint: truncated data");
        hash_ = updateChecksum(hash_, destination, bytes);
        remaining_ -= bytes;
    }

    template <typename T> T value() {
        T result{};
        read(reinterpret_cast<char*>(&result), sizeof(result));
        return result;
    }

    std::vector<float> floats(size_t count) {
        require(static_cast<uint64_t>(count) * sizeof(float));
        std::vector<float> result(count);
        if (count) read(reinterpret_cast<char*>(result.data()), count * sizeof(float));
        return result;
    }

    uint64_t remaining() const { return remaining_; }
    uint64_t hash() const { return hash_; }

private:
    std::istream& stream_;
    uint64_t remaining_;
    uint64_t hash_ = 14695981039346656037ull;
};

template <typename T>
T readNative(std::istream& is) {
    T val{};
    is.read(reinterpret_cast<char*>(&val), sizeof(T));
    if (!is) {
      throw std::runtime_error("AdaLoRAAdapter::loadFromFile: unexpected EOF");
    }
    return val;
}

} // anonymous namespace

// ─── saveToFile ──────────────────────────────────────────────────────────────

void AdaLoRAAdapter::saveToFile(const std::string& path,
                                const std::string& model_fingerprint) const {
    if (model_fingerprint.size() > kFingerprintBytes ||
        model_fingerprint.find('\0') != std::string::npos)
        throw std::runtime_error("AdaLoRA checkpoint: invalid fingerprint");
    if (impl_->default_rank_ == 0 || !finiteFloat(impl_->default_alpha_) ||
        impl_->default_alpha_ <= 0 || impl_->insertion_order_.size() > kMaxLayers ||
        !finiteFloat(impl_->beta1_) || !finiteFloat(impl_->beta2_) ||
        impl_->beta1_ < 0.0f || impl_->beta1_ >= 1.0f ||
        impl_->beta2_ < 0.0f || impl_->beta2_ >= 1.0f ||
        !finiteFloat(impl_->orthogonality_reg_weight_) ||
        impl_->orthogonality_reg_weight_ < 0.0f)
        throw std::runtime_error("AdaLoRA checkpoint: invalid configuration");
    if (impl_->schedule_.configured &&
        (impl_->schedule_.target == 0 ||
         impl_->schedule_.initial < impl_->schedule_.target ||
         ((impl_->schedule_.total_steps == 0) != (impl_->schedule_.delta_t == 0)) ||
         (impl_->schedule_.total_steps != 0 &&
          (impl_->schedule_.warmup >= impl_->schedule_.total_steps ||
           impl_->schedule_.final >=
               impl_->schedule_.total_steps - impl_->schedule_.warmup)))) {
        throw std::runtime_error("AdaLoRA checkpoint: invalid budget schedule");
    }
    uint64_t size = 8 + sizeof(uint32_t) + kFingerprintBytes +
        sizeof(uint64_t) + sizeof(float) + sizeof(uint64_t) +
        3 * sizeof(float) + sizeof(uint64_t) + 6 * sizeof(uint64_t) +
        2 * sizeof(uint8_t) + sizeof(uint32_t) + sizeof(uint64_t);
    size_t rank_capacity = 0;
    for (const auto& name : impl_->insertion_order_) {
        const auto& layer = impl_->layers_.at(name);
        if (layer.max_rank > std::numeric_limits<size_t>::max() - rank_capacity)
            throw std::runtime_error("AdaLoRA checkpoint: rank capacity overflow");
        rank_capacity += layer.max_rank;
        const auto expected_B = checkedProduct(layer.in_dim, layer.max_rank);
        const auto expected_A = checkedProduct(layer.out_dim, layer.max_rank);
        const size_t active_count = static_cast<size_t>(
            std::count(layer.mask.begin(), layer.mask.end(), uint8_t{1}));
        if (name.empty() || name.size() > kMaxNameBytes || name.find('\0') != std::string::npos ||
            layer.in_dim == 0 || layer.out_dim == 0 || layer.max_rank == 0 ||
            layer.initial_rank < layer.max_rank || layer.active_rank == 0 ||
            layer.active_rank > layer.max_rank || active_count != layer.active_rank ||
            !finiteFloat(layer.alpha) || layer.alpha <= 0 ||
            !finiteFloat(layer.importance) || layer.importance < 0 ||
            expected_B != layer.B.size() || expected_A != layer.A.size() ||
            layer.lambda.size() != layer.max_rank || layer.mask.size() != layer.max_rank ||
            layer.score.size() != layer.max_rank ||
            layer.mean_B.size() != expected_B || layer.uncertainty_B.size() != expected_B ||
            layer.mean_A.size() != expected_A || layer.uncertainty_A.size() != expected_A ||
            layer.mean_lambda.size() != layer.max_rank ||
            layer.uncertainty_lambda.size() != layer.max_rank ||
            !validFloats(layer.B) || !validFloats(layer.A) ||
            !validFloats(layer.lambda) || !validNonNegativeFloats(layer.score) ||
            !validNonNegativeFloats(layer.mean_B) ||
            !validNonNegativeFloats(layer.uncertainty_B) ||
            !validNonNegativeFloats(layer.mean_A) ||
            !validNonNegativeFloats(layer.uncertainty_A) ||
            !validNonNegativeFloats(layer.mean_lambda) ||
            !validNonNegativeFloats(layer.uncertainty_lambda) ||
            std::any_of(layer.mask.begin(), layer.mask.end(),
                        [](uint8_t bit) { return bit > 1; }))
            throw std::runtime_error("AdaLoRA checkpoint: invalid layer");
        addSize(size, sizeof(uint32_t) + name.size() +
            5 * sizeof(uint64_t) + 2 * sizeof(float));
        if (expected_B > kMaxCheckpointBytes / (3 * sizeof(float)) ||
            expected_A > kMaxCheckpointBytes / (3 * sizeof(float)) ||
            layer.max_rank > kMaxCheckpointBytes / (4 * sizeof(float)))
            throw std::runtime_error("AdaLoRA checkpoint: layer state exceeds size limit");
        addSize(size, static_cast<uint64_t>(expected_B) * 3 * sizeof(float));
        addSize(size, static_cast<uint64_t>(expected_A) * 3 * sizeof(float));
        addSize(size, static_cast<uint64_t>(layer.max_rank) * 4 * sizeof(float));
        addSize(size, layer.mask.size());
    }
    if (impl_->schedule_.configured && !impl_->insertion_order_.empty() &&
        (impl_->schedule_.target < impl_->insertion_order_.size() ||
         impl_->schedule_.target > rank_capacity ||
         impl_->schedule_.initial > rank_capacity))
        throw std::runtime_error("AdaLoRA checkpoint: schedule is infeasible for layers");
    if (size > kMaxCheckpointBytes)
        throw std::runtime_error("AdaLoRA checkpoint: size limit exceeded");

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs)
        throw std::runtime_error("AdaLoRAAdapter::saveToFile: cannot open '" + path + "'");
    CheckpointWriter writer(ofs);

    // Magic
    writer.write(kMagic.data(), kMagic.size());

    // Version
    writer.value<uint32_t>(kFormatVersion);

    // Fingerprint — exactly kFingerprintBytes, NUL-padded
    char fp_buf[kFingerprintBytes] = {};
    std::memcpy(fp_buf, model_fingerprint.data(), model_fingerprint.size());
    writer.write(fp_buf, kFingerprintBytes);

    writer.value<uint64_t>(impl_->default_rank_);
    writer.value<float>(impl_->default_alpha_);
    writer.value<uint64_t>(impl_->rank_budget_);
    writer.value<uint32_t>(static_cast<uint32_t>(impl_->insertion_order_.size()));

    for (const auto& name : impl_->insertion_order_) {
        const auto& layer = impl_->layers_.at(name);
        const auto name_len = static_cast<uint32_t>(name.size());
        writer.value<uint32_t>(name_len);
        writer.write(name.data(), name.size());
        writer.value<uint64_t>(layer.in_dim);
        writer.value<uint64_t>(layer.out_dim);
        writer.value<uint64_t>(layer.max_rank);
        writer.value<uint64_t>(layer.active_rank);
        writer.value<float>(layer.alpha);
        writer.value<float>(layer.importance);
        writer.floats(layer.B);
        writer.floats(layer.A);
        writer.value<uint64_t>(layer.initial_rank);
        writer.floats(layer.lambda);
        if (!layer.mask.empty())
            writer.write(reinterpret_cast<const char*>(layer.mask.data()), layer.mask.size());
        writer.floats(layer.score);
        writer.floats(layer.mean_B);
        writer.floats(layer.uncertainty_B);
        writer.floats(layer.mean_A);
        writer.floats(layer.uncertainty_A);
        writer.floats(layer.mean_lambda);
        writer.floats(layer.uncertainty_lambda);
    }

    writer.value<float>(impl_->beta1_);
    writer.value<float>(impl_->beta2_);
    writer.value<float>(impl_->orthogonality_reg_weight_);
    writer.value<uint64_t>(impl_->step_count_);
    writer.value<uint64_t>(impl_->schedule_.initial);
    writer.value<uint64_t>(impl_->schedule_.target);
    writer.value<uint64_t>(impl_->schedule_.warmup);
    writer.value<uint64_t>(impl_->schedule_.final);
    writer.value<uint64_t>(impl_->schedule_.total_steps);
    writer.value<uint64_t>(impl_->schedule_.delta_t);
    writer.value<uint8_t>(impl_->schedule_.configured ? 1 : 0);
    writer.value<uint8_t>(impl_->finalized_ ? 1 : 0);
    const auto digest = writer.hash();
    ofs.write(reinterpret_cast<const char*>(&digest), sizeof(digest));
    ofs.flush();
    if (!ofs)
        throw std::runtime_error("AdaLoRAAdapter::saveToFile: write error on '" + path + "'");
    ofs.close();
    if (!ofs)
        throw std::runtime_error("AdaLoRAAdapter::saveToFile: close error on '" + path + "'");
}

/**
 * @brief ─── loadFromFile ─────────────────────────────────────────────────────────────
 * @param[in] path Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Validates a temporary implementation before replacing current state.
 */

std::string AdaLoRAAdapter::loadFromFile(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs)
        throw std::runtime_error("AdaLoRAAdapter::loadFromFile: cannot open '" + path + "'");
    const auto end = ifs.tellg();
    constexpr uint64_t minimum_size = 8 + sizeof(uint32_t) + kFingerprintBytes +
        sizeof(uint64_t) + sizeof(float) + sizeof(uint64_t) + 3 * sizeof(float) +
        sizeof(uint64_t) + 6 * sizeof(uint64_t) + 2 * sizeof(uint8_t) +
        sizeof(uint32_t) + sizeof(uint64_t);
    if (end < 0 || static_cast<uint64_t>(end) < 8 + sizeof(uint32_t) ||
        static_cast<uint64_t>(end) > kMaxCheckpointBytes)
        throw std::runtime_error("AdaLoRA checkpoint: invalid file size");
    ifs.seekg(0);
    char magic_buf[8] = {};
    ifs.read(magic_buf, sizeof(magic_buf));
    if (!ifs || std::memcmp(magic_buf, kMagic.data(), 8) != 0)
        throw std::runtime_error("AdaLoRAAdapter::loadFromFile: bad magic in '" + path + "'");
    const uint32_t version = readNative<uint32_t>(ifs);
    if (version != kFormatVersion)
        throw std::runtime_error("AdaLoRAAdapter::loadFromFile: unsupported version " +
                                 std::to_string(version) + " in '" + path + "'");
    if (static_cast<uint64_t>(end) < minimum_size)
        throw std::runtime_error("AdaLoRA checkpoint: invalid file size");
    // Hash and validate the bytes actually parsed, including the header.
    ifs.seekg(0);
    CheckpointReader reader(ifs, static_cast<uint64_t>(end) - sizeof(uint64_t));
    reader.read(magic_buf, sizeof(magic_buf));
    if (std::memcmp(magic_buf, kMagic.data(), sizeof(magic_buf)) != 0 ||
        reader.value<uint32_t>() != kFormatVersion)
        throw std::runtime_error("AdaLoRA checkpoint: invalid header");

    char fp_buf[kFingerprintBytes + 1] = {};
    reader.read(fp_buf, kFingerprintBytes);
    const auto fp_end = std::find(fp_buf, fp_buf + kFingerprintBytes, '\0');
    if (!std::all_of(fp_end, fp_buf + kFingerprintBytes, [](char c) { return c == '\0'; }))
        throw std::runtime_error("AdaLoRA checkpoint: invalid fingerprint padding");
    std::string fingerprint(fp_buf, fp_end);
    const size_t default_rank = checkedSize(reader.value<uint64_t>());
    const float default_alpha = reader.value<float>();
    const size_t rank_budget = checkedSize(reader.value<uint64_t>());
    if (default_rank == 0 || !finiteFloat(default_alpha) || default_alpha <= 0)
        throw std::runtime_error("AdaLoRA checkpoint: invalid configuration");
    auto replacement = std::make_unique<Impl>(default_rank, default_alpha, rank_budget);
    // The setter permits zero, whereas the constructor substitutes a default.
    replacement->rank_budget_ = rank_budget;
    const uint32_t layer_count = reader.value<uint32_t>();
    if (layer_count > kMaxLayers)
        throw std::runtime_error("AdaLoRA checkpoint: too many layers");
    reader.require(static_cast<uint64_t>(layer_count) *
                    (sizeof(uint32_t) + 5 * sizeof(uint64_t) + 2 * sizeof(float) + 1));
    for (uint32_t i = 0; i < layer_count; ++i) {
        const uint32_t name_len = reader.value<uint32_t>();
        if (name_len == 0 || name_len > kMaxNameBytes)
            throw std::runtime_error("AdaLoRA checkpoint: invalid name length");
        reader.require(static_cast<uint64_t>(name_len) +
                       5 * sizeof(uint64_t) + 2 * sizeof(float));
        std::string name(name_len, '\0');
        reader.read(name.data(), name_len);
        if (name.find('\0') != std::string::npos || replacement->layers_.count(name))
            throw std::runtime_error("AdaLoRA checkpoint: invalid or duplicate layer name");

        Impl::Layer layer;
        layer.layer_name = name;
        layer.in_dim = checkedSize(reader.value<uint64_t>());
        layer.out_dim = checkedSize(reader.value<uint64_t>());
        layer.max_rank = checkedSize(reader.value<uint64_t>());
        layer.active_rank = checkedSize(reader.value<uint64_t>());
        layer.alpha = reader.value<float>();
        layer.importance = reader.value<float>();
        if (layer.in_dim == 0 || layer.out_dim == 0 || layer.max_rank == 0 ||
            layer.active_rank == 0 || layer.active_rank > layer.max_rank ||
            !finiteFloat(layer.alpha) || layer.alpha <= 0 ||
            !finiteFloat(layer.importance) || layer.importance < 0)
            throw std::runtime_error("AdaLoRA checkpoint: invalid layer metadata");
        const auto b_count = checkedProduct(layer.in_dim, layer.max_rank);
        const auto a_count = checkedProduct(layer.out_dim, layer.max_rank);
        if (b_count > kMaxCheckpointBytes / (3 * sizeof(float)) ||
            a_count > kMaxCheckpointBytes / (3 * sizeof(float)) ||
            layer.max_rank > kMaxCheckpointBytes / (4 * sizeof(float)))
            throw std::runtime_error("AdaLoRA checkpoint: layer state exceeds size limit");
        reader.require((static_cast<uint64_t>(b_count) + a_count) * sizeof(float) +
                       sizeof(uint64_t));
        layer.B = reader.floats(b_count);
        layer.A = reader.floats(a_count);
        layer.initial_rank = checkedSize(reader.value<uint64_t>());
        if (layer.initial_rank < layer.max_rank)
            throw std::runtime_error("AdaLoRA checkpoint: invalid initial rank");
        layer.lambda = reader.floats(layer.max_rank);
        layer.mask.resize(layer.max_rank);
        reader.read(reinterpret_cast<char*>(layer.mask.data()), layer.mask.size());
        layer.score = reader.floats(layer.max_rank);
        layer.mean_B = reader.floats(b_count);
        layer.uncertainty_B = reader.floats(b_count);
        layer.mean_A = reader.floats(a_count);
        layer.uncertainty_A = reader.floats(a_count);
        layer.mean_lambda = reader.floats(layer.max_rank);
        layer.uncertainty_lambda = reader.floats(layer.max_rank);
        const size_t active_count = static_cast<size_t>(
            std::count(layer.mask.begin(), layer.mask.end(), uint8_t{1}));
        if (active_count != layer.active_rank ||
            std::any_of(layer.mask.begin(), layer.mask.end(),
                        [](uint8_t bit) { return bit > 1; }) ||
            !validFloats(layer.B) || !validFloats(layer.A) ||
            !validFloats(layer.lambda) || !validNonNegativeFloats(layer.score) ||
            !validNonNegativeFloats(layer.mean_B) ||
            !validNonNegativeFloats(layer.uncertainty_B) ||
            !validNonNegativeFloats(layer.mean_A) ||
            !validNonNegativeFloats(layer.uncertainty_A) ||
            !validNonNegativeFloats(layer.mean_lambda) ||
            !validNonNegativeFloats(layer.uncertainty_lambda))
            throw std::runtime_error("AdaLoRA checkpoint: invalid layer tensors");
        replacement->layers_.emplace(name, std::move(layer));
        replacement->insertion_order_.push_back(std::move(name));
    }
    const float beta1 = reader.value<float>();
    const float beta2 = reader.value<float>();
    const float orthogonality_weight = reader.value<float>();
    const uint64_t step_count = reader.value<uint64_t>();
    Impl::BudgetSchedule schedule;
    schedule.initial = checkedSize(reader.value<uint64_t>());
    schedule.target = checkedSize(reader.value<uint64_t>());
    schedule.warmup = checkedSize(reader.value<uint64_t>());
    schedule.final = checkedSize(reader.value<uint64_t>());
    schedule.total_steps = checkedSize(reader.value<uint64_t>());
    schedule.delta_t = checkedSize(reader.value<uint64_t>());
    const uint8_t schedule_configured = reader.value<uint8_t>();
    const uint8_t finalized = reader.value<uint8_t>();
    if (schedule_configured > 1 || finalized > 1 ||
        !finiteFloat(beta1) || beta1 < 0.0f || beta1 >= 1.0f ||
        !finiteFloat(beta2) || beta2 < 0.0f || beta2 >= 1.0f ||
        !finiteFloat(orthogonality_weight) || orthogonality_weight < 0.0f)
        throw std::runtime_error("AdaLoRA checkpoint: invalid training state");
    schedule.configured = schedule_configured != 0;
    if (schedule.configured) {
        if (schedule.target == 0 || schedule.initial < schedule.target ||
            ((schedule.total_steps == 0) != (schedule.delta_t == 0)) ||
            (schedule.total_steps != 0 &&
             (schedule.warmup >= schedule.total_steps ||
              schedule.final >= schedule.total_steps - schedule.warmup)))
            throw std::runtime_error("AdaLoRA checkpoint: invalid schedule");
    } else if (schedule.initial != 0 || schedule.target != 0 ||
               schedule.warmup != 0 || schedule.final != 0 ||
               schedule.total_steps != 0 || schedule.delta_t != 0) {
        throw std::runtime_error("AdaLoRA checkpoint: unconfigured schedule has state");
    }
    replacement->beta1_ = beta1;
    replacement->beta2_ = beta2;
    replacement->orthogonality_reg_weight_ = orthogonality_weight;
    replacement->step_count_ = step_count;
    replacement->schedule_ = schedule;
    replacement->finalized_ = finalized != 0;
    size_t rank_capacity = 0;
    for (const auto& name : replacement->insertion_order_) {
        const size_t rank = replacement->layers_.at(name).max_rank;
        if (rank > std::numeric_limits<size_t>::max() - rank_capacity)
            throw std::runtime_error("AdaLoRA checkpoint: rank capacity overflow");
        rank_capacity += rank;
    }
    if (schedule.configured && !replacement->insertion_order_.empty() &&
        (schedule.target < replacement->insertion_order_.size() ||
         schedule.target > rank_capacity || schedule.initial > rank_capacity))
        throw std::runtime_error("AdaLoRA checkpoint: schedule is infeasible for layers");
    if (replacement->finalized_) {
        for (const auto& name : replacement->insertion_order_) {
            const auto& layer = replacement->layers_.at(name);
            if (layer.active_rank != layer.max_rank)
                throw std::runtime_error("AdaLoRA checkpoint: finalized layer is not compact");
        }
    }
    if (reader.remaining() != 0)
        throw std::runtime_error("AdaLoRA checkpoint: trailing data");
    if (readNative<uint64_t>(ifs) != reader.hash())
        throw std::runtime_error("AdaLoRA checkpoint: checksum mismatch");
    if (ifs.peek() != std::char_traits<char>::eof() || ifs.bad())
        throw std::runtime_error("AdaLoRA checkpoint: trailing data");
    impl_.swap(replacement);
    return fingerprint;
}

/**
 * @brief ─── isCacheValid ─────────────────────────────────────────────────────────────
 * @param[in] checkpoint_path Path to the checkpoint.
 * @param[in] current_fingerprint Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: ifs(), read(), std::memcmp(), data(), stored_fp(), empty().
 */

bool AdaLoRAAdapter::isCacheValid(const std::string& checkpoint_path,
                                  const std::string& current_fingerprint) {
    std::ifstream ifs(checkpoint_path, std::ios::binary);
    if (!ifs) {
      return false;
    }

    // Magic
    char magic_buf[8] = {};
    ifs.read(magic_buf, 8);
    if (!ifs || std::memcmp(magic_buf, kMagic.data(), 8) != 0) {
      return false;
    }

    // Version
    uint32_t version = 0;
    ifs.read(reinterpret_cast<char*>(&version), sizeof(version));
    if (!ifs || version != kFormatVersion) {
      return false;
    }

    // Fingerprint
    char fp_buf[kFingerprintBytes + 1] = {};
    ifs.read(fp_buf, static_cast<std::streamsize>(kFingerprintBytes));
    if (!ifs) {
      return false;
    }

    const std::string stored_fp(fp_buf);
    if (stored_fp.empty() || current_fingerprint.empty()) {
      return false;
    }

    return stored_fp == current_fingerprint;
}

} // namespace training
} // namespace themis
