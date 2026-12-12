/**
 * @file hnsw_tt_bridge.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 1.0.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 100/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

#pragma once

#include "tensor/tensor_index.h"
#include "storage/tensor_train_decomposer.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <string>
#include <vector>

namespace themis {
namespace tensor {

// ============================================================================
// HnswTTConfig
// ============================================================================

struct HnswTTConfig {
    // HNSW navigation layer
    size_t  M              = 16;     ///< HNSW M-parameter (neighbours per node)
    size_t  ef_construction = 200;   ///< ef during index construction
    size_t  ef_search       = 50;    ///< ef during search (candidate pool)
    size_t  sketch_dim      = 64;    ///< First-core sketch dimension for HNSW
                                     ///<   (0 = use full first-core dimension)

    // TT re-ranking layer
    size_t  rerank_candidates = 200; ///< Candidates passed to TT re-ranker
    size_t  max_tt_rank       = 32;  ///< Maximum TT-rank for compression
    double  epsilon           = 0.01; ///< Relative reconstruction error bound

    // Routing threshold (used by TensorRouter to decide HYBRID)
    double  kappa_min = 2.0;  ///< Minimum compressibility for HYBRID route
    double  kappa_max = 6.0;  ///< Maximum compressibility (above → pure TT)
};

// ============================================================================
// HnswTTBridge
// ============================================================================

/**
 * @brief Hybrid index combining HNSW navigation with TT-domain re-ranking.
 *
 * Implements `ITensorIndex` so it can be managed by `TensorIndexManager` as
 * a first-class entry alongside pure-TT and pure-HNSW indexes.
 *
 * ### Thread safety
 * Concurrent search() calls are safe after build().  add() / remove() acquire
 * an exclusive lock internally.
 *
 * @note If HNSW navigation fails, search() scans the authoritative TT store
 * before re-ranking so results are not based on a partial candidate set.
 */
class HnswTTBridge final : public ITensorIndex {
public:
    /**
     * @brief Construct with configuration.
     *
     * @param config   Tuning parameters for both layers.
     * @param dim      Expected flat-vector dimension and TT first-core size;
     *                 zero infers it from the first non-empty train.
     */
    explicit HnswTTBridge(HnswTTConfig config = {}, size_t dim = 0);
    ~HnswTTBridge() override;

    // ITensorIndex implementation ----------------------------------------

    /**
     * @brief Add a tensor train to the hybrid index.
     * @param id Unique index ID.
     * @param train Tensor train; its first-core dimension must match the
     *        configured or established index dimension.
     * @return True when inserted; false for a duplicate ID or dimension
     *         mismatch.
     */
    [[nodiscard]] bool add(int64_t id,
                           const storage::TTTrain& train) override;

    /**
     * @brief Decompose and add a flat vector.
     * @param id Unique index ID.
     * @param vector Non-null vector with `dim` elements.
     * @param dim Positive dimension matching the configured or established
     *        index dimension.
     * @return True when inserted; false for invalid input, duplicate ID, or
     *         dimension mismatch.
     */
    [[nodiscard]] bool addFlat(int64_t id,
                               const float* vector,
                               size_t dim) override;

    bool remove(int64_t id) override;

    /**
     * @brief Search by tensor train and re-rank candidates in TT space.
     * @param query Query train; its first-core dimension must match the index.
     * @param k Maximum number of results; non-positive values return empty.
     * @return Ranked results, or empty when the query dimension is incompatible.
     */
    std::vector<TensorSearchResult> search(
        const storage::TTTrain& query, int k) const override;

    /**
     * @brief Decompose and search a flat vector.
     * @param query Non-null vector with `dim` elements.
     * @param dim Positive dimension matching the index dimension.
     * @param k Maximum number of results; non-positive values return empty.
     * @return Ranked results, or empty for invalid input or dimension mismatch.
     */
    std::vector<TensorSearchResult> searchFlat(
        const float* query, size_t dim, int k) const override;

    std::optional<float> innerProduct(int64_t id_a,
                                       int64_t id_b) const override;

    std::optional<float> norm(int64_t id) const override;

    const storage::TTTrain* get(int64_t id) const override;

    bool save(const std::string& path) const override;
    /**
     * @brief Replace the index from a validated `.htb` file.
     * @param path Source file previously produced by save(); must identify a
     *        readable, bounded `.htb` snapshot.
     * @return True only after the complete file passes structural validation;
     *         false for missing, truncated, malformed, inconsistent, or
     *         configured-dimension-incompatible input.
     * @note Counts and core payload sizes are bounded by remaining file bytes.
     *       Structural failures preserve the current index contents.
     */
    bool load(const std::string& path) override;

    [[nodiscard]] size_t           size()  const override;
    [[nodiscard]] TensorIndexStats stats() const override;

    // HnswTTBridge-specific extras ---------------------------------------

    /**
     * @brief Return the first-core sketch for a stored vector.
     *
     * Used by the HNSW layer internally; exposed for testing.
     *
     * @param id  Vector ID.
     * @return    Float sketch of dimension min(n_1, sketch_dim), or empty.
     */
    std::vector<float> getSketch(int64_t id) const;

    /**
     * @brief Expose current configuration.
     */
    const HnswTTConfig& config() const { return cfg_; }

private:
    // -----------------------------------------------------------------------
    // Internal helpers
    // -----------------------------------------------------------------------

    /// Extract the first-core sketch from a TTTrain for HNSW insertion.
    std::vector<float> extractSketch(const storage::TTTrain& train) const;

    /// TT-domain cosine similarity: <A,B>_TT / (||A||_TT · ||B||_TT).
    float ttCosineSimilarity(const storage::TTTrain& a,
                             const storage::TTTrain& b) const;

    // -----------------------------------------------------------------------
    // Static TT arithmetic helpers (shared with tensor_index.cpp logic)
    // -----------------------------------------------------------------------

    static float ttInnerProductFromTrains(const storage::TTTrain& A,
                                           const storage::TTTrain& B);
    static float ttNormFromTrain(const storage::TTTrain& T);

    // -----------------------------------------------------------------------
    // State
    // -----------------------------------------------------------------------

    HnswTTConfig cfg_;
    size_t       dim_ = 0;

    // HNSW layer — lazily initialised on first add()
    struct HnswLayer;
    std::unique_ptr<HnswLayer> hnsw_;

    // TT storage layer
    struct TTStore;
    std::unique_ptr<TTStore> tt_store_;

    mutable std::shared_mutex rw_mutex_;
    TensorIndexStats          stats_;
};

} // namespace tensor
} // namespace themis
