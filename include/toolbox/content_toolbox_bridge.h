/**
 * @file content_toolbox_bridge.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.1.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

// ContentToolboxBridge bridges the content/ processing + storage layer
// with the toolbox/ ingestion pipeline.
//
// Dependency direction: toolbox/ → content/ (permitted).
//                       content/ → toolbox/ is FORBIDDEN.
//
// Both headers are included here because this bridge class sits in
// toolbox/ and explicitly wires the two subsystems together.

#include "toolbox/ingestion_toolbox.h"
#include "content/content_manager.h"
#include "ingestion/ingestion_sinks.h"
#include "ingestion/base_entity.h"
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace themis {
namespace toolbox {

// ─────────────────────────────────────────────────────────────────────────────
// ContentToolboxBridge
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Unified ingest entry-point that combines ContentManager's
 *        security/storage layer with the IngestionToolbox enrichment pipeline.
 *
 * ## Motivation
 *
 * `ContentManager` handles:
 *  - Malware scanning & abuse detection (`ContentSecurity`)
 *  - Deduplication (`DeduplicationChecker`)
 *  - Blob storage to RocksDB with optional encryption
 *  - Chunking, embedding generation, VectorIndex storage
 *
 * `IngestionToolbox` handles:
 *  - NER (legal / generic)
 *  - Deontic extraction
 *  - Graph entity assembly
 *  - Graph store sink (`IGraphWriter`)
 *  - Vector store sink (`IVectorWriter`)
 *
 * A single `ingest()` call on this bridge runs both pipelines and returns
 * a combined result so callers never need to coordinate them manually.
 *
 * ## Dependency direction
 * @code
 *   toolbox/ContentToolboxBridge → content/ContentManager  (OK)
 *   toolbox/ContentToolboxBridge → toolbox/IngestionToolbox (OK)
 *   content/ → toolbox/  (FORBIDDEN — never introduce this)
 * @endcode
 *
 * ## Thread-safety
 * `ingest()` is thread-safe.  All internal state is protected by a mutex.
 * `ContentManager` and `IngestionToolbox` must themselves be thread-safe
 * (they are, as documented in their respective headers).
 *
 * ## Usage — server bootstrap
 * @code
 * auto bridge = std::make_shared<ContentToolboxBridge>(
 *     toolbox,           // already configured via ToolboxBuilder
 *     content_manager,   // already initialised with storage / index
 *     graph_writer,      // optional — writes NER entities to graph store
 *     vector_writer      // optional — writes embeddings to vector index
 * );
 *
 * auto result = bridge->ingest(
 *     raw_bytes, meta, ingestion::VectorWriteContext{"tenant-from-auth-context", "legal-docs"});
 * if (!result.ok) { LOG_ERROR("ingest failed: {}", result.error); }
 * if (result.degraded) { LOG_WARN("ingest incomplete: {}", result.error); }
 * @endcode
 */
class ContentToolboxBridge {
public:
    /// Observable state for an independent bridge stage or sink.
    enum class StageState {
        kNotAttempted,
        kSucceeded,
        kFailed,
        kNoData,
        kNotConfigured
    };

    /**
     * @brief Construct the bridge.
     *
     * @param toolbox         Configured `IngestionToolbox` for enrichment.
     *                        Must not be null.
     * @param content_manager Initialised `ContentManager` for storage.
     *                        Must not be null.
     * @param graph_writer    Optional sink for NER graph entities.
     * @param vector_writer   Optional sink for embedding vectors.
     */
    ContentToolboxBridge(
        std::shared_ptr<IngestionToolbox>               toolbox,
        std::shared_ptr<content::ContentManager>        content_manager,
        std::shared_ptr<ingestion::IGraphWriter>        graph_writer  = nullptr,
        std::shared_ptr<ingestion::IVectorWriter>       vector_writer = nullptr
    );

    ~ContentToolboxBridge();

    // Non-copyable, movable
    ContentToolboxBridge(const ContentToolboxBridge&) = delete;
    ContentToolboxBridge& operator=(const ContentToolboxBridge&) = delete;
    ContentToolboxBridge(ContentToolboxBridge&&) noexcept;
    ContentToolboxBridge& operator=(ContentToolboxBridge&&) noexcept;

    // ─────────────────────────────────────────────────────────────────────────
    // BridgeResult — combined outcome of a single ingest() call
    // ─────────────────────────────────────────────────────────────────────────

    /**
     * @brief Combined outcome of ContentManager ingest + Toolbox enrichment.
     */
    struct BridgeResult {
        // ContentManager output
        std::string content_id;            ///< Primary content ID assigned by ContentManager
        std::vector<std::string> child_ids;///< Child content IDs (archive members)

        // IngestionToolbox output
        std::vector<ingestion::BaseEntity>   entities;   ///< NER / deontic entities
        std::vector<ingestion::EntityRelation> relations; ///< Graph relations
        std::vector<ingestion::VectorRecord> vectors;    ///< Embedding records

        // Status
        /// True only for the legacy core-operation outcome. A true value does
        /// not imply that every optional sink succeeded; inspect @c degraded
        /// and the stage states before retrying.
        bool ok{false};
        bool degraded{false}; ///< True when requested enrichment or persistence was skipped/partial.
        std::string error;

        /// true when entities or vectors were written to external sinks
        bool sinks_written{false};
        StageState extraction{StageState::kNotAttempted};
        StageState graph_write{StageState::kNotAttempted};
        StageState vector_write{StageState::kNotAttempted};

        /// @return True when no attempted configured stage failed and
        ///         extraction and every applicable sink completed.
        [[nodiscard]] bool complete() const noexcept;
    };

    // ─────────────────────────────────────────────────────────────────────────
    // ingest() — main entry point
    // ─────────────────────────────────────────────────────────────────────────

    /**
     * @brief Ingest raw bytes through both ContentManager and IngestionToolbox.
     *
     * Steps performed in order:
     *  1. `ContentManager::ingestRawBlob()` — security scan, dedup, store blob,
     *     generate chunks + embeddings.
     *  2. Retrieve extracted text from ContentManager result.
     *  3. `IngestionToolbox::extractEntitySetResult()` — preserve workflow
     *     failure details during NER/deontic/graph assembly.
     *  4. Write entities and relations to `graph_writer` if set.
     *  5. Write vector records to `vector_writer` if set.
     *  6. Return combined `BridgeResult`.
     *
     * @param data         Raw binary content to ingest (any format).
     * @param filename     Original filename hint (used for MIME detection and
     *                     archive member naming), e.g. "report.pdf".
     * @param mime_type    Optional MIME type override.  When empty, ContentManager
     *                     auto-detects via magic bytes + extension.
     * @param context      Trusted operation tenant and explicit target
     *                     collection. Persistent vector writes require both;
     *                     neither is inferred from content or user_context.
     * @param user_context User context string forwarded to ContentManager for
     *                     per-user encryption and access control.
     * @return Result containing explicit extraction and per-sink states. A
     *         successful core ingest may have `ok=true` and `degraded=true`;
     *         callers must not interpret that as complete sink durability.
     * @note There is no retry loop or cross-sink rollback. A failed optional
     *       sink may follow a successful content or graph write; reconcile by
     *       stable IDs rather than blindly retrying the entire operation.
     */
    BridgeResult ingest(
        std::span<const std::byte> data,
        const std::string& filename,
        const ingestion::VectorWriteContext& context,
        const std::string& mime_type    = "",
        const std::string& user_context = ""
    );

    /**
     * @brief Run the enrichment pipeline for content already stored in
     *        ContentManager (re-enrichment path).
     *
     * Retrieves the extracted text for @p content_id from ContentManager,
     * runs the Toolbox enrichment pipeline, and writes to the sinks.
     * Does NOT re-ingest the raw blob (no security re-scan, no dedup check).
     *
     * @param content_id    ID previously returned by `ingest()` or an earlier
     *                      `ContentManager::ingestRawBlob()` call.
     * @param context       Trusted tenant and explicit target collection for
     *                      re-enrichment; neither value is inferred.
     * @return BridgeResult with explicit partial/degraded state and per-sink
     *         outcomes. Repeated calls may repeat upserts.
     *         `content_id` in the result is set to the input @p content_id.
     * @note This operation does not perform security re-scan or provide
     *       exactly-once persistence across independent stores.
     */
    BridgeResult enrichExisting(
        const std::string& content_id,
        const ingestion::VectorWriteContext& context
    );

    // ─────────────────────────────────────────────────────────────────────────
    // Accessors
    // ─────────────────────────────────────────────────────────────────────────

    std::shared_ptr<IngestionToolbox>        toolbox()        const;
    std::shared_ptr<content::ContentManager> contentManager() const;
    std::shared_ptr<ingestion::IGraphWriter> graphWriter()    const;
    std::shared_ptr<ingestion::IVectorWriter> vectorWriter()  const;

    // ─────────────────────────────────────────────────────────────────────────
    // Prometheus metrics (Phase 2.4)
    // ─────────────────────────────────────────────────────────────────────────

    /**
     * @brief Return cumulative count of bridge ingest/enrichment failures.
     *
     * Used for Prometheus metric `toolbox_bridge_failures_total`.
     * Incremented on ContentManager failures, null checks, or other
     * bridge-level errors. Does not count individual sink write failures
     * (those are tracked separately).
     */
    uint64_t failuresTotal() const noexcept;

    /**
     * @brief Return cumulative count of graph writer failures.
     *
     * Used for Prometheus metric `toolbox_bridge_graph_write_failures_total`.
     * Incremented when an entity write to the graph sink fails, but the
     * bridge continues processing (soft-fail behavior).
     */
    uint64_t graphWriteFailuresTotal() const noexcept;

    /**
     * @brief Return cumulative count of vector writer failures.
     *
     * Used for Prometheus metric `toolbox_bridge_vector_write_failures_total`.
     * Incremented when a vector record write to the vector sink fails, but the
     * bridge continues processing (soft-fail behavior).
     */
    uint64_t vectorWriteFailuresTotal() const noexcept;

    /**
     * @brief Export all bridge metrics in Prometheus text format.
     *
     * Returns empty string if no operations have been recorded yet.
     * Includes failure counters and latency histogram buckets.
     */
    std::string getMetricsText() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;

    /**
     * @brief Record operation latency for metrics histogram.
     *
     * Used internally by ingest() and enrichExisting() to populate latency buckets.
     * @param latency_ms Operation latency in milliseconds
     */
    void recordLatency(uint64_t latency_ms) noexcept;
};

} // namespace toolbox
} // namespace themis
