/**
 * @file tensor_train_decomposer.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.0.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace themis {
namespace storage {

// ============================================================================
// TTCore — a single 3-D core tensor G_k  (shape: r_{k-1} × n_k × r_k)
// ============================================================================

/**
 * @brief One core tensor in a TT-chain.
 *
 * Data is stored in row-major order: element [l][i][r] lives at
 * `data[l * n * r_right + i * r_right + r]`.
 */
struct TTCore {
    std::size_t r_left  = 1;  ///< Left bond dimension
    std::size_t n       = 1;  ///< Mode size (physical dimension)
    std::size_t r_right = 1;  ///< Right bond dimension

    /// Flattened core data (length = r_left * n * r_right)
    std::vector<float> data;

    /// @brief Access element G[l][i][r]
    float& at(std::size_t l, std::size_t i, std::size_t r) {
        return data[l * n * r_right + i * r_right + r];
    }
    const float& at(std::size_t l, std::size_t i, std::size_t r) const {
        return data[l * n * r_right + i * r_right + r];
    }

    std::size_t numElements() const noexcept {
        return r_left * n * r_right;
    }
};

// ============================================================================
// TTTrain — full TT-decomposition of one tensor
// ============================================================================

/**
 * @brief A Tensor-Train representation of a dense multi-dimensional tensor.
 *
 * The number of cores equals the tensor order (number of dimensions).
 * `mode_sizes[k]` gives n_k (the original size along mode k).
 */
struct TTTrain {
    /// Original tensor mode sizes (length = order d)
    std::vector<std::size_t> mode_sizes;

    /// TT-cores G₁, G₂, …, Gd
    std::vector<TTCore> cores;

    /// Frobenius norm of the original tensor (set by decomposer)
    double original_norm = 0.0;

    /// Achieved reconstruction error: ‖T - T_approx‖_F / ‖T‖_F
    double achieved_eps  = 0.0;

    /// Order (number of dimensions)
    std::size_t order() const noexcept { return cores.size(); }

    /// Total number of parameters stored in all cores
    std::size_t totalParams() const noexcept;

    /**
     * @brief Estimate logical storage occupied by this decoded train.
     * @return Object and active vector-element bytes, or std::nullopt on size overflow.
     * @note This excludes allocator overhead and unused vector capacity; it is
     *       deterministic accounting, not a resident-memory measurement.
     */
    [[nodiscard]] std::optional<std::size_t> decodedStorageBytes() const noexcept;

    /// Maximum TT-rank across all bonds
    std::size_t maxRank() const noexcept;

    /// Compression ratio vs. dense storage (∏ n_k / totalParams)
    double compressionRatio() const noexcept;

    /// Reconstruct full dense tensor (use only for testing; cost = O(n^d))
    std::vector<float> reconstruct() const;

    /// Serialise to bytes for RocksDB storage
    std::vector<uint8_t> serialize() const;

    /**
     * @brief Decode a serialized train without authenticating its origin.
     * @param bytes Complete serialized train; truncated, oversized length fields,
     *              arithmetic overflow and trailing data are rejected.
     * @return Decoded train, or std::nullopt for malformed bytes.
     * @throws std::bad_alloc if memory allocation fails.
     * @note Callers must independently establish integrity and validate tensor
     *       shapes and semantics before using the train.
     */
    static std::optional<TTTrain> deserialize(const std::vector<uint8_t>& bytes);

    /**
     * @brief Decode a train only when its logical decoded storage fits a budget.
     * @param bytes Complete serialized train; malformed encodings are rejected.
     * @param max_decoded_bytes Maximum logical bytes for the train object and
     *        active vector elements; values below sizeof(TTTrain) reject all
     *        trains.
     * @return Decoded train, or std::nullopt for malformed data or a budget
     *         exceeded before the corresponding vector allocation.
     * @throws std::bad_alloc if an allowed allocation fails.
     * @note The budget excludes allocator overhead and unused vector capacity;
     *       it is not an RSS ceiling. Integrity and semantic validation remain
     *       the caller's responsibility.
     */
    static std::optional<TTTrain> deserialize(
        const std::vector<uint8_t>& bytes, std::size_t max_decoded_bytes);

    /**
     * @brief Decode directly from a byte view while enforcing a logical storage budget.
     * @param bytes Non-owning serialized train view; valid for the duration of this call.
     * @param max_decoded_bytes Maximum logical bytes for the train object and
     *        active vector elements; values below sizeof(TTTrain) reject all trains.
     * @return Decoded train, or std::nullopt for malformed data or a budget exceeded.
     * @throws std::bad_alloc if an allowed allocation fails.
     * @note The view is not retained. The budget excludes allocator overhead and
     *       unused vector capacity and is not an RSS ceiling.
     */
    static std::optional<TTTrain> deserialize(
        std::span<const uint8_t> bytes, std::size_t max_decoded_bytes);
};

// ============================================================================
// TensorTrainConfig — decomposition parameters
// ============================================================================

/**
 * @brief Configuration for the TT-SVD decomposition algorithm.
 */
struct TensorTrainConfig {
    /**
     * @brief Relative reconstruction error tolerance ε ∈ [0, 1].
     *
     * The algorithm selects SVD truncation thresholds such that
     * ‖T - T_approx‖_F ≤ eps * ‖T‖_F.
     *
     * Default: 0.01 (1% error).
     */
    double eps = 0.01;

    /**
     * @brief Hard cap on the TT-rank at every bond.
     *
     * 0 = no cap (rank determined solely by `eps`).
     * Non-zero values override the SVD-based truncation when it would
     * produce a higher rank, trading accuracy for memory.
     */
    std::size_t max_rank = 0;

    /**
     * @brief Data type of the input dense tensor.
     *
     * Currently "float32" and "float64" are supported.  float64 inputs are
     * downcast to float32 for core storage.
     */
    std::string dtype = "float32";

    /**
     * @brief Number of power-iteration steps for the randomised SVD.
     *
     * 0 = exact truncated SVD via LAPACK dgesdd.
     * > 0 = randomised SVD (faster for large unfoldings but approximate).
     *
     * Default: 0 (exact SVD).
     */
    int svd_power_iterations = 0;
};

// ============================================================================
// DecompositionStats
// ============================================================================

/**
 * @brief Post-decomposition statistics returned alongside the TTTrain.
 */
struct DecompositionStats {
    double elapsed_ms         = 0.0; ///< Wall-clock time in milliseconds
    double compression_ratio  = 0.0; ///< dense_elements / tt_parameters
    double achieved_eps       = 0.0; ///< Actual ‖T-T_approx‖_F / ‖T‖_F
    std::size_t max_rank      = 0;   ///< Maximum bond dimension
    std::size_t total_params  = 0;   ///< Total TT-core parameters
    std::size_t dense_elements= 0;   ///< Product of all mode sizes
};

// ============================================================================
// TensorTrainDecomposer
// ============================================================================

/**
 * @brief Stateless engine for Tensor-Train decomposition (TT-SVD).
 *
 * ### Algorithm (Oseledets 2011, Algorithm 1)
 * 1. Compute Frobenius norm ‖T‖_F and derive per-step truncation δ = ε/√(d-1)·‖T‖_F.
 * 2. For k = 1 … d-1:
 *    a. Unfold residual into matrix C of shape (r_{k-1}·n_k) × (n_{k+1}·…·n_d).
 *    b. Truncated SVD: C ≈ U Σ Vᵀ, keeping r_k singular values with σᵢ > δ.
 *    c. G_k ← reshape(U·diag(Σ)^{1/2}, r_{k-1}, n_k, r_k).
 *    d. Residual ← reshape(diag(Σ)^{1/2}·Vᵀ, r_k, n_{k+1}·…·n_d).
 * 3. G_d ← residual (shape 1 × n_d × 1 after division by ‖T‖_F or similar).
 *
 * ### Usage
 * @code
 * TensorTrainDecomposer decomposer;
 * TensorTrainConfig cfg;
 * cfg.eps = 0.01;
 *
 * // dense 6D tensor of shape {4,4,4,4,4,4}
 * std::vector<float> dense(4096, 0.0f);
 * // … fill dense …
 *
 * auto [train, stats] = decomposer.decompose(dense, {4,4,4,4,4,4}, cfg);
 * std::cout << "compression ratio: " << stats.compression_ratio << "\n";
 * @endcode
 */
class TensorTrainDecomposer {
public:
    TensorTrainDecomposer() = default;
    ~TensorTrainDecomposer() = default;

    TensorTrainDecomposer(const TensorTrainDecomposer&) = default;
    TensorTrainDecomposer& operator=(const TensorTrainDecomposer&) = default;

    // ─── Core decomposition ───────────────────────────────────────────────

    /**
     * @brief Decompose a dense float32 tensor into TT-format.
     *
     * @param data       Flat row-major tensor data (length = ∏ mode_sizes).
     * @param mode_sizes Sizes of each mode (d ≥ 2).
     * @param cfg        Decomposition configuration.
     * @return Pair {TTTrain, DecompositionStats}.
     * @throws std::invalid_argument if the mode count is below two, any mode is
     *         zero, the product overflows or differs from data size, input
     *         contains non-finite values, or cfg.eps is outside finite [0, 1].
     * @note eps == 0 requests the exact existing no-tolerance path.
     */
    std::pair<TTTrain, DecompositionStats>
    decompose(const std::vector<float>&       data,
              const std::vector<std::size_t>& mode_sizes,
              const TensorTrainConfig&         cfg = {}) const;

    /**
     * @brief Decompose a dense float64 tensor (downcast to float32 for cores).
     */
    std::pair<TTTrain, DecompositionStats>
    decomposeF64(const std::vector<double>&      data,
                 const std::vector<std::size_t>& mode_sizes,
                 const TensorTrainConfig&         cfg = {}) const;

    // ─── TT-Rounding ──────────────────────────────────────────────────────

    /**
     * @brief Re-compress an existing TTTrain to a tighter eps or lower max_rank.
     *
     * Implements right-to-left orthogonalisation + left-to-right truncation
     * (Oseledets 2011, Algorithm 2 / TT-rounding).
     *
     * @param train Source TT-train.
     * @param cfg   New (tighter) configuration.
     * @return Rounded TTTrain with reduced ranks.
     */
    TTTrain round(const TTTrain& train, const TensorTrainConfig& cfg) const;

    /**
     * @brief Re-compress an existing TTTrain without full reconstruction.
     *
     * Implements the efficient TT-rounding algorithm (Oseledets 2011,
     * Algorithm 2):
     *  1. Right-to-left LQ orthogonalisation (Modified Gram-Schmidt on rows)
     *     redistributes the Frobenius norm into the first core.
     *  2. Left-to-right truncated-SVD sweep discards singular values below
     *     δ = ε · ‖T‖_F / √(d−1), reducing bond dimensions.
     *
     * Complexity: O(d · r² · n) — avoids the O(∏ n_k) cost of full
     * reconstruction used by `round()`.
     *
     * Never increases any bond dimension: if the train is already compact at
     * the requested `eps`, it is returned unchanged (same ranks).
     *
     * @param train  Source TT-train.
     * @param cfg    Target configuration (eps / max_rank).  Typically the same
     *               or tighter than the original decomposition parameters.
     * @return       Recompressed TTTrain with equal or lower bond dimensions.
     */
    TTTrain recompress(const TTTrain& train, const TensorTrainConfig& cfg) const;

    // ─── Inner product (compressed domain) ───────────────────────────────

    /**
     * @brief Compute ⟨A, B⟩ = ∑ A(i₁…id)·B(i₁…id) without reconstructing.
     *
     * Complexity: O(d · n · r³) using the transfer-matrix technique.
     *
     * @throws std::invalid_argument if A and B have incompatible mode_sizes.
     */
    static double innerProduct(const TTTrain& a, const TTTrain& b);

    /**
     * @brief Compute ‖A‖_F = sqrt(⟨A,A⟩) in compressed domain.
     */
    static double frobeniusNorm(const TTTrain& a);

    /**
     * @brief Cosine similarity cos(A,B) = ⟨A,B⟩ / (‖A‖·‖B‖) in [−1, 1].
     *
     * Returns 0.0 when either norm is zero.
     */
    static double cosineSimilarity(const TTTrain& a, const TTTrain& b);

    /**
     * @brief Shared truncated-SVD helper for cross-decomposer reuse.
     *
     * Exposes the production Golub-Reinsch truncated SVD implementation used
     * internally by TT-SVD so other decomposers (for example HT) can avoid
     * maintaining duplicate low-level SVD code paths.
     *
     * @param mat           Input matrix in row-major layout (m×n).
     * @param m             Number of rows.
     * @param n             Number of columns.
     * @param delta         Truncation threshold for singular values.
     * @param max_rank_cap  Hard cap for retained rank (0 = no extra cap).
     * @param U             Output left singular vectors (m×rank_out).
     * @param S             Output singular values (rank_out).
     * @param Vt            Output right singular vectors transposed (rank_out×n).
     * @param rank_out      Chosen truncated rank (>= 1 for non-empty matrices).
     */
    static void truncatedSVDShared(const std::vector<float>& mat,
                                   std::size_t m, std::size_t n,
                                   double delta,
                                   std::size_t max_rank_cap,
                                   std::vector<float>& U,
                                   std::vector<float>& S,
                                   std::vector<float>& Vt,
                                   std::size_t& rank_out);

private:
    /// Perform truncated SVD of an m×n matrix.  Returns U, S, Vt truncated to
    /// `rank` columns/rows (rank chosen so that σ_{rank+1} ≤ delta, or by
    /// max_rank cap). Uses Householder bidiagonalisation (Golub-Reinsch).
    ///
    /// Exposed for other tensor decomposers (e.g. HT) to reuse the same
    /// numerically robust truncation routine.
    static void truncatedSVD(const std::vector<float>& mat,
                             std::size_t m, std::size_t n,
                             double delta,
                             std::size_t max_rank_cap,
                             std::vector<float>& U,
                             std::vector<float>& S,
                             std::vector<float>& Vt,
                             std::size_t& rank_out);

private:
    /// Matrix multiply C = A·B where A is (m×k) and B is (k×n) — row-major.
    static std::vector<float> matMul(const std::vector<float>& A,
                                     const std::vector<float>& B,
                                     std::size_t m,
                                     std::size_t k,
                                     std::size_t n);

    /// Compute Frobenius norm of a flat vector.
    static double vecNorm(const std::vector<float>& v) noexcept;
};

} // namespace storage
} // namespace themis
