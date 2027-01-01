/**
 * @file graph_index.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "index/temporal_graph.h"
#include <string>
#include <string_view>
#include <cstddef>
#include <vector>
#include <utility>
#include <optional>
#include <unordered_set>
#include <unordered_map>
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <functional>
#include <chrono>
#include <memory>

namespace themis {

#include "themis/export.h"

class BaseEntity;
class IExpressionEvaluator;

namespace utils {
    class AuditLogger;
}

/// GraphIndexManager
/// - Verwaltet Adjazenz-Indizes für gerichtete Kanten
/// - Key-Schema:
///   - Out: graph:out:<from_pk>:<edge_id>  -> value: <to_pk>
///   - In:  graph:in:<to_pk>:<edge_id>    -> value: <from_pk>
///   - Opt-in fresh-v2 mode uses the length-prefixed graph:v2: index-family
///     codec for edge documents and both adjacency directions.
/// - Atomare Operationen via WriteBatch
/// - In-Memory Topologie für O(1) Nachbarschaftsabfragen
/// - Saubere Fehler über Status-Rückgabe, kein Exception-API nach außen
/// - Optional: Audit Logging für Graph-Operationen (Phase 1 Knowledge Graph Protection)
///
/// Note: Windows DLL exports are handled centrally by the module target via
/// CMake's WINDOWS_EXPORT_ALL_SYMBOLS. Keeping the explicit class-level export
/// here creates inconsistent dllimport/dllexport bindings across translation
/// units and triggers C4273 in mixed build/import scenarios.
class GraphIndexManager {
public:
    /**
     * @brief Selects the on-disk graph-key format owned by this manager.
     * @note FreshV2 is intentionally host-selected. Its constructor accepts only
     *       an empty database or one carrying the matching v2 ownership marker;
     *       it never interprets legacy graph keys as v2 and provides no fallback.
     */
    enum class StorageMode {
        Legacy,
        FreshV2
    };

    struct AdjacencyInfo {
        std::string edgeId;
        std::string targetPk;
        std::string graphId; // multi-graph identifier
    };

    /**
     * @brief Stable error categories exposed by bounded graph providers.
     */
    enum class BoundedTraversalError {
        None,             ///< The operation succeeded.
        Input,            ///< Invalid identifiers or provider bounds.
        MissingStart,     ///< The exact start-node document is absent.
        MissingTarget,    ///< The exact target-node document is absent.
        WorkLimit,        ///< A vertex or edge execution limit was reached.
        Deadline,         ///< The cooperative traversal deadline expired.
        Cancelled,        ///< The work meter denied or failed further execution.
        MalformedGraph,   ///< A persisted graph record is missing or inconsistent.
        StorageFailure    ///< RocksDB, snapshot, iterator or database failure.
    };

    /**
     * @brief Operation status retaining the legacy fields consumed by callers.
     */
    struct Status {
        bool ok = true; ///< True when the operation completed successfully.
        std::string message; ///< Human-readable diagnostic on failure.
        static Status OK() { return {}; }
        static Status Error(std::string msg) { return Status{false, std::move(msg)}; }

        /**
         * @brief Return the typed classification of a bounded traversal error.
         * @return `None` for success, otherwise one of the stable bounded-provider
         *         categories. For non-bounded operations the result is StorageFailure.
         * @note This method preserves the Status ABI and source-compatible existing
         *       `ok`/`message` fields while exposing a structured outcome to new
         *       bounded-provider callers.
         */
        [[nodiscard]] BoundedTraversalError boundedTraversalError() const noexcept;
    };

    /**
     * @brief Exact edge selected as a bounded traversal parent edge.
     */
    struct BoundedTraversalEdge {
        std::string edgeId; ///< Exact edge identifier decoded from the document.
        std::string fromVertexId; ///< Exact source endpoint decoded from the document.
        std::string toVertexId; ///< Exact target endpoint decoded from the document.
        std::string graphId; ///< Exact selected graph scope for the decoded edge.
        std::string type; ///< Exact optional `_type` decoded from the edge document.
        double weight = 1.0; ///< Exact `_weight`/`weight`, or the legacy default.
    };

    /**
     * @brief One vertex in a bounded traversal and its discovery parent.
     */
    struct BoundedTraversalNode {
        std::string vertexId; ///< Exact canonical vertex identifier.
        std::size_t depth = 0; ///< Minimum edge depth or final path hop position.
        std::string parentVertexId; ///< Empty for the root; otherwise exact parent ID.
        std::string parentEdgeId; ///< Empty for the root; otherwise exact discovery edge ID.
    };

    /**
     * @brief Complete bounded traversal result, never a truncated publication.
     */
    struct BoundedTraversalResult {
        std::vector<BoundedTraversalNode> nodes; ///< BFS order or shortest-path order.
        std::size_t edgesExamined = 0; ///< Adjacency candidates charged by the provider.
        std::vector<BoundedTraversalEdge> edges; ///< BFS discovery or path edges in node order.
    };

    struct EdgeMutationResult {
        Status status;
        std::string edgeId;
        std::optional<std::string> previousFrom;
        std::optional<std::string> previousTo;
        std::optional<std::string> previousGraphId;
        bool committedChange = false;
    };

    /**
     * @brief Meter for graph traversal candidates and serialized content.
     * @param candidates Number of newly examined candidates.
     * @param content_bytes Serialized bytes about to be decoded or processed.
     * @return True to continue; false stops traversal without returning partial results.
     */
    using BoundedTraversalWorkMeter =
        std::function<bool(std::size_t candidates, std::size_t content_bytes)>;

    /**
     * @brief Construct a graph manager with legacy storage behavior.
     * @param db Open RocksDB wrapper that outlives the manager.
     * @throws std::runtime_error when the database carries an explicit graph
     *         storage marker that excludes legacy access.
     */
    explicit GraphIndexManager(RocksDBWrapper& db);

    /**
     * @brief Construct a graph manager for the explicitly selected storage contract.
     * @param db Open RocksDB wrapper that outlives the manager.
     * @param storage_mode Legacy default or explicit FreshV2 for a fresh
     *        Developer DB. FreshV2 has no legacy fallback.
     * @throws std::runtime_error when the selected mode cannot inspect ownership,
     *         FreshV2 cannot mark an empty database, or a marked database contains
     *         incompatible, legacy, malformed or unsupported graph keys.
     * @note Mode is immutable. Only Legacy is retained by default so existing
     *       deployments are unchanged.
     */
    GraphIndexManager(RocksDBWrapper& db, StorageMode storage_mode);

    /// @brief Return the immutable storage mode selected at construction.
    [[nodiscard]] StorageMode storageMode() const noexcept;

    /** @brief Return whether this manager owns indexes for the exact wrapper object. */
    [[nodiscard]] bool isBoundTo(const RocksDBWrapper& db) const noexcept;

    /**
     * @brief Read one edge document through the selected mode's exact key.
     * @param edgeId Edge identifier used by the manager-owned document key.
     * @return Serialized edge bytes, or std::nullopt when absent.
     * @note FreshV2 never probes legacy `edge:` keys.
     */
    [[nodiscard]] std::optional<std::vector<uint8_t>>
    readEdgeDocument(std::string_view edgeId) const;

    /**
     * @brief Read one graph-scoped edge document through the selected mode.
     * @param edgeId Canonical edge identifier.
     * @param graphId Exact graph scope. An empty legacy scope selects an
     *        unscoped document; FreshV2 requires non-empty scope and verifies
     *        the stored `_graph` before publication.
     * @return Status plus the exact serialized document, or OK plus nullopt
     *         when absent. No legacy/FreshV2 fallback is performed.
     */
    [[nodiscard]] std::pair<Status, std::optional<std::vector<uint8_t>>>
    readEdgeDocument(std::string_view edgeId, std::string_view graphId) const;

    /**
     * @brief Read one node document through the manager's exact storage mode.
     * @param vertexId Canonical node identifier.
     * @return Stored bytes, or an empty optional when absent.
     * @note No fallback between legacy and fresh-v2 keyspaces is performed.
     */
    [[nodiscard]] std::optional<std::vector<uint8_t>>
    readNodeDocument(std::string_view vertexId) const;

    /**
     * @brief Read one graph-scoped node document through the selected mode.
     * @param vertexId Canonical node identifier.
     * @param graphId Exact legacy graph scope; validated in all modes.
     * @return Status plus the exact serialized document, or OK plus nullopt
     *         when absent. Legacy uses `node:<graph>:<vertex>`; FreshV2 uses
     *         only its owner-selected node key. No fallback is performed.
     */
    [[nodiscard]] std::pair<Status, std::optional<std::vector<uint8_t>>>
    readNodeDocument(std::string_view vertexId, std::string_view graphId) const;

    /**
     * @brief Read the staged edge after ownership-safe transaction writes.
     * @param edgeId Canonical edge identifier.
     * @param transaction Active manager-capable transaction.
     * @return Stored/staged bytes, absence, or a storage error encoded by Status.
     */
    [[nodiscard]] std::pair<Status, std::optional<std::vector<uint8_t>>>
    readEdgeDocument(
        std::string_view edgeId,
        RocksDBWrapper::TransactionWrapper& transaction);

    /**
     * @brief Read the staged node after ownership-safe transaction writes.
     * @param vertexId Canonical node identifier.
     * @param transaction Active manager-capable transaction.
     * @return Stored/staged bytes, absence, or a storage error encoded by Status.
     */
    [[nodiscard]] std::pair<Status, std::optional<std::vector<uint8_t>>>
    readNodeDocument(
        std::string_view vertexId,
        RocksDBWrapper::TransactionWrapper& transaction);
    
    // Set optional audit logger for tracking graph operations (Phase 1)
    void setAuditLogger(std::shared_ptr<utils::AuditLogger> logger, std::string user_context = "system");
    
    // Set user context for audit logging
    void setUserContext(std::string user_id);
    
    // Phase 4: Set optional expression evaluator for advanced filtering
    void setExpressionEvaluator(std::shared_ptr<IExpressionEvaluator> evaluator);
    
    // Get expression evaluator
    std::shared_ptr<IExpressionEvaluator> getExpressionEvaluator() const;


    // Topologie aus RocksDB laden (optional beim Start)
    Status rebuildTopology();

    /// Edge-Operationen (Edge-Entity benötigt Felder: id, _from, _to)
    /// 
    /// @brief Fügt eine Kante zum Graphen hinzu (atomare Operation über WriteBatch).
    /// 
    /// @param edge BaseEntity mit erforderlichen Feldern:
    ///   - id: Eindeutige Kanten-ID (non-empty)
    ///   - _from: Quell-Knoten-ID (non-empty, fail-closed QW-45 Guard)
    ///   - _to: Ziel-Knoten-ID (non-empty, fail-closed QW-45 Guard)
    /// 
    /// @return Status::OK() after the edge document and both adjacency keys
    ///         commit, or Status::Error() for invalid input, unreadable/malformed
    ///         existing data, ambiguous legacy identity/endpoints, or commit
    ///         failure.
    /// 
    /// @note **QW-45 Fail-Closed Guard:** Empty or missing _from/_to node IDs are rejected
    ///       before persistence to prevent graph topology corruption. The guards ensure that
    ///       every edge has valid, non-empty source and target node references. Any validation
    ///       failure returns Status::Error() immediately (fail-closed behavior).
    /// @note Repeating the same ID atomically replaces its document and
    ///       endpoints. The old outgoing/incoming keys are deleted in the same
    ///       RocksDB batch. A loaded topology is changed while holding its
    ///       publication lock, and only after commit; failed commits leave the
    ///       previously published topology unchanged.
    /// @note The manager-owned path holds the wrapper's graph-writer capability
    ///       from committed-record preflight through batch commit. Caller-owned
    ///       batch and transaction overloads fail closed because their commit
    ///       lifetime cannot be fenced by the manager.
    /// @thread_safety Concurrent manager-owned mutations are serialized by the
    ///       wrapper graph writer. Topology readers observe the complete old or
    ///       committed replacement after an internally synchronized publication.
    /// @warning The legacy writer rejects ':' in id, _from, and _to. Generic
    /// wrapper writes to graph key prefixes are rejected. Mutable raw RocksDB
    /// handles remain outside this capability boundary.
    /// @brief Persist a graph node through the manager-owned graph writer fence.
    /// @param node Entity whose primary key is the canonical vertex ID.
    /// @return OK after commit; error for invalid IDs, DB failure, or batch failure.
    /// @throws None. Storage and commit failures are returned as Status errors.
    Status putNode(const BaseEntity& node);

    Status addEdge(const BaseEntity& edge);

    /**
     * @brief Adds or atomically replaces an edge and reports its fenced prior identity.
     * @param edge Edge entity with non-empty id, _from and _to fields.
     *        Separator-bearing components are accepted only in FreshV2 mode.
     * @return Commit status plus the prior committed endpoints/graph identity when
     *         the edge existed. `committedChange` is true only after RocksDB commit.
     * @note The previous identity is captured under the same graph-writer fence as
     *       the replacement, so transport-side incremental notifications cannot
     *       observe a different concurrently committed predecessor.
     * @thread_safety Concurrent mutations are serialized by the manager-owned
     *               graph-writer fence; readers observe old or committed topology.
     */
    [[nodiscard]] EdgeMutationResult addEdgeWithOutcome(const BaseEntity& edge);

    /**
     * @brief Atomically deletes one committed edge document and its adjacency.
     * @param edgeId Non-empty edge identifier; separators are accepted only
     *        in FreshV2 mode.
     * @return Status::OK() if deleted or already absent; Status::Error() when
     *         existing identity/endpoints are invalid, ambiguous, unreadable,
     *         or the batch cannot commit.
     * @note Topology is invalidated/published only after commit. Repeating a
     *       delete is idempotent.
     * @thread_safety Uses the same manager-owned graph-write and topology
     *       publication synchronization as addEdge().
     */
    Status deleteEdge(std::string_view edgeId);

    /**
     * @brief Atomically deletes an edge and reports its fenced prior identity.
     * @param edgeId Non-empty, separator-free edge identifier.
     * @return Commit status plus prior endpoints/graph identity. A missing edge is
     *         a successful idempotent outcome with `committedChange == false`.
     * @thread_safety Uses the same manager-owned graph-writer fence as addEdgeWithOutcome().
     */
    [[nodiscard]] EdgeMutationResult deleteEdgeWithOutcome(std::string_view edgeId);

    // Varianten für Transaktionen: nutzen bestehende WriteBatch
    /// @brief Caller-owned graph batches fail closed.
    /// @param edge Edge with non-empty, unambiguous id, _from, and _to fields.
    /// @param batch Active batch that remains owned by the caller.
    /// @return Status::Error(); graph mutations require a manager-owned,
    ///         fenced batch. Other caller-staged operations are unaffected.
    Status addEdge(const BaseEntity& edge, RocksDBWrapper::WriteBatchWrapper& batch);
    Status deleteEdge(std::string_view edgeId, RocksDBWrapper::WriteBatchWrapper& batch);

    // MVCC Transaction Varianten
    /// @brief Stage an edge through a transaction-owned graph capability.
    /// @param edge Edge with non-empty, unambiguous id, _from, and _to fields.
    /// @param txn Active transaction; its lifetime retains the graph writer lock.
    /// @return OK only after exact document and both adjacency mutations are staged.
    /// @note The topology cache is conservatively invalidated, never changed
    ///       before commit. Callers must roll back a failed transaction.
    Status addEdge(const BaseEntity& edge, RocksDBWrapper::TransactionWrapper& txn);
    /**
     * @brief Stage an edge and capture its exact fenced predecessor identity.
     * @param edge Edge with non-empty, unambiguous id, _from, and _to fields.
     * @param txn Active manager-capable transaction.
     * @param[out] outcome Predecessor identity and canonical edge ID on a
     *        successful staging result; unchanged endpoint state on failure.
     * @return OK only when document and adjacency mutations are staged.
     * @note `committedChange` is deliberately false until the caller commits;
     *       the returned predecessor remains valid for the transaction that
     *       acquired the graph writer capability.
     */
    Status addEdge(
        const BaseEntity& edge,
        RocksDBWrapper::TransactionWrapper& txn,
        EdgeMutationResult& outcome);
    /// @brief Stage a node document in an exact manager-owned transaction.
    /// @param node Node whose primary key is the canonical vertex ID.
    /// @param txn Active transaction retaining the graph writer capability.
    /// @return OK only when the exact mode-selected node key is staged.
    Status putNode(const BaseEntity& node,
                   RocksDBWrapper::TransactionWrapper& txn);
    /// @brief Stage deletion of an orphan node document.
    /// @param vertexId Non-empty canonical node identifier.
    /// @param txn Active transaction retaining the graph writer capability.
    /// @return OK when absent/already deleted; error while any outgoing or
    ///         incoming adjacency is present.
    Status deleteEdge(std::string_view edgeId, RocksDBWrapper::TransactionWrapper& txn);
    /**
     * @brief Stage an edge delete and return its exact fenced graph identity.
     * @param edgeId Canonical edge identifier.
     * @param txn Active manager-capable transaction.
     * @param[out] graphId Previous `_graph` value normalized to `default`
     *        when absent/empty. Set to `default` for an idempotent missing edge.
     * @return OK only after exact document/adjacency deletion staging.
     */
    Status deleteEdge(
        std::string_view edgeId,
        RocksDBWrapper::TransactionWrapper& txn,
        std::string& graphId);
    /**
     * @brief Stage edge deletion and report the exact fenced predecessor.
     * @param edgeId Canonical edge identifier.
     * @param txn Active manager-capable transaction.
     * @param[out] outcome Exact prior endpoints/graph identity. An idempotent
     *        missing edge reports `committedChange=false`.
     * @return OK only after deletion staging succeeds.
     * @note As with addEdge, the outcome becomes committed only after the
     *       containing transaction commits; failed transactions must roll back.
     */
    Status deleteEdge(
        std::string_view edgeId,
        RocksDBWrapper::TransactionWrapper& txn,
        EdgeMutationResult& outcome);
    Status deleteNode(std::string_view vertexId,
                      RocksDBWrapper::TransactionWrapper& txn);

    /// Create a generic write batch. Graph mutations through this batch currently
    /// fail closed; atomic caller-owned graph batches are not supported.
    std::unique_ptr<RocksDBWrapper::WriteBatchWrapper> createWriteBatch();

    // Nachbarschaftsabfragen (nutzt In-Memory falls verfügbar, sonst RocksDB)
    std::pair<Status, std::vector<std::string>> outNeighbors(std::string_view fromPk) const;
    std::pair<Status, std::vector<std::string>> inNeighbors(std::string_view toPk) const;

    // Nachbarschaft mit Kanten-IDs (für RETURN e/p)
    std::pair<Status, std::vector<AdjacencyInfo>> outAdjacency(std::string_view fromPk) const;
    std::pair<Status, std::vector<AdjacencyInfo>> inAdjacency(std::string_view toPk) const;

    // Shortest-Path-Algorithmen (gewichtete Graphen)
    // Weight wird aus Edge-Entity-Feld "_weight" gelesen (default: 1.0)
    struct PathResult {
        std::vector<std::string> path;  // Knoten vom Start zum Ziel
        double totalCost = 0.0;
    };
    
    // Path Constraints for advanced traversal control
    struct PathConstraints {
        bool unique_vertices = false;      // No vertex visited twice (cycle detection)
        bool unique_edges = false;         // No edge traversed twice
        std::unordered_set<std::string> forbidden_vertices;  // Blacklist vertices
        std::unordered_set<std::string> forbidden_edges;     // Blacklist edges
        std::unordered_set<std::string> required_vertices;   // Must-visit vertices
        int max_edge_count = -1;           // Limit edges per path (-1 = unlimited)
        int min_edge_count = 0;            // Minimum edges per path
    };

    // Sprint B: Temporal Graph Extensions
    // Traversal with temporal filtering (edges must be valid at specified timestamp)
    std::pair<Status, std::vector<std::string>> bfsAtTime(
        std::string_view startPk,
        int64_t timestamp_ms,
        int maxDepth = 3
    ) const;
    
    /// Find the shortest path whose edges are valid at the supplied timestamp.
    /// @param startPk Start vertex primary key; must not be empty.
    /// @param targetPk Target vertex primary key; must not be empty.
    /// @param timestamp_ms Timestamp at which edges must be valid.
    /// @return The shortest valid path, or an error status when no path exists.
    std::pair<Status, PathResult> dijkstraAtTime(
        std::string_view startPk,
        std::string_view targetPk,
        int64_t timestamp_ms
    ) const;

    /// Find a shortest temporally valid path with an optional edge-count bound.
    /// @param startPk Start vertex primary key; must not be empty.
    /// @param targetPk Target vertex primary key; must not be empty.
    /// @param timestamp_ms Timestamp at which edges must be valid.
    /// @param max_edge_count Non-negative maximum number of edges, or -1 for no limit.
    /// @return The shortest valid path, or an error status for invalid input or when no path satisfies the constraints.
    std::pair<Status, PathResult> dijkstraAtTime(
        std::string_view startPk,
        std::string_view targetPk,
        int64_t timestamp_ms,
        int max_edge_count
    ) const;

    // Sprint B Extended: Time-Range Queries
    // Find all edges valid during a time window (any overlap)
    struct EdgeInfo {
        std::string edgeId;
        std::string fromPk;
        std::string toPk;
        std::optional<int64_t> valid_from;
        std::optional<int64_t> valid_to;
    };
    
    std::pair<Status, std::vector<EdgeInfo>> getEdgesInTimeRange(
        int64_t range_start_ms,
        int64_t range_end_ms,
        bool require_full_containment = false
    ) const;
    
    // Find edges from specific node valid in time range
    std::pair<Status, std::vector<EdgeInfo>> getOutEdgesInTimeRange(
        std::string_view fromPk,
        int64_t range_start_ms,
        int64_t range_end_ms,
        bool require_full_containment = false
    ) const;

    // ===== Temporal Aggregations =====
    enum class Aggregation { COUNT, SUM, AVG, MIN, MAX };

    struct TemporalAggregationResult {
        size_t count = 0;
        double value = 0.0; // SUM for SUM, AVG for AVG, MIN/MAX as appropriate
    };

    /// Aggregate a numeric edge property across edges matching the time range.
    /// - property: the numeric field name on the Edge entity (e.g. "_weight" or "cost")
    /// - agg: aggregation type (COUNT, SUM, AVG, MIN, MAX)
    /// - range_start_ms / range_end_ms: time window
    /// - require_full_containment: if true only include fully contained edges
    /// - optional edge_type: if provided, only consider edges with matching _type
    std::pair<Status, TemporalAggregationResult> aggregateEdgePropertyInTimeRange(
        std::string_view property,
        Aggregation agg,
        int64_t range_start_ms,
        int64_t range_end_ms,
        bool require_full_containment = false,
        std::optional<std::string_view> edge_type = std::nullopt
    ) const;

    // Temporal aggregations over time ranges
    std::pair<Status, TemporalStats> getTemporalStats(
        int64_t range_start_ms,
        int64_t range_end_ms,
        bool require_full_containment = false
    ) const;

    // Traversierungen
    std::pair<Status, std::vector<std::string>> bfs(
        std::string_view startPk,
        int maxDepth = 3
    ) const;

    // BFS with edge type filtering and graph scope (server-side)
    std::pair<Status, std::vector<std::string>> bfs(
        std::string_view startPk,
        int maxDepth,
        std::string_view edge_type,
        std::string_view graph_id
    ) const;

    /**
     * @brief Traverse outgoing edges in one property graph with explicit work limits.
     * @param startPk Start vertex ID; non-empty and at most 1024 bytes. ':' is
     *        rejected by Legacy mode and preserved by FreshV2.
     * @param graphId Graph scope; same limits apply. It may contain ':' in
     *        FreshV2 and is matched from the edge document.
     * @param maxDepth Maximum number of edges from the start vertex, from 0 through 8.
     * @param maxVertices Maximum returned vertices, including the start, from 1 through 4096.
     * @param maxEdges Maximum incoming preflight and outgoing traversal entries
     *        examined combined, from 1 through 65536.
     * @param timeout Maximum cooperative traversal duration, from 1 ms through 30 s.
     * @param edgeType Optional exact `_type` filter; an empty value accepts every edge type.
     * @param workMeter Optional synchronous callback charged before processing each
     *        scoped adjacency entry and before decoding each edge document.
     *        The callback is not retained and should be fast and non-blocking.
     * @return Breadth-first ordered vertices with their minimum depth, exact parent-edge
     *         records and examined-edge count, or an error when validation, storage reads,
     *         iterator status, a work limit, or the work meter denies further processing.
     *         The count includes incoming preflight and outgoing traversal entries, not
     *         unique edges. Each non-root node identifies its parent vertex and edge, and
     *         `edges` contains the corresponding exact decoded discovery records.
     * @note Limit and timeout failures return no partial result. The timeout is checked between
     *       storage operations and cannot interrupt an individual synchronous RocksDB read.
     *       At nonzero depth, incoming entries across the selected graph are first
     *       checked against outgoing entries, even outside the reachable subgraph.
     *       Malformed or inconsistent incoming entries fail, as does budget exhaustion.
     *       The preflight and each examined outgoing adjacency, its edge document and matching incoming
     *       adjacency are checked in one RocksDB snapshot, acquired after input validation;
     *       concurrent commits after that point are not visible. Missing or mismatched
     *       incoming entries fail the traversal, even for edges excluded by edgeType.
     *       Callers must keep the database open for the duration of the call.
     *       This traversal does not enforce caller authorization, prove adjacency
     *       completeness or ownership, or resolve key collisions.
     *       The meter accounts serialized edge-document bytes after retrieval but before decode.
     *       Standard callback exceptions become traversal errors; non-standard exceptions
     *       propagate to the caller.
     */
    [[nodiscard]] std::pair<Status, BoundedTraversalResult> boundedBfs(
        std::string_view startPk,
        std::string_view graphId,
        int maxDepth,
        std::size_t maxVertices,
        std::size_t maxEdges,
        std::chrono::milliseconds timeout,
        std::string_view edgeType = {},
        const BoundedTraversalWorkMeter& workMeter = {}
    ) const;
    /// @brief Bounded BFS bound to one caller-owned committed snapshot.
    [[nodiscard]] std::pair<Status, BoundedTraversalResult> boundedBfs(
        const RocksDBWrapper::SnapshotHandle& snapshot,
        std::string_view startPk, std::string_view graphId, int maxDepth,
        std::size_t maxVertices, std::size_t maxEdges,
        std::chrono::milliseconds timeout, std::string_view edgeType = {},
        const BoundedTraversalWorkMeter& workMeter = {}) const;

    /**
     * @brief Find a direct, hop-bounded shortest path in one graph snapshot.
     * @param startPk Exact canonical start-node ID; non-empty and at most 1024 bytes.
     *        `:` is rejected by Legacy mode and preserved by FreshV2.
     * @param targetPk Exact canonical target-node ID with the same constraints.
     * @param graphId Exact graph scope; at most 1024 bytes. `:` is rejected by Legacy.
     * @param maxHops Maximum number of path edges, from 0 through 10.
     * @param maxVertices Maximum distinct discovered vertices including the start,
     *        from 1 through 4096.
     * @param maxEdges Maximum outgoing adjacency entries examined, from 1 through 65536.
     * @param timeout Cooperative execution deadline, from 1 ms through 30 s.
     * @param edgeType Optional exact `_type` filter; empty accepts every edge type.
     * @param workMeter Optional synchronous callback charged for adjacency candidates
     *        and serialized node/edge-document bytes before decode.
     * @return A path whose nodes are ordered from start to target and whose `edges`
     *         contain the exact decoded edge documents in path order. Both endpoints
     *         are validated from exact node keys in the same RocksDB snapshot. If no
     *         path exists within `maxHops`, the call succeeds with an empty path.
     * @note Missing endpoints, invalid input, work-limit, deadline, cancellation,
     *       malformed graph and storage failures are available through
     *       `Status::boundedTraversalError()`. A failure never publishes a partial path.
     *       Edge scanning stops immediately after the target is discovered. Limits and
     *       cancellation are checked before document decoding and again before result
     *       publication. No legacy/FreshV2 fallback and no unbounded traversal is used.
     *       The timeout cannot interrupt one synchronous RocksDB read.
     */
    [[nodiscard]] std::pair<Status, BoundedTraversalResult> boundedShortestPath(
        std::string_view startPk,
        std::string_view targetPk,
        std::string_view graphId,
        int maxHops,
        std::size_t maxVertices,
        std::size_t maxEdges,
        std::chrono::milliseconds timeout,
        std::string_view edgeType = {},
        const BoundedTraversalWorkMeter& workMeter = {}
    ) const;
    /// @brief Bounded shortest path bound to one caller-owned snapshot.
    [[nodiscard]] std::pair<Status, BoundedTraversalResult> boundedShortestPath(
        const RocksDBWrapper::SnapshotHandle& snapshot,
        std::string_view startPk, std::string_view targetPk,
        std::string_view graphId, int maxHops, std::size_t maxVertices,
        std::size_t maxEdges, std::chrono::milliseconds timeout,
        std::string_view edgeType = {},
        const BoundedTraversalWorkMeter& workMeter = {}) const;

    /// @brief Exact node document read from one caller-owned snapshot.
    [[nodiscard]] std::pair<Status, std::optional<std::vector<uint8_t>>>
    readNodeDocument(const RocksDBWrapper::SnapshotHandle& snapshot,
                     std::string_view vertexId,
                     std::string_view graphId) const;

    // Dijkstra: Kürzester Pfad von start zu target
    std::pair<Status, PathResult> dijkstra(
        std::string_view startPk,
        std::string_view targetPk
    ) const;

    // Dijkstra with edge type filtering and graph scope (server-side)
    std::pair<Status, PathResult> dijkstra(
        std::string_view startPk,
        std::string_view targetPk,
        std::string_view edge_type,
        std::string_view graph_id
    ) const;
    
    // BFS with path constraints
    std::pair<Status, std::vector<std::string>> bfsWithConstraints(
        std::string_view startPk,
        int maxDepth,
        const PathConstraints& constraints,
        std::string_view edge_type = "",
        std::string_view graph_id = ""
    ) const;
    
    // Dijkstra with path constraints
    std::pair<Status, PathResult> dijkstraWithConstraints(
        std::string_view startPk,
        std::string_view targetPk,
        const PathConstraints& constraints,
        std::string_view edge_type = "",
        std::string_view graph_id = ""
    ) const;

    // A*: Kürzester Pfad mit Heuristik (optional)
    // heuristic: Funktion die Schätzkosten von einem Knoten zum Ziel liefert
    using HeuristicFunc = std::function<double(const std::string& node)>;
    std::pair<Status, PathResult> aStar(
        std::string_view startPk,
        std::string_view targetPk,
        HeuristicFunc heuristic = nullptr
    ) const;

    // Statistiken
    size_t getTopologyNodeCount() const;
    size_t getTopologyEdgeCount() const;

    /// Return all vertex IDs present in the in-memory topology (sources and
    /// targets of all edges added via addEdge). When the topology has not been
    /// loaded, returns an empty vector. Thread-safe.
    std::vector<std::string> getAllVertices() const;

    // Edge attribute retrieval (for weighted graph algorithms)
    // Returns edge weight from specified attribute (default: "_weight")
    // Falls back to 1.0 if attribute doesn't exist or edge not found
    double getEdgeWeight(std::string_view graphId, std::string_view edgeId, 
                        std::string_view weightAttribute = "_weight") const;

    // General string field accessor for edge entities.
    // Tries key formats: "edge:<graphId>:<edgeId>" and "edge:<edgeId>".
    // Returns nullopt if the edge or field does not exist.
    std::optional<std::string> getEdgeField(std::string_view edgeId,
                                            std::string_view fieldName) const;

    /**
     * @brief Result states for retrieving a graph vertex and all of its properties.
     */
    enum class NodePropertiesStatus {
        Found,                 ///< Canonical graph node exists and decoded successfully.
        NotFound,              ///< Canonical graph node key does not exist.
        InvalidInput,          ///< Vertex ID is empty, oversized, qualified or contains controls.
        DatabaseUnavailable,   ///< RocksDB is closed or closing.
        StorageError,          ///< RocksDB failed with a status other than NotFound.
        DeserializationError   ///< Stored bytes could not be decoded as a BaseEntity.
    };

    /**
     * @brief Full graph-node lookup result.
     * @details properties is meaningful only when status is Found.
     */
    struct NodePropertiesResult {
        NodePropertiesStatus status = NodePropertiesStatus::NotFound; ///< Lookup outcome.
        BaseEntity properties; ///< Decoded entity populated only when status is Found.
    };

    /**
     * @brief Read all properties for one graph vertex from its canonical key.
     * @param vertexId Unqualified, non-empty vertex primary key of at most
     *        1024 bytes; control characters and ':' are not supported.
     * @return Found and the decoded entity, NotFound, InvalidInput,
     *         DatabaseUnavailable, StorageError, or DeserializationError.
     * @note Uses only KeySchema::makeGraphNodeKey(vertexId), performs one exact
     *       point read and one entity decode, and never scans or falls back to
     *       another key namespace. The returned entity is owned by the result.
     *       FreshV2 stores no legacy node documents and always returns NotFound;
     *       transports may report this as an explicit unsupported operation.
     */
    [[nodiscard]] NodePropertiesResult getNodeProperties(
        std::string_view vertexId) const;

    // General string field accessor for vertex (node) entities.
    // Uses key format: "node:<vertexId>" (KeySchema::makeGraphNodeKey).
    // Returns nullopt if the vertex or field does not exist.
    std::optional<std::string> getNodeField(std::string_view vertexId,
                                            std::string_view fieldName) const;

    // Optional: provide FieldEncryption for encrypting sensitive edge fields
    void setFieldEncryption(std::shared_ptr<class FieldEncryption> fe) { field_encryption_ = fe; }

    // Returns a deduplicated list of all vertex IDs present in the in-memory
    // topology (union of source vertices in outEdges_ and target vertices in
    // inEdges_).  Returns an empty vector when the topology has not been
    // populated yet.
    std::pair<Status, std::vector<std::string>> allVertices() const;

private:
    RocksDBWrapper& db_;
    StorageMode storage_mode_ = StorageMode::Legacy;

    [[nodiscard]] std::string nodeKey_(std::string_view vertexId) const;
    [[nodiscard]] std::string edgeKey_(std::string_view edgeId) const;
    [[nodiscard]] std::string outKey_(std::string_view fromPk,
                                       std::string_view edgeId) const;
    [[nodiscard]] std::string inKey_(std::string_view toPk,
                                      std::string_view edgeId) const;
    [[nodiscard]] std::string outPrefix_() const;
    [[nodiscard]] std::string outPrefix_(std::string_view fromPk) const;
    [[nodiscard]] std::string inPrefix_() const;
    [[nodiscard]] std::string inPrefix_(std::string_view toPk) const;
    void initializeFreshV2Storage_();

    // ========================================================================
    // Thread Safety: Lock Hierarchy (Phase 3 A-5 Circular Lock Ordering)
    // ========================================================================
    // 
    // LOCK HIERARCHY (prevents deadlocks via consistent acquisition order):
    //   Tier 1 (Global):    topology_mutex_      ← Acquire FIRST
    //   Tier 2 (Partition): [reserved for future partition locks]
    //   Tier 3 (Element):   [reserved for future element-level locks]
    // 
    // INVARIANT: All code paths must acquire locks in order Tier 1 → Tier 2 → Tier 3.
    //            Violating this order creates deadlock risk. ThreadSanitizer detects violations.
    //            See: https://github.com/google/sanitizers/wiki/ThreadSanitizerDeadlockDetector
    //
    // In-Memory Adjazenzlisten (thread-safe via topology_mutex_)
    mutable std::shared_mutex topology_mutex_;  // Tier 1: Global topology lock
    std::unordered_map<std::string, std::vector<AdjacencyInfo>> outEdges_; // fromPk -> [(edgeId, toPk)]
    std::unordered_map<std::string, std::vector<AdjacencyInfo>> inEdges_;  // toPk -> [(edgeId, fromPk)]
    std::atomic<bool> topologyLoaded_{false};

    // Hilfsfunktionen
    void addEdgeToTopology_(const std::string& edgeId, const std::string& from, const std::string& to, const std::string& graphId = "");
    void removeEdgeFromTopology_(const std::string& edgeId, const std::string& from, const std::string& to, const std::string& graphId = "");
    void addEdgeToTopologyUnlocked_(const std::string& edgeId, const std::string& from, const std::string& to, const std::string& graphId = "");
    void removeEdgeFromTopologyUnlocked_(const std::string& edgeId, const std::string& from, const std::string& to, const std::string& graphId = "");
    
    // Edge-Weight-Parsing (liest _weight aus Edge-Entity, default 1.0)
    double getEdgeWeight_(std::string_view graphId, std::string_view edgeId) const;

    // Edge-Type-Parsing (liest _type aus Edge-Entity, empty wenn nicht gesetzt)
    std::string getEdgeType_(std::string_view graphId, std::string_view edgeId) const;

    // Parse keys: graph:out:<graph_id>:<fromPk>:<edgeId>
    static bool parseOutKey_(std::string_view key, std::string& graphId, std::string& fromPk, std::string& edgeId);
    // Parse keys: graph:in:<graph_id>:<toPk>:<edgeId>
    static bool parseInKey_(std::string_view key, std::string& graphId, std::string& toPk, std::string& edgeId);
    
    static std::vector<uint8_t> toBytes(std::string_view sv);

    // Optional FieldEncryption instance (not owned)
    std::shared_ptr<class FieldEncryption> field_encryption_;
    
    // Phase 1: Optional AuditLogger for knowledge graph protection
    std::shared_ptr<utils::AuditLogger> audit_logger_;
    std::string user_context_ = "system";  // Default user context
    
    // Phase 4: Optional ExpressionEvaluator for advanced filtering
    std::shared_ptr<IExpressionEvaluator> expression_evaluator_;
    
    // Helper: Log audit event if logger is set
    void logAuditEvent_(const std::string& event_type, const std::string& resource, 
                       const std::string& operation, size_t count = 0, int depth = 0) const;
};

} // namespace themis
