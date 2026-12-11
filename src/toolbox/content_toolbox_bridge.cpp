/**
 * @file content_toolbox_bridge.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.1.0
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "toolbox/content_toolbox_bridge.h"
#include "utils/logger.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace themis {
namespace toolbox {

namespace {

class OperationLatencyGuard {
public:
    explicit OperationLatencyGuard(std::function<void(uint64_t)> finish)
        : started_at_(std::chrono::steady_clock::now())
        , finish_(std::move(finish)) {}

    ~OperationLatencyGuard() {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started_at_);
        finish_(static_cast<uint64_t>(elapsed.count()));
    }

    OperationLatencyGuard(const OperationLatencyGuard&) = delete;
    OperationLatencyGuard& operator=(const OperationLatencyGuard&) = delete;

private:
    std::chrono::steady_clock::time_point started_at_;
    std::function<void(uint64_t)> finish_;
};

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// ContentToolboxBridge::Impl
// ─────────────────────────────────────────────────────────────────────────────

class ContentToolboxBridge::Impl {
public:
    Impl(std::shared_ptr<IngestionToolbox>          toolbox,
         std::shared_ptr<content::ContentManager>   content_manager,
         std::shared_ptr<ingestion::IGraphWriter>   graph_writer,
         std::shared_ptr<ingestion::IVectorWriter>  vector_writer)
        : toolbox_(std::move(toolbox))
        , content_manager_(std::move(content_manager))
        , graph_writer_(std::move(graph_writer))
        , vector_writer_(std::move(vector_writer))
        , bridge_failures_total_(0)
        , graph_write_failures_total_(0)
        , vector_write_failures_total_(0)
        , bridge_latency_us_bucket_0_100_(0)     ///< 0-100 microseconds
        , bridge_latency_us_bucket_100_1000_(0)  ///< 100-1000 microseconds
        , bridge_latency_us_bucket_1000_10000_(0) ///< 1-10 milliseconds
        , bridge_latency_us_bucket_10000_plus_(0) ///< 10+ milliseconds
        , bridge_latency_us_sum_(0)               ///< Histogram sum in microseconds
        , bridge_operations_total_(0)             ///< Total ingest/enrichExisting operations
    {}

    std::shared_ptr<IngestionToolbox>         toolbox_;
    std::shared_ptr<content::ContentManager>  content_manager_;
    std::shared_ptr<ingestion::IGraphWriter>  graph_writer_;
    std::shared_ptr<ingestion::IVectorWriter> vector_writer_;
    mutable std::mutex                        mutex_;

    // Phase 2.4: Prometheus metrics for bridge failures
    std::atomic<uint64_t> bridge_failures_total_;        ///< Total ingest/enrichment failures
    std::atomic<uint64_t> graph_write_failures_total_;   ///< Graph writer failures
    std::atomic<uint64_t> vector_write_failures_total_;  ///< Vector writer failures

    // Phase 3: Extended metrics for diagnostics
    std::atomic<uint64_t> bridge_latency_us_bucket_0_100_;    ///< Histogram bucket: 0-100 us
    std::atomic<uint64_t> bridge_latency_us_bucket_100_1000_; ///< Histogram bucket: 100-1000 us
    std::atomic<uint64_t> bridge_latency_us_bucket_1000_10000_;///< Histogram bucket: 1-10 ms
    std::atomic<uint64_t> bridge_latency_us_bucket_10000_plus_; ///< Histogram bucket: 10+ ms
    std::atomic<uint64_t> bridge_latency_us_sum_;             ///< Histogram sum in microseconds
    std::atomic<uint64_t> bridge_operations_total_;      ///< Total operations (calls to ingest/enrichExisting)
};

// ─────────────────────────────────────────────────────────────────────────────
// ContentToolboxBridge public API
// ─────────────────────────────────────────────────────────────────────────────

ContentToolboxBridge::ContentToolboxBridge(
    std::shared_ptr<IngestionToolbox>         toolbox,
    std::shared_ptr<content::ContentManager>  content_manager,
    std::shared_ptr<ingestion::IGraphWriter>  graph_writer,
    std::shared_ptr<ingestion::IVectorWriter> vector_writer)
{
    // Phase 2.1: Comprehensive null-check with descriptive errors
    if (!toolbox) {
        throw std::invalid_argument(
            "ContentToolboxBridge: toolbox must not be null; "
            "construct IngestionToolbox via ToolboxBuilder.build() or IngestionToolbox::createDefault()");
    }
    if (!content_manager) {
        throw std::invalid_argument(
            "ContentToolboxBridge: content_manager must not be null; "
            "ensure content::ContentManager has been initialized before bridge construction");
    }
    
    // Phase 2.2: Log optional writer status
    if (!graph_writer) {
        THEMIS_DEBUG("ContentToolboxBridge: no graph_writer provided; "
                     "NER entities will not be persisted to graph store");
    }
    if (!vector_writer) {
        THEMIS_DEBUG("ContentToolboxBridge: no vector_writer provided; "
                     "embedding vectors will not be persisted to vector store");
    }
    
    impl_ = std::make_unique<Impl>(
        std::move(toolbox),
        std::move(content_manager),
        std::move(graph_writer),
        std::move(vector_writer));
}

ContentToolboxBridge::~ContentToolboxBridge() = default;

ContentToolboxBridge::ContentToolboxBridge(ContentToolboxBridge&&) noexcept = default;
ContentToolboxBridge& ContentToolboxBridge::operator=(ContentToolboxBridge&&) noexcept = default;

bool ContentToolboxBridge::BridgeResult::complete() const noexcept {
    const auto successful_or_inapplicable = [](StageState state) {
        return state == StageState::kSucceeded
            || state == StageState::kNoData
            || state == StageState::kNotConfigured;
    };
    return ok
        && !degraded
        && successful_or_inapplicable(extraction)
        && successful_or_inapplicable(graph_write)
        && successful_or_inapplicable(vector_write);
}

// ─────────────────────────────────────────────────────────────────────────────
// Helper: Record bridge operation latency
// ─────────────────────────────────────────────────────────────────────────────

void ContentToolboxBridge::recordLatency(uint64_t latency_ms) noexcept {
    impl_->bridge_operations_total_.fetch_add(1, std::memory_order_relaxed);
    
    // Convert milliseconds to microseconds for histogram
    const uint64_t latency_us = latency_ms * 1000;
    impl_->bridge_latency_us_sum_.fetch_add(latency_us, std::memory_order_relaxed);
    if (latency_us < 100) {
        impl_->bridge_latency_us_bucket_0_100_.fetch_add(1, std::memory_order_relaxed);
    } else if (latency_us < 1000) {
        impl_->bridge_latency_us_bucket_100_1000_.fetch_add(1, std::memory_order_relaxed);
    } else if (latency_us < 10000) {
        impl_->bridge_latency_us_bucket_1000_10000_.fetch_add(1, std::memory_order_relaxed);
    } else {
        impl_->bridge_latency_us_bucket_10000_plus_.fetch_add(1, std::memory_order_relaxed);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// ingest()
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Ingest.
 * @param[in] data Input parameter.
 * @param[in] filename Input parameter.
 * @param[in] mime_type Input parameter.
 * @param[in] context Trusted tenant and explicit target collection.
 * @param[in] user_context Input parameter.
 * @return Return value.
 */
ContentToolboxBridge::BridgeResult ContentToolboxBridge::ingest(
    std::span<const std::byte> data,
    const std::string& filename,
    const ingestion::VectorWriteContext& context,
    const std::string& mime_type,
    const std::string& user_context)
{
    OperationLatencyGuard latency_guard(
        [this](uint64_t latency_ms) { recordLatency(latency_ms); });
    BridgeResult out;

    if (!ingestion::isValidVectorWriteContext(context)) {
        out.degraded = true;
        out.error = "ingest: ownership context is missing or invalid";
        impl_->bridge_failures_total_.fetch_add(1);
        return out;
    }

    // Phase 2.3: Early validation for empty input
    if (data.empty()) {
        out.ok = false;
        out.degraded = true;
        out.error = "ingest: data span is empty; cannot ingest zero-byte content";
        impl_->bridge_failures_total_.fetch_add(1);
        return out;
    }

    // ── Step 1: ContentManager ingest (security, dedup, storage, embeddings)
    std::string blob(reinterpret_cast<const char*>(data.data()),data.size());

    content::ContentManager::IngestResult cm_result;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex_);
        cm_result = impl_->content_manager_->ingestRawBlob(
            blob, filename, mime_type, user_context);
    }

    if (!cm_result.success) {
        out.degraded = true;
        out.error = "ContentManager::ingestRawBlob failed: " + cm_result.error_message;
        impl_->bridge_failures_total_.fetch_add(1);
        THEMIS_WARN("ContentToolboxBridge::ingest: ContentManager failed: {}", out.error);
        return out;
    }

    out.content_id  = cm_result.primary_content_id;
    out.child_ids   = cm_result.extracted_content_ids;

    // ── Step 2: Retrieve extracted text for Toolbox enrichment
    std::string extracted_text = {};
    std::string effective_mime = mime_type;
    std::string source_file_id;
    uint64_t source_size_bytes = data.size();
    {
        std::lock_guard<std::mutex> lk(impl_->mutex_);
        auto assembly = impl_->content_manager_->assembleContent(
            cm_result.primary_content_id, /*include_text=*/true);
        if (assembly && assembly->assembled_text) {
            extracted_text = *assembly->assembled_text;
        }
        if (auto meta = impl_->content_manager_->getContentMeta(
                cm_result.primary_content_id)) {
            effective_mime = meta->mime_type;
            if (!meta->hash_sha256.empty()) {
                source_file_id = "sha256:" + meta->hash_sha256;
            }
            if (meta->size_bytes >= 0) {
                source_size_bytes =
                    static_cast<uint64_t>(meta->size_bytes);
            }
        }
    }

    if (extracted_text.empty()) {
        // No text available (binary-only content or extraction failed).
        // Return the content_id from ContentManager but skip enrichment.
        out.ok = true;
        out.degraded = true;
        out.extraction = StageState::kNoData;
        out.graph_write = impl_->graph_writer_
            ? StageState::kNoData : StageState::kNotConfigured;
        out.vector_write = impl_->vector_writer_
            ? StageState::kNoData : StageState::kNotConfigured;
        out.error = "ingest: no assembled text available; enrichment skipped";
        return out;
    }

    // Toolbox enrichment — capture pointer under lock, call outside
    // IngestionToolbox is internally thread-safe; holding the lock during
    // the potentially expensive extraction would serialize all concurrent
    // ingest calls unnecessarily.
    std::shared_ptr<IngestionToolbox> toolbox_ptr;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex_);
        toolbox_ptr = impl_->toolbox_;
    }
    
    // Phase 2.5: Validate toolbox is available before enrichment
    if (!toolbox_ptr) {
        out.ok = false;
        out.degraded = true;
        out.extraction = StageState::kFailed;
        out.error = "toolbox not initialized; cannot enrich extracted content";
        impl_->bridge_failures_total_.fetch_add(1);
        THEMIS_ERROR("ContentToolboxBridge::ingest: toolbox null check failed for content_id '{}'",
                     out.content_id);
        return out;
    }
    
    auto extraction = toolbox_ptr->extractEntitySetResult(
        extracted_text, effective_mime, filename, source_file_id,
        source_size_bytes);
    if (!extraction) {
        out.degraded = true;
        out.extraction = StageState::kFailed;
        out.error = "toolbox extraction failed: " + extraction.error().message();
        impl_->bridge_failures_total_.fetch_add(1);
        THEMIS_WARN("ContentToolboxBridge: extraction failed for '{}': {}",
                    out.content_id, out.error);
        return out;
    }
    ingestion::BaseEntitySet entity_set = std::move(extraction.value());
    out.entities   = entity_set.nodes;
    out.relations  = entity_set.edges;
    out.vectors    = entity_set.chunks;
    out.extraction = StageState::kSucceeded;

    // ── Step 4: Write entities to graph store sink
    bool sinks_written = false;
    if (!impl_->graph_writer_) {
        out.graph_write = StageState::kNotConfigured;
    } else if (entity_set.nodes.empty() && entity_set.edges.empty()) {
        out.graph_write = StageState::kNoData;
    } else {
        auto nodes_res = entity_set.nodes.empty()
            ? Result<void>{}
            : impl_->graph_writer_->writeEntities(entity_set.nodes);
        auto relations_res = entity_set.edges.empty() || !nodes_res
            ? Result<void>{}
            : impl_->graph_writer_->writeRelations(entity_set.edges);
        if (!nodes_res || !relations_res) {
            impl_->graph_write_failures_total_.fetch_add(1);
            out.graph_write = StageState::kFailed;
            out.degraded = true;
            const auto message = !nodes_res
                ? nodes_res.error().message()
                : relations_res.error().message();
            out.error = "graph writer failed: " + message;
            THEMIS_WARN("ContentToolboxBridge: graph_writer failed for '{}': {}",
                        out.content_id, message);
        } else {
            sinks_written = true;
            out.graph_write = StageState::kSucceeded;
        }
    }

    // ── Step 5: Write vector records to vector store sink
    if (!impl_->vector_writer_) {
        out.vector_write = StageState::kNotConfigured;
    } else if (out.vectors.empty()) {
        out.vector_write = StageState::kNoData;
    } else {
        auto res = impl_->vector_writer_->writeVectors(out.vectors, context);
        if (!res) {
            impl_->vector_write_failures_total_.fetch_add(1);
            out.vector_write = StageState::kFailed;
            out.degraded = true;
            if (!out.error.empty()) {
                out.error += "; ";
            }
            out.error += "vector writer failed: " + res.error().message();
            THEMIS_WARN("ContentToolboxBridge: vector_writer failed for '{}': {}",
                        out.content_id, res.error().message());
        } else {
            sinks_written = true;
            out.vector_write = StageState::kSucceeded;
        }
    }

    out.sinks_written = sinks_written;
    out.ok = true;
    
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// enrichExisting()
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Enrich Existing.
 * @param[in] content_id Identifier of the content.
 * @param[in] context Trusted tenant and explicit target collection.
 * @return Return value.
 */
ContentToolboxBridge::BridgeResult ContentToolboxBridge::enrichExisting(
    const std::string& content_id,
    const ingestion::VectorWriteContext& context)
{
    OperationLatencyGuard latency_guard(
        [this](uint64_t latency_ms) { recordLatency(latency_ms); });
    BridgeResult out;
    out.content_id = content_id;

    if (!ingestion::isValidVectorWriteContext(context)) {
        out.degraded = true;
        out.error = "enrichExisting: ownership context is missing or invalid";
        impl_->bridge_failures_total_.fetch_add(1);
        return out;
    }

    // Phase 2.6: Validate input before processing
    if (content_id.empty()) {
        out.ok = false;
        out.degraded = true;
        out.error = "enrichExisting: content_id must not be empty";
        impl_->bridge_failures_total_.fetch_add(1);
        THEMIS_WARN("ContentToolboxBridge::enrichExisting: empty content_id provided");
        return out;
    }

    // Retrieve metadata to get MIME type and filename hint
    std::string mime_type = {};
    std::string filename_hint = {};
    std::string extracted_text = {};
    std::string source_file_id = {};
    uint64_t source_size_bytes = 0;

    {
        std::lock_guard<std::mutex> lk(impl_->mutex_);

        auto meta = impl_->content_manager_->getContentMeta(content_id);
        if (!meta) {
            out.degraded = true;
            out.error = "enrichExisting: content_id '" + content_id + "' not found in ContentManager";
            impl_->bridge_failures_total_.fetch_add(1);
            THEMIS_WARN("ContentToolboxBridge::enrichExisting: content '{}' not found", content_id);
            return out;
        }
        mime_type     = meta->mime_type;
        filename_hint = meta->original_filename;
        if (!meta->hash_sha256.empty()) {
            source_file_id = "sha256:" + meta->hash_sha256;
        }
        if (meta->size_bytes >= 0) {
            source_size_bytes = static_cast<uint64_t>(meta->size_bytes);
        }

        auto assembly = impl_->content_manager_->assembleContent(
            content_id, /*include_text=*/true);
        if (assembly && assembly->assembled_text) {
            extracted_text = *assembly->assembled_text;
        }
    }

    if (extracted_text.empty()) {
        out.ok = true;  // No text — nothing to enrich
        out.degraded = true;
        out.extraction = StageState::kNoData;
        out.graph_write = impl_->graph_writer_
            ? StageState::kNoData : StageState::kNotConfigured;
        out.vector_write = impl_->vector_writer_
            ? StageState::kNoData : StageState::kNotConfigured;
        out.error = "enrichExisting: no assembled text available; enrichment skipped";
        return out;
    }

    // Toolbox enrichment — capture pointer under lock, call outside
    std::shared_ptr<IngestionToolbox> toolbox_ptr2;
    {
        std::lock_guard<std::mutex> lk(impl_->mutex_);
        toolbox_ptr2 = impl_->toolbox_;
    }
    
    // Phase 2.7: Validate toolbox is available before enrichment
    if (!toolbox_ptr2) {
        out.ok = false;
        out.degraded = true;
        out.extraction = StageState::kFailed;
        out.error = "toolbox not initialized; cannot enrich existing content for '" + content_id + "'";
        impl_->bridge_failures_total_.fetch_add(1);
        THEMIS_ERROR("ContentToolboxBridge::enrichExisting: toolbox null check failed for content_id '{}'",
                     content_id);
        return out;
    }
    
    auto extraction = toolbox_ptr2->extractEntitySetResult(
        extracted_text, mime_type, filename_hint, source_file_id,
        source_size_bytes);
    if (!extraction) {
        out.degraded = true;
        out.extraction = StageState::kFailed;
        out.error = "toolbox extraction failed: " + extraction.error().message();
        impl_->bridge_failures_total_.fetch_add(1);
        THEMIS_WARN("ContentToolboxBridge: existing-content extraction failed for '{}': {}",
                    content_id, out.error);
        return out;
    }
    ingestion::BaseEntitySet entity_set = std::move(extraction.value());
    out.entities = entity_set.nodes;
    out.relations = entity_set.edges;
    out.vectors = entity_set.chunks;
    out.extraction = StageState::kSucceeded;

    bool sinks_written = false;
    if (!impl_->graph_writer_) {
        out.graph_write = StageState::kNotConfigured;
    } else if (entity_set.nodes.empty() && entity_set.edges.empty()) {
        out.graph_write = StageState::kNoData;
    } else {
        auto nodes_res = entity_set.nodes.empty()
            ? Result<void>{}
            : impl_->graph_writer_->writeEntities(entity_set.nodes);
        auto relations_res = entity_set.edges.empty() || !nodes_res
            ? Result<void>{}
            : impl_->graph_writer_->writeRelations(entity_set.edges);
        if (!nodes_res || !relations_res) {
            impl_->graph_write_failures_total_.fetch_add(1);
            out.graph_write = StageState::kFailed;
            out.degraded = true;
            const auto message = !nodes_res
                ? nodes_res.error().message()
                : relations_res.error().message();
            out.error = "graph writer failed: " + message;
            THEMIS_WARN("ContentToolboxBridge::enrichExisting: graph_writer failed for '{}': {}",
                        content_id, message);
        } else {
            sinks_written = true;
            out.graph_write = StageState::kSucceeded;
        }
    }

    if (!impl_->vector_writer_) {
        out.vector_write = StageState::kNotConfigured;
    } else if (out.vectors.empty()) {
        out.vector_write = StageState::kNoData;
    } else {
        auto res = impl_->vector_writer_->writeVectors(out.vectors, context);
        if (!res) {
            impl_->vector_write_failures_total_.fetch_add(1);
            out.vector_write = StageState::kFailed;
            out.degraded = true;
            if (!out.error.empty()) {
                out.error += "; ";
            }
            out.error += "vector writer failed: " + res.error().message();
            THEMIS_WARN("ContentToolboxBridge::enrichExisting: vector_writer failed for '{}': {}",
                        content_id, res.error().message());
        } else {
            sinks_written = true;
            out.vector_write = StageState::kSucceeded;
        }
    }

    out.sinks_written = sinks_written;
    out.ok = true;
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// Accessors
// ─────────────────────────────────────────────────────────────────────────────

std::shared_ptr<IngestionToolbox> ContentToolboxBridge::toolbox() const {
    return impl_->toolbox_;
}

std::shared_ptr<content::ContentManager> ContentToolboxBridge::contentManager() const {
    return impl_->content_manager_;
}

std::shared_ptr<ingestion::IGraphWriter> ContentToolboxBridge::graphWriter() const {
    return impl_->graph_writer_;
}

std::shared_ptr<ingestion::IVectorWriter> ContentToolboxBridge::vectorWriter() const {
    return impl_->vector_writer_;
}

// ─────────────────────────────────────────────────────────────────────────────
// Prometheus metrics
// ─────────────────────────────────────────────────────────────────────────────

uint64_t ContentToolboxBridge::failuresTotal() const noexcept {
    return impl_->bridge_failures_total_.load();
}

uint64_t ContentToolboxBridge::graphWriteFailuresTotal() const noexcept {
    return impl_->graph_write_failures_total_.load();
}

uint64_t ContentToolboxBridge::vectorWriteFailuresTotal() const noexcept {
    return impl_->vector_write_failures_total_.load();
}

std::string ContentToolboxBridge::getMetricsText() const {
    const uint64_t ops = impl_->bridge_operations_total_.load();
    if (ops == 0) {
      return "";
    }

    const uint64_t failures = impl_->bridge_failures_total_.load();
    const uint64_t graph_failures = impl_->graph_write_failures_total_.load();
    const uint64_t vector_failures = impl_->vector_write_failures_total_.load();
    const uint64_t bucket_0_100 = impl_->bridge_latency_us_bucket_0_100_.load();
    const uint64_t bucket_100_1000 = impl_->bridge_latency_us_bucket_100_1000_.load();
    const uint64_t bucket_1000_10000 = impl_->bridge_latency_us_bucket_1000_10000_.load();
    const uint64_t bucket_10000_plus = impl_->bridge_latency_us_bucket_10000_plus_.load();
    const uint64_t latency_sum_us = impl_->bridge_latency_us_sum_.load();

    std::ostringstream out = {};

    out << "# HELP toolbox_bridge_failures_total Total bridge operation failures.\n";
    out << "# TYPE toolbox_bridge_failures_total counter\n";
    out << "toolbox_bridge_failures_total " << failures << "\n";

    out << "# HELP toolbox_bridge_graph_write_failures_total Graph writer failures.\n";
    out << "# TYPE toolbox_bridge_graph_write_failures_total counter\n";
    out << "toolbox_bridge_graph_write_failures_total " << graph_failures << "\n";

    out << "# HELP toolbox_bridge_vector_write_failures_total Vector writer failures.\n";
    out << "# TYPE toolbox_bridge_vector_write_failures_total counter\n";
    out << "toolbox_bridge_vector_write_failures_total " << vector_failures << "\n";

    out << "# HELP toolbox_bridge_latency_us Histogram of bridge operation latency in microseconds.\n";
    out << "# TYPE toolbox_bridge_latency_us histogram\n";
    out << "toolbox_bridge_latency_us_bucket{le=\"100\"} " << bucket_0_100 << "\n";
    out << "toolbox_bridge_latency_us_bucket{le=\"1000\"} " 
        << (bucket_0_100 + bucket_100_1000) << "\n";
    out << "toolbox_bridge_latency_us_bucket{le=\"10000\"} " 
        << (bucket_0_100 + bucket_100_1000 + bucket_1000_10000) << "\n";
    out << "toolbox_bridge_latency_us_bucket{le=\"+Inf\"} " 
        << (bucket_0_100 + bucket_100_1000 + bucket_1000_10000 + bucket_10000_plus) << "\n";
    out << "toolbox_bridge_latency_us_sum " << latency_sum_us << "\n";
    out << "toolbox_bridge_latency_us_count " << ops << "\n";

    return out.str();
}

} // namespace toolbox
} // namespace themis
