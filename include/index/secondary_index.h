/**
 * @file secondary_index.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "storage/rocksdb_wrapper.h"
#include "index/index_compression.h"
#include "index/secondary_index_metadata_cache.h"
#include "query/request_context.h"
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <functional>
#include <utility>
#include <unordered_set>
#include <unordered_map>
#include <atomic>
#include <cstdint>
#include <memory>

namespace themis {

class BaseEntity;
class IExpressionEvaluator;

// Forward declaration for spatial index integration
namespace index {
class SpatialIndexManager;
}

/// SecondaryIndexManager
/// - Gleichheitsbasierte Sekundärindizes pro Tabelle/Spalte(n)
/// - Single-Column Key-Schema: idx:table:column:value:PK
/// - Composite Key-Schema: idx:table:col1+col2:val1:val2:PK
/// - Atomare Pflege via RocksDB WriteBatch (Put/Delete + Index-Updates)
/// - Keine Exceptions im API: Status-Objekt mit klaren Fehlermeldungen
/// - Index schema creation/drop must be serialized externally with writes and
///   transactions using that schema. The borrowed DB must outlive this manager
///   and must not be moved or closed concurrently with manager operations.
class SecondaryIndexManager {
public:
    struct Status {
        enum class Outcome {
            Success,
            InProgress,
            Unsupported,
            Failure,
            Unavailable
        };

        bool ok = true;
        std::string message;
        Outcome outcome = Outcome::Success;
        /// Original typed storage error, when this status wraps a storage failure.
        std::optional<::themis::Error> storage_error;
        static Status OK() { return {}; }
        static Status Error(std::string msg) {
            return Status{false, std::move(msg), Outcome::Failure};
        }
        static Status StorageError(
            std::string operation, ::themis::Error storage_error) {
            const auto code = storage_error.code();
            const bool unavailable =
                code == errors::ErrorCode::ERR_STORAGE_NOT_OPEN ||
                code == errors::ErrorCode::ERR_STORAGE_IO_ERROR ||
                code == errors::ErrorCode::ERR_STORAGE_TIMEOUT ||
                code == errors::ErrorCode::ERR_STORAGE_BACKEND_ERROR;
            auto message = operation + ": storage failure: " +
                           storage_error.message();
            return Status{
                false,
                std::move(message),
                unavailable ? Outcome::Unavailable : Outcome::Failure,
                std::move(storage_error)};
        }
        static Status InProgress(std::string msg) {
            return Status{false, std::move(msg), Outcome::InProgress};
        }
        static Status Unsupported(std::string msg) {
            return Status{false, std::move(msg), Outcome::Unsupported};
        }
    };

    /// Index compression configuration (v1.7.0).
    struct Config {
        bool enable_compression = false;
        index::CompressionAlgorithm compression_algorithm = index::CompressionAlgorithm::NONE;
        int  compression_level  = 3; ///< Algorithm-specific level (e.g. 1–22 for ZSTD)
        size_t transactional_put_batch_size = 64; ///< Default chunk size for putBatch() transactions.

        // Fine-grained technique flags.  When enable_compression is true and
        // these flags are not explicitly set to false, all techniques are active.
        bool enable_prefix_compression = true;
        bool enable_delta_encoding     = true;
        bool enable_rle                = true;
        bool enable_dict_encoding      = true;
        bool enable_bloom_filter       = true;
    };

    explicit SecondaryIndexManager(RocksDBWrapper& db);
    explicit SecondaryIndexManager(RocksDBWrapper& db, const Config& config);

    /**
     * @brief Check whether this manager borrows the given wrapper instance.
     * @param db Wrapper to compare; it must remain alive during the call.
     * @return True only for the same wrapper object, not merely the same path.
     * @note This does not validate open state, database generation, or ownership.
     *       The borrowed wrapper must outlive the manager and must not be moved.
     */
    [[nodiscard]] bool isBoundTo(const RocksDBWrapper& db) const noexcept {
        return &db_ == &db;
    }
    
    // Phase 4: Set optional expression evaluator for advanced filtering
    void setExpressionEvaluator(std::shared_ptr<IExpressionEvaluator> evaluator);
    
    // Get expression evaluator
    std::shared_ptr<IExpressionEvaluator> getExpressionEvaluator() const;
    
    // Set optional spatial index manager for atomic geo index updates (Phase 2)
    void setSpatialIndexManager(index::SpatialIndexManager* spatial_mgr);
    
    // Get spatial index manager
    index::SpatialIndexManager* getSpatialIndexManager() const;

    /**
     * @brief Build and publish a single-column index from existing entities.
     * @param table Nonempty table name without ':'.
     * @param column Nonempty column name without ':'.
     * @param unique Reject duplicate indexed values when true.
     * @return InProgress on writer-gate contention; Error on invalid input,
     *         malformed entity, duplicate value, scan or write failure.
     *         Pre-commit errors discard the staged batch.
     *         An exact active recreation succeeds without mutation; a changed
     *         active definition is rejected before staging.
     * @note Concurrent secondary-index entity writes are excluded from the
     *       scan-to-atomic-publication interval by the RocksDB writer gate.
     */
    Status createIndex(std::string_view table, std::string_view column, bool unique = false);
    /**
     * @brief Build and publish a composite index from existing entities.
     * @param table Nonempty table name.
     * @param columns At least two valid, nonempty column names.
     * @param unique Reject duplicate indexed tuples when true.
     * @return InProgress on writer-gate contention; Error on invalid input,
     *         malformed entity, duplicate tuple, scan or write failure.
     *         Pre-commit errors discard the staged batch.
     *         An exact active recreation succeeds without mutation; changed
     *         columns, order or uniqueness are rejected.
     * @note Concurrent secondary-index entity writes are excluded from the
     *       scan-to-atomic-publication interval by the RocksDB writer gate.
     */
    Status createCompositeIndex(std::string_view table, const std::vector<std::string>& columns, bool unique = false);
    /// @brief Atomically removes regular-index entries, shadow entries, metadata, and state.
    /// @return Error on scan, staging, or commit failure; the committed index is then unchanged.
    Status dropIndex(std::string_view table, std::string_view column);
    /// @brief Atomically removes composite-index entries, shadow entries, metadata, and state.
    /// @return Error on scan, staging, or commit failure; the committed index is then unchanged.
    Status dropCompositeIndex(std::string_view table, const std::vector<std::string>& columns);
    bool hasIndex(std::string_view table, std::string_view column) const;
    bool hasCompositeIndex(std::string_view table, const std::vector<std::string>& columns) const;

    // Backward-compatibility: Unified IndexType for simple "createIndex(..., IndexType)"
    enum class IndexType { REGULAR, RANGE, SPARSE, GEO, TTL, FULLTEXT, PARTIAL };
    Status createIndex(std::string_view table, std::string_view column, IndexType type);

    // Partial (filtered) index: only indexes rows satisfying the given predicate.
    // Predicate syntax: "field = 'value'", "field > 123", "field IS NOT NULL", etc.
    // Key schema: pidx:<table>:<column>:<encoded_value>:<PK>
    /// Exact active recreations are idempotent; changed predicates or uniqueness are rejected.
    Status createPartialIndex(std::string_view table, std::string_view column,
                              std::string_view predicate, bool unique = false);
    /// @brief Atomically removes partial entries, shadow entries, metadata, and state.
    /// @return Error on scan, staging, or commit failure; the committed index is then unchanged.
    Status dropPartialIndex(std::string_view table, std::string_view column);
    bool hasPartialIndex(std::string_view table, std::string_view column) const;
    std::optional<std::string> getPartialIndexPredicate(std::string_view table,
                                                        std::string_view column) const;
    std::pair<Status, std::vector<std::string>> scanKeysEqualPartial(
        std::string_view table,
        std::string_view column,
        std::string_view value) const;

    /**
     * @brief Build a lexicographic range index from existing entities.
     * @param table Nonempty table name without ':'.
     * @param column Nonempty column name without ':'.
     * @return InProgress on writer-gate contention; Error on invalid input,
     *         malformed entity, scan or write failure. Pre-commit errors
     *         discard the staged batch.
     *         An exact active recreation succeeds without mutation; a changed
     *         active type or definition is rejected.
     * @note Concurrent secondary-index entity writes are excluded from the
     *       scan-to-atomic-publication interval by the RocksDB writer gate.
     */
    Status createRangeIndex(std::string_view table, std::string_view column);
    /// @brief Atomically removes legacy/v1 and shadow entries, metadata, and state.
    /// @return Error on scan, staging, or commit failure; the committed index is then unchanged.
    Status dropRangeIndex(std::string_view table, std::string_view column);
    bool hasRangeIndex(std::string_view table, std::string_view column) const;

    /**
     * @brief Build a sparse index, omitting null or missing values.
     * @param table Nonempty table name without ':'.
     * @param column Nonempty column name without ':'.
     * @param unique Reject duplicate indexed values when true.
     * @return InProgress on writer-gate contention; Error on invalid input,
     *         malformed entity, duplicate value, scan or write failure.
     *         Pre-commit errors discard the staged batch.
     *         An exact active recreation succeeds without mutation; changed
     *         type or uniqueness is rejected.
     * @note Concurrent secondary-index entity writes are excluded from the
     *       scan-to-atomic-publication interval by the RocksDB writer gate.
     */
    Status createSparseIndex(std::string_view table, std::string_view column, bool unique = false);
    /// @brief Atomically removes sparse entries, shadow entries, metadata, and state.
    /// @return Error on scan, staging, or commit failure; the committed index is then unchanged.
    Status dropSparseIndex(std::string_view table, std::string_view column);
    bool hasSparseIndex(std::string_view table, std::string_view column) const;

    /// Exact active recreations are idempotent; changed definitions are rejected.
    /// The writer gate is held through check and publication.
    // Geo-Index: GeoJSON-Punkt-Speicherung mit Bounding-Box und Radius-Queries
    // Erwartet Felder: "lat" (double) und "lon" (double) oder GeoJSON "geometry"
    Status createGeoIndex(std::string_view table, std::string_view column);
    Status dropGeoIndex(std::string_view table, std::string_view column);
    bool hasGeoIndex(std::string_view table, std::string_view column) const;

    /// Exact active recreations are idempotent; changed TTL values are rejected.
    /// The writer gate is held through check and publication.
    // TTL-Index: Time-To-Live für automatisches Löschen nach Ablauf
    // ttl_seconds: Lebensdauer in Sekunden
    Status createTTLIndex(std::string_view table, std::string_view column, int64_t ttl_seconds);
    Status dropTTLIndex(std::string_view table, std::string_view column);
    bool hasTTLIndex(std::string_view table, std::string_view column) const;
    
    // TTL-Cleanup: Löscht abgelaufene Entities (periodisch aufrufen)
    std::pair<Status, size_t> cleanupExpiredEntities(std::string_view table, std::string_view column);

    // Fulltext-Index: Inverted Index für Textsuche
    struct FulltextConfig {
        bool stemming_enabled = false;
        std::string language = "none"; // "en", "de", "none"
        bool stopwords_enabled = false; // remove stopwords during tokenization
        std::vector<std::string> stopwords; // optional custom stopword list (lowercase)
        bool normalize_umlauts = false; // de: ä->a, ö->o, ü->u, ß->ss
    };
    
    /// Exact active recreations are idempotent; changed full-text configuration is rejected.
    // Overload: use default FulltextConfig
    Status createFulltextIndex(std::string_view table, std::string_view column);
    Status createFulltextIndex(std::string_view table, std::string_view column, const FulltextConfig& config);
    /// @brief Atomically removes postings, scoring, document lengths, shadow keys, metadata, and state.
    /// @return Error on scan, staging, or commit failure; the committed index is then unchanged.
    /// @note Existing full-text key namespaces and standalone InvertedIndex ownership stay unchanged.
    Status dropFulltextIndex(std::string_view table, std::string_view column);
    bool hasFulltextIndex(std::string_view table, std::string_view column) const;
    
    // Get fulltext index configuration
    std::optional<FulltextConfig> getFulltextConfig(std::string_view table, std::string_view column) const;
    
    // Fulltext-Suche: AND-Logik für alle Tokens (deprecated: use scanFulltextWithScores)
    std::pair<Status, std::vector<std::string>> scanFulltext(
        std::string_view table,
        std::string_view column,
        std::string_view query,
        size_t limit = 1000
    ) const;
    
    // Fulltext-Suche mit BM25-Scores
    struct FulltextResult {
        std::string pk;
        double score;
    };
    /**
     * @brief Searches an indexed field with BM25 scoring and cooperative request stops.
     * @param table Indexed table name.
     * @param column Indexed text column name.
     * @param query Text to tokenize and match; all resulting tokens are required.
     * @param limit Maximum number of scored results to return.
     * @param request Deadline/cancellation source polled throughout retrieval loops.
     * @param stop_reason Receives the observed stop cause; reset to None on entry.
     * @return Status and top-scored matches, or an error with no matches when stopped
     *         or when the index/query operation fails.
     * @note A stop is cooperative; synchronous storage reads and result sorting are
     *       not interrupted while in progress. Existing overload remains unbounded.
     */
    std::pair<Status, std::vector<FulltextResult>> scanFulltextWithScores(
        std::string_view table,
        std::string_view column,
        std::string_view query,
        size_t limit,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;
    std::pair<Status, std::vector<FulltextResult>> scanFulltextWithScores(
        std::string_view table,
        std::string_view column,
        std::string_view query,
        size_t limit = 1000
    ) const;

    // Phrase search: exact phrase matching with position awareness
    std::pair<Status, std::vector<FulltextResult>> scanFulltextPhrase(
        std::string_view table,
        std::string_view column,
        std::string_view phrase,
        size_t limit = 1000
    ) const;

    // Fuzzy search: Levenshtein distance-based similarity matching
    std::pair<Status, std::vector<FulltextResult>> scanFulltextFuzzy(
        std::string_view table,
        std::string_view column,
        std::string_view query,
        int maxDistance = 2,  // Maximum Levenshtein distance
        size_t limit = 1000
    ) const;

    /**
     * @brief Scans geo entries inside a bounding box.
     * @return Error status and no keys on iterator failure or malformed keys.
     */
    std::pair<Status, std::vector<std::string>> scanGeoBox(
        std::string_view table,
        std::string_view column,
        double minLat, double maxLat,
        double minLon, double maxLon,
        size_t limit = 1000
    ) const;

    /**
     * @brief Scans geo entries inside a radius.
     * @return Error status and no keys on iterator failure or malformed keys.
     */
    std::pair<Status, std::vector<std::string>> scanGeoRadius(
        std::string_view table,
        std::string_view column,
        double centerLat, double centerLon,
        double radiusKm,
        size_t limit = 1000
    ) const;

    // Range-Scan: [lower, upper] je nach Inclusives; leeres optional = ungebunden
    std::pair<Status, std::vector<std::string>> scanKeysRange(
        std::string_view table,
        std::string_view column,
        const std::optional<std::string>& lower,
        const std::optional<std::string>& upper,
        bool includeLower,
        bool includeUpper,
        size_t limit = 1000,
        bool reversed = false
    ) const;
    /**
     * @brief Scans a range index while cooperatively observing request stops.
     * @param table Indexed table name.
     * @param column Indexed column name.
     * @param lower Optional lower bound.
     * @param upper Optional upper bound.
     * @param includeLower Whether to include the lower bound.
     * @param includeUpper Whether to include the upper bound.
     * @param limit Maximum number of keys returned.
     * @param reversed Whether to return keys in reverse order.
     * @param request Deadline and cancellation state polled during index iteration.
     * @param stop_reason Receives the stop cause, or None when the scan completes.
     * @return Status and keys; on cancellation or deadline expiry, returns an error
     *         and no partial keys. Backend iterator failures preserve their typed
     *         storage error and likewise return no partial keys.
     * @note Existing overload remains available for unbounded scans.
     */
    std::pair<Status, std::vector<std::string>> scanKeysRange(
        std::string_view table,
        std::string_view column,
        const std::optional<std::string>& lower,
        const std::optional<std::string>& upper,
        bool includeLower,
        bool includeUpper,
        size_t limit,
        bool reversed,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;

    // Range-Scan mit Cursor-Anker (value, pk) für effiziente Pagination über ORDER BY
    // Wenn anchor gesetzt ist, startet der Scan strikt nach (ascending) bzw. strikt vor (descending)
    // dem angegebenen (value, pk) innerhalb der gegebenen Bounds.
    /**
     * @brief Scans a range index from a strict value-and-primary-key cursor.
     * @param table Indexed table name; must not be empty.
     * @param column Indexed column name; must have a range index.
     * @param lowerValue Optional lower bound for indexed values.
     * @param upperValue Optional upper bound for indexed values.
     * @param includeLowerValue Whether the lower bound is inclusive.
     * @param includeUpperValue Whether the upper bound is inclusive.
     * @param limit Maximum number of primary keys to return.
     * @param reversed Whether to scan in descending order.
     * @param anchor Optional (value, primary key) cursor; results start strictly
     *        after it in ascending order or strictly before it in descending order.
     * @return Status and primary keys; an invalid table, column, or missing index
     *         returns an error with no keys. Iterator failures preserve their
     *         typed storage error and discard keys accumulated before failure.
     *         An absent anchor starts at the bounds.
     */
    std::pair<Status, std::vector<std::string>> scanKeysRangeAnchored(
        std::string_view table,
        std::string_view column,
        const std::optional<std::string>& lowerValue,
        const std::optional<std::string>& upperValue,
        bool includeLowerValue,
        bool includeUpperValue,
        size_t limit,
        bool reversed,
        const std::optional<std::pair<std::string, std::string>>& anchor
    ) const;

    // Datenpflege (atomar, inkl. Indizes)
    Status put(std::string_view table, const BaseEntity& entity);
    Status erase(std::string_view table, std::string_view pk);

    // v1.3.4+: Batch Insert API - reduces commit overhead by batching inserts into configurable transaction chunks.
    Status putBatch(std::string_view table, const std::vector<BaseEntity>& entities);
    Status putBatch(std::string_view table, const std::vector<BaseEntity>& entities, size_t transaction_batch_size);
    void setTransactionalPutBatchSize(size_t batch_size);
    size_t getTransactionalPutBatchSize() const { return transactional_put_batch_size_; }

    // Varianten für Transaktionen: nutzen bestehende WriteBatch
    /**
     * @brief Adds or updates an entity using a caller-owned write batch.
     * @param table Table containing the entity.
     * @param entity Entity to write and index.
     * @param batch Batch that receives the data and index mutations; the caller
     *        controls when that batch is committed. It must belong to this manager's DB.
     * @return Success status, or an error when the entity or its indexes cannot be written.
     *         A foreign batch is rejected before this call stages any mutation.
     * @note Other errors may follow staged writes; roll back rather than commit.
     */
    Status put(std::string_view table, const BaseEntity& entity, RocksDBWrapper::WriteBatchWrapper& batch);

    /**
     * @brief Removes an entity using a caller-owned write batch.
     * @param table Table containing the entity.
     * @param pk Primary key of the entity to remove.
     * @param batch Batch that receives the data and index mutations; the caller
     *        controls when that batch is committed. It must belong to this manager's DB.
     * @return Success status, or an error when the entity or its indexes cannot be removed.
     *         A foreign batch is rejected before this call stages any mutation.
     * @note Other errors may follow staged writes; roll back rather than commit.
     */
    Status erase(std::string_view table, std::string_view pk, RocksDBWrapper::WriteBatchWrapper& batch);
    
    // MVCC Transaction variants
    /**
     * @brief Adds or updates an entity within a caller-owned MVCC transaction.
     * @param table Table containing the entity.
     * @param entity Entity to write and index.
     * @param txn Transaction that receives the data and index mutations; the caller
     *        controls commit or rollback. It must belong to this manager's DB.
     * @return Success status, or an error when the entity or its indexes cannot be written.
     *         A structurally malformed preimage is rejected before the entity write.
     *         A foreign transaction is rejected before this call stages any mutation.
     * @note Other errors may follow earlier staged writes; roll back rather than commit.
     */
    Status put(std::string_view table, const BaseEntity& entity, RocksDBWrapper::TransactionWrapper& txn);
    /**
     * @brief Stage an entity with a pre-serialized value in an MVCC transaction.
     * @param table Table name.
     * @param entity Entity used for index extraction.
     * @param serialized Pre-serialized entity bytes matching @p entity.
     * @param txn Active transaction owned by the caller's database.
     * @return Success or a storage/index failure without committing @p txn.
     */
    Status put(
        std::string_view table,
        const BaseEntity& entity,
        const std::vector<uint8_t>& serialized,
        RocksDBWrapper::TransactionWrapper& txn);

    /**
     * @brief Stage an entity using a pre-read preimage from the same transaction.
     * @param table Table name.
     * @param entity Entity used for index extraction.
     * @param serialized Pre-serialized entity bytes matching @p entity.
     * @param preimage Current relational value read through @p txn, or nullopt
     *        when absent.
     * @param txn Active caller-owned MVCC transaction.
     * @return Success or a storage/index failure without committing @p txn.
     * @note The preimage must come from the same transaction and isolation
     *       snapshot. It is validated before staging the new entity.
     */
    Status put(
        std::string_view table,
        const BaseEntity& entity,
        const std::vector<uint8_t>& serialized,
        const std::optional<std::vector<uint8_t>>& preimage,
        RocksDBWrapper::TransactionWrapper& txn);

    /**
     * @brief Removes an entity within a caller-owned MVCC transaction.
     * @param table Table containing the entity.
     * @param pk Primary key of the entity to remove.
     * @param txn Transaction that receives the data and index mutations; the caller
     *        controls commit or rollback. It must belong to this manager's DB.
     * @return Success status, or an error when the entity or its indexes cannot be removed.
     *         A structurally malformed preimage is rejected before deletion.
     *         A foreign transaction is rejected before this call stages any mutation.
     * @note Other errors may follow earlier staged writes; roll back rather than commit.
     */
    Status erase(std::string_view table, std::string_view pk, RocksDBWrapper::TransactionWrapper& txn);

    // Abfragen über Index = Gleichheit
    // Liefert primäre Schlüssel
    /**
     * @brief Finds primary keys whose indexed column equals a value.
     * @param table Indexed table name.
     * @param column Indexed column name.
     * @param value Exact value to match.
     * @return Status and matching primary keys, or an error when the equality index
     *         is unavailable or the scan fails.
     */
    std::pair<Status, std::vector<std::string>> scanKeysEqual(
        std::string_view table,
        std::string_view column,
        std::string_view value
    ) const;
    /**
     * @brief Finds equality-index keys in the committed state plus an open
     *        caller-owned transaction's staged puts and deletes.
     */
    std::pair<Status, std::vector<std::string>> scanKeysEqual(
        std::string_view table,
        std::string_view column,
        std::string_view value,
        RocksDBWrapper::TransactionWrapper& txn
    ) const;
    /**
     * @brief Scans an equality index while cooperatively observing request stops.
     * @param table Indexed table name.
     * @param column Indexed column name.
     * @param value Value to match.
     * @param request Deadline and cancellation state polled during index iteration.
     * @param stop_reason Receives the stop cause, or None when the scan completes.
     * @return Status and matching primary keys; on cancellation or deadline expiry,
     *         returns an error and no partial keys.
     * @note Existing overload remains available for unbounded scans.
     */
    std::pair<Status, std::vector<std::string>> scanKeysEqual(
        std::string_view table,
        std::string_view column,
        std::string_view value,
        const ::themis::query::RequestContext& request,
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;
    
    // Composite index scan: alle Spalten müssen exakt matchen
    /**
     * @brief Finds primary keys matching every value in a composite index.
     * @param table Indexed table name.
     * @param columns Composite-index columns in index order.
     * @param values Values corresponding to @p columns; both lists must have equal size.
     * @return Status and matching primary keys, or an error when the lists differ
     *         or the requested composite index is unavailable.
     */
    std::pair<Status, std::vector<std::string>> scanKeysEqualComposite(
        std::string_view table,
        const std::vector<std::string>& columns,
        const std::vector<std::string>& values
    ) const;

    // Liefert komplett deserialisierte Entities
    std::pair<Status, std::vector<BaseEntity>> scanEntitiesEqual(
        std::string_view table,
        std::string_view column,
        std::string_view value
    ) const;
    /**
     * @brief Reads entities matching an equality index through an open
     *        transaction, including its staged index and entity state.
     */
    std::pair<Status, std::vector<BaseEntity>> scanEntitiesEqual(
        std::string_view table,
        std::string_view column,
        std::string_view value,
        RocksDBWrapper::TransactionWrapper& txn
    ) const;
    
    std::pair<Status, std::vector<BaseEntity>> scanEntitiesEqualComposite(
        std::string_view table,
        const std::vector<std::string>& columns,
        const std::vector<std::string>& values
    ) const;

    // Schätzung der Trefferanzahl (nur Zählen bis maxProbe; capped=true wenn abgeschnitten)
    size_t estimateCountEqual(
        std::string_view table,
        std::string_view column,
        std::string_view value,
        size_t maxProbe = 1000,
        bool* capped = nullptr
    ) const;
    
    size_t estimateCountEqualComposite(
        std::string_view table,
        const std::vector<std::string>& columns,
        const std::vector<std::string>& values,
        size_t maxProbe = 1000,
        bool* capped = nullptr
    ) const;

    // Utility: Geohash-Encoding (Lat/Lon -> Morton-Code mit konfigurierbarer Precision)
    static std::string encodeGeohash(double lat, double lon, int precision = 12);
    static std::pair<double, double> decodeGeohash(std::string_view geohash);
    
    // Utility: Haversine-Distanz in Kilometern
    static double haversineDistance(double lat1, double lon1, double lat2, double lon2);
    
    // Utility: Fulltext-Tokenizer (Whitespace + Lowercase)
    static std::vector<std::string> tokenize(std::string_view text);
    
    // Utility: Fulltext-Tokenizer mit Stemming (Whitespace + Lowercase + Stem)
    static std::vector<std::string> tokenize(std::string_view text, const FulltextConfig& config);

    // Index-Statistiken und Wartung
    struct IndexStats {
        std::string type;              // "regular", "composite", "range", "sparse", "geo", "ttl", "fulltext", "partial"
        std::string table = {};
        std::string column;            // oder col1+col2+... für Composite
        size_t entry_count = 0;        // Anzahl Index-Einträge
        size_t estimated_size_bytes = 0; // Geschätzte Größe (Keys + Values)
        bool unique = false;           // Unique-Constraint
        std::string additional_info;   // Typ-spezifische Infos
    };
    
    // Liefert Statistiken für einen bestimmten Index (erkennt Typ automatisch)
    IndexStats getIndexStats(std::string_view table, std::string_view column) const;
    
    // Liefert Statistiken für alle Indizes einer Tabelle
    std::vector<IndexStats> getAllIndexStats(const std::string& table);
    
    // Rebuild eines Index (nützlich bei Inkonsistenzen).
    // Failure/cancellation preserves the published generation; retry safely
    // removes incomplete shadow state.
    Status rebuildIndex(
        const std::string& table, const std::string& column);
    // Rebuild mit Fortschritts-Callback: progress(done,total) -> true=weiter, false=abbrechen
    Status rebuildIndex(
        const std::string& table, const std::string& column,
        std::function<bool(size_t,size_t)> progress);

    // Online-Rebuild mit minimalem Lese-Impact:
    // Baut den Index in einem Shadow-Prefix auf, während der Live-Index für Reads verfügbar
    // bleibt. Am Ende wird in einem einzigen WriteBatch atomar auf den Live-Prefix umgeschaltet.
    // Der komplette Entity-Snapshot wird validiert; Les-/Schreib-/Parsefehler und Abbruch
    // verhindern die Veröffentlichung und lassen den Live-Index unverändert.
    // throttle_us: Mikrosekunden Pause alle 100 Entities (0 = kein Throttling)
    // progress: optionaler Callback progress(done,total) -> true=weiter, false=abbrechen
    Status rebuildIndexOnline(
        const std::string& table, const std::string& column,
        uint32_t throttle_us = 0,
        std::function<bool(size_t,size_t)> progress = nullptr);
    
    // Rebuild aller Indizes einer Tabelle
    void reindexTable(const std::string& table);

    // Metriken für Rebuild-Operationen
    struct RebuildMetrics {
        std::atomic<uint64_t> rebuild_count{0};           // Anzahl durchgeführter Rebuilds
        std::atomic<uint64_t> rebuild_duration_ms{0};     // Gesamtdauer aller Rebuilds in ms
        std::atomic<uint64_t> rebuild_entities_processed{0}; // Anzahl verarbeiteter Entities
        std::atomic<uint64_t> online_rebuild_count{0};    // Anzahl durchgeführter Online-Rebuilds
    };
    
    // Query-Metriken (Prometheus): Zählwerte für Cursor/Range-Scans
    struct QueryMetrics {
        std::atomic<uint64_t> cursor_anchor_hits_total{0};   // Anzahl Cursor-Anker-Verwendungen (ORDER BY Pagination)
        std::atomic<uint64_t> range_scan_steps_total{0};     // Anzahl besuchter Indexeinträge bei Range-Scans
    };
    
    RebuildMetrics& getRebuildMetrics() { return rebuild_metrics_; }
    const RebuildMetrics& getRebuildMetrics() const { return rebuild_metrics_; }
    QueryMetrics& getQueryMetrics() { return query_metrics_; }
    const QueryMetrics& getQueryMetrics() const { return query_metrics_; }

    // Index compression (v1.7.0)
    const Config& getCompressionConfig() const { return compression_config_; }
    index::IndexCompressionCodec& getCompressionCodec() { return *compression_codec_; }
    const index::IndexCompressionCodec& getCompressionCodec() const { return *compression_codec_; }
    bool isCompressionEnabled() const { return compression_config_.enable_compression; }

private:
    RocksDBWrapper& db_;
    RebuildMetrics rebuild_metrics_;
    mutable QueryMetrics query_metrics_;
    
    // Phase 4: Optional ExpressionEvaluator for advanced filtering
    std::shared_ptr<IExpressionEvaluator> expression_evaluator_;
    
    // Phase 2: Optional SpatialIndexManager for atomic geo index updates
    index::SpatialIndexManager* spatial_index_mgr_ = nullptr;

    // Index compression (v1.7.0)
    Config compression_config_;
    std::unique_ptr<index::IndexCompressionCodec> compression_codec_;
    size_t transactional_put_batch_size_ = 64;

    // Meta-Key für vorhandene Indizes: idxmeta:<table>:<column>
    // Composite: idxmeta:<table>:col1+col2+col3
    // Meta-Value: "unique" oder "" (leer = nicht-unique)
    static std::string makeIndexMetaKey(std::string_view table, std::string_view column);
    static std::string makeCompositeIndexMetaKey(std::string_view table, const std::vector<std::string>& columns);

    // Range-Index-Metadaten: ridxmeta:<table>:<column>
    static std::string makeRangeIndexMetaKey(std::string_view table, std::string_view column);
    // Range-Index-Lifecycle: ridxstate:<table>:<column> -> active|rebuilding|invalid
    static std::string makeRangeIndexStateKey(std::string_view table, std::string_view column);

    // Sparse-Index-Metadaten: sidxmeta:<table>:<column>
    static std::string makeSparseIndexMetaKey(std::string_view table, std::string_view column);

    // Geo-Index-Metadaten: gidxmeta:<table>:<column>
    static std::string makeGeoIndexMetaKey(std::string_view table, std::string_view column);
    
    // TTL-Index-Metadaten: ttlidxmeta:<table>:<column> -> Value: TTL-Sekunden als String
    static std::string makeTTLIndexMetaKey(std::string_view table, std::string_view column);
    
    // Fulltext-Index-Metadaten: ftidxmeta:<table>:<column>
    static std::string makeFulltextIndexMetaKey(std::string_view table, std::string_view column);
    
    // Index-Key-Builder
    // Single: idx:table:column:value:PK
    // Composite: idx:table:col1+col2:val1:val2:PK
    static std::string makeIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk);
    static std::string makeCompositeIndexKey(std::string_view table, const std::vector<std::string>& columns, const std::vector<std::string>& values, std::string_view pk);
    static std::string makeCompositeIndexPrefix(std::string_view table, const std::vector<std::string>& columns, const std::vector<std::string>& values);

    // Unique-Index sentinel key used for GetForUpdate locking (Concurrent-Unique-Lücke fix).
    // Single-column: "uidx:table:col:encodedVal"
    // Composite:     "uidx:table:col1+col2:encVal1:encVal2"
    static std::string makeUniqueSentinelKey_(std::string_view table, std::string_view col, std::string_view encodedVal);
    static std::string makeCompositeUniqueSentinelKey_(std::string_view table, const std::vector<std::string>& columns, const std::vector<std::string>& values);

    // Range-Index-Key-Builder: ridx:v1:table:column:encodedValue:PK
    // and the matching unbound/value prefix.
    static std::string makeRangeIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk);
    static std::string makeRangeIndexPrefix(std::string_view table, std::string_view column, std::string_view valuePrefix);

    // Sparse-Index-Key-Builder: sidx:table:column:value:PK (wie idx, aber NULL-Werte werden übersprungen)
    static std::string makeSparseIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk);

    // Geo-Index-Key-Builder: gidx:table:column:geohash:PK
    // Geohash: Z-Order-Curve (Morton-Code) für räumliche Lokalität
    static std::string makeGeoIndexKey(std::string_view table, std::string_view column, std::string_view geohash, std::string_view pk);
    static std::string makeGeoIndexPrefix(std::string_view table, std::string_view column, std::string_view geohashPrefix);

    // TTL-Index-Key-Builder: ttlidx:table:column:timestamp:PK
    // timestamp: Unix-Timestamp (Sekunden) als Expire-Time
    static std::string makeTTLIndexKey(std::string_view table, std::string_view column, int64_t expireTimestamp, std::string_view pk);
    static std::string makeTTLIndexPrefix(std::string_view table, std::string_view column);
    
    // Fulltext-Index-Key-Builder: ftidx:table:column:token:PK
    // token: Einzelnes Wort aus tokenisiertem Text (lowercase)
    static std::string makeFulltextIndexKey(std::string_view table, std::string_view column, std::string_view token, std::string_view pk);
    static std::string makeFulltextIndexPrefix(std::string_view table, std::string_view column, std::string_view token);
    // Fulltext Zusatz-Schlüssel für Scoring
    static std::string makeFulltextTFKey(std::string_view table, std::string_view column, std::string_view token, std::string_view pk); // fttf:table:column:token:PK
    static std::string makeFulltextDocLenKey(std::string_view table, std::string_view column, std::string_view pk); // ftdlen:table:column:PK
    static std::string makeFulltextDocLenPrefix(std::string_view table, std::string_view column); // ftdlen:table:column:

    // Partial-Index-Metadaten: pidxmeta:<table>:<column> -> predicate[|unique]
    static std::string makePartialIndexMetaKey(std::string_view table, std::string_view column);
    // Partial-Index-Key-Builder: pidx:<table>:<column>:<encoded_value>:<PK>
    static std::string makePartialIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk);
    static std::string makePartialIndexPrefix(std::string_view table, std::string_view column, std::string_view valuePrefix = {});

    // Prüft ob Index unique ist
    bool isUniqueIndex_(std::string_view table, std::string_view column) const;
    bool isUniqueCompositeIndex_(std::string_view table, const std::vector<std::string>& columns) const;
    bool isSparseIndexUnique_(std::string_view table, std::string_view column) const;
    bool isPartialIndexUnique_(std::string_view table, std::string_view column) const;

    // Evaluates a partial index predicate string against an entity.
    // Returns true if the entity satisfies the predicate (should be indexed).
    static bool evaluatePartialPredicate_(const BaseEntity& entity, const std::string& predicate);

    // Sichere Kodierung für Key-Komponenten (':' und '%' werden percent-encodiert)
    static std::string encodeKeyComponent(std::string_view raw);

    // Hilfsfunktionen
    Status updateIndexesForPut_(std::string_view table,
                                std::string_view pk,
                                const BaseEntity& newEntity,
                                RocksDBWrapper::WriteBatchWrapper& batch);
    Status updateIndexesForDelete_(std::string_view table,
                                   std::string_view pk,
                                   const BaseEntity* oldEntityOpt,
                                   RocksDBWrapper::WriteBatchWrapper& batch);
    [[nodiscard]] Result<bool> hasVisibleUniqueConflict_(
        std::string_view prefix,
        std::string_view pk,
        RocksDBWrapper::WriteBatchWrapper& batch) const;
    
    // MVCC Transaction Varianten
    Status updateIndexesForPut_(std::string_view table,
                                std::string_view pk,
                                const BaseEntity& newEntity,
                                RocksDBWrapper::TransactionWrapper& txn);
    Status updateIndexesForDelete_(std::string_view table,
                                   std::string_view pk,
                                   const BaseEntity* oldEntityOpt,
                                   RocksDBWrapper::TransactionWrapper& txn);
    [[nodiscard]] Result<bool> hasVisibleUniqueConflict_(
        std::string_view prefix,
        std::string_view pk,
        RocksDBWrapper::TransactionWrapper& txn) const;
    std::pair<Status, std::vector<std::string>> scanKeysEqualVisible_(
        std::string_view table,
        std::string_view column,
        std::string_view value,
        RocksDBWrapper::TransactionWrapper& transaction,
        const std::unordered_map<
            std::string,
            std::optional<std::vector<uint8_t>>>& staged_values) const;
    
    Result<std::unordered_set<std::string>>
    loadIndexedColumns_(std::string_view table) const;
    Result<std::unordered_set<std::string>>
    loadRangeIndexedColumns_(std::string_view table) const;
    Result<std::unordered_set<std::string>>
    loadSparseIndexedColumns_(std::string_view table) const;
    Result<std::unordered_set<std::string>>
    loadGeoIndexedColumns_(std::string_view table) const;
    Result<std::unordered_set<std::string>>
    loadTTLIndexedColumns_(std::string_view table) const;
    Result<std::unordered_set<std::string>>
    loadFulltextIndexedColumns_(std::string_view table) const;
    Result<std::unordered_map<std::string, std::string>>
    loadPartialIndexedColumns_(std::string_view table) const;
    Result<SecondaryIndexMetadataCache::IndexMetadata>
    loadValidatedMetadata_(std::string_view table) const;
    Result<SecondaryIndexMetadataCache::IndexMetadata>
    validatedMetadata_(std::string_view table) const;
    
    // TTL-Helpers
    int64_t getTTLSeconds_(std::string_view table, std::string_view column) const;
    
    // Fulltext-Helpers: BM25 Score Computation (internal)
    std::pair<Status, std::vector<FulltextResult>> computeBM25Scores_(
        std::string_view table,
        std::string_view column,
        std::string_view query,
        size_t limit,
        const ::themis::query::RequestContext& request = {},
        ::themis::query::StopReason* stop_reason = nullptr
    ) const;
    
    // Prüft ob Feld-Wert NULL/leer ist (für Sparse-Index)
    static bool isNullOrEmpty_(const std::optional<std::string>& value);
};

} // namespace themis
