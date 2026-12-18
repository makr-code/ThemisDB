/**
 * @file schema_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <deque>
#include <optional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <chrono>
#include <nlohmann/json.hpp>

namespace themis {

// Forward declarations
class RocksDBWrapper;
class SecondaryIndexManager;
class Changefeed;

using json = nlohmann::json;

/// Configuration for adaptive TTL based on table mutation rate.
///
/// Used with SchemaManager::enableAdaptiveTTL().
/// When adaptive TTL is enabled, the effective cache TTL is computed as:
///   effective_ttl = clamp(base_ttl / (1 + scale_factor * rate), min_ttl, max_ttl)
/// where rate = mutations per second observed within the measurement window.
struct AdaptiveTTLConfig {
    std::chrono::seconds min_ttl{5};    ///< Minimum TTL used when mutation rate is very high
    std::chrono::seconds max_ttl{300};  ///< Maximum TTL used when mutation rate is zero
    std::chrono::seconds window{60};    ///< Sliding window for mutation rate measurement
    double scale_factor{1.0};           ///< Sensitivity: higher → TTL shrinks faster with rate
};

/// SchemaManager - Database Self-Awareness and Schema Discovery
///
/// Provides comprehensive schema introspection capabilities enabling ThemisDB
/// to understand its own structure and answer questions about stored data.
///
/// Features:
/// - Automatic table/collection discovery via RocksDB key scanning
/// - Property type detection from stored entities
/// - Index metadata collection from SecondaryIndexManager
/// - Relationship discovery (graph edges)
/// - Thread-safe caching with configurable TTL (default 60s)
/// - JSON export for REST API and MCP integration
///
/// Architecture:
///   SchemaManager
///   ├─→ RocksDB Key Scanning (table discovery)
///   ├─→ BaseEntity Parsing (property types)
///   └─→ SecondaryIndexManager (index metadata)
///
/// Thread-Safety:
/// - Uses std::shared_mutex for read-heavy cache access
/// - Multiple concurrent readers, single writer
/// - Cache reads, refreshes and schema mutations are synchronized
/// - TTL reconfiguration and adaptive-TTL operations are thread-safe
///
/// Performance:
/// - Discovery time: <100ms for typical schemas (tested up to 100 tables)
/// - Cache hit rate: >90% expected
/// - Memory overhead: <50 MB for 100 tables
///
/// Usage:
///   SchemaManager schema_mgr(db, index_mgr);
///   auto tables = schema_mgr.getAllTables();
///   auto schema_json = schema_mgr.toJSON();
///
/// Version: 1.5.0
/// Issue: makr-code/ThemisDB#1
class SchemaManager {
public:
    /**
     * @brief Metadata describing one table property or column.
     */
    struct PropertyInfo {
        std::string name;                           // Property name
        std::string type;                           // Type: "string", "integer", "double", "boolean", "vector", "binary", "null"
        bool indexed = false;                       // Has secondary index
        bool nullable = true;                       // Can be null/missing
        std::string index_type;                     // "regular", "range", "sparse", "geo", "ttl", "fulltext"
        
        /**
         * @brief Serialise this property descriptor to JSON.
         * @return JSON object representing the property metadata.
         */
        json toJSON() const;
    };

    /**
     * @brief Metadata describing one secondary index.
     */
    struct IndexInfo {
        std::string name;                           // Index name (column name)
        std::string type;                           // "regular", "range", "sparse", "geo", "ttl", "fulltext", "composite"
        std::vector<std::string> columns;           // Column list (for composite indexes)
        bool unique = false;                        // Unique constraint
        
        /**
         * @brief Serialise this index descriptor to JSON.
         * @return JSON object representing the index metadata.
         */
        json toJSON() const;
    };

    /**
     * @brief Schema snapshot for one table or collection.
     */
    struct TableSchema {
        std::string name;                           // Table/collection name
        std::string type;                           // "relational", "document", "graph_node", "graph_edge", "vector"
        std::vector<PropertyInfo> properties;       // Properties/columns
        std::vector<IndexInfo> indexes;             // Secondary indexes
        size_t estimated_row_count = 0;             // Approximate row count
        
        /**
         * @brief Serialise this table schema to JSON.
         * @return JSON object representing the table metadata.
         */
        json toJSON() const;
    };

    /**
     * @brief Failure category for a schema mutation.
     */
    enum class SchemaMutationError {
        none,            ///< Mutation succeeded and was persisted.
        invalid_input,   ///< The descriptor or patch failed validation.
        table_not_found, ///< PATCH target was not in the current schema cache.
        storage_failure  ///< The backing store rejected persistence.
    };

    /**
     * @brief Detailed outcome for a schema mutation.
     */
    struct SchemaMutationResult {
        SchemaMutationError error{SchemaMutationError::none};
        std::string message;

        /**
         * @brief Check whether the schema mutation was acknowledged.
         * @return true on success; false for validation, lookup, or storage failure.
         */
        [[nodiscard]] bool succeeded() const noexcept {
            return error == SchemaMutationError::none;
        }
    };

    /**
     * @brief Schema snapshot for one relationship or edge type.
     */
    struct RelationshipSchema {
        std::string name;                           // Edge type/relationship name
        std::string from_table;                     // Source node type
        std::string to_table;                       // Target node type
        std::vector<PropertyInfo> properties;       // Edge properties
        
        /**
         * @brief Serialise this relationship schema to JSON.
         * @return JSON object representing the relationship metadata.
         */
        json toJSON() const;
    };

    /**
     * @brief Aggregated database-level schema metadata.
     */
    struct DatabaseMetadata {
        std::string version;                        // ThemisDB version
        size_t table_count = 0;                     // Total tables/collections
        size_t total_rows = 0;                      // Total entities (approx)
        std::vector<std::string> capabilities;      // Enabled features
        std::chrono::system_clock::time_point last_refresh;
        
        /**
         * @brief Serialise this database metadata snapshot to JSON.
         * @return JSON object representing database-level capabilities and counts.
         */
        json toJSON() const;
    };

    /// Constructor
    /// @param db RocksDB wrapper for key scanning
    /// @param index_mgr Secondary index manager (optional, for index metadata)
    explicit SchemaManager(
        RocksDBWrapper& db,
        SecondaryIndexManager* index_mgr = nullptr
    );

    /// Destructor
    ~SchemaManager() = default;

    // Disable copy and move
    SchemaManager(const SchemaManager&) = delete;
    SchemaManager& operator=(const SchemaManager&) = delete;
    SchemaManager(SchemaManager&&) noexcept = delete;
    SchemaManager& operator=(SchemaManager&&) noexcept = delete;

    // ========================================================================
    // Public API - Schema Discovery
    // ========================================================================

    /**
     * @brief Return all discovered tables and collections.
     * @return Cached or freshly discovered table schemas.
     */
    std::vector<TableSchema> getAllTables();

    /**
     * @brief Return the schema for one table or collection.
     * @param name Table or collection name.
     * @return Table schema, or std::nullopt if the table is unknown.
     */
    std::optional<TableSchema> getTable(std::string_view name);

    /**
     * @brief Return all discovered relationship schemas.
     * @return Edge and relationship types discovered in the database.
     */
    std::vector<RelationshipSchema> getAllRelationships();

    /**
     * @brief Return aggregated database-level metadata.
     * @return Version, capability, and estimated-count snapshot.
     */
    DatabaseMetadata getDatabaseMetadata();

    /**
     * @brief Force a full schema-cache refresh.
     *
     * Rescans RocksDB, reloads persisted custom schemas, and rebuilds all
     * cached schema views. Call this after structural changes such as create
     * or drop table operations. This also reconciles changes made through
     * another SchemaManager instance using the same database.
     */
    void refreshCache();

    /**
     * @brief Set the fixed schema-cache time-to-live.
     * @param ttl Cache expiration duration.
     *
     * This operation is safe while other threads read the cache. A zero TTL
     * revalidates the cache on every subsequent cache read.
     */
    void setCacheTTL(std::chrono::seconds ttl);

    /// Register a Changefeed for real-time schema change notifications.
    /// When set, every schema mutation (create/update/delete) emits a
    /// ChangeEvent with key "schema:{table_name}" into the given changefeed.
    /// @param changefeed Non-owning pointer; may be nullptr to disable notifications.
    void setChangefeed(Changefeed* changefeed);

    /**
     * @brief Record a data mutation for a table.
     *
     * When adaptive TTL is enabled, high-frequency mutations cause the cache
     * to expire sooner so that stale statistics are refreshed more quickly.
     * This method is thread-safe and serialized with TTL reconfiguration.
     *
     * @param table_name Name of the table that was mutated.
     */
    void recordMutation(std::string_view table_name);

    /**
     * @brief Enable adaptive TTL mode.
     *
     * The effective cache TTL is recomputed on every cache-validity check
     * based on the per-table mutation rate observed in a sliding window.
     * Calling this method resets any previously collected mutation history.
     *
     * @param config Adaptive TTL parameters (uses defaults if omitted).
     */
    void enableAdaptiveTTL(AdaptiveTTLConfig config = {});

    /**
     * @brief Disable adaptive TTL and revert to the fixed TTL set by setCacheTTL().
     */
    void disableAdaptiveTTL();

    /**
     * @brief Return the currently effective schema-cache TTL.
     * @return Fixed TTL when adaptive mode is off, otherwise the rate-adjusted TTL.
     */
    std::chrono::seconds getEffectiveTTL() const;

    // ========================================================================
    // JSON Export API
    // ========================================================================

    /**
     * @brief Export the full discovered schema as JSON.
     * @return A cache-generation-consistent JSON representation compatible
     *         with REST and MCP consumers.
     *
     * Tables, relationships and database metadata are copied from one locked
     * cache generation. This is not a database-wide RocksDB snapshot.
     */
    json toJSON();

    /**
     * @brief Export one table schema as JSON.
     * @param table_name Table or collection name.
     * @return JSON object for the table, or an empty object if unknown.
     */
    json tableToJSON(std::string_view table_name);

    /**
     * @brief Export build- and runtime-capability flags as JSON.
     * @return JSON object listing enabled database capabilities.
     */
    json getCapabilitiesJSON();

    // ========================================================================
    // Schema Management API (PUT/PATCH)
    // ========================================================================

    /**
     * @brief Store or replace a custom schema override for a table.
     * @param table_name Table or collection name.
     * @param schema Custom schema definition to persist.
     * @return true only after the schema is persisted; false on validation or
     *         storage failure, without publishing the candidate.
     * @note Acknowledged writes use a synchronous WAL transaction.
     */
    [[nodiscard]] bool setTableSchema(std::string_view table_name, const TableSchema& schema);

    /**
     * @brief Store a custom schema and report whether rejection was input or storage related.
     * @param table_name Table or collection name; must match schema.name.
     * @param schema Custom schema definition to validate and persist.
     * @return A success result after persistence, or an invalid_input or
     *         storage_failure result. Failed mutations do not publish the candidate.
     * @note Acknowledged writes use a synchronous WAL transaction.
     */
    [[nodiscard]] SchemaMutationResult setTableSchemaWithResult(
        std::string_view table_name,
        const TableSchema& schema);

    /**
     * @brief Apply a partial JSON patch to an existing schema.
     * @param table_name Table or collection name.
     * @param updates JSON object with fields to update.
     * @return true only after the validated patch is persisted; false if the
     *         table is missing, input is malformed, validation fails, or storage
     *         rejects the update. Failed patches leave the prior schema visible.
     * @note Acknowledged writes use a synchronous WAL transaction.
     */
    [[nodiscard]] bool patchTableSchema(std::string_view table_name, const json& updates);

    /**
     * @brief Apply a schema patch and distinguish input, lookup, and storage failures.
     * @param table_name Table or collection name.
     * @param updates JSON object with fields to update.
     * @return A success result after persistence, or invalid_input,
     *         table_not_found, or storage_failure. Failed patches leave the prior
     *         schema visible; this operation does not discover uncached tables.
     * @note Acknowledged writes use a synchronous WAL transaction.
     */
    [[nodiscard]] SchemaMutationResult patchTableSchemaWithResult(
        std::string_view table_name,
        const json& updates);

    /**
     * @brief Delete a persisted custom schema override.
     * @param table_name Table or collection name.
     * @return true if the persisted custom schema was deleted; false if it does
     *         not exist or storage rejects deletion. The live schema is retained
     *         when deletion fails.
     * @note Acknowledged deletions use a synchronous WAL transaction.
     */
    bool deleteTableSchema(std::string_view table_name);

    /**
     * @brief Validate a table schema before persistence or application.
     * @param schema Schema candidate to validate.
     * @return Empty string when valid, otherwise a human-readable error message.
     */
    std::string validateSchema(const TableSchema& schema) const;

    /**
     * @brief Parse a TableSchema from JSON.
     * @param j JSON object representing a table schema.
     * @return Parsed TableSchema value.
     * @throws std::runtime_error if the JSON shape is malformed or required fields are missing.
     */
    static TableSchema parseTableSchema(const json& j);

private:
    // ========================================================================
    // Internal Implementation
    // ========================================================================

    /// Discover all tables by scanning RocksDB keys
    /// Scans key prefixes to identify table/collection names
    std::vector<std::string> discoverTableNames();

    /// Discover properties for a table by sampling entities
    /// Parses BaseEntity objects to detect property types
    /// @param table_name Table/collection name
    /// @param sample_size Number of entities to sample (default: 100)
    std::vector<PropertyInfo> discoverProperties(
        std::string_view table_name,
        size_t sample_size = 100
    );

    /// Discover indexes for a table from SecondaryIndexManager
    /// @param table_name Table/collection name
    std::vector<IndexInfo> discoverIndexes(std::string_view table_name);

    /// Estimate row count for a table
    /// Uses RocksDB iterator to count keys with table prefix
    /// @param table_name Table/collection name
    size_t estimateRowCount(std::string_view table_name);

    /// Determine table type from key schema
    /// @param table_name Table/collection name
    /// @return "relational", "document", "graph_node", "graph_edge", "vector"
    std::string determineTableType(std::string_view table_name);

    /// Check if cache is valid (not expired)
    /// Caller must hold cache_mutex_.
    bool isCacheValid() const;

    /// Build cache from scratch
    /// Caller must hold cache_mutex_ for writing.
    void buildCache();

    /// Build database metadata from the currently locked cache.
    /// Caller must hold cache_mutex_.
    DatabaseMetadata makeDatabaseMetadataLocked() const;

    /// Emit a schema change event to the registered changefeed (if any).
    /// @param table_name Table that changed
    /// @param event_kind "schema_created", "schema_updated", or "schema_deleted"
    void notifySchemaChange(std::string_view table_name, std::string_view event_kind);

    /// Load custom schemas from RocksDB
    [[nodiscard]] bool loadCustomSchemas();

    /// Compute the adaptive TTL from current per-table mutation rates.
    /// Caller must hold mutation_mutex_.
    std::chrono::seconds computeAdaptiveTTL() const;

    // ========================================================================
    // Member Variables
    // ========================================================================

    RocksDBWrapper& db_;                                    // Database wrapper
    SecondaryIndexManager* index_mgr_;                      // Index manager (optional)
    Changefeed* changefeed_ = nullptr;                      // Changefeed for schema notifications (optional)

    // Cache
    std::map<std::string, TableSchema> table_cache_;        // Table name -> schema
    std::map<std::string, RelationshipSchema> rel_cache_;   // Edge type -> schema
    std::chrono::system_clock::time_point last_refresh_;    // Last cache refresh time
    std::chrono::seconds cache_ttl_{60};                    // Protected by mutation_mutex_

    // Custom schemas (persisted in RocksDB under "config:schema:{table_name}")
    std::map<std::string, TableSchema> custom_schemas_;     // User-defined schemas

    // Thread safety
    mutable std::shared_mutex cache_mutex_;                 // Read-write lock for cache

    // Adaptive TTL
    bool adaptive_ttl_enabled_ = false;                     // Protected by mutation_mutex_
    AdaptiveTTLConfig adaptive_ttl_config_;                 // Protected by mutation_mutex_
    // Per-table mutation timestamps within the sliding window
    mutable std::map<std::string, std::deque<std::chrono::system_clock::time_point>> mutation_log_;
    mutable std::mutex mutation_mutex_;                     // Protects mutation_log_
};

} // namespace themis
