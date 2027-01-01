/**
 * @file query_engine.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <functional>
#include <string_view>
#include <vector>
#include <optional>
#include <utility>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <atomic>
#include <chrono>
#include <nlohmann/json.hpp>
#include "utils/expected.h"
#include "query/query_resource_limits.h"
#include "query/request_context.h"
#include "themis/base/interfaces/storage_interface.h"
#include "themis/base/interfaces/index_interface.h"
#include "themis/base/interfaces/query_interface.h"
#include "utils/expected.h"  // For Result<T> pattern

namespace themis {

class RocksDBWrapper;
class SecondaryIndexManager;
class BaseEntity;
class VectorIndexManager;
class GraphIndexManager;
class StatisticsCollector;
class AQLTranslator;
namespace rag {
class RAGProvider;
}
namespace utils {
class AuditLogger;
}
namespace index {
class SpatialIndexManager;
}

namespace query {

// Smart pointer type aliases for dependency injection
using IStorageEnginePtr = std::shared_ptr<IStorageEngine>;

// Forward declaration for StatisticsCollector (avoid including the header)
using StatisticsCollector = ::themis::StatisticsCollector;
using IIndexManagerPtr = std::shared_ptr<IIndexManager>;
// using IQueryEnginePtr = std::shared_ptr<IQueryEngine>;  // IQueryEngine not defined
using IExpressionEvaluatorPtr = std::shared_ptr<IExpressionEvaluator>;
using IVectorIndexPtr = std::shared_ptr<IVectorIndex>;
using ISecondaryIndexPtr = std::shared_ptr<ISecondaryIndex>;
using IGraphIndexPtr = std::shared_ptr<IGraphIndex>;

// Minimal forward declarations for early usage
struct Expression; struct Query; class CTECache; struct QueryPlanNode;

struct RecursivePathQuery {
    std::string start_node;
    std::string end_node;
    std::string edge_type;
    std::string graph_id; // multi-graph scope (optional, default="default")
    /// Maximum number of edges in a returned path; execution clamps this to 100.
    size_t max_depth = 5;
    std::optional<std::string> valid_from;
    std::optional<std::string> valid_to;
    // Optional: weitere Filter auf Knoten/Kanten
    
    // Spatial constraints for Graph+Geo hybrid queries
    struct SpatialConstraint {
        std::string vertex_geom_field = "location"; // field containing geometry in vertex
        std::shared_ptr<query::Expression> spatial_filter; // e.g., ST_Within(v.location, @region)
    };
    std::optional<SpatialConstraint> spatial_constraint;
};

// General Traversal Query Structures
enum class TraversalDirection { OUTBOUND, INBOUND, ANY };

struct TraversalResult {
    std::string vertex_pk;
    int depth = 0;
    std::vector<std::string> path;   // Full path from start to this vertex
    std::vector<std::string> edges;  // Edge IDs traversed
    nlohmann::json vertex_data;      // Full vertex entity data
};

struct VectorGeoQuery {
    std::string table;
    std::string vector_field = "embedding";
    std::string geom_field = "location";
    std::vector<float> query_vector;
    size_t k = 10; // top-k results
    std::shared_ptr<query::Expression> spatial_filter; // e.g., ST_Within(location, @region)
    // Additional non-spatial predicates (equality / range) allowed now
    std::vector<std::shared_ptr<query::Expression>> extra_filters; // evaluated conjunctively
};

struct FilteredVectorSearchQuery {
    std::string table;
    std::string vector_field = "embedding";
    std::vector<float> query_vector;
    size_t k = 10;
    
    // Attribute filters for pre-filtering via SecondaryIndex
    struct AttributeFilter {
        std::string field = {};
        // Vermeide Konflikt mit möglichem Windows Makro IN
        #ifdef IN
        #undef IN
        #endif
        enum class Op { 
            EQUALS,           // field == value
            NOT_EQUALS,       // field != value (post-filter only)
            CONTAINS,         // string contains (post-filter only)
            GREATER_THAN,     // field > value
            LESS_THAN,        // field < value
            GREATER_EQUAL,    // field >= value
            LESS_EQUAL,       // field <= value
            IN,               // field in [values]
            RANGE             // value_min <= field <= value_max
        } op = Op::EQUALS;
        
        std::string value;              // For EQUALS, GT, LT, GTE, LTE, NOT_EQUALS, CONTAINS
        std::vector<std::string> values; // For IN
        std::string value_min;          // For RANGE
        std::string value_max;          // For RANGE
    };
    
    std::vector<AttributeFilter> filters;
    
    // Strategy hint: "auto", "pre-filter", "post-filter"
    std::string strategy = "auto";
};

struct RadiusVectorSearchQuery {
    std::string table;
    std::string vector_field = "embedding";
    std::vector<float> query_vector;
    float epsilon = 0.5f;  // Distance threshold
    size_t max_results = 0; // 0 = unlimited
    
    // Reuse AttributeFilter from FilteredVectorSearchQuery
    std::vector<FilteredVectorSearchQuery::AttributeFilter> filters;
    std::string strategy = "auto";
};

struct ContentSearchQuery {
    std::string table;
    std::string fulltext_field = "content"; // Field containing text content
    std::string fulltext_query;             // Search query string
    size_t limit = 100;
    
    // Optional metadata filters (category, mime_type, author, etc.)
    struct MetadataFilter {
        std::string field;
        enum class Op { EQUALS, NOT_EQUALS, CONTAINS, IN } op = Op::EQUALS;
        std::string value = {};
        std::vector<std::string> values; // for IN
    };
    std::vector<MetadataFilter> metadata_filters;
    
    // Score threshold (BM25)
    double min_score = 0.0;
};

struct ContentGeoQuery {
    std::string table;
    std::string text_field;
    std::string fulltext_query;
    std::string geom_field = "location";
    std::shared_ptr<query::Expression> spatial_filter; // e.g., ST_DWithin(location, @center, 5000)
    size_t limit = 100;
    bool boost_by_distance = false; // if true, re-rank by spatial proximity
    std::optional<std::vector<float>> center_point; // for distance boosting: [lon, lat]
};

using RocksDBWrapper = ::themis::RocksDBWrapper;
using SecondaryIndexManager = ::themis::SecondaryIndexManager;
using BaseEntity = ::themis::BaseEntity;
using VectorIndexManager = ::themis::VectorIndexManager;
using SpatialIndexManager = ::themis::index::SpatialIndexManager;

using AQLTranslator = ::themis::AQLTranslator; // avoid including translator in header

// Forward declarations für AQL-Typen
struct ForNode;
struct FilterNode;
struct LetNode;
struct ReturnNode;
struct SortNode;
struct LimitNode;
struct CollectNode;
struct Expression;

struct PredicateEq {
    std::string column;
    std::string value; // bereits als String; Encoding für Indexkeys übernimmt SecondaryIndexManager
};

struct PredicateRange {
    std::string column;
    std::optional<std::string> lower; // gte
    std::optional<std::string> upper; // lte
    bool includeLower = true;
    bool includeUpper = true;
};

struct PredicateFulltext {
    std::string column;
    std::string query;
    size_t limit = 1000;
};

// Phrase Search Predicate for exact phrase matching
struct PredicatePhrase {
    std::string column;
    std::string phrase;
    size_t limit = 1000;
};

// Fuzzy Search Predicate for approximate matching with Levenshtein distance
struct PredicateFuzzy {
    std::string column = {};
    std::string query = {};
    int maxDistance = 2;  // Maximum edit distance
    size_t limit = 1000;
};

// Spatial Predicate for Geo queries (G3 - AQL Parser Integration)
struct PredicateSpatial {
    enum class Operation {
        Intersects,    // ST_Intersects(geometry_column, query_geometry)
        Within,        // ST_Within(geometry_column, query_geometry)
        Contains,      // ST_Contains(geometry_column, query_geometry)
        DWithin        // ST_DWithin(geometry_column, center_point, distance)
    };
    
    std::string column;                    // geometry column name (e.g., "location", "geometry")
    Operation operation;                   // spatial operation type
    std::shared_ptr<query::Expression> query_geom; // query geometry expression (parsed at runtime)
    
    // For DWithin queries
    std::optional<double> distance;        // distance in meters
    
    // Computed MBR for index filtering (set by translator)
    std::optional<std::pair<double, double>> bbox_min; // (minx, miny)
    std::optional<std::pair<double, double>> bbox_max; // (maxx, maxy)
};

struct OrderBy {
    std::string column;
    bool desc = false;
    size_t limit = 1000;
    // Optional Cursor-Anker für effiziente Paginierung über Range-Indizes
    // Wenn gesetzt, startet der Scan strikt NACH dem Tupel (cursor_value, cursor_pk)
    // bei asc (desc=false) bzw. strikt VOR dem Tupel bei desc=true.
    std::optional<std::string> cursor_value; // Wert der Sortierspalte des letzten Elements
    std::optional<std::string> cursor_pk;    // PK des letzten Elements (Tiebreaker)
};

struct ConjunctiveQuery {
    std::string table;
    std::vector<PredicateEq> predicates; // alle mit AND verknüpft
    std::vector<PredicateRange> rangePredicates; // zusätzliche AND-Range-Prädikate
    std::optional<OrderBy> orderBy; // optionales ORDER BY über Range-Index
    std::optional<PredicateFulltext> fulltextPredicate; // optional: FULLTEXT(column, query, limit)
    std::optional<PredicatePhrase> phrasePredicate; // optional: PHRASE(column, phrase, limit)
    std::optional<PredicateFuzzy> fuzzyPredicate; // optional: FUZZY(column, query, maxDistance, limit)
    std::optional<PredicateSpatial> spatialPredicate; // optional: ST_*(geometry_column, ...) (G3)

    // Direct primary-key lookup fast path.
    // When set, executeAndKeys / executeAndEntities skip all secondary-index
    // scans and perform a single direct storage read for the given primary key.
    // Other predicates are ignored when pk_eq is set — use this only when the
    // primary key uniquely identifies the desired entity.
    // This is ACID-compliant: the direct RocksDB read uses the same isolation
    // level as any other storage access in the engine.
    std::optional<std::string> pk_eq;
};

// Disjunctive Query: OR-verknüpfte AND-Blöcke (Disjunctive Normal Form)
// Beispiel: (city==Berlin AND age>18) OR (city==Munich AND age>21)
struct DisjunctiveQuery {
    std::string table;
    std::vector<ConjunctiveQuery> disjuncts; // OR-verknüpfte Conjunctions
    std::optional<OrderBy> orderBy;
};

using GraphIndexManager = ::themis::GraphIndexManager;

class QueryEngine {
public:
    /**
     * @brief Callback for inference against one request-authorized model version.
     * @param model_id Opaque artifact ID selected by the query.
     * @param immutable_version Exact immutable version; aliases are not resolved.
     * @param numeric_features Object containing finite numeric feature values.
     * @return The prediction as JSON.
     * @note The host is responsible for authenticating and authorizing the artifact.
     */
    using AutoMLPredictor = std::function<nlohmann::json(
        const std::string& model_id,
        const std::string& immutable_version,
        const nlohmann::json& numeric_features)>;

    /**
     * Request-local controls consumed by the canonical AQL dispatcher.
     *
     * QueryEngine instances are synchronous execution hosts. Keeping these
     * controls on the local engine avoids introducing a second dispatch
     * implementation in transport adapters while preserving the public AQL
     * runner entry points.
     */
    struct AqlDispatchOptions {
        bool optimize = true;
        bool allow_full_scan = true;
        bool ignore_aql_limit = false;
        QueryResourceLimits limits;
        AutoMLPredictor automl_predictor;
    };

    /**
     * Set options for the next synchronous AQL dispatch on this engine.
     */
    void setAqlDispatchOptions(AqlDispatchOptions options);

    /**
     * Return a consistent snapshot of the current AQL dispatch options.
     */
    [[nodiscard]] AqlDispatchOptions aqlDispatchOptions() const;

    /**
     * Enforce result-only row and serialized-row-byte limits.
     * The envelope metadata itself is excluded from byte accounting.
     */
    [[nodiscard]] static Result<void> validateAqlResultLimits(
        const nlohmann::json& result,
        const QueryResourceLimits& limits);

    // DEPRECATED: Legacy Status struct - use Result<T> instead
    // Kept temporarily for backward compatibility during migration
    struct [[deprecated("Use Result<T> pattern instead")]] Status {
        bool ok = true;
        std::string message;
        /**
         * @brief OK.
         * @return Return value.
         * @details Implements OK without additional internal calls.
         */
        static Status OK() { return {}; }
        /**
         * @brief Error.
         * @param[in] msg Input parameter.
         * @return Return value.
         * @details Calls: std::move().
         */
        static Status Error(std::string msg) { return Status{false, std::move(msg)}; }
    };

    // ========================================================================
    // LEGACY CONSTRUCTORS (Backward Compatibility)
    // ========================================================================
    QueryEngine(RocksDBWrapper& db, SecondaryIndexManager& secIdx);
    QueryEngine(RocksDBWrapper& db, SecondaryIndexManager& secIdx, GraphIndexManager& graphIdx);
    QueryEngine(RocksDBWrapper& db, SecondaryIndexManager& secIdx, GraphIndexManager& graphIdx,
                VectorIndexManager* vectorIdx, SpatialIndexManager* spatialIdx);
    
    // ========================================================================
    // NEW CONSTRUCTORS (Dependency Injection via Interfaces)
    // ========================================================================
    
    QueryEngine(
        IStorageEnginePtr storage,
        IIndexManagerPtr index_manager
    );

    /// @brief Creates a default interface-backed engine for compatibility.
    /// @note The storage provider is initially closed and equality-index support
    ///       depends on the default index implementation; callers requiring
    ///       production execution must inject initialized providers.
    [[nodiscard]] static std::shared_ptr<QueryEngine> createDefault();
    
    /**
     * @brief Set Storage.
     * @param[in] storage Storage provider to use for all subsequent interface-path
     *        reads; nullptr explicitly makes that path unavailable.
     * @note No fallback to concrete RocksDB members is performed by an
     *       interface-constructed engine.
     */
    void setStorage(IStorageEnginePtr storage);

    void setStatisticsCollector(StatisticsCollector* sc) noexcept {
        /**
         * @brief Lk.
         * @param[in] config_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lk(config_mutex_);
        stats_collector_ = sc;
    }

    /**
     * @brief Installs collection-level authorization for subsequent requests.
     * @param[in] checker Callable evaluated without `config_mutex_`; an empty
     *                    callable disables the collection check.
     * @param[in] caller_id Identity forwarded to the checker.
     * @note Callable copies and destruction occur outside the configuration
     *       lock, so a stateful checker may safely re-enter configuration APIs.
     */
    void setCollectionAccessChecker(
        std::function<bool(const std::string& collection,
                           const std::string& caller_id)> checker,
        std::string caller_id = "") noexcept
    {
        std::shared_ptr<const CollectionAccessConfigSnapshot> next;
        try {
            next = std::make_shared<const CollectionAccessConfigSnapshot>(
                CollectionAccessConfigSnapshot{
                    std::move(checker), std::move(caller_id)});
        } catch (...) {
            return;
        }
        std::shared_ptr<const CollectionAccessConfigSnapshot> previous;
        {
            std::lock_guard<std::mutex> lock(config_mutex_);
            previous.swap(collection_access_config_);
            collection_access_config_.swap(next);
        }
    }

    void setAuditLogger(::themis::utils::AuditLogger* al) noexcept {
        /**
         * @brief Lk.
         * @param[in] config_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lk(config_mutex_);
        audit_logger_ = al;
    }

    void setQueryTimeout(
        std::chrono::milliseconds query_timeout = std::chrono::seconds(30),
        std::chrono::milliseconds lock_timeout  = std::chrono::seconds(1)) noexcept
    {
        /**
         * @brief Lk.
         * @param[in] config_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lk(config_mutex_);
        query_timeout_ms_ = query_timeout;
        lock_timeout_ms_  = lock_timeout;
    }

    /**
     * @brief Get expression evaluator.
     * @return Return value.
     */
    IExpressionEvaluatorPtr get_expression_evaluator();
    
    // Forward declaration for EvaluationContext
    struct EvaluationContext;
    
    /**
     * @brief Expression evaluation (public for testing)
     * @param[in] expr Input parameter.
     * @param[in] ctx Input parameter.
     * @return True when the operation succeeds.
     */
    bool evaluateCondition(
        const std::shared_ptr<query::Expression>& expr,
        const EvaluationContext& ctx
    ) const;
    
    /**
     * @brief Finds the shortest path without returning paths beyond the depth limit.
     * @param q Query with non-empty start node and an optional maximum edge count.
     * @return A single path, an empty vector when no path is within the bounded depth,
     *         or a query error when graph access fails.
     * @note The maximum depth is capped at 100. Graph-index shortest-path calls are
     *       synchronous and cannot be interrupted while in progress.
     */
    Result<std::vector<std::vector<std::string>>> executeRecursivePathQuery(const RecursivePathQuery& q) const;

    // General graph traversal (non-shortest path)
    // Performs BFS with depth filtering and direction support
    // Edge type filtering: pass edgeTypeFilter to restrict which edges are followed.
    Result<std::vector<TraversalResult>> executeGeneralTraversal(
        const std::string& startVertex,
        int minDepth,
        int maxDepth,
        TraversalDirection direction,
        const std::string& graphId = "default",
        const std::string& edgeTypeFilter = ""
    ) const;

    /**
     * @brief Traverse a graph while applying an additional request-scoped collection policy.
     * @param startVertex Starting vertex key; its collection is checked before access.
     * @param minDepth Minimum returned traversal depth; must be non-negative.
     * @param maxDepth Maximum traversal depth; must not be less than minDepth.
     * @param direction Edge traversal direction.
     * @param graphId Graph identifier used by the existing traversal contract.
     * @param edgeTypeFilter Optional edge type restriction.
     * @param authorizeCollection Trusted per-call predicate applied before each
     *        visited vertex is loaded or expanded; an empty predicate adds no policy.
     * @return Traversal results, or the existing query error including access denied.
     * @note The configured engine-level policy and this request policy are both
     *       enforced. A throwing request predicate is treated as denial; it may
     *       be called concurrently if the caller shares it across traversals.
     */
    Result<std::vector<TraversalResult>> executeGeneralTraversal(
        const std::string& startVertex,
        int minDepth,
        int maxDepth,
        TraversalDirection direction,
        const std::string& graphId,
        const std::string& edgeTypeFilter,
        const std::function<bool(const std::string&)>& authorizeCollection
    ) const;

    /**
     * @brief Traverse a graph with request-scoped collection and vertex policies.
     * @param startVertex Starting vertex key; its collection and vertex are checked.
     * @param minDepth Minimum returned traversal depth; must be non-negative.
     * @param maxDepth Maximum traversal depth; must not be less than minDepth.
     * @param direction Edge traversal direction.
     * @param graphId Graph identifier used by the existing traversal contract.
     * @param edgeTypeFilter Optional edge type restriction.
     * @param authorizeCollection Trusted per-call predicate applied before each
     *        visited vertex is loaded or expanded; an empty predicate adds no policy.
     * @param authorizeVertex Trusted per-call predicate applied to each visited
     *        vertex's materialized entity before it is returned or expanded. Missing
     *        or malformed vertices use the existing minimal entity representation;
     *        callers can reject it. A false result or exception returns access denied.
     * @return Traversal results, or the existing query error including access denied.
     * @note The configured engine-level policy and both request policies are enforced.
     *       The vertex predicate is not called when empty.
     */
    Result<std::vector<TraversalResult>> executeGeneralTraversal(
        const std::string& startVertex,
        int minDepth,
        int maxDepth,
        TraversalDirection direction,
        const std::string& graphId,
        const std::string& edgeTypeFilter,
        const std::function<bool(const std::string&)>& authorizeCollection,
        const std::function<bool(const std::string&, const nlohmann::json&)>& authorizeVertex
    ) const;

    /**
     * @brief Execute And Entities.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<BaseEntity>> executeAndEntities(const ConjunctiveQuery& q) const;

    /**
     * @brief Execute a query with cooperative deadline and cancellation.
     * @param q Query to execute; full-text and range/order queries use request-aware
     *        retrieval, while other query forms use the legacy path with entry/exit
     *        stop checks.
     * @param request Absolute deadline and cancellation source; borrowed cancellation
     *        state must remain valid until this synchronous call returns.
     * @param stop_reason Receives the stop cause, or None when no stop was observed.
     * @return Materialized entities, or an error with no partial entities when stopped.
     * @note Full-text scans and range/order key processing poll cooperatively. Range
     *       index calls, sorting, individual storage reads, and other query forms
     *       remain synchronous or checkpoint-only.
     */
    Result<std::vector<BaseEntity>> executeAndEntities(
        const ConjunctiveQuery& q,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;

    /**
     * Execute an AND query through request-aware optimized planning when the
     * concrete index provider is available.
     */
    Result<std::vector<BaseEntity>> executeAndEntitiesAql(
        const ConjunctiveQuery& q,
        bool optimize,
        bool allow_full_scan,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;
    
    /**
     * @brief Execute And Keys.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<std::string>> executeAndKeys(const ConjunctiveQuery& q) const;

    /**
     * @brief Execute a full-text key query with cooperative deadline and cancellation.
     * @param q Query to execute; must contain a full-text predicate for cooperative
     *        scan polling. Other query forms use the legacy path with stop checkpoints.
     * @param request Absolute deadline and cancellation source.
     * @param stop_reason Receives the stop cause, or None when no stop was observed.
     * @return Matching keys, or an error with no partial keys when stopped.
     * @note Structural key-list intersection polls cooperatively. Individual index
     *       reads and sorting are synchronous/checkpoint-only.
     */
    Result<std::vector<std::string>> executeAndKeys(
        const ConjunctiveQuery& q,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;

    /**
     * @brief Execute And Count.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<size_t> executeAndCount(const ConjunctiveQuery& q) const;

    // Variant with BM25 score support for FULLTEXT queries
    struct KeysWithScores {
        std::vector<std::string> keys;
        std::shared_ptr<std::unordered_map<std::string, double>> bm25_scores; // pk -> score
    };
    /**
     * @brief Execute And Keys With Scores.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<KeysWithScores> executeAndKeysWithScores(const ConjunctiveQuery& q) const;

    /**
     * @brief OR-Queries: Union von mehreren AND-Blöcken
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<std::string>> executeOrKeys(const DisjunctiveQuery& q) const;
    
    /**
     * @brief Execute Or Entities.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<BaseEntity>> executeOrEntities(const DisjunctiveQuery& q) const;
    // Varianten mit Fallback (nutzen Full-Scan, wenn kein Index vorhanden ist)
    Result<std::vector<std::string>> executeOrKeysWithFallback(
        const DisjunctiveQuery& q,
        bool optimize = true
    ) const;

    Result<std::vector<std::string>> executeOrKeysWithFallback(
        const DisjunctiveQuery& q,
        bool optimize,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;
    
    Result<std::vector<BaseEntity>> executeOrEntitiesWithFallback(
        const DisjunctiveQuery& q,
        bool optimize = true
    ) const;

    Result<std::vector<BaseEntity>> executeOrEntitiesWithFallback(
        const DisjunctiveQuery& q,
        bool optimize,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;

    /**
     * @brief Sequenzielles Ausführen in vorgegebener Reihenfolge (z.
     * @param[in] table Input parameter.
     * @param[in] orderedPredicates Input parameter.
     * @return Return value.
     * @details B. vom Optimizer)
     */
    Result<std::vector<std::string>> executeAndKeysSequential(
        const std::string& table,
        const std::vector<PredicateEq>& orderedPredicates
    ) const;

    /**
     * @brief Execute ordered equality-index predicates with cooperative cancellation.
     * @param table Non-empty collection name.
     * @param orderedPredicates Non-empty equality predicates in planner-selected order.
     * @param request Deadline and cancellation source borrowed for this synchronous call.
     * @param stop_reason Receives the stop cause, or None when no stop was observed.
     * @return Matching keys, or an error without partial keys when stopped.
     * @note Equality index iteration polls every 64 entries. Sorting polls only at
     *       operation boundaries; key-list intersection polls every 64 comparisons.
     */
    Result<std::vector<std::string>> executeAndKeysSequential(
        const std::string& table,
        const std::vector<PredicateEq>& orderedPredicates,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;
    
    /**
     * @brief Execute And Entities Sequential.
     * @param[in] table Input parameter.
     * @param[in] orderedPredicates Input parameter.
     * @return Return value.
     */
    Result<std::vector<BaseEntity>> executeAndEntitiesSequential(
        const std::string& table,
        const std::vector<PredicateEq>& orderedPredicates
    ) const;

    /**
     * @brief Materialize ordered equality-query results with cooperative cancellation.
     * @param table Non-empty collection name.
     * @param orderedPredicates Non-empty equality predicates in planner-selected order.
     * @param request Deadline and cancellation source borrowed for this synchronous call.
     * @param stop_reason Receives the stop cause, or None when no stop was observed.
     * @return Matching entities, or an error without partial entities when stopped.
     * @note Entity hydration is sequential and polls around individual storage reads.
     *       One storage read and deserialization operation cannot be interrupted.
     */
    Result<std::vector<BaseEntity>> executeAndEntitiesSequential(
        const std::string& table,
        const std::vector<PredicateEq>& orderedPredicates,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;

    // Varianten mit Fallback (nutzen Full-Scan, wenn kein Index vorhanden ist)
    Result<std::vector<std::string>> executeAndKeysWithFallback(
        const ConjunctiveQuery& q,
        bool optimize = true
    ) const;
    
    Result<std::vector<BaseEntity>> executeAndEntitiesWithFallback(
        const ConjunctiveQuery& q,
        bool optimize = true
    ) const;

    /**
     * @brief Execute an AND query with request-aware fallback scanning.
     * @param q Query to execute; missing indexes use a cooperative sequential scan.
     * @param optimize Whether to choose the existing optimized indexed path.
     * @param request Absolute deadline and cancellation source.
     * @param stop_reason Receives the observed stop cause, or None if not stopped.
     * @return Matching keys, or an error without partial results when stopped
     *         or when the fallback prefix iterator fails.
     * @note Full-scan collection/filtering and equality/range index iteration poll
     *       cooperatively. Sorting and other index families remain checkpoint-only.
     *       A nonzero request fullScanEntryLimit bounds entries processed per
     *       fallback full scan, not indexed execution or total query work.
     */
    Result<std::vector<std::string>> executeAndKeysWithFallback(
        const ConjunctiveQuery& q,
        bool optimize,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;

    /**
     * @brief Materialize an AND query with request-aware fallback scanning.
     * @param q Query to execute; missing indexes use a cooperative sequential scan.
     * @param optimize Whether to choose the existing optimized indexed path.
     * @param request Absolute deadline and cancellation source.
     * @param stop_reason Receives the observed stop cause, or None if not stopped.
     * @return Matching entities, or an error without partial results when stopped
     *         or when the fallback prefix iterator fails.
     * @note Fallback scanning, equality/range index iteration, and entity hydration
     *       poll cooperatively; individual synchronous storage reads cannot be
     *       interrupted. The request's optional full-scan entry limit does not
     *       bound entity hydration or indexed execution.
     */
    Result<std::vector<BaseEntity>> executeAndEntitiesWithFallback(
        const ConjunctiveQuery& q,
        bool optimize,
        const RequestContext& request,
        StopReason* stop_reason = nullptr
    ) const;
    
    // Join/LET/COLLECT Support (MVP) - Declared in cpp to avoid header dependency
    struct EvaluationContext;
    
    /**
     * @brief Execute a join using the existing request and evaluation context.
     * @param for_nodes Collection iterations.
     * @param filters Query filters evaluated for each candidate row.
     * @param let_nodes LET bindings evaluated in order.
     * @param return_node Optional result expression.
     * @param sort Optional result ordering.
     * @param limit Optional result limit.
     * @param parent_context Borrowed CTE context, if present; it must outlive this call.
     * @param request Borrowed cancellation/deadline context, if present.
     * @param stop_reason Receives the observed stop cause when a request is stopped.
     * @return Result rows, or an error without partial rows on execution failure.
     * @note Use the overload with an AutoML predictor for AutoML LET expressions.
     */
    Result<std::vector<nlohmann::json>> executeJoin(
        const std::vector<query::ForNode>& for_nodes,
        const std::vector<std::shared_ptr<query::FilterNode>>& filters,
        const std::vector<query::LetNode>& let_nodes,
        const std::shared_ptr<query::ReturnNode>& return_node,
        const std::shared_ptr<query::SortNode>& sort,
        const std::shared_ptr<query::LimitNode>& limit,
        const EvaluationContext* parent_context = nullptr,
        const RequestContext* request = nullptr,
        StopReason* stop_reason = nullptr
    ) const;

    /**
     * @brief Execute a join and evaluate LET expressions with optional scoped inference.
     * @param for_nodes Collection iterations; AutoML HTTP callers currently use one FOR.
     * @param filters Query filters evaluated for each candidate row.
     * @param let_nodes LET bindings evaluated in order.
     * @param return_node Optional result expression.
     * @param sort Optional result ordering.
     * @param limit Optional result limit.
     * @param parent_context Borrowed CTE context, if present; it must outlive this call.
     * @param request Borrowed cancellation/deadline and scan-budget context, if present.
     * @param stop_reason Receives the observed stop cause when a request is stopped.
     * @param automl_predictor Optional request-scoped provider for exact model versions.
     * @return Result rows, or an error without partial rows on scan, storage, or inference failure.
     * @note An AutoML LET error discards the entire result set; a failed row is not silently
     *       omitted. AutoML LETs require a provider and a nonzero request scan budget.
     *       The provider is used only during this synchronous call.
     */
    Result<std::vector<nlohmann::json>> executeJoin(
        const std::vector<query::ForNode>& for_nodes,
        const std::vector<std::shared_ptr<query::FilterNode>>& filters,
        const std::vector<query::LetNode>& let_nodes,
        const std::shared_ptr<query::ReturnNode>& return_node,
        const std::shared_ptr<query::SortNode>& sort,
        const std::shared_ptr<query::LimitNode>& limit,
        const EvaluationContext* parent_context,
        const RequestContext* request,
        StopReason* stop_reason,
        AutoMLPredictor automl_predictor
    ) const;

    /**
     * @brief Execute a join under one request cancellation/deadline context.
     * @param for_nodes Collection iterations.
     * @param filters Query filters evaluated for each candidate row.
     * @param let_nodes LET bindings evaluated in order.
     * @param return_node Optional result expression.
     * @param sort Optional result ordering.
     * @param limit Optional result limit.
     * @param request Request context used for cooperative cancellation and deadlines.
     * @param stop_reason Optional output for the observed stop reason.
     * @param parent_context Borrowed CTE context, if present; it must outlive this call.
     * @return Join rows, or an error without partial rows on execution failure.
     * @note Use the overload with an AutoML predictor for AutoML LET expressions.
     */
    Result<std::vector<nlohmann::json>> executeJoin(
        const std::vector<query::ForNode>& for_nodes,
        const std::vector<std::shared_ptr<query::FilterNode>>& filters,
        const std::vector<query::LetNode>& let_nodes,
        const std::shared_ptr<query::ReturnNode>& return_node,
        const std::shared_ptr<query::SortNode>& sort,
        const std::shared_ptr<query::LimitNode>& limit,
        const RequestContext& request,
        StopReason* stop_reason = nullptr,
        const EvaluationContext* parent_context = nullptr
    ) const;

    /**
     * @brief Execute a join under one request cancellation/deadline and inference context.
     * @param for_nodes Collection iterations; AutoML HTTP callers currently use one FOR.
     * @param filters Query filters evaluated for each candidate row.
     * @param let_nodes LET bindings evaluated in order.
     * @param return_node Optional result expression.
     * @param sort Optional result ordering.
     * @param limit Optional result limit.
     * @param request Request context used for cooperative cancellation and deadline checks.
     * @param stop_reason Optional output for the observed stop reason.
     * @param parent_context Borrowed CTE context, if present; it must outlive this call.
     * @param automl_predictor Optional request-scoped provider for exact model versions.
     * @return Join rows, or an error with no partial rows on stop, storage, or inference failure.
     * @note An AutoML LET error discards the entire result set. Missing providers fail closed.
     *       AutoML LETs also require a nonzero request scan budget. The provider is used
     *       only during this synchronous call.
     */
    Result<std::vector<nlohmann::json>> executeJoin(
        const std::vector<query::ForNode>& for_nodes,
        const std::vector<std::shared_ptr<query::FilterNode>>& filters,
        const std::vector<query::LetNode>& let_nodes,
        const std::shared_ptr<query::ReturnNode>& return_node,
        const std::shared_ptr<query::SortNode>& sort,
        const std::shared_ptr<query::LimitNode>& limit,
        const RequestContext& request,
        StopReason* stop_reason,
        const EvaluationContext* parent_context,
        AutoMLPredictor automl_predictor
    ) const;
    
    /**
     * @brief Execute Group By.
     * @param[in] for_node Input parameter.
     * @param[in] collect Input parameter.
     * @param[in] filters Input parameter.
     * @param[in] return_node Input parameter.
     * @return Return value.
     */
    Result<std::vector<nlohmann::json>> executeGroupBy(
        const query::ForNode& for_node,
        const std::shared_ptr<query::CollectNode>& collect,
        const std::vector<std::shared_ptr<query::FilterNode>>& filters,
        const std::shared_ptr<query::ReturnNode>& return_node,
        const RequestContext* request = nullptr,
        StopReason* stop_reason = nullptr
    ) const;
    
    // Phase 4.1: CTE execution helper
    // Executes CTEs (decoupled from AQLTranslator types to avoid circular deps)
    struct CTESpec {
        std::string name;
        std::shared_ptr<query::Query> subquery;
        bool should_materialize = false;
    };
    
    /**
     * @brief Execute CTEs.
     * @param[in] ctes Input parameter.
     * @param[in,out] context Input/output parameter.
     * @return Return value.
     */
    Result<void> executeCTEs(
        const std::vector<CTESpec>& ctes,
        EvaluationContext& context
    ) const;

    // ============================================================================
    // Hybrid Multi-Model Queries
    // ============================================================================
    
    // Vector + Geo: Spatial-filtered ANN search
    // Returns top-k vectors that satisfy spatial constraint
    struct VectorGeoResult {
        std::string pk;
        float vector_distance = 0.0f;
        nlohmann::json entity;
    };
    /**
     * @brief Execute Vector Geo Query.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<VectorGeoResult>> executeVectorGeoQuery(
        const VectorGeoQuery& q
    ) const;

    /// @brief Executes a vector/hybrid query with cooperative request cancellation.
    /// @param q Query to execute.
    /// @param request Absolute deadline and cancellation state; not retained after return.
    /// @return Results, or a distinct cancellation/deadline error. Index searches
    ///         and bounded filtered candidate refinement poll the context.
    Result<std::vector<VectorGeoResult>> executeVectorGeoQuery(
        const VectorGeoQuery& q,
        const ::themis::query::RequestContext& request
    ) const;
    
    // Content + Geo: Fulltext + Spatial hybrid search
    // Returns documents matching fulltext query within spatial constraint
    struct ContentGeoResult {
        std::string pk;
        double bm25_score = 0.0;
        std::optional<double> geo_distance; // if boost_by_distance enabled
        nlohmann::json entity;
    };
    /**
     * @brief Execute Content Geo Query.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<ContentGeoResult>> executeContentGeoQuery(
        const ContentGeoQuery& q
    ) const;
    Result<std::vector<ContentGeoResult>> executeContentGeoQuery(
        const ContentGeoQuery& q,
        const RequestContext& request
    ) const;
    
    // Filtered Vector Search: Pure vector search with attribute pre/post-filtering
    // No spatial constraints (use VectorGeoQuery for geo+vector)
    struct FilteredVectorSearchResult {
        std::string pk;
        float vector_distance = 0.0f;
        nlohmann::json entity;
    };
    /**
     * @brief Execute Filtered Vector Search.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<FilteredVectorSearchResult>> executeFilteredVectorSearch(
        const FilteredVectorSearchQuery& q
    ) const;
    
    // Radius Vector Search: Epsilon-based neighbors with attribute filtering
    // Returns all vectors within distance threshold (epsilon)
    struct RadiusVectorSearchResult {
        std::string pk;
        float vector_distance = 0.0f;
        nlohmann::json entity;
    };
    /**
     * @brief Execute Radius Vector Search.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<RadiusVectorSearchResult>> executeRadiusVectorSearch(
        const RadiusVectorSearchQuery& q
    ) const;
    
    // Content Search: Fulltext + Metadata filtering
    // Returns documents matching fulltext query and metadata filters
    struct ContentSearchResult {
        std::string pk;
        double bm25_score = 0.0;
        nlohmann::json entity;
    };
    /**
     * @brief Execute Content Search.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<ContentSearchResult>> executeContentSearch(
        const ContentSearchQuery& q
    ) const;

    // ------------------------------------------------------------------
    // Query Plan Visualisation
    // ------------------------------------------------------------------

    /**
     * @brief Build Explain Plan.
     * @param[in] q Input parameter.
     * @return Return value.
     */
    query::QueryPlanNode buildExplainPlan(const ConjunctiveQuery& q) const;

    /**
     * @brief List Collections.
     * @return Return value.
     */
    /**
     * @brief Lists collections through the engine's active storage provider.
     * @return Sorted collection names or a checked storage error.
     */
    [[nodiscard]] Result<std::vector<std::string>> listCollectionsChecked() const;

    /**
     * @brief Compatibility view of listCollectionsChecked().
     * @throws std::runtime_error when the storage provider is unavailable or a
     *         scan fails; it never converts that failure into empty success.
     */
    [[nodiscard]] std::vector<std::string> listCollections() const;

private:
    friend class ::themis::rag::RAGProvider;

    /**
     * @brief Resolve one exact ContentManager chunk locator to its stored text.
     * @param exact_source_key Exact `chunk:<id>` key already carried by a typed source reference.
     * @param expected_content_id Expected owning content ID; mismatches are treated as not found.
     * @return Stored non-whitespace text and source version, empty when the source is missing
     *         or identity mismatches, or a storage-corruption/input error when malformed.
     * @note Performs one exact RocksDB lookup; it never scans or guesses keys. Internal RAG bridge.
     */
    [[nodiscard]] Result<std::optional<std::pair<std::string, std::int64_t>>> readContentChunkText(
        std::string_view exact_source_key, std::string_view expected_content_id) const;

    /**
     * @brief Resolve one exact ingestion source row and validate its file identity.
     * @param exact_source_key Primary key carried by the typed ingestion source reference.
     * @param expected_source_file_id SHA-256 source identity carried by the indexed vector.
     * @return Stored non-whitespace chunk text, or an empty optional when the row is
     *         missing or its identity does not match; malformed storage is an error.
     * @note Performs one exact lookup in `ingestion_sources`; it does not scan or infer keys.
     */
    [[nodiscard]] Result<std::optional<std::string>> readIngestionSourceText(
        std::string_view exact_source_key, std::string_view expected_source_file_id) const;

    RocksDBWrapper* db_ = nullptr;  // Changed from reference to pointer to support nullptr in DI constructor
    SecondaryIndexManager* secIdx_ = nullptr;  // Changed from reference to pointer
    GraphIndexManager* graphIdx_ = nullptr;
    VectorIndexManager* vectorIdx_ = nullptr;  // Optional for Vector+Geo optimization
    SpatialIndexManager* spatialIdx_ = nullptr;  // Optional for Spatial pre-filtering
    StatisticsCollector* stats_collector_ = nullptr;  ///< Optional; for cardinality-based optimisation
    AqlDispatchOptions aql_dispatch_options_;
    ::themis::utils::AuditLogger* audit_logger_ = nullptr;  ///< Optional non-owning audit sink for query phase telemetry
    struct AuditConfigSnapshot {
        ::themis::utils::AuditLogger* audit_logger;
        std::chrono::milliseconds query_timeout_ms;
    };

    struct CollectionAccessConfigSnapshot {
        std::function<bool(const std::string&, const std::string&)> checker;
        std::string caller_id;
    };
    std::shared_ptr<const CollectionAccessConfigSnapshot> collection_access_config_;

    // ── Concurrency protection (Q4) ─────────────────────────────────────────
    mutable std::mutex config_mutex_;

    [[nodiscard]] AuditConfigSnapshot snapshotAuditConfig() const noexcept {
        /**
         * @brief Lk.
         * @param[in] config_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lk(config_mutex_);
        return AuditConfigSnapshot{audit_logger_, query_timeout_ms_};
    }

    /**
     * @brief Copies the collection access configuration for one query operation.
     * @return An owned checker and caller identity valid after the configuration lock is released.
     * @note Callers must invoke the copied checker without holding `config_mutex_`.
     */
    [[nodiscard]] CollectionAccessConfigSnapshot snapshotCollectionAccessConfig() const {
        std::shared_ptr<const CollectionAccessConfigSnapshot> snapshot;
        {
            std::lock_guard<std::mutex> lock(config_mutex_);
            snapshot = collection_access_config_;
        }
        return snapshot ? *snapshot : CollectionAccessConfigSnapshot{};
    }

    std::chrono::milliseconds query_timeout_ms_{30000};

    std::chrono::milliseconds lock_timeout_ms_{1000};
    
    // New interface-based dependencies (used with DI constructors)
    // When these are set, they take precedence over legacy pointers
    IStorageEnginePtr storage_;
    IIndexManagerPtr index_manager_;
    bool interface_mode_{false};

    [[nodiscard]] Result<std::optional<std::vector<std::uint8_t>>>
    readStorageBlob_(std::string_view key) const;
    [[nodiscard]] Result<std::vector<std::string>>
    executeAndKeysInjected_(const ConjunctiveQuery& q) const;
    [[nodiscard]] Result<std::vector<BaseEntity>>
    executeAndEntitiesInjected_(const ConjunctiveQuery& q) const;
    
    // Internal expression evaluator that wraps QueryEngine's evaluation logic
    // This is returned by get_expression_evaluator() to break circular dependencies
    class QueryExpressionEvaluator : public IExpressionEvaluator {
    public:
    ~QueryExpressionEvaluator() override = default;
        /**
         * @brief Query Expression Evaluator.
         * @param[in,out] engine Input/output parameter.
         * @return Return value.
         */
        explicit QueryExpressionEvaluator(QueryEngine* engine) 
            : engine_(engine) {}
        
        // Delegates to AQL parser + QueryEngine::evaluateCondition()
        bool evaluate(const std::string& expression, const void* context) const override;
        std::string get_expression_type() const override;

        /**
         * @brief Helpers for richer evaluation paths (non-override)
         * @param[in] expression Input parameter.
         * @param[in] context Input parameter.
         * @return True when the operation succeeds.
         */
        bool evaluateBoolean(std::string_view expression, const void* context) const;
        /**
         * @brief Can Evaluate.
         * @param[in] expression Input parameter.
         * @return True when the operation succeeds.
         */
        bool canEvaluate(std::string_view expression) const;
        
    private:
        QueryEngine* engine_;
    };
    
    /**
     * @brief Expression evaluation helpers (implemented in cpp)
     * @param[in] expr Input parameter.
     * @param[in] ctx Input parameter.
     * @return Return value.
     */
    Result<nlohmann::json> evaluateExpression(
        const std::shared_ptr<query::Expression>& expr,
        const EvaluationContext& ctx
    ) const;

    /**
     * @brief Intersect Sorted Lists.
     * @param[in] lists Input parameter.
     * @return Return value.
     */
    static std::vector<std::string> intersectSortedLists_(std::vector<std::vector<std::string>> lists);
    /**
     * @brief Union Sorted Lists.
     * @param[in] lists Input parameter.
     * @return Return value.
     */
    static std::vector<std::string> unionSortedLists_(std::vector<std::vector<std::string>> lists);

    /**
     * @brief Full-Scan Fallback: Durchsucht alle Reihen einer Tabelle und filtert per Prädikaten
     * @param[in] q Input parameter.
     * @return Return value.
     */
    Result<std::vector<std::string>> fullScanAndFilter_(
        const ConjunctiveQuery& q,
        const RequestContext* request = nullptr,
        StopReason* stop_reason = nullptr
    ) const;
    Result<std::vector<std::string>> executeAndKeysWithFallbackImpl_(
        const ConjunctiveQuery& q,
        bool optimize,
        const RequestContext* request,
        StopReason* stop_reason
    ) const;

    // Range-Unterstützung
    /**
     * @brief Execute And Keys Range Aware.
     * @param[in] q Query containing equality/range predicates and optional ordering.
     * @param request Optional request context; when supplied, index reads and sorting
     *        are checked at stage boundaries and key intersection polls every 64
     *        comparisons. Equality and range index iteration poll every 64 entries;
     *        sorting polls only at operation boundaries.
     * @param stop_reason Receives the cancellation/deadline cause when observed.
     * @return Matching keys, or an error without partial keys when stopped.
     */
    Result<std::vector<std::string>> executeAndKeysRangeAware_(
        const ConjunctiveQuery& q,
        const RequestContext* request = nullptr,
        StopReason* stop_reason = nullptr
    ) const;
    /**
     * @brief Materialize range-aware results while observing request cancellation.
     * @param q Query containing range predicates and/or ordering.
     * @param request Deadline and cancellation source used by key retrieval and hydration.
     * @param stop_reason Receives the stop cause when observed.
     * @return Entities, or an error with partial entities discarded on stop.
     * @note Individual index operations and storage reads remain synchronous; polling
     *       occurs at stage boundaries and during candidate processing/hydration.
     */
    Result<std::vector<BaseEntity>> executeAndEntitiesRangeAware_(
        const ConjunctiveQuery& q,
        const RequestContext& request,
        StopReason* stop_reason
    ) const;
    /**
     * @brief Execute the legacy unbounded range-aware entity path.
     * @param q Query containing range predicates and/or ordering.
     * @return Matching entities, or an execution error.
     */
    Result<std::vector<BaseEntity>> executeAndEntitiesRangeAware_(const ConjunctiveQuery& q) const;
    Result<std::vector<nlohmann::json>> loadAqlForRows_(
        const query::ForNode& for_node,
        const std::vector<std::shared_ptr<query::FilterNode>>& filters,
        const std::shared_ptr<query::SortNode>& sort,
        const RequestContext* request,
        StopReason* stop_reason) const;
};

// EvaluationContext Definition (moved from class body to avoid json dependency in header)
struct QueryEngine::EvaluationContext {
    std::unordered_map<std::string, nlohmann::json> bindings;
    // Optional: BM25/FULLTEXT score context, keyed by primary key ("_key")
    std::shared_ptr<std::unordered_map<std::string, double>> bm25_scores;
    
    // Phase 3: CTE materialization storage (legacy - use cte_cache for large CTEs)
    std::unordered_map<std::string, std::vector<nlohmann::json>> cte_results;
    
    // Phase 4.3: Managed CTE cache with spill-to-disk
    std::shared_ptr<query::CTECache> cte_cache;
    
    // Phase 3.4: Parent context for correlated subqueries
    const EvaluationContext* parent = nullptr;
    
    /**
     * @brief Bind.
     * @param[in] var Input parameter.
     * @param[in] value Input parameter.
     * @details Calls: std::move().
     */
    void bind(const std::string& var, nlohmann::json value) {
        bindings[var] = std::move(value);
    }
    
    std::optional<nlohmann::json> get(const std::string& var) const {
        // First check local bindings
        auto it = bindings.find(var);
        if (it != bindings.end()) {
          return std::make_optional(it->second);
        }
        
        // Phase 3.4: Check parent context for correlated variables
        if (parent) {
            return parent->get(var);
        }
        
        return std::nullopt;
    }
    
    void setBm25Scores(std::shared_ptr<std::unordered_map<std::string, double>> scores) {
        bm25_scores = std::move(scores);
    }
    double getBm25ScoreForPk(const std::string& pk) const {
        if (!bm25_scores) {
          return 0.0;
        }
        auto it = bm25_scores->find(pk);
        if (it == bm25_scores->end()) {
          return 0.0;
        }
        return it->second;
    }
    
    /**
     * @brief Phase 4.
     * @param[in] name Input parameter.
     * @param[in] results Input parameter.
     * @details 3: CTE access with cache fallback (out-of-line to avoid incomplete CTECache)
     */
    void storeCTE(const std::string& name, std::vector<nlohmann::json> results);
    /**
     * @brief Get CTE.
     * @param[in] name Input parameter.
     * @return Return value.
     */
    std::optional<std::vector<nlohmann::json>> getCTE(const std::string& name) const;
    
    // Phase 3.4: Create child context with parent chain
    EvaluationContext createChild() const {
        EvaluationContext child;
        child.parent = this;
        child.bm25_scores = bm25_scores; // Share BM25 scores
        child.cte_results = cte_results;  // Share CTE results
        child.cte_cache = cte_cache;      // Share CTE cache
        return child;
    }
};

} // namespace query
} // namespace themis
