/**
 * @file ada_lora_adapter.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.12
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace themis {
namespace training {

/**
 * @brief Per-layer rank allocation and importance score snapshot.
 */
struct AdaLoRALayerStats {
    std::string layer_name;         ///< Layer identifier
    size_t      max_rank    = 0;    ///< Maximum allowed rank for this layer
    size_t      active_rank = 0;    ///< Currently active (unpruned) rank
    float       importance  = 0.0f; ///< Mean active-triplet score at last update
    float       alpha       = 0.0f; ///< LoRA alpha (initial scale uses initial rank)
    size_t      in_dim      = 0;    ///< Input dimension of the projection
    size_t      out_dim     = 0;    ///< Output dimension of the projection
};

/**
 * @brief Result of a rank-reallocation pass.
 *
 * Invalid budgets are reported via exceptions, so a returned result always
 * has @c success == true.
 */
struct ReallocResult {
    bool success = true;            ///< Always true for a returned result
    size_t total_active_rank = 0;   ///< Sum of active ranks after reallocation (== budget)
    size_t layers_pruned     = 0;   ///< Layers whose rank was reduced
    size_t layers_expanded   = 0;   ///< Layers whose rank was increased
};

/** @brief Result of one supervised AdaLoRA adapter update. */
struct AdaLoRATrainStepResult {
    float loss = 0.0f;          ///< Mean half-squared error before the update
    float       gradient_norm = 0.0f; ///< L2 norm of active P/Λ/Q gradients
    size_t sample_count = 0;    ///< Number of feature rows processed
};

/**
 * @brief A compact, plain-LoRA projection exported from an AdaLoRA layer.
 *
 * `lora_a` is row-major [rank, in_dim], `lora_b` is row-major
 * [out_dim, rank], and `alpha` is the requested target alpha. Their standard
 * `alpha / rank` scaled product exactly matches the masked AdaLoRA delta.
 */
struct AdaLoRAExportLayer {
    std::string layer_name;
    size_t in_dim = 0;
    size_t out_dim = 0;
    size_t rank = 0;
    float alpha = 0.0f;
    std::vector<float> lora_a;
    std::vector<float> lora_b;
};

/**
 * @brief AdaLoRA adapter with importance-based rank allocation
 *        (Zhang et al., ICLR 2023, arXiv:2303.10512).
 *
 * The stored projection is mathematically P·diag(Λ)·Q, with P (out_dim × r)
 * and Q (r × in_dim). The existing weight accessors expose the equivalent
 * transposed internal layouts: B=Qᵀ (in_dim × r), A=Pᵀ (r × out_dim).
 * Rank reallocation masks triplets without moving factors; `finalize()` makes
 * the active triplets a compact prefix for export. Checkpoints use format v3.
 *
 * Not thread-safe: an instance must not be shared between threads without
 * external synchronisation.
 */
class AdaLoRAAdapter {
public:
    /**
     * @brief Construct AdaLoRA adapter.
     * @param default_rank   Default maximum rank per layer (> 0)
     * @param default_alpha  Default LoRA alpha (> 0)
     * @param rank_budget    Global rank budget used by reallocateRanks() (> 0)
     */
    explicit AdaLoRAAdapter(size_t default_rank   = 4,
                            float  default_alpha  = 8.0f,
                            size_t rank_budget    = 64);

    ~AdaLoRAAdapter();

    AdaLoRAAdapter(const AdaLoRAAdapter&)            = delete;
    AdaLoRAAdapter& operator=(const AdaLoRAAdapter&) = delete;
    AdaLoRAAdapter(AdaLoRAAdapter&&) noexcept;
    AdaLoRAAdapter& operator=(AdaLoRAAdapter&&) noexcept;

    // -------------------------------------------------------------------------
    // Layer management
    // -------------------------------------------------------------------------

    /**
     * @brief Register a new adapter layer.
     *
     * Qᵀ (exposed as B) is Kaiming-uniform initialised; Pᵀ (exposed as A) is
     * zero-initialised. The effective rank starts fully active.
     *
     * @param layer_name  Unique identifier (must not already exist)
     * @param in_dim      Input feature dimension (> 0)
     * @param out_dim     Output feature dimension (> 0)
     * @param max_rank    Maximum rank for this layer (0 = use adapter default)
     * @param alpha       LoRA alpha override (0.0 = use adapter default)
     * @throws std::invalid_argument on bad dimensions or duplicate name
     */
    void addLayer(const std::string& layer_name,
                  size_t in_dim,
                  size_t out_dim,
                  size_t max_rank = 0,
                  float  alpha    = 0.0f);

    /**
     * @brief Remove a registered layer.
     * @return true if the layer existed and was removed; false otherwise.
     */
    bool removeLayer(const std::string& layer_name);

    /** @brief Whether a layer with the given name is registered. */
    bool hasLayer(const std::string& layer_name) const;

    /** @brief Names of all registered layers in insertion order. */
    std::vector<std::string> layerNames() const;

    /** @brief Number of registered layers. */
    size_t layerCount() const;

    // -------------------------------------------------------------------------
    // Importance scoring and rank reallocation
    // -------------------------------------------------------------------------

    /**
     * @brief Weight-magnitude fallback score (no gradients available).
     *
     * Sets layer importance from the magnitude of active P·Λ·Q triplets.
     * This is a magnitude heuristic, not the
     * AdaLoRA sensitivity score.
     *
     * @param layer_name  Target layer
     * @throws std::out_of_range if the layer does not exist
     */
    void updateImportance(const std::string& layer_name);

    /**
     * @brief Apply the magnitude fallback updateImportance() to all layers.
     */
    void updateAllImportances();

    /**
     * @brief AdaLoRA sensitivity-based importance update for one layer.
     *
     * For every element w of P, Λ, and Q (using the currently stored weights and
     * the gradients of the loss w.r.t. them at the same step):
     *   I(t) = |w · ∂L/∂w|
     *   Ī(t) = β1 · Ī(t-1) + (1-β1) · I(t)
     *   Ū(t) = β2 · Ū(t-1) + (1-β2) · |I(t) - Ī(t)|
     *   s    = Ī(t) · Ū(t)
     * and the triplet score becomes S_i = s(Λ_i) + mean_j s(P[j,i]) +
     * mean_j s(Q[i,j]).
     * Ī and Ū start at zero.  Call before the optimiser updates the weights.
     *
     * @param layer_name  Target layer
     * @param grad_P      ∂L/∂P, same layout as P (out_dim × max_rank, row-major)
     * @param grad_lambda ∂L/∂Λ, one value per rank component
     * @param grad_Q      ∂L/∂Q, same layout as Q (max_rank × in_dim, row-major)
     * @throws std::out_of_range     if the layer does not exist
     * @throws std::invalid_argument on size mismatch or non-finite gradients
     */
    void updateImportanceFromGradients(const std::string&        layer_name,
                                       const std::vector<float>& grad_P,
                                       const std::vector<float>& grad_lambda,
                                       const std::vector<float>& grad_Q);

    /**
     * @brief Configure the EMA coefficients for sensitivity smoothing.
     * @param beta1  Sensitivity EMA coefficient β1, in [0, 1) (default 0.85)
     * @param beta2  Uncertainty EMA coefficient β2, in [0, 1) (default 0.85)
     * @throws std::invalid_argument if a coefficient is outside [0, 1)
     */
    void setSensitivityBetas(float beta1, float beta2);

    /** @brief Current (β1, β2) EMA coefficients. */
    std::pair<float, float> sensitivityBetas() const;

    /**
     * @brief Current per-triplet scores S_i of a layer (max_rank entries).
     *
     * Entry i corresponds to rank component i in the current physical order.
     * Before finalization, the mask—not a prefix—identifies active triplets.
     * @throws std::out_of_range if the layer does not exist
     */
    std::vector<float> getTripletScores(const std::string& layer_name) const;

    /**
     * @brief Globally mask the lowest-scoring triplets to meet the rank budget.
     *
     * Every layer retains at least one triplet. Remaining slots are selected
     * globally by score descending, then component index ascending, then layer
     * insertion order ascending. Factors and EMA state are not moved, so a
     * masked triplet can be reactivated by a later call.
     *
     * @param total_budget  Requested total number of active ranks (> 0)
     * @return Actual total and the numbers of layers whose active counts changed.
     * @throws std::invalid_argument if the budget is zero, below layer count,
     *         or above the sum of maximum ranks.
     */
    ReallocResult reallocateRanks(size_t total_budget);

    /**
     * @brief Reallocate using the adapter's configured rank_budget.
     * @throws std::invalid_argument under the same conditions as
     *         reallocateRanks(size_t), except an empty adapter returns empty.
     */
    ReallocResult reallocateRanks();

    // -------------------------------------------------------------------------
    // Budget schedule and orthogonality regulariser
    // -------------------------------------------------------------------------

    /**
     * @brief Configure the cubic AdaLoRA budget schedule.
     *
     * @param initial_budget  b(0) (>= target_budget)
     * @param target_budget   b(T) (> 0)
     * @param warmup_steps    t_i: steps that keep b(0)
     * @param final_steps     t_f: final steps that keep b(T)
     * @param total_steps     Optional training horizon; zero disables automatic
     *                        reallocation during optimizer updates.
     * @param delta_t         Reallocation interval when total_steps is nonzero.
     * @throws std::invalid_argument if target_budget == 0 or
     *         initial_budget < target_budget, or the horizon/interval is invalid.
     * @note Invalid input leaves the previous schedule unchanged.
     */
    void setBudgetSchedule(size_t initial_budget,
                           size_t target_budget,
                           size_t warmup_steps,
                           size_t final_steps,
                           size_t total_steps = 0,
                           size_t delta_t = 0);

    /**
     * @brief Set the orthogonality regularization weight used by optimizer steps.
     * @param weight Finite, non-negative coefficient applied to the full physical
     *        P/Q factor penalty, including masked rank components.
     * @throws std::invalid_argument if @p weight is negative or non-finite.
     * @note Task-loss gradients and Λ updates remain mask-gated; the orthogonality
     *       term updates all P/Q components so its reported loss and gradients agree.
     */
    void setOrthogonalityRegWeight(float weight);

    /** @brief Current orthogonality regularization weight. */
    float orthogonalityRegWeight() const;

    /** @brief Number of successful optimizer steps applied by this adapter. */
    uint64_t stepCount() const;

    /**
     * @brief Budget b(t) of the configured cubic schedule.
     *
     *   b(t) = b(0)                                                 t < t_i
     *   b(t) = floor(b(T) + (b(0)-b(T)) · (1 - (t-t_i)/(T-t_i-t_f))³) t_i <= t < T-t_f
     *   b(t) = b(T)                                                 otherwise
     *
     * @param step         Current step t
     * @param total_steps  Total number of training steps T (> t_i + t_f)
     * @return Scheduled budget, with exact integer flooring; steps at or beyond
     *         T - t_f return the target budget.
     * @throws std::logic_error      if no schedule was configured
     * @throws std::invalid_argument if total_steps <= t_i + t_f
     */
    size_t budgetAt(size_t step, size_t total_steps) const;

    /**
     * @brief Compact active components to the prefix and freeze rank allocation.
     *
     * Calling this is a finalization boundary: training and reallocation are
     * rejected afterwards. Returns (layer name, exported rank) in insertion
     * order.
     */
    std::vector<std::pair<std::string, size_t>> finalize();

    /**
     * @brief Fold masked AdaLoRA triplets into ordinary LoRA factors.
     * @param target_alpha Positive target LoRA alpha.
     * @return Compact layer factors whose alpha/rank scaled product equals the
     *         current masked AdaLoRA update.
     */
    std::vector<AdaLoRAExportLayer> exportToLoRA(float target_alpha) const;

    /**
     * @brief Orthogonality regulariser R(P,Q) over all configured rank components:
     *        ||PᵀP − I||²_F + ||QQᵀ − I||²_F.
     * @param layer_name Registered layer.
     * @return Unweighted penalty over the full physical rank, including masked
     *         components.
     * @throws std::out_of_range if the layer does not exist
     * @throws std::runtime_error if weights or the computed penalty are non-finite.
     * @note The returned penalty is unweighted. Optimizer methods add it only
     *       when a positive orthogonality regularization weight is configured.
     * @note Masked components remain part of the regularizer so they can be
     *       reactivated without changing the regularization contract.
     */
    double orthogonalityPenalty(const std::string& layer_name) const;

    /**
     * @brief Gradients of R(P,Q) mapped to the transposed B and A storage.
     *
     * The gradients are returned in the same layouts as getWeights() and cover
     * all configured rank components, including currently masked components.
     * @param layer_name Registered layer.
     * @return Unweighted gradients in B, A order.
     * @throws std::out_of_range if the layer does not exist
     * @throws std::runtime_error if weights or gradients are non-finite or a
     *         gradient cannot be represented as float.
     * @note The caller must apply any regularisation weight and optimiser update.
     */
    std::pair<std::vector<float>, std::vector<float>>
    orthogonalityPenaltyGradients(const std::string& layer_name) const;

    // -------------------------------------------------------------------------
    // Rank and importance access
    // -------------------------------------------------------------------------

    /**
     * @brief Current active rank for a layer.
     * @throws std::out_of_range if the layer does not exist
     */
    size_t getActiveRank(const std::string& layer_name) const;

    /**
     * @brief Maximum rank for a layer.
     * @throws std::out_of_range if the layer does not exist
     */
    size_t getMaxRank(const std::string& layer_name) const;

    /**
     * @brief Mean active-triplet importance score at the last update.
     * @throws std::out_of_range if the layer does not exist
     */
    float getImportance(const std::string& layer_name) const;

    /**
     * @brief Snapshot of all layer statistics.
     * @return Vector of AdaLoRALayerStats (one per registered layer)
     */
    std::vector<AdaLoRALayerStats> getLayerStats() const;

    /**
     * @brief Compare ordered layer identities and projection layouts.
     * @param expected Snapshot to compare with this adapter, in insertion order.
     * @return True iff count, names, input/output dimensions, maximum ranks and
     *         alpha values match exactly. Active ranks and importance are not
     *         layout fields and are not compared. Empty layouts match each other.
     * @note Compares metadata only; does not copy weight tensors.
     */
    [[nodiscard]] bool matchesLayerLayout(
        const std::vector<AdaLoRALayerStats>& expected) const;

    /**
     * @brief Total active parameter count (sum over layers of 2 * active_rank *
     *        (in_dim + out_dim) / 2).
     */
    size_t totalActiveParameterCount() const;

    // -------------------------------------------------------------------------
    // Weight access
    // -------------------------------------------------------------------------

    /**
     * @brief Overwrite the equivalent transposed Qᵀ and Pᵀ matrices for a layer.
     *
     * @param layer_name  Target layer
     * @param B           Flat row-major Qᵀ data (in_dim × max_rank floats)
     * @param A           Flat row-major Pᵀ data (max_rank × out_dim floats)
     * @throws std::out_of_range    if the layer does not exist
     * @throws std::invalid_argument if vector sizes do not match or weights are non-finite
     */
    void setWeights(const std::string&        layer_name,
                    const std::vector<float>& B,
                    const std::vector<float>& A);

    /**
     * @brief Read B and A weight matrices for a layer.
     * @throws std::out_of_range if the layer does not exist
     */
    std::pair<std::vector<float>, std::vector<float>>
    getWeights(const std::string& layer_name) const;

    // -------------------------------------------------------------------------
    // Forward pass
    // -------------------------------------------------------------------------

    /**
     * @brief Compute the LoRA contribution using only the active rank components.
     *
     * Performs the masked P·diag(Λ)·Q product with scale
     * alpha/(r_init + 1e-5).
     *
     * @param layer_name  Layer whose weights are applied
     * @param input       Flat row-major input (batch_size × in_dim)
     * @param batch_size  Number of rows in @p input
     * @return Flat row-major output (batch_size × out_dim)
     * @throws std::out_of_range    if the layer does not exist
     * @throws std::invalid_argument if input size != batch_size × in_dim
     */
    std::vector<float> forward(const std::string&        layer_name,
                               const std::vector<float>& input,
                               size_t                    batch_size) const;

    /**
     * @brief Apply one supervised gradient-descent step to a layer's active LoRA factors.
     * @param layer_name Registered projection layer to update.
     * @param input Flat row-major frozen-model activations, shaped batch_size × in_dim.
     * @param targets Flat row-major desired adapter residuals, shaped batch_size × out_dim.
     * @param batch_size Number of feature rows; must be greater than zero.
     * @param learning_rate Positive finite SGD learning rate.
     * @return Mean half-squared error and gradient norm measured before the update.
     * @throws std::out_of_range if layer_name is not registered.
     * @throws std::invalid_argument if shapes do not match or learning_rate is invalid.
     * @note This computes gradients for the AdaLoRA factors only; callers supply activations
     *       and residual targets from their frozen base-model training backend.
     */
    [[nodiscard]] AdaLoRATrainStepResult trainBatch(
        const std::string& layer_name,
        const std::vector<float>& input,
        const std::vector<float>& targets,
        size_t batch_size,
        float learning_rate);

    /**
     * @brief Train block-sharded output adapters with next-token cross-entropy.
     * @param input Flat [batch_size, hidden_size] frozen-model final hidden states.
     * @param base_logits Flat [batch_size, vocabulary_size] logits from the frozen model.
     * @param target_token_ids One target token index per row in the concatenated output shards.
     * @param batch_size Number of token positions; must be greater than zero.
     * @param learning_rate Positive finite SGD learning rate.
     * @param max_gradient_norm Positive finite global A/B gradient-norm ceiling.
     * @return Mean next-token cross-entropy, pre-clipping gradient norm, and token count.
     * @throws std::invalid_argument if shards, tensor shapes, token ids, or optimizer values are invalid.
     * @throws std::runtime_error if logits, loss, gradient norm, updated weights or
     *         importance are non-finite; weights remain unchanged on these failures.
     * @note Registered layers partition the vocabulary dimension in insertion order. Their
     *       LoRA deltas are concatenated into one output projection at serving/export time.
     *       The frozen base model must produce the activations and base logits for each row.
     */
    [[nodiscard]] AdaLoRATrainStepResult trainCausalLmBatch(
        const std::vector<float>& input,
        const std::vector<float>& base_logits,
        const std::vector<size_t>& target_token_ids,
        size_t batch_size,
        float learning_rate,
        float max_gradient_norm = 1.0f);

    /**
     * @brief Train the same causal-LM objective with per-token sample weights.
     * @param sample_weights One positive finite weight per token row.
     * @param batch_size Number of token positions.
     * @return Weighted mean next-token cross-entropy and pre-clipping gradient norm.
     * @throws std::invalid_argument if sample_weights does not match batch_size or contains
     *         a non-positive/non-finite value; all other constraints match trainCausalLmBatch().
     * @throws std::runtime_error for non-finite intermediate or updated values; weights
     *         remain unchanged on these failures.
     */
    [[nodiscard]] AdaLoRATrainStepResult trainCausalLmBatch(
        const std::vector<float>& input,
        const std::vector<float>& base_logits,
        const std::vector<size_t>& target_token_ids,
        const std::vector<float>& sample_weights,
        size_t batch_size,
        float learning_rate,
        float max_gradient_norm = 1.0f);

    // -------------------------------------------------------------------------
    // Configuration
    // -------------------------------------------------------------------------

    /** @brief Global rank budget used by reallocateRanks(). */
    size_t rankBudget() const;

    /**
     * @brief Update the global rank budget, including to zero.
     * @param budget New budget. Zero is retained and checkpointed, but the
     *        no-argument reallocateRanks() throws until a positive budget is set.
     */
    void setRankBudget(size_t budget);

    // -------------------------------------------------------------------------
    // Persistence — adapter checkpoint save / load
    // -------------------------------------------------------------------------

    /**
     * @brief Persist the complete adapter state to a binary checkpoint file.
     *
     * The bounded format uses host byte order and IEEE-754 32-bit floats:
     *   - 8-byte magic ("ADALORA\0")
     *   - 4-byte uint32 version (3; every other version is rejected)
     *   - 64-byte model fingerprint (SHA-256 hex, NUL-padded)
     *   - uint64 default_rank, float default_alpha, uint64 rank_budget
     *   - 4-byte uint32 layer count
     *   - For each layer (in insertion order):
     *       - uint32 name length, nonempty name bytes (no NUL, at most 4096)
     *       - uint64 in_dim, out_dim, max_rank, active_rank
     *       - float alpha, float importance
     *       - float32 Qᵀ (in_dim × max_rank), Pᵀ (max_rank × out_dim)
     *       - uint64 initial rank, Λ, byte mask, per-triplet scores
     *       - per-element sensitivity/uncertainty EMA state for P, Λ and Q
     *   - schedule, step count, sensitivity betas, orthogonality weight,
     *     reallocation interval and training horizon
     *   - uint64 FNV-1a checksum of all preceding bytes
     *
     * Files are limited to 256 MiB and 65536 layers. Default rank and budget
     * are stored independently of these limits as uint64 values, and must be
     * representable as size_t on load. The checksum detects
     * accidental corruption, not malicious tampering. Saving truncates the
     * destination and is not atomic; use a temporary file and atomic rename
     * when required. The checkpoint covers implemented adapter state only.
     * The caller must separately persist optimizer state, random state, data position,
     * and any base-model or tokenizer state needed to resume training.
     *
     * @param path             Destination file path (parent directory must exist).
     * @param model_fingerprint Optional SHA-256 fingerprint of the base model
     *                          (up to 64 bytes, without NUL); stored for cache
     *                          invalidation. Empty stores all-zero bytes.
     * @throws std::runtime_error on invalid or non-finite
     *         state, size limit, invalid fingerprint or I/O failure.
     */
    void saveToFile(const std::string& path,
                    const std::string& model_fingerprint = "") const;

    /**
     * @brief Restore adapter state from a binary checkpoint file.
     *
     * Parses a complete v3 checkpoint into a fresh implementation and swaps it
     * into place only after all fields, bounds and the checksum validate.
     * Every non-v3 version is rejected. On any error the current state remains
     * unchanged.
     *
     * @param path  Source file path.
     * @return The model fingerprint string stored in the checkpoint header
     *         (empty if none was stored).
     * @throws std::runtime_error on I/O failure, bad magic, unsupported
     *         format version, size limit, checksum failure or inconsistent content.
     */
    std::string loadFromFile(const std::string& path);

    /**
     * @brief Check whether a saved checkpoint is still valid for the given model.
     *
     * Reads only the header of @p checkpoint_path and compares the stored
     * fingerprint against @p current_fingerprint. It does not validate the
     * payload or checksum; a subsequent load can still fail.
     *
     * @param checkpoint_path     Path to a checkpoint written by saveToFile().
     * @param current_fingerprint SHA-256 fingerprint of the current base model.
     * @return true  — checkpoint exists and fingerprint matches (no rebuild needed).
     * @return false — checkpoint absent, unreadable, unsupported, or fingerprint
     *                 absent or different (rebuild required).
     */
    static bool isCacheValid(const std::string& checkpoint_path,
                             const std::string& current_fingerprint);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace training
} // namespace themis
