/**
 * @file vector_index.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "storage/rocksdb_wrapper.h"
#include "index/ann_index.h"
#include "query/request_context.h"
#include <string>
#include <array>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <optional>
#include <utility>
#include <memory>
#include <cstdint>
#include <mutex>
#include <stdexcept>

namespace themis {

class BaseEntity;
class SecondaryIndexManager;
class ProductQuantizer;
class IExpressionEvaluator;
class HnswLayerOptimizer;
class RotaryEmbedding;
struct HnswOptimizationConfig;
struct RotationConfig;

namespace utils {
    class AuditLogger;
}

/// @brief Typed tenant/collection identity for one manager-bound vector namespace.
///
/// The logical object/index name remains a separate `initScoped()` argument.
/// Values are byte-exact and are encoded into physical keys with the v2
/// length-prefixed key schema; they are not authorization credentials.
struct VectorNamespaceIdentity final {
    std::string tenant_id;
    std::string collection;

    [[nodiscard]] bool operator==(const VectorNamespaceIdentity&) const = default;
};

/// @brief Immutable generation inputs bound to one scoped vector namespace.
///
/// A bound contract is a complete identity: it supplies the embedding model,
/// chunking profile, index schema and ANN implementation that produced the
/// records. Partial caller-supplied contracts are rejected.
struct VectorGenerationContract final {
    /// @brief Stable identifier of the embedding model.
    std::string embedding_model_id;
    /// @brief Content or release hash of the embedding model.
    std::string embedding_model_hash;
    /// @brief Embedding dimension; zero means unbound.
    std::uint32_t embedding_dim = 0;
    /// @brief Stable identifier of the chunking profile.
    std::string chunking_profile_id;
    /// @brief Hash of the chunking profile definition.
    std::string chunking_profile_hash;
    /// @brief Version of the persisted scoped index schema.
    std::string index_schema_version = "2.0";
    /// @brief Stable identifier of the selected ANN backend.
    std::string ann_backend;

    /// @brief Returns true only for a complete production generation contract.
    [[nodiscard]] bool isBound() const noexcept {
        return !embedding_model_id.empty() &&
               !embedding_model_hash.empty() &&
               embedding_dim != 0 &&
               !chunking_profile_id.empty() &&
               !chunking_profile_hash.empty() &&
               !index_schema_version.empty() &&
               !ann_backend.empty();
    }

    [[nodiscard]] bool operator==(const VectorGenerationContract&) const = default;
};

/// @brief Manages a vector index namespace backed by RocksDB with optional HNSW ANN acceleration.
///
/// VectorIndexManager supports:
/// - Optional HNSWlib-Unterstützung (compile-time)
/// - Fallback: Brute-Force (L2/Cosine) über in-memory Cache oder RocksDB-Scan
/// - Unscoped persistence keeps the legacy RocksDB key `vec:<objectName>:<pk>`.
/// - `initScoped()` uses a separate versioned, length-prefixed tenant/collection/index/PK keyspace.
/// - Atomare Operationen via WriteBatch (analog zu Secondary/Graph-Indizes)
/// - In-Memory Cache für schnellen Zugriff, optional HNSW-Index für ANN
/// - Optional: Audit Logging für Vector-Operationen (Phase 1 Knowledge Graph Protection)
///
/// If cache publication fails after a direct or owned-batch write, this manager
/// rejects subsequent cache-dependent reads and writes. Transaction mutations
/// register cache/HNSW publication that runs only after RocksDB confirms the
/// commit; rollback and commit failure leave manager state unchanged.
///
/// Sources:
/// - HNSW Algorithm: Malkov, Y. A., & Yashunin, D. A. (2018).
///   "Efficient and robust approximate nearest neighbor search using Hierarchical Navigable Small World graphs"
///   IEEE Transactions on Pattern Analysis and Machine Intelligence
/// - Library: hnswlib - https://github.com/nmslib/hnswlib
/// - License: Apache 2.0
/// - ThemisDB Integration: Transactional updates, RocksDB persistence, audit logging
class VectorIndexManager {
public:
    enum class Metric { L2, COSINE, DOT };

    /// @brief Result of a vector index operation; carries ok/error state and message.
    struct Status {
        enum class FailureKind : std::uint8_t {
            none,
            publication_pending,
            operational
        };

        bool ok = true;
        std::string message = {};
        /// Whether a successful search result satisfies the search contract.
        /// Operational statuses default to complete; search callers should use
        /// the explicit factories below when publishing partial candidates.
        bool complete = true;
        /// Backend that produced a search result (for example "hnsw",
        /// "scann", or "brute-force").
        std::string backend = {};
        /// True when the configured backend was not used and a fallback
        /// backend produced the result.
        bool fallback = false;
        /// True when this failure is known to have staged a write. False does
        /// not establish that no write was staged in every failure path.
        bool write_staged = false;
        /// Stable non-corruption classification for checked read callers.
        FailureKind failure_kind = FailureKind::none;
        /// @brief Returns a successful Status.
        static Status OK() { return {}; }
        /// @brief Marks a complete search performed by a named backend.
        static Status SearchComplete(std::string backend, bool fallback = false) {
            Status status;
            status.backend = std::move(backend);
            status.fallback = fallback;
            return status;
        }
        /// @brief Marks an explicitly incomplete but usable search result.
        static Status SearchIncomplete(std::string message,
                                       std::string backend,
                                       bool fallback = false) {
            Status status{true, std::move(message), false,
                          std::move(backend), fallback};
            return status;
        }
        /// @brief Returns an error Status with the given message.
        /// @param msg Human-readable error description.
        /// @return Status with ok=false and the provided message.
        static Status Error(std::string msg) {
            Status status;
            status.ok = false;
            status.complete = false;
            status.message = std::move(msg);
            status.failure_kind = FailureKind::operational;
            return status;
        }
        /// @brief Marks a recoverable provider wait for a transaction decision.
        static Status PublicationPending(std::string msg) {
            Status status;
            status.ok = false;
            status.complete = false;
            status.message = std::move(msg);
            status.failure_kind = FailureKind::publication_pending;
            return status;
        }
        /// @brief Returns a failure after staging an external write or delete.
        /// @param msg Human-readable error description.
        /// @return Error status with write_staged set; the caller must resolve the transaction.
        static Status StagedError(std::string msg) {
            Status status;
            status.ok = false;
            status.complete = false;
            status.message = std::move(msg);
            status.write_staged = true;
            return status;
        }
    };

    /// @brief A single KNN result entry holding the primary key and distance to the query vector.
    struct Result {
        std::string pk;
        float distance = 0.0f; // smaller is better; HNSW: squared L2, 1 - cosine, or negative dot
    };

    /// @brief Constructs a VectorIndexManager bound to the given RocksDB wrapper.
    /// @param db Reference to the RocksDB wrapper used for persistence.
    explicit VectorIndexManager(RocksDBWrapper& db);
    /// @brief Destructor; attempts shutdown and logs failures. Pending writes
    ///        cannot survive destruction; explicitly check shutdown first.
    ~VectorIndexManager() noexcept;
    
    /// @brief Sets the optional audit logger for tracking vector operations.
    /// @param logger Shared audit logger instance; pass nullptr to disable.
    /// @param user_context User identifier attached to audit log entries.
    void setAuditLogger(std::shared_ptr<utils::AuditLogger> logger, std::string user_context = "system");
    
    /// @brief Sets the user context used in audit log entries.
    /// @param user_id Identifier of the acting user.
    void setUserContext(std::string user_id);
    
    /// @brief Sets the optional expression evaluator used for advanced candidate filtering.
    /// @param evaluator Shared evaluator instance; pass nullptr to disable.
    void setExpressionEvaluator(std::shared_ptr<IExpressionEvaluator> evaluator);
    
    /// @brief Returns the currently configured expression evaluator, or nullptr if none is set.
    std::shared_ptr<IExpressionEvaluator> getExpressionEvaluator() const;
    
    /// @brief Configuration for the optional advanced (FAISS/DiskANN/ScaNN) index backend.
    ///
    /// Enable FAISS-based advanced indexing (IVF+PQ/HNSW) for large-scale datasets.
    /// @note Requires THEMIS_GPU_ENABLED for FAISS/DiskANN support.
    struct AdvancedIndexConfig {
        bool enabled = false;           // Enable advanced indexing
        size_t nlist = 1024;           // Number of IVF clusters
        size_t nprobe = 64;            // Number of clusters to search
        bool use_pq = true;            // Enable Product Quantization
        size_t pq_m = 8;               // Number of sub-quantizers
        size_t pq_nbits = 8;           // Bits per sub-quantizer
        bool use_gpu = false;          // Use GPU acceleration
        int gpu_device = 0;            // GPU device ID
        size_t train_size = 100000;    // Training set size
        enum class Type {
            IVF_FLAT,     // IVF without compression
            IVF_PQ,       // IVF + Product Quantization (default)
            HNSW_FLAT,    // HNSW without IVF
            IVF_HNSW_PQ,  // IVF + HNSW + PQ
            SCANN,        // ScaNN: tree-AH partitioned ANN (pure C++, no extra deps)
            DISKANN       // DiskANN: SSD-resident graph index (requires THEMIS_ENABLE_DISKANN)
        } index_type = Type::IVF_PQ;

        // ScaNN-specific parameters (used when index_type == SCANN)
        size_t scann_num_leaves           = 1000; // Voronoi cells
        size_t scann_leaves_to_search     = 100;  // Cells probed per query
        size_t scann_reorder_num_neighbors = 200; // Re-ranking candidates

        // DiskANN-specific parameters (used when index_type == DISKANN)
        std::string diskann_index_path;      // On-disk graph file path (required)
        size_t      diskann_cache_mb = 1024; // RAM cache budget in MiB
    };
    
    /// @brief Applies an advanced index configuration.
    /// @param config Configuration to activate; must be called before init() to take effect.
    /// @return Error for an unsupported configuration or invalid ScaNN leaf/PQ parameters.
    Status setAdvancedIndexConfig(const AdvancedIndexConfig& config);
    
    /// @brief Returns the current advanced index configuration.
    AdvancedIndexConfig getAdvancedIndexConfig() const { return advanced_config_; }
    
    /// @brief Returns true when the advanced ANN backend is enabled and initialised.
    bool isAdvancedIndexEnabled() const {
        return (advanced_config_.enabled && advanced_index_ != nullptr) ||
               ann_backend_ != nullptr;
    }

    /// @brief Returns the backend that direct manager searches currently use.
    [[nodiscard]] std::string getSearchBackendName() const {
        if (advanced_config_.enabled &&
            !advanced_configuration_error_.empty()) {
            if (advanced_config_.index_type ==
                AdvancedIndexConfig::Type::DISKANN) return "diskann-unavailable";
            if (advanced_config_.index_type ==
                AdvancedIndexConfig::Type::SCANN) return "scann-unavailable";
            return "faiss-unavailable";
        }
        if (ann_backend_) {
            return advanced_config_.index_type ==
                           AdvancedIndexConfig::Type::DISKANN
                       ? "diskann"
                       : "scann";
        }
        if (advanced_index_) {
            return "faiss";
        }
        return isHnswEnabled() ? "hnsw" : "brute-force";
    }


    /// @brief Initialises an index namespace with the given parameters.
    /// @param objectName Namespace prefix used as the RocksDB key prefix.
    /// @param dim Vector dimension.
    /// @param metric Distance metric (L2, COSINE, DOT).
    /// @param M HNSW M parameter (graph connections per node).
    /// @param efConstruction HNSW efConstruction parameter.
    /// @note HNSW and ScaNN initialization reject a nonempty matching storage
    ///       prefix or unverified snapshot artifacts. Prefix ambiguity can
    ///       reject nested namespaces; raw writers remain uncoordinated after init.
    /// @param efSearch HNSW efSearch parameter.
    /// @param savePath Optional on-disk directory for auto-save.
    /// @return Error for invalid lifecycle/configuration values, unavailable
    ///         selected backends, or unverified persistence state. Advanced
    ///         backend initialization failures do not fall back silently.
    Status init(std::string_view objectName, int dim, Metric metric = Metric::COSINE,
                int M = 16, int efConstruction = 200, int efSearch = 64,
                const std::string& savePath = "");

    /// @brief Initializes an isolated vector manager for one tenant and collection.
    ///
    /// Scoped managers use a versioned, length-prefixed `v2:vec:` physical key
    /// containing tenant, collection, logical index name, and logical PK. Their
    /// cache and ANN structure contain only this namespace. Startup/rebuild
    /// validates a persisted namespace descriptor and the complete exact-prefix
    /// scan with strict TVOWN v1 metadata before making the manager queryable.
    /// The descriptor binds schema version, identity, logical index, dimension,
    /// and metric; existing records without a descriptor are rejected rather
    /// than adopted. Legacy `vec:` records and snapshots are never read as fallback.
    /// A versioned `:generation` sidecar is initialized atomically with the
    /// descriptor and advanced once in the same transaction/write batch as each
    /// successful scoped mutation; empty batches do not advance it. The v2
    /// manifest also records entry count, a deterministic content digest and the
    /// generation contract. Startup and rebuild validate all fields with the
    /// exact vector snapshot. Schema-v1 manifests, including v1 manifests with a
    /// sidecar, are rejected rather than migrated.
    ///
    /// Scoped storage currently supports plaintext `embedding` vectors and the
    /// built-in per-manager HNSW or brute-force backend. Encrypted/quantized
    /// storage and alternative ANN backends are rejected because a verified
    /// scoped recovery contract is not established for them.
    ///
    /// @param identity Immutable tenant and collection identity for this manager.
    /// @param objectName Logical vector index/object name, separate from identity.
    /// @param dim Vector dimension.
    /// @param metric Distance metric.
    /// @param M HNSW M parameter.
    /// @param efConstruction HNSW construction parameter.
    /// @param efSearch HNSW search parameter.
    /// @param savePath Must be empty; configure a scoped snapshot destination
    ///        explicitly with setAutoSavePath() after initialization or call
    ///        saveIndex()/loadIndex() directly.
    /// @return Error for invalid identity, unsupported storage/backend configuration,
    ///         a missing/malformed/unsupported/mismatched descriptor or
    ///         generation, an orphaned generation, or any malformed, unowned,
    ///         or mismatched persisted namespace record.
    /// @note A successful manager holds an exclusive in-process RocksDBWrapper
    ///       lease for this namespace until destruction. Generic overlapping
    ///       writes and same-namespace managers are rejected. Separately,
    ///       RocksDBWrapper::open() holds a directory ownership lock that rejects
    ///       a second wrapper opening the same database directory, including
    ///       across processes. This does not protect access outside the wrapper
    ///       contract, path aliases, network/cluster filesystems, or source-row
    ///       transactions. The generation is a commit counter. Count and digest
    ///       alone do not provide backup/restore; the separate scoped snapshot
    ///       format adds that binding for explicit recovery. Migration and
    ///       standalone ANN binary restoration remain unsupported. Scoped gRPC
    ///       retrieval remains unavailable.
    Status initScoped(const VectorNamespaceIdentity& identity,
                      std::string_view objectName, int dim,
                      Metric metric = Metric::COSINE, int M = 16,
                      int efConstruction = 200, int efSearch = 64,
                      const std::string& savePath = "");

    /// @brief Initializes a scoped namespace with a complete generation contract.
    /// @param identity Immutable tenant and collection namespace identity.
    /// @param objectName Logical vector index name.
    /// @param dim Configured vector dimension.
    /// @param metric Distance metric.
    /// @param M HNSW graph degree.
    /// @param efConstruction HNSW construction width.
    /// @param efSearch HNSW query width.
    /// @param savePath Must be empty for initialization; scoped snapshots are
    ///        explicit immutable directories rather than startup restore inputs.
    /// @param contract Complete embedding/chunk/index/ANN generation identity.
    /// @return Error for an incomplete contract, dimension/backend/schema
    ///         mismatch, or persisted contract mismatch. No incomplete
    ///         caller-supplied contract is persisted.
    Status initScoped(const VectorNamespaceIdentity& identity,
                      std::string_view objectName, int dim,
                      Metric metric, int M, int efConstruction, int efSearch,
                      const std::string& savePath,
                      const VectorGenerationContract& contract);

    /// @brief Sets the auto-save path and enables or disables automatic saving on shutdown.
    /// @param savePath Directory path for index persistence.
    /// @param autoSave When true, the index is saved automatically during shutdown().
    /// @throws std::runtime_error for an unreadable path, an existing immutable
    ///         scoped target, an incomplete scoped generation contract, or
    ///         existing HNSW snapshot artifacts whose restore cannot be verified.
    /// @note For scoped managers this configures only the new
    ///       `scoped-ann-snapshot.json` publication format; it never discovers
    ///       or loads legacy `meta.txt`/`index.bin` files.
        void setAutoSavePath(const std::string& savePath, bool autoSave = true);
    /// @brief Flushes pending writes and shuts down, saving if auto-save is enabled.
    /// @return Error on flush failure or alternative ANN save failure; pending
    ///         writes remain available for retry while the manager remains alive.
    Status shutdown(); // Speichert Index wenn auto_save aktiviert

    /// @brief Adjusts the efSearch parameter at runtime (without rebuilding the index).
    /// @param efSearch New efSearch value; larger values improve recall at the cost of speed.
    Status setEfSearch(int efSearch);

    /// @brief Rebuilds this manager's index from its supported storage namespace.
    /// @return For a manager initialized with initScoped(), returns success only
    ///         after validating its namespace descriptor and one exact-prefix
    ///         RocksDB snapshot, then atomically publishing rebuilt cache/ANN
    ///         state. On a scoped scan/build
    ///         failure, returns an error and leaves the manager unavailable
    ///         instead of exposing prior cache/ANN data as current. Unscoped
    ///         managers return an error because storage ownership/generation
    ///         is unverified.
    /// @note Scoped rebuild does not coordinate raw writers or other managers;
    ///       exclude concurrent external writes while recovery runs.
    Status rebuildFromStorage();

    // ===== Incremental Re-indexing =====

    /// Statistics returned by incrementalReindex().
    struct IncrementalReindexStats {
        size_t added     = 0; ///< Vectors added to HNSW (new in storage)
        size_t removed   = 0; ///< Vectors marked deleted in HNSW (gone from storage)
        size_t updated   = 0; ///< Vectors updated in-place in HNSW (data changed)
        size_t unchanged = 0; ///< Vectors already up-to-date (no action taken)
        size_t total_scanned = 0; ///< Total storage entries scanned
        bool   full_rebuild_triggered = false; ///< True when auto full-rebuild ran
    };

    /// @brief Requests synchronization of the index with stored vectors.
    /// @param rebuild_threshold Reserved deleted-label rebuild threshold; currently unused.
    /// @param vectorField Reserved vector field name; currently unused.
    /// @return Currently returns an error and zero statistics without changing
    ///         the index for initialized managers; incremental reconciliation is
    ///         unsupported until storage ownership and generation can be verified.
    std::pair<Status, IncrementalReindexStats> incrementalReindex(
        float rebuild_threshold = 0.20f,
        std::string_view vectorField = "embedding");

    /// @brief Persists the active index and its metadata to a directory.
    /// @param directory Target directory; created if it does not exist.
    /// @return Error if the index or configuration is unsupported, storage and cache
    ///         disagree, the immutable target already exists, or files cannot
    ///         be written; otherwise OK.
    ///         Pending encrypted writes are committed first; on failure they
    ///         remain buffered and the save returns an error.
    /// @note Scoped save supports plaintext built-in HNSW or brute-force
    ///       managers with a complete generation contract. It writes one
    ///       checksummed `scoped-ann-snapshot.json` into a previously absent
    ///       directory. The file binds namespace, logical index, parameters,
    ///       backend, complete contract, generation, manifest count/digest and
    ///       every PK/storage hash. It persists no ANN binary or authority
    ///       vectors; authoritative vector storage is still required.
    ///       Unscoped HNSW save remains unavailable because its persisted
    ///       generation and model identity are unverified.
    ///       In non-HNSW RocksDB builds, only the plaintext fallback using the
    ///       uncompressed "embedding" field is supported. It saves vectors and
    ///       storage digests in plaintext; it is not an encrypted backup. Exclude
    ///       direct database writes by other managers while saving or loading.
    ///       Delimiter-based storage keys can alias across namespaces; matching
    ///       bytes do not establish ownership, model identity, or generation.
    ///       The snapshot replacement does not guarantee power-loss durability.
    Status saveIndex(const std::string& directory) const;
    /// @brief Restores index state from files written by saveIndex().
    /// @param directory Source directory containing index files written by saveIndex().
    /// @return Error if the format or files cannot be read or checked.
    /// @note A scoped manager must already be initialized with initScoped().
    ///       Load validates the snapshot checksum, scope, parameters, complete
    ///       contract, generation, current RocksDB manifest and every PK/storage
    ///       hash before rebuilding manager-local cache/HNSW state exclusively
    ///       from storage. A failed validation does not mutate the manager.
    ///       No snapshot vector is used as authority, and legacy snapshots are
    ///       never read. The non-HNSW unscoped fallback can restore an
    ///       uninitialized manager,
    ///       validates the complete snapshot before replacing its state, and
    ///       rejects old fallback files that contain no recoverable vectors.
    ///       It cannot establish namespace ownership, model identity, or
    ///       database generation from legacy keys and stored digests.
    ///       HNSW restore returns an error without modifying manager state: old
    ///       files have no authoritative generation or model binding, and old
    ///       DOT files were indistinguishable from COSINE files.
    ///       Direct writes by other managers must not race with loading.
    Status loadIndex(const std::string& directory);

    /// @brief Adds an entity to the index; encrypted writes may be buffered.
    /// @note Write vectors must match the initialized dimension and contain
    ///       only finite values. This does not establish a model identity.
    ///       Across all add/update overloads and owned batches, SQ8 rejects
    ///       nonzero vectors whose maximum magnitude is below 127 times the
    ///       smallest positive normal float, before staging or committing.
    ///       The encryption setting must be readable and valid; a missing
    ///       config or missing setting retains the existing disabled default.
    ///       At the buffer threshold earlier writes commit separately; a later
    ///       failure of the triggering write does not undo that commit.
    ///       An HNSW publication error reports whether the write committed or
    ///       remains staged. Staged writes may still commit on a later flush.
    ///       Alternative ANN direct writes require ScaNN with L2. Encrypted
    ///       writes commit before ANN publication; a publication failure makes
    ///       this manager reject searches and ANN snapshot saves.
    ///       If either an existing/pending record or the incoming entity has
    ///       `vector_ownership`, both must decode as strict TVOWN v1 metadata
    ///       for the exact same `(tenant_id, collection, logical_pk)` tuple;
    ///       malformed metadata, legacy adoption, and ownership removal return
    ///       an error before the attempted write is staged or committed.
    ///       Unowned-to-unowned replacement remains supported. This comparison
    ///       is not caller authorization or collection-scoped search.
    /// @param e Entity whose vector field is indexed.
    /// @param vectorField Must be "embedding" (the default); other names are rejected.
    Status addEntity(const BaseEntity& e, std::string_view vectorField = "embedding");
    /// @brief Replaces an entity using a single put; encrypted puts may be buffered.
    /// @note Invalid vectors are rejected before mutation. The direct add's
    ///       ScaNN metric, commit, ownership-guard and publication-failure
    ///       rules also apply.
    /// @param e Entity with updated vector data.
    /// @param vectorField Must be "embedding"; other names are rejected.
    Status updateEntity(const BaseEntity& e, std::string_view vectorField = "embedding");
    /// @brief Removes an entity from the index by primary key using a direct commit.
    /// @note ScaNN removal requires a verified label mapping for stored vectors;
    ///       other alternative ANN backends are rejected before deletion.
    /// @param pk Primary key of the entity to remove.
    /// @return Status indicating success or failure of the removal.
    Status removeByPk(std::string_view pk);
    
    /// @brief Rejects adds through an external WriteBatch.
    /// @param e Entity argument retained for API compatibility; it is not read.
    /// @param batch External WriteBatch; it is not modified.
    /// @param vectorField Vector field argument retained for API compatibility; it is not read.
    /// @return Error with write_staged=false; the entity and batch are unchanged.
    /// @note Rejected until commit-aware cache publication is available. Use
    ///       addBatch() for a manager-owned atomic write.
    Status addEntity(const BaseEntity& e, RocksDBWrapper::WriteBatchWrapper& batch, 
                     std::string_view vectorField = "embedding");
    /// @brief Rejects updates through an external WriteBatch.
    /// @note The batch and vector index remain unchanged. Use updateBatch() for
    ///       a manager-owned write; commit-aware external publication is not
    ///       implemented.
    /// @param e Entity argument retained for API compatibility; it is not read.
    /// @param batch External WriteBatch; it is not modified.
    /// @param vectorField Vector field argument retained for API compatibility; it is not read.
    /// @return Error with write_staged=false; the entity and batch are unchanged.
    Status updateEntity(const BaseEntity& e, RocksDBWrapper::WriteBatchWrapper& batch,
                        std::string_view vectorField = "embedding");
    /// @brief Rejects deletes through an external WriteBatch.
    /// @note The batch and vector index remain unchanged. Use removeBatch() for
    ///       a manager-owned write; commit-aware external publication is not
    ///       implemented.
    /// @param pk Primary key argument retained for API compatibility; it is not read.
    /// @param batch External WriteBatch; it is not modified.
    /// @return Error with write_staged=false; the delete and batch are unchanged.
    Status removeByPk(std::string_view pk, RocksDBWrapper::WriteBatchWrapper& batch);

    /// @brief Stages an add through an external MVCC transaction.
    /// @note Scoped record, TVOWN ownership, generation and manifest mutate in
    ///       the same transaction. Cache/HNSW publication runs only after a
    ///       confirmed commit; rollback leaves the manager unchanged.
    Status addEntity(const BaseEntity& e, RocksDBWrapper::TransactionWrapper& txn,
                     std::string_view vectorField = "embedding",
                     std::string_view transactionTenant = {});
    /// @brief Stages an update through an external MVCC transaction.
    /// @note Cache/HNSW publication runs only after a confirmed commit.
    Status updateEntity(const BaseEntity& e, RocksDBWrapper::TransactionWrapper& txn,
                        std::string_view vectorField = "embedding",
                        std::string_view transactionTenant = {});
    /// @brief Stages a delete through an external MVCC transaction.
    /// @note Scoped metadata is staged atomically and publication is deferred
    ///       until a confirmed commit.
    Status removeByPk(std::string_view pk, RocksDBWrapper::TransactionWrapper& txn,
                      std::string_view transactionTenant = {});

#ifdef THEMIS_TEST_BUILD
    enum class TestTransactionStage {
        Record,
        Generation,
        Manifest,
        PublicationRegistration
    };
    void failNextTestTransactionStage(TestTransactionStage stage);
#endif

    /// @brief Finds the k nearest neighbours of the query vector.
    /// @param query Query vector; must match the index dimension and contain only finite values.
    /// @param k Number of results to return.
    /// @param whitelistPks Optional set of PKs to restrict the search to
    ///        (pre-filtering); an empty set matches nothing, nullptr is unrestricted.
    /// @note HNSW searches flush pending encrypted writes and return an error if
    ///       publication may be inconsistent. This is manager-local; raw writers
    ///       and other managers are not coordinated. With vector encryption,
    ///       HNSW uses approximate graph search rather than the non-HNSW
    ///       encrypted brute-force ranking.
    /// @return Search status and results. `complete=false` explicitly identifies
    ///         an incomplete ANN/filter/top-k outcome; `backend` and `fallback`
    ///         identify how the returned results were selected. Operational
    ///         errors have empty results.
    std::pair<Status, std::vector<Result>> searchKnn(
        const std::vector<float>& query,
        size_t k,
        const std::vector<std::string>* whitelistPks = nullptr
    ) const;

    /// @brief Finds nearest neighbours while observing request cancellation and deadline.
    /// @param query Query vector; must match the index dimension.
    /// @param k Maximum number of results to return.
    /// @param whitelistPks Optional set of primary keys restricting the scan;
    ///        an empty set matches nothing, nullptr is unrestricted.
    /// @param request Absolute deadline and cancellation state; not retained after return.
    /// @param stop_reason Receives the request stop reason, or None on completion; may be null.
    /// @return Search status and results. Results are empty when stopped; operational errors
    ///         remain represented by Status and are distinct from request cancellation/deadline.
    /// @note Cache/storage brute-force work polls cooperatively. Synchronous ANN backend calls
    ///       are checkpoint-only: results are discarded if the request stops during the call.
    [[nodiscard]] std::pair<Status, std::vector<Result>> searchKnn(
        const std::vector<float>& query,
        size_t k,
        const std::vector<std::string>* whitelistPks,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;

    /// KNN-Suche mit optionalem Evaluator-basiertem Kandidatenfilter.
    ///
    /// Der Evaluator wird nur fuer den JSON-Kontextvertrag
    /// `themis_json_context_v1` angewendet (Kontext: `const nlohmann::json*`).
    /// Andere Evaluator-Typen liefern einen Fehler; es erfolgt kein ungefilterter
    /// Erfolgs-Fallback.
    std::pair<Status, std::vector<Result>> searchKnnEvaluated(
        const std::vector<float>& query,
        size_t k,
        const IExpressionEvaluator* evaluator,
        size_t candidateMultiplier = 4,
        const std::vector<std::string>* whitelistPks = nullptr
    ) const;

    /// @brief Evaluator-filtered KNN search that observes request stop conditions.
    /// @param query Query vector; must match the index dimension.
    /// @param k Maximum number of results to return.
    /// @param evaluator Optional evaluator; supported JSON-context evaluators are applied to
    ///        candidates. Unsupported evaluators return an error.
    /// @param candidateMultiplier Number of ANN candidates requested per result, clamped to >= 1.
    /// @param whitelistPks Optional set of primary keys restricting candidate generation.
    /// @param request Absolute deadline and cancellation state; not retained after return.
    /// @param stop_reason Receives the request stop reason, or None on completion; may be null.
    /// @return Search status and results. Stopped searches return no partial results and report
    ///         cancellation/deadline through @p stop_reason.
    /// @note Candidate evaluation and brute-force scans poll periodically. Synchronous ANN calls
    ///       are checkpoint-only and late results are discarded.
    [[nodiscard]] std::pair<Status, std::vector<Result>> searchKnnEvaluated(
        const std::vector<float>& query,
        size_t k,
        const IExpressionEvaluator* evaluator,
        size_t candidateMultiplier,
        const std::vector<std::string>* whitelistPks,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;

    /// @brief Simple post-filter applied to KNN results based on entity attribute equality.
    struct AttributeFilter {
        std::string field;
        std::string value;
        enum class Op { EQUALS, NOT_EQUALS, CONTAINS } op = Op::EQUALS;
    };
    
    // Extended AttributeFilter für Pre-Filtering via SecondaryIndex
    // Hinweis: Windows headers definieren ggf. ein Makro IN. Konflikt vermeiden.
    #ifdef IN
    #undef IN
    #endif
    /// @brief Extended attribute filter with range, set, and comparison operators for pre-filtering via SecondaryIndex.
    struct AttributeFilterV2 {
        std::string field = {};
        enum class Op { 
            EQUALS,           // field == value
            NOT_EQUALS,       // field != value
            CONTAINS,         // string contains substring
            GREATER_THAN,     // field > value (numeric/string)
            LESS_THAN,        // field < value
            GREATER_EQUAL,    // field >= value
            LESS_EQUAL,       // field <= value
            IN,               // field in [values]
            RANGE             // value_min <= field <= value_max
        } op = Op::EQUALS;
        
        std::string value;              // For EQUALS, NOT_EQUALS, CONTAINS, GT, LT, GTE, LTE
        std::vector<std::string> values; // For IN operator
        std::string value_min;          // For RANGE operator
        std::string value_max;          // For RANGE operator
        
        /// @brief Creates an equality filter matching @p field == @p value.
        /// @param field Attribute field name to match against.
        /// @param value Expected value for the equality check.
        /// @return AttributeFilterV2 configured for equality matching.
        static AttributeFilterV2 Equals(std::string field, std::string value) {
            return {std::move(field), Op::EQUALS, std::move(value), {}, "", ""};
        }
        /// @brief Creates a range filter matching @p min <= @p field <= @p max.
        /// @param field Attribute field name to apply the range to.
        /// @param min Lower bound of the range (inclusive).
        /// @param max Upper bound of the range (inclusive).
        /// @return AttributeFilterV2 configured for range matching.
        static AttributeFilterV2 Range(std::string field, std::string min, std::string max) {
            return {std::move(field), Op::RANGE, "", {}, std::move(min), std::move(max)};
        }
        /// @brief Creates a set-membership filter matching @p field in @p vals.
        /// @param field Attribute field name to check membership for.
        /// @param vals Set of accepted values.
        /// @return AttributeFilterV2 configured for set-membership matching.
        static AttributeFilterV2 In(std::string field, std::vector<std::string> vals) {
            return {std::move(field), Op::IN, "", std::move(vals), "", ""};
        }
    };
    
    /// @brief KNN search with post-filtering based on entity attributes.
    /// @param query Query vector with the initialized dimension and finite values only.
    /// @param k Number of results to return.
    /// @param filters Attribute filters applied after HNSW search.
    /// @param candidateMultiplier Fetch k*multiplier candidates from HNSW before filtering.
    std::pair<Status, std::vector<Result>> searchKnnFiltered(
        const std::vector<float>& query,
        size_t k,
        const std::vector<AttributeFilter>& filters,
        size_t candidateMultiplier = 3  // Fetch k*multiplier from HNSW, then filter
    ) const;
    
    /// @brief KNN search with pre-filtering via SecondaryIndexManager.
    /// @param query Query vector with the initialized dimension and finite values only.
    /// @param k Number of results to return.
    /// @param filters Attribute filters used to generate a PK whitelist.
    /// @param secondaryIdx SecondaryIndexManager required when @p filters is non-empty.
    /// @return Error for a missing secondary manager, unsupported operators, scan
    ///         failures, invalid configuration, or a whitelist over the configured limit.
    std::pair<Status, std::vector<Result>> searchKnnPreFiltered(
        const std::vector<float>& query,
        size_t k,
        const std::vector<AttributeFilterV2>& filters,
        SecondaryIndexManager* secondaryIdx = nullptr
    ) const;

    /// @brief Request-aware variant of @ref searchKnnPreFiltered.
    /// @param request Cooperative deadline and cancellation state.
    /// @param stop_reason Receives the request stop reason; may be null.
    /// @return No partial candidates or ANN results after a request stop.
    [[nodiscard]] std::pair<Status, std::vector<Result>> searchKnnPreFiltered(
        const std::vector<float>& query,
        size_t k,
        const std::vector<AttributeFilterV2>& filters,
        SecondaryIndexManager* secondaryIdx,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;

    // ===== Radius Search (Epsilon Neighbors) =====
    
    /// @brief Finds neighbours within the distance threshold.
    /// @param query Query vector with the initialized dimension and finite values only.
    /// @param epsilon Finite, non-negative maximum distance.
    /// @param max_results Maximum results, or zero for no limit. The non-HNSW
    ///        path selects the closest results from its available candidates.
    /// @param whitelistPks Optional candidate keys; an empty set matches
    ///        nothing, while nullptr is unrestricted.
    /// @return Search status and results ordered by distance. HNSW candidate
    ///         generation is approximate; existing cache completeness limits apply.
    ///         Non-HNSW allowlist point-read or decoding failures return an
    ///         error without partial results.
    std::pair<Status, std::vector<Result>> searchKnnRadius(
        const std::vector<float>& query,
        float epsilon,
        size_t max_results = 0,  // 0 = unbegrenzt
        const std::vector<std::string>* whitelistPks = nullptr
    ) const;

    /// Radius-Suche mit optionalem Evaluator-basiertem Kandidatenfilter.
    ///
    /// Der Evaluator wird nur fuer den JSON-Kontextvertrag
    /// `themis_json_context_v1` angewendet (Kontext: `const nlohmann::json*`).
    /// Andere Evaluator-Typen liefern einen Fehler statt eines ungefilterten
    /// Erfolgs-Fallbacks.
    std::pair<Status, std::vector<Result>> searchKnnRadiusEvaluated(
        const std::vector<float>& query,
        float epsilon,
        size_t max_results,
        const IExpressionEvaluator* evaluator,
        const std::vector<std::string>* whitelistPks = nullptr
    ) const;
    
    /// @brief Radius search with pre-filtering via SecondaryIndexManager.
    /// @param query Query vector with the initialized dimension and finite values only.
    /// @param epsilon Finite, non-negative maximum distance.
    /// @param max_results Maximum result count, or zero for no result limit.
    /// @param filters Attribute filters used to generate the candidate whitelist.
    /// @param secondaryIdx Required when @p filters is non-empty; scan failures,
    ///        unsupported operators, or configuration errors return no results.
    /// @return Search status and radius results, or an error without results for
    ///         invalid, unavailable, or degraded filtering dependencies.
    std::pair<Status, std::vector<Result>> searchKnnRadiusPreFiltered(
        const std::vector<float>& query,
        float epsilon,
        size_t max_results,
        const std::vector<AttributeFilterV2>& filters,
        SecondaryIndexManager* secondaryIdx = nullptr
    ) const;

    // ===== Batch Operations =====
    
    /// Add multiple entities in single batch (more efficient than individual adds)
    /// @note All inputs are validated before the owned batch is written;
    ///       its cache is updated only after the storage commit succeeds.
    ///       When vector encryption is enabled, encryption is attempted before
    ///       the commit and a failure returns an error.
    ///       Pending encrypted direct writes are committed first and retained
    ///       if their commit fails; a later batch failure does not undo them.
    ///       HNSW publication follows the commit; a publication failure reports
    ///       the committed storage and makes this manager's HNSW searches fail.
    ///       Alternative ANN publication also follows the commit. If it fails,
    ///       this manager rejects subsequent searches and ANN snapshot saves.
    ///       Owned alternative ANN batches currently require ScaNN and L2;
    ///       other backends and metrics are rejected before this batch commits.
    ///       If an existing/pending or incoming entity has `vector_ownership`,
    ///       both must contain valid TVOWN v1 metadata for the exact same
    ///       `(tenant_id, collection, logical_pk)` tuple. Malformed metadata,
    ///       legacy adoption, and ownership removal reject the entire batch
    ///       before pending writes are flushed or this batch is committed.
    ///       Unowned-to-unowned replacement remains supported; this comparison
    ///       does not authenticate owner context or scope search.
    ///       Non-empty batches require vectorField "embedding".
    Status addBatch(const std::vector<BaseEntity>& entities, std::string_view vectorField = "embedding");
    
    /// Update multiple entities in single batch.
    /// @note Storage is committed before the cache and backend publication.
    ///       Pending encrypted direct writes are committed first. Backend
    ///       publication is not transactional and does not guarantee alternative ANN consistency.
    ///       The same TVOWN ownership guard as addBatch() is applied before
    ///       pending writes are flushed or this batch is committed.
    ///       A backend publication error explicitly reports that storage committed;
    ///       retry is not guaranteed to be safe.
    ///       Non-empty batches require vectorField "embedding".
    Status updateBatch(const std::vector<BaseEntity>& entities, std::string_view vectorField = "embedding");
    
    /// @brief Removes multiple entities by primary key in a single batch.
    /// @note Storage is committed before cache and HNSW changes. Pending
    ///       encrypted direct writes are committed first. ScaNN uses verified
    ///       label mappings; other alternative ANN backends are rejected.
    ///       HNSW publication errors report that storage already committed.
    /// @param pks List of primary keys to remove.
    /// @return Status indicating success or failure of the batch removal.
    Status removeBatch(const std::vector<std::string>& pks);

    // ===== Vector Statistics & Aggregation =====

    /// @brief Distance distribution and count statistics for the index.
    struct Statistics {
        size_t vector_count = 0;
        int dimension = 0;
        float min_distance = 0.0f;
        float max_distance = 0.0f;
        float mean_distance = 0.0f;
        float std_dev_distance = 0.0f;
        std::string metric_name;
    };
    
    /// @brief Get cache-based distance distribution and vector count.
    /// @return Statistics or an error if HNSW is inconsistent.
    /// @note May include pending encrypted writes.
    std::pair<Status, Statistics> getStatistics() const;
    
    /// @brief Computes the centroid (mean vector) of all vectors in the index.
    /// @return Centroid, or an error if the cache is empty or HNSW is inconsistent.
    /// @note May include pending encrypted writes.
    std::pair<Status, std::vector<float>> computeCentroid() const;
    
    /// @brief Computes per-dimension variance across all vectors in the index.
    /// @return Variance, or an error if the cache is empty or HNSW is inconsistent.
    /// @note May include pending encrypted writes.
    std::pair<Status, std::vector<float>> computeVariance() const;
    
    /// @brief Find cache entries whose distance exceeds the outlier threshold.
    /// @param threshold Standard-deviation multiplier.
    /// @return Primary keys, or an error if HNSW is inconsistent.
    /// @note May include pending encrypted writes.
    std::pair<Status, std::vector<std::string>> findOutliers(float threshold = 3.0f) const;

    // ===== Vector Quantization (Feature #7) =====
    
    /// Enable/disable product quantization for memory compression
    /// Must be called before adding vectors or after training
    Status enableQuantization(bool enable, int num_subquantizers = 8);
    
    /// Train quantizer with existing vectors or provided training set
    /// If training_vectors is empty, uses existing vectors from cache
    Status trainQuantizer(const std::vector<std::vector<float>>& training_vectors = {});
    
    /// Check if quantization is enabled and trained
    bool isQuantizationEnabled() const { return quantization_enabled_; }
    bool isQuantizerTrained() const;
    
    /// @brief Product quantization state and compression statistics.
    struct QuantizationStats {
        bool enabled = false;
        bool trained = false;
        int num_subquantizers = 0;
        float compression_ratio = 0.0f;
        size_t memory_usage_bytes = 0;
    };
    QuantizationStats getQuantizationStats() const;

    /// @brief Returns the index namespace (object name).
    const std::string& getObjectName() const { return objectName_; }
    /// @brief Returns the manager-bound tenant/collection identity when scoped.
    const std::optional<VectorNamespaceIdentity>& getNamespaceIdentity() const {
        return scoped_namespace_;
    }
    /// @brief Returns the vector dimension.
    int getDimension() const { return dim_; }
    /// @brief Returns the configured distance metric.
    Metric getMetric() const { return metric_; }
    /// @brief Returns the current efSearch parameter.
    int getEfSearch() const { return efSearch_; }
    /// @brief Returns the HNSW M parameter.
    int getM() const { return m_; }
    /// @brief Returns the HNSW efConstruction parameter.
    int getEfConstruction() const { return efConstruction_; }
    /// @brief Returns the number of vectors currently represented by this manager.
    /// @note This is synchronized with manager operations, but may include
    ///       buffered writes that have not committed, and is not reliable after
    ///       a reported HNSW or ANN batch publication error.
    /// @throws std::runtime_error if a cache publication failure invalidated this manager.
    size_t getVectorCount() const {
        std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
        if (cache_inconsistent_) {
            throw std::runtime_error("getVectorCount: vector cache is inconsistent");
        }
        if (useHnsw_ || ann_backend_ != nullptr) {
            return pkToId_.size();
        }
        return cache_.size();
    }
    /// @brief Returns true when the HNSW index is active.
    bool isHnswEnabled() const { return useHnsw_; }
    /// @brief Returns the configured on-disk save path.
    const std::string& getSavePath() const { return savePath_; }
    
    /// @brief Read one cached or stored vector by primary key.
    /// @param pk Primary key within the initialized index namespace.
    /// @return Vector, or nullopt if absent, invalid, unreadable, decryption
    ///         fails, or the cache, HNSW or ANN state is inconsistent.
    /// @note A storage point read does not populate the index or prove cache
    ///       completeness, transactional consistency, ownership, or a generation.
    ///       Raw storage writes and other managers may make cached values stale.
    std::optional<std::vector<float>> getVectorByPk(std::string_view pk) const;

    /// @brief Checked point read in the exact configured vector namespace.
    /// @param pk Primary key within the initialized legacy or scoped namespace.
    /// @return Status plus the vector; an OK/nullopt result is confirmed absence.
    /// @note Unlike `getVectorByPk()`, storage, decode, corruption, ownership and
    ///       inconsistent-state failures are distinguishable from absence.
    [[nodiscard]] std::pair<Status, std::optional<std::vector<float>>>
    readVectorByPk(std::string_view pk) const;
    /// @brief Checked point read from one exact caller-owned RocksDB snapshot.
    [[nodiscard]] std::pair<Status, std::optional<std::vector<float>>>
    readVectorByPk(const RocksDBWrapper::SnapshotHandle& snapshot,
                   std::string_view pk) const;

    /**
     * @brief List logical primary keys in this manager's exact namespace.
     * @return Keys from the exact configured legacy or scoped namespace, or an
     *         empty vector for uninitialized/inconsistent/scan-failed state.
     * @note Shared state is locked during discovery. Scoped keys are accepted
     *       only through strict TVOWN-v1 physical-key decoding; no inferred
     *       tenant/collection fallback is performed.
     */
    [[nodiscard]] std::vector<std::string> listPrimaryKeys() const;
    
    /// @brief Returns true when per-vector encryption is enabled.
    /// @throws std::runtime_error if config:vector is unreadable or invalid.
    /// @note An absent configuration or encryption_enabled setting is disabled.
    bool isVectorEncryptionEnabled() const;
    /// @brief Enables or disables per-vector encryption.
    /// @throws std::runtime_error if config:vector is unreadable, invalid, or
    ///         cannot be written, or if called by a scoped manager (global
    ///         encryption settings cannot be changed through that manager).
    /// @note Changing this setting does not migrate existing stored vectors.
    void setVectorEncryptionEnabled(bool enabled);
    /// @brief Returns the key ID used for vector encryption.
    const std::string& getVectorKeyId() const { return vectorKeyId_; }
    /// @brief Sets the key ID used for vector encryption.
    void setVectorKeyId(const std::string& keyId) { vectorKeyId_ = keyId; }
    
    /// @brief Returns true when HNSW index encryption is enabled.
    bool isHnswEncryptionEnabled() const;
    /// @brief Enables or disables HNSW index encryption.
    /// @throws std::runtime_error when called by a scoped manager; global HNSW
    ///         settings cannot be changed through a scoped manager.
    void setHnswEncryptionEnabled(bool enabled);
    /// @brief Returns the key ID used for HNSW index encryption.
    const std::string& getHnswKeyId() const { return hnswKeyId_; }
    /// @brief Sets the key ID used for HNSW index encryption.
    void setHnswKeyId(const std::string& keyId) { hnswKeyId_ = keyId; }
    
    /// @brief Returns the HNSW layer optimizer, or nullptr if not configured.
    HnswLayerOptimizer* getHnswOptimizer() const { return hnsw_optimizer_.get(); }
    
    /// @brief Commits pending encrypted direct writes.
    /// @throws std::runtime_error on commit failure; pending writes remain in
    ///         this live manager for retry. Cached vectors may already include
    ///         uncommitted writes. A destructor cannot retain pending writes.
    void flushEncryptedWrites() const;
    
    // ===== Rotary Embeddings Support =====
    
    /// Enable/disable rotary embeddings with configuration
    Status setRotaryEmbeddingConfig(const struct RotationConfig& config);

    /**
     * @brief Disable rotary embeddings for subsequent vector operations.
     *
     * Clears the active RoPE configuration and resets runtime counters. Calls
     * that require rotary embeddings will fail closed after this method returns.
     *
     * @return OK when RoPE was disabled, or an error when RoPE is already off.
     */
    Status disableRotaryEmbedding();
    
    /// Check if rotary embeddings are enabled
    bool isRotaryEmbeddingEnabled() const { return rotary_enabled_; }
    
    /// Get current rotary embedding configuration
    /// Returns nullopt if rotary embeddings are not enabled
    std::optional<struct RotationConfig> getRotaryEmbeddingConfig() const;

    struct RotaryEmbeddingStats {
        uint64_t total_rotated_entities = 0;
        uint64_t total_relational_rotations = 0;
        double avg_rotation_time_us = 0.0;
    };

    /// Get runtime RoPE stats. Returns nullopt when RoPE is disabled.
    std::optional<RotaryEmbeddingStats> getRotaryEmbeddingStats() const;
    
    /// @brief Adds an entity with automatic positional rotation applied to its embedding.
    /// @param e Entity whose vector field is indexed.
    /// @param vectorField Must be "embedding"; other names are rejected.
    /// @param position Position index used to compute the rotation angle.
    /// @return Status indicating success or failure.
    Status addEntityWithRotation(
        const BaseEntity& e,
        std::string_view vectorField,
        size_t position
    );
    
    /// @brief Adds an entity with relational rotation for Knowledge Graph edges.
    /// @param e Entity whose vector field is indexed.
    /// @param vectorField Must be "embedding"; other names are rejected.
    /// @param relation_type Relation type identifier used to compute the rotation.
    /// @return Status indicating success or failure.
    Status addEntityWithRelationalRotation(
        const BaseEntity& e,
        std::string_view vectorField,
        const std::string& relation_type
    );

    /**
     * @brief Runtime counters for rotary embedding operations.
     *
     * Incremented atomically by addEntityWithRotation (total_rotated_entities)
     * and addEntityWithRelationalRotation (relational_rotations).
     */
    struct RotaryStats {
        uint64_t total_rotated_entities{0};  ///< Cumulative positional-rotation adds
        uint64_t relational_rotations{0};    ///< Cumulative relational-rotation adds
    };

    /// Return a snapshot of the rotary embedding counters.
    RotaryStats getRotaryStats() const {
        return { rotary_positional_rotations_.load(std::memory_order_relaxed),
                 rotary_relational_rotations_.load(std::memory_order_relaxed) };
    }
    
    /**
     * @brief Search with positional rotation and no request deadline.
     * @param query Query vector, whose dimension must match the configured index.
     * @param k Maximum number of results.
     * @param query_position Position used to rotate the query before KNN retrieval.
     * @param whitelistPks Optional allow-list passed unchanged to KNN retrieval.
     * @return Search status and results; preserves the legacy unbounded behavior.
     */
    std::pair<Status, std::vector<Result>> searchWithRotation(
        const std::vector<float>& query,
        int k,
        size_t query_position,
        const std::vector<std::string>* whitelistPks = nullptr
    ) const;

    /**
     * @brief Search with positional rotation while observing request stop state.
     * @param query Query vector, whose dimension must match the configured index.
     * @param k Maximum number of results; existing legacy range behavior is retained.
     * @param query_position Position used to rotate the query before KNN retrieval.
     * @param whitelistPks Optional allow-list passed unchanged to KNN retrieval.
     * @param request Absolute deadline and cancellation state; not retained.
     * @param stop_reason Receives the stop cause, or None on completion; may be null.
     * @return Status and ranked results. A stopped request returns no partial results;
     *         ordinary index errors are returned through Status.
     * @note Rotation itself and synchronous ANN backend calls are checkpoint-only;
     *       request-aware KNN scans poll cooperatively. A stopped late result is discarded.
     */
    [[nodiscard]] std::pair<Status, std::vector<Result>> searchWithRotation(
        const std::vector<float>& query,
        int k,
        size_t query_position,
        const std::vector<std::string>* whitelistPks,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason
    ) const;

private:
    struct PublicationLifetime {
        std::mutex mutex;
        bool alive = true;
    };
    std::shared_ptr<PublicationLifetime> publication_lifetime_ =
        std::make_shared<PublicationLifetime>();
#ifdef THEMIS_TEST_BUILD
    std::array<size_t,
               static_cast<size_t>(TestTransactionStage::PublicationRegistration) + 1>
        pending_test_transaction_stage_faults_{};
    [[nodiscard]] bool consumeTestTransactionStageFault(
        TestTransactionStage stage);
#endif
    Status initScopedImpl(const VectorNamespaceIdentity& identity,
                          std::string_view objectName, int dim,
                          Metric metric, int M, int efConstruction, int efSearch,
                          const std::string& savePath,
                          const VectorGenerationContract& contract);

    RocksDBWrapper& db_;
    std::string objectName_;
    std::optional<VectorNamespaceIdentity> scoped_namespace_;
    std::unique_ptr<RocksDBWrapper::ScopedVectorWriteGuard> scoped_write_guard_;
    uint64_t scoped_generation_ = 0;
    uint64_t scoped_entry_count_ = 0;
    std::string scoped_content_sha256_;
    VectorGenerationContract scoped_generation_contract_;
    int dim_ = 0;
    Metric metric_ = Metric::COSINE;
    int efSearch_ = 64;
    int m_ = 16;
    int efConstruction_ = 200;
        std::string savePath_; // Verzeichnis für saveIndex/loadIndex
        bool autoSave_ = false; // Automatisches Speichern bei shutdown()
    
    // Phase 1: Vector encryption configuration
    std::string vectorKeyId_ = "vector_embeddings";  // Key ID for vector encryption
    
    // Phase 2: HNSW index encryption configuration
    std::string hnswKeyId_ = "hnsw_index";  // Key ID for HNSW index encryption

    // In-Memory Mapping PK <-> Label-ID (für HNSW) und Cache für Fallback
    mutable std::recursive_mutex index_state_mutex_;
    mutable std::unordered_map<std::string, size_t> pkToId_;
    mutable std::vector<std::string> idToPk_;
    mutable std::unordered_map<std::string, std::vector<float>> cache_; // für Fallback/Whitelist

    // Product Quantization (Feature #7)
    bool quantization_enabled_ = false;
    std::unique_ptr<ProductQuantizer> quantizer_;
    mutable std::unordered_map<std::string, std::vector<uint8_t>> quantized_cache_;  // PK -> codes

    // HNSWlib Index (wenn verfügbar)
#ifdef THEMIS_HNSW_ENABLED
    struct HnswDeleter { void operator()(void* /*p*/) const {} };
    // Wir verwenden Pointer-void, um hnswlib-Header-Dependency zu vermeiden, wenn nicht definiert
    void* hnswIndex_ = nullptr; // tatsächlich hnswlib::HierarchicalNSW<float>*
    void* hnswSpace_ = nullptr; // tatsächlich hnswlib::SpaceInterface<float>* (owned; freed with hnswIndex_)
    bool useHnsw_ = false;
#else
    bool useHnsw_ = false;
#endif
    // Protected by index_state_mutex_. Once publication may have partially
    // changed HNSW, searches must not use either it or a possibly partial cache.
    mutable bool hnsw_inconsistent_ = false;
    // Failed ANN batch publication or search can leave the backend incomplete.
    mutable bool ann_inconsistent_ = false;
    // A failed post-write publication may leave only part of the cache updated.
    bool cache_inconsistent_ = false;
    // Search is fail-closed while staged transactions can still publish.
    std::size_t pending_transaction_publications_ = 0;

    Status checkHnswReadable_() const;
    void publishHnswAdd_(const std::string& pk, const std::vector<float>& vector);
    void publishHnswRemove_(const std::string& pk);
    /// @brief Validates an incoming owner tuple against the stored or pending key.
    /// @note Caller must hold `index_state_mutex_`; this is an overwrite guard,
    ///       not authorization or a system-wide storage fence.
    /// @return Error for unreadable storage, malformed metadata, legacy adoption,
    ///         or any change to an existing owner tuple.
    [[nodiscard]] Status validateOwnershipWrite_(
        const BaseEntity& entity, std::string_view pk) const;
    Status validateAnnRemoval_(std::string_view pk) const;
    void publishAnnRemove_(const std::string& pk);
    void publishCommittedTransactionMutation_(
        std::string pk, std::optional<std::vector<float>> vector,
        std::optional<uint64_t> generation,
        std::optional<uint64_t> entryCount,
        std::optional<std::string> contentSha256) noexcept;
    void abortTransactionPublication_() noexcept;
    const std::string& hnswLabelPk_(size_t id) const;

    // Hilfsfunktionen
    static float l2(const std::vector<float>& a, const std::vector<float>& b);
    static float cosineOneMinus(const std::vector<float>& a, const std::vector<float>& b);
    static float dotProduct(const std::vector<float>& a, const std::vector<float>& b);
    static void normalizeL2(std::vector<float>& v);
    float distance(const std::vector<float>& a, const std::vector<float>& b, bool encryptVectors) const;

    // Storage Keys
    std::string makeObjectKey(std::string_view pk) const;
    [[nodiscard]] Status validateScopedEntity_(
        const BaseEntity& entity, std::string_view pk,
        std::optional<std::vector<float>>& vector) const;
    [[nodiscard]] Status rebuildScopedFromStorage_();
    std::pair<Status, std::optional<std::vector<float>>> readVectorByPk_(std::string_view pk) const;
    std::pair<Status, std::optional<std::vector<float>>> readVectorByPk_(
        const RocksDBWrapper::SnapshotHandle& snapshot,
        std::string_view pk) const;

    // Interne Suche
    std::vector<Result> bruteForceSearch_(const std::vector<float>& query, size_t k,
                                          bool encryptVectors,
                                          const std::vector<std::string>* whitelist,
                                          const ::themis::query::RequestContext* request = nullptr,
                                          ::themis::query::StopReason* stop_reason = nullptr,
                                          Status* error = nullptr) const;
    std::pair<Status, std::vector<Result>> searchKnnImpl_(
        const std::vector<float>& query,
        size_t k,
        const std::vector<std::string>* whitelist,
        const ::themis::query::RequestContext* request,
        ::themis::query::StopReason* stop_reason
    ) const;
    std::pair<Status, std::vector<Result>> searchKnnEvaluatedImpl_(
        const std::vector<float>& query,
        size_t k,
        const IExpressionEvaluator* evaluator,
        size_t candidateMultiplier,
        const std::vector<std::string>* whitelist,
        const ::themis::query::RequestContext* request,
        ::themis::query::StopReason* stop_reason
    ) const;

    // Encryption insert batching (Phase 1): reduce per-vector DB commit overhead
    mutable std::unique_ptr<RocksDBWrapper::WriteBatchWrapper> encBatch_;
    mutable size_t encBatchCount_ = 0;
    // Ownership metadata for encrypted writes not yet committed. Protected by
    // index_state_mutex_ and cleared only after their batch commits.
    mutable std::unordered_map<std::string, std::optional<std::string>>
        pendingVectorOwnership_;
    size_t encBatchSize_ = 256; // commit every N encrypted inserts
    [[nodiscard]] Status flushEncBatch() const;
    [[nodiscard]] Status readVectorEncryptionSetting(bool& enabled) const;
    
    // Phase 5: Safe HNSW resource cleanup (RAII safety fix)
    void releaseHnswResources_() noexcept;
    
    // Phase 1: Optional AuditLogger for knowledge graph protection
    std::shared_ptr<utils::AuditLogger> audit_logger_;
    std::string user_context_ = "system";  // Default user context
    
    // Phase 4: Optional ExpressionEvaluator for advanced filtering
    std::shared_ptr<IExpressionEvaluator> expression_evaluator_;
    
    // Phase 4: HNSW Layer Optimizer for vector index optimization
    std::unique_ptr<HnswLayerOptimizer> hnsw_optimizer_;
    
    // Rotary Embeddings support
    std::unique_ptr<RotaryEmbedding> rotary_embedding_;
    bool rotary_enabled_ = false;
    mutable std::atomic<uint64_t> rotary_positional_rotations_{0};
    mutable std::atomic<uint64_t> rotary_relational_rotations_{0};
    mutable std::atomic<uint64_t> rotary_query_rotations_{0};
    mutable std::atomic<uint64_t> rotary_total_rotation_time_us_{0};
    
    // Advanced Vector Index Integration (v1.5.0+)
    AdvancedIndexConfig advanced_config_;
    std::string advanced_configuration_error_;
    std::unique_ptr<class AdvancedVectorIndex> advanced_index_;
    mutable bool advanced_index_dirty_ = false;
    // Alternative ANN backends (ScaNN / DiskANN) – active when index_type is SCANN or DISKANN
    std::unique_ptr<index::IAnnIndex> ann_backend_;

    [[nodiscard]] Status rebuildAdvancedFaiss_();
    [[nodiscard]] Status publishAdvancedFaissAdd_(
        const std::string& pk, const std::vector<float>& vector);
    
    // Helper: Log audit event if logger is set
    void logAuditEvent_(const std::string& event_type, const std::string& resource,
                       const std::string& operation, size_t count = 0) const;
    
    // Helper: Load HNSW optimization configuration from YAML
    void loadHnswOptimizationConfig_();
};

} // namespace themis
