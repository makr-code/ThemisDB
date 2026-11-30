/**
 * @file vector_auto_buffer.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "index/vector_auto_buffer.h"
#include "index/product_quantizer.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace themis {

/**
 * @brief ===== BufferedOp Helper =====
 * @param[in] entity Input parameter.
 * @param[in] fallback_dim Input parameter.
 * @return Return value.
 * @details Calls: extractVector(), has_value(), size().
 */

size_t VectorAutoBuffer::BufferedOp::estimateVectorSize(const BaseEntity& entity,
                                                         std::string_view vector_field,
                                                         size_t fallback_dim) {
    // Estimate size of vector data in entity.
    // Attempts to read the actual embedding dimension from the entity; falls back
    // to `fallback_dim` (configurable via VectorAutoBufferConfig::fallback_dim,
    // default 768) so callers with non-standard model dimensions get accurate
    // memory accounting.
    try {
        auto embedding = entity.extractVector(vector_field);
        if (embedding.has_value()) {
            const auto max = std::numeric_limits<size_t>::max();
            return embedding->size() > max / sizeof(float)
                ? max : embedding->size() * sizeof(float);
        }
    } catch (...) {
        // extractVector() threw (field absent or wrong type); use the caller-
        // supplied fallback dimension rather than a hardcoded constant.
    }
    const auto max = std::numeric_limits<size_t>::max();
    return fallback_dim > max / sizeof(float) ? max : fallback_dim * sizeof(float);
}

size_t VectorAutoBuffer::BufferedOp::estimateEntitySize(const BaseEntity& entity,
                                                       std::string_view vector_field,
                                                       size_t fallback_dim) {
    const auto vector_bytes = estimateVectorSize(entity, vector_field, fallback_dim);
    const auto max = std::numeric_limits<size_t>::max();
    const auto key_bytes = entity.getPrimaryKey().size();
    if (key_bytes > max - sizeof(BaseEntity) ||
        vector_bytes > max - sizeof(BaseEntity) - key_bytes) {
        return max;
    }
    return sizeof(BaseEntity) + key_bytes + vector_bytes;
}

// ===== VectorAutoBuffer Implementation =====

VectorAutoBuffer::VectorAutoBuffer(VectorIndexManager* vectorIndex, 
                                   VectorAutoBufferConfig config)
    : vectorIndex_(vectorIndex), config_(std::move(config)) {
    if (!vectorIndex_) {
        throw std::invalid_argument("VectorAutoBuffer: vectorIndex cannot be null");
    }
    stats_.last_flush_time = std::chrono::steady_clock::now();
}

VectorAutoBuffer::~VectorAutoBuffer() noexcept {
    // Wave 3-C Fix 2: destructor must be noexcept — wrap stop() so exceptions
    // from the flush thread, the final flush, or any downstream index operation
    // cannot propagate during stack unwinding (undefined behaviour per [except.terminate]).
    if (running_.load()) {
        try {
            stop();
        } catch (const std::exception& e) {
            // Destructor must never propagate exceptions; log and swallow.
            THEMIS_WARN("VectorAutoBuffer::~VectorAutoBuffer: exception during stop (ignored): {}",
                        e.what());
        } catch (...) {
            THEMIS_WARN("VectorAutoBuffer::~VectorAutoBuffer: unknown exception during stop (ignored)");
        }
    }
}

/**
 * @brief Start.
 * @details Calls: exchange(), THEMIS_WARN(), THEMIS_INFO(), count(), std::thread().
 */
void VectorAutoBuffer::start() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (running_.load()) {
        THEMIS_WARN("VectorAutoBuffer already running");
        return;
    }
    VectorAutoBufferConfig config;
    {
        std::lock_guard<std::timed_mutex> lock(buffers_mutex_);
        config = config_;
    }

    THEMIS_INFO("Starting VectorAutoBuffer with max_vectors={}, flush_interval={}ms",
                config.max_vectors_per_buffer,
                config.flush_interval.count());
    {
        std::lock_guard<std::mutex> lock(flush_mutex_);
        running_.store(true);
    }
    try {
        if (config.async_flush) {
            flush_thread_ = std::thread(&VectorAutoBuffer::flushThread, this);
        }
    } catch (...) {
        running_.store(false);
        throw;
    }
}

/**
 * @brief Stop.
 * @details Waits for the worker before accessing or destroying its state.
 */
void VectorAutoBuffer::stop() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    {
        std::lock_guard<std::mutex> lock(flush_mutex_);
        if (!running_.exchange(false)) {
            return;
        }
    }
    
    THEMIS_INFO("Stopping VectorAutoBuffer...");
    
    // Wake up flush thread
    flush_cv_.notify_all();
    
    // Wait for flush thread to finish
    if (flush_thread_.joinable()) {
        flush_thread_.join();
    }
    
    // Final flush of remaining vectors
    size_t flushed = 0;
    const auto status = flushWithStatus(flushed);
    if (!status.ok) {
        THEMIS_ERROR("VectorAutoBuffer stopped with queued operations after {} reported writes: {}",
                     flushed, status.message);
    } else {
        THEMIS_INFO("VectorAutoBuffer stopped, final flush: {} vectors", flushed);
    }
}

std::string VectorAutoBuffer::makeBufferKey(const BaseEntity& /*entity*/) const {
    // Use entity type/namespace as buffer key
    // For now, use a simple "vectors" namespace
    // In production, this could be extracted from entity metadata
    return "vectors";
}

/**
 * @brief Add.
 * @param[in] entity Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), setAttribute(), getPrimaryKey(), empty(), VectorIndexManager::Status::Error(), makeBufferKey(), lock(), THEMIS_WARN().
 */
VectorIndexManager::Status VectorAutoBuffer::add(const BaseEntity& entity) {
    auto span = Tracer::startSpan("VectorAutoBuffer.add");
    span.setAttribute("pk", entity.getPrimaryKey());
    
    if (entity.getPrimaryKey().empty()) {
        return VectorIndexManager::Status::Error("Entity primary key cannot be empty");
    }
    
    std::string buffer_key = makeBufferKey(entity);
    auto result = VectorIndexManager::Status::OK();
    
    {
        std::unique_lock<std::timed_mutex> lock(buffers_mutex_);
        if (config_.vector_field != "embedding") {
            return VectorIndexManager::Status::Error(
                "Only the embedding vector field is supported; operation not enqueued");
        }
        BufferedOp op(OpType::ADD, entity, config_.vector_field, config_.fallback_dim);
        if (auto status = ensureCapacityLocked_(op.memory_bytes); !status.ok) return status;
        auto& buffer = buffers_[buffer_key];
        size_t op_size = op.memory_bytes;
        buffer.add(std::move(op));
        
        stats_.vectors_buffered++;
        stats_.current_buffer_size++;
        stats_.current_buffer_memory += op_size;
        
        // Check if this buffer needs immediate flush
        if (buffer.operations.size() >= config_.max_vectors_per_buffer) {
            THEMIS_DEBUG("Buffer size threshold reached for {}, flushing {} vectors",
                        buffer_key,buffer.operations.size());
            
            size_t flushed = flushBuffer(buffer_key, buffer);
            stats_.size_triggered_flush++;
            if (!buffer.operations.empty()) {
                result = VectorIndexManager::Status::Error(
                    "Vector operation was enqueued; flush failed and may have committed; do not enqueue it again");
            }
            
            THEMIS_DEBUG("Flushed {} vectors from {}", flushed, buffer_key);
        }
    }
    
    // Wake up flush thread if async
    if (running_.load()) {
        std::lock_guard<std::mutex> lock(flush_mutex_);
        flush_cv_.notify_one();
    }
    
    return result;
}

/**
 * @brief Update.
 * @param[in] entity Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), setAttribute(), getPrimaryKey(), empty(), VectorIndexManager::Status::Error(), makeBufferKey(), lock(), op().
 */
VectorIndexManager::Status VectorAutoBuffer::update(const BaseEntity& entity) {
    auto span = Tracer::startSpan("VectorAutoBuffer.update");
    span.setAttribute("pk", entity.getPrimaryKey());
    
    if (entity.getPrimaryKey().empty()) {
        return VectorIndexManager::Status::Error("Entity primary key cannot be empty");
    }
    
    std::string buffer_key = makeBufferKey(entity);
    auto result = VectorIndexManager::Status::OK();
    
    {
        std::lock_guard<std::timed_mutex> lock(buffers_mutex_);
        if (config_.vector_field != "embedding") {
            return VectorIndexManager::Status::Error(
                "Only the embedding vector field is supported; operation not enqueued");
        }
        BufferedOp op(OpType::UPDATE, entity, config_.vector_field, config_.fallback_dim);
        if (auto status = ensureCapacityLocked_(op.memory_bytes); !status.ok) return status;
        auto& buffer = buffers_[buffer_key];
        size_t op_size = op.memory_bytes;
        buffer.add(std::move(op));
        
        stats_.vectors_buffered++;
        stats_.current_buffer_size++;
        stats_.current_buffer_memory += op_size;
        
        if (buffer.operations.size() >= config_.max_vectors_per_buffer) {
            flushBuffer(buffer_key, buffer);
            stats_.size_triggered_flush++;
            if (!buffer.operations.empty()) {
                result = VectorIndexManager::Status::Error(
                    "Vector operation was enqueued; flush failed and may have committed; do not enqueue it again");
            }
        }
    }
    
    if (running_.load()) {
        std::lock_guard<std::mutex> lock(flush_mutex_);
        flush_cv_.notify_one();
    }
    
    return result;
}

/**
 * @brief Remove.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), setAttribute(), empty(), VectorIndexManager::Status::Error(), lock(), op(), add(), std::move().
 */
VectorIndexManager::Status VectorAutoBuffer::remove(const std::string& pk) {
    auto span = Tracer::startSpan("VectorAutoBuffer.remove");
    span.setAttribute("pk", pk);
    
    if (pk.empty()) {
        return VectorIndexManager::Status::Error("Primary key cannot be empty");
    }
    
    std::string buffer_key = "vectors";  // Same as makeBufferKey
    auto result = VectorIndexManager::Status::OK();
    
    {
        std::lock_guard<std::timed_mutex> lock(buffers_mutex_);
        
        BufferedOp op(OpType::REMOVE, pk);
        if (auto status = ensureCapacityLocked_(op.memory_bytes); !status.ok) return status;
        auto& buffer = buffers_[buffer_key];
        size_t op_size = op.memory_bytes;
        buffer.add(std::move(op));
        
        stats_.vectors_buffered++;
        stats_.current_buffer_size++;
        stats_.current_buffer_memory += op_size;
        
        if (buffer.operations.size() >= config_.max_vectors_per_buffer) {
            flushBuffer(buffer_key, buffer);
            stats_.size_triggered_flush++;
            if (!buffer.operations.empty()) {
                result = VectorIndexManager::Status::Error(
                    "Vector operation was enqueued; flush failed and may have committed; do not enqueue it again");
            }
        }
    }
    
    if (running_.load()) {
        std::lock_guard<std::mutex> lock(flush_mutex_);
        flush_cv_.notify_one();
    }
    
    return result;
}

VectorIndexManager::Status VectorAutoBuffer::ensureCapacityLocked_(size_t operation_bytes) {
    const auto limit = config_.max_memory_bytes;
    if (operation_bytes <= limit && stats_.current_buffer_memory <= limit - operation_bytes) {
        return VectorIndexManager::Status::OK();
    }
    ++stats_.buffer_overflow_count;
    if (operation_bytes > limit) {
        return VectorIndexManager::Status::Error("Vector operation not enqueued: estimated size exceeds buffer limit");
    }
    auto status = VectorIndexManager::Status::OK();
    flushInternal(true, &status);
    if (!status.ok) {
        return VectorIndexManager::Status::Error(
            "Vector operation not enqueued: capacity flush failed; earlier operations may have committed: " +
            status.message);
    }
    if (stats_.current_buffer_memory > limit - operation_bytes) {
        return VectorIndexManager::Status::Error("Vector operation not enqueued: buffer memory limit reached");
    }
    return VectorIndexManager::Status::OK();
}

/**
 * @brief Flush.
 * @return Return value.
 * @details Calls: flushInternal().
 */
size_t VectorAutoBuffer::flush() {
    return flushInternal(false);
}

VectorIndexManager::Status VectorAutoBuffer::flushWithStatus(size_t& flushed) {
    auto status = VectorIndexManager::Status::OK();
    flushed = flushInternal(false, &status);
    return status;
}

/**
 * @brief Flush For.
 * @param[in] namespace_key Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), empty(), flushBuffer().
 */
size_t VectorAutoBuffer::flushFor(const std::string& namespace_key) {
    std::lock_guard<std::timed_mutex> lock(buffers_mutex_);
    
    auto it = buffers_.find(namespace_key);
    if (it == buffers_.end() || it->second.operations.empty()) {
        return 0;
    }
    
    return flushBuffer(namespace_key, it->second);
}

/**
 * @brief Flush Internal.
 * @param[in] lock_held Input parameter.
 * @return Return value.
 * @details Calls: Tracer::startSpan(), lock(), try_lock_for(), std::chrono::seconds(), THEMIS_WARN(), empty(), flushBuffer(), std::chrono::steady_clock::now().
 */
size_t VectorAutoBuffer::flushInternal(bool lock_held, VectorIndexManager::Status* error) {
    auto span = Tracer::startSpan("VectorAutoBuffer.flush");
    
    std::unique_lock<std::timed_mutex> lock(buffers_mutex_, std::defer_lock);
    if (!lock_held) {
        if (!lock.try_lock_for(std::chrono::seconds(30))) {
            THEMIS_WARN("VectorAutoBuffer::flushInternal: timeout acquiring buffers_mutex_");
            if (error) {
                *error = VectorIndexManager::Status::Error("Vector buffer lock timeout");
            }
            return 0;
        }
    }
    
    if (buffers_.empty()) {
        return 0;
    }
    
    size_t total_flushed = 0;
    
    // Flush all buffers
    for (auto& [buffer_key, buffer] : buffers_) {
        if (buffer.operations.empty()) {
            continue;
        }
        
        size_t flushed = flushBuffer(buffer_key, buffer, error);
        total_flushed += flushed;
    }
    
    stats_.flush_count++;
    stats_.last_flush_time = std::chrono::steady_clock::now();
    
    THEMIS_DEBUG("Flushed {} total vectors from {} buffers", 
                 total_flushed,buffers_.size());
    
    return total_flushed;
}

/**
 * @brief Flush Buffer.
 * @param[in] buffer_key Input parameter.
 * @param[in,out] buffer Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), Tracer::startSpan(), setAttribute(), size(), reserve(), push_back(), VectorIndexManager::Status::Error(), applyCompression().
 */
size_t VectorAutoBuffer::flushBuffer(const std::string& buffer_key, NamespaceBuffer& buffer,
                                     VectorIndexManager::Status* error) {
    if (buffer.operations.empty()) {
        return 0;
    }
    
    auto span = Tracer::startSpan("VectorAutoBuffer.flushBuffer");
    span.setAttribute("buffer_key", buffer_key);
    span.setAttribute("operations", static_cast<int64_t>(buffer.operations.size()));
    
    size_t total_flushed = 0;
    while (!buffer.operations.empty()) {
        const auto type = buffer.operations.front().type;
        std::vector<BaseEntity> entities;
        std::vector<std::string> keys;
        size_t count = 0;
        for (const auto& op : buffer.operations) {
            if (op.type != type) {
                break;
            }
            if (type == OpType::REMOVE) {
                keys.push_back(op.pk);
            } else {
                entities.push_back(op.entity);
            }
            ++count;
        }

        if (type != OpType::REMOVE && config_.vector_field != "embedding") {
            if (error && error->ok) {
                *error = VectorIndexManager::Status::Error(
                    "Only the embedding vector field is supported; queued operations retained");
            }
            break;
        }
        auto status = type == OpType::REMOVE
            ? vectorIndex_->removeBatch(keys)
            : type == OpType::ADD
                ? vectorIndex_->addBatch(applyCompression(entities), config_.vector_field)
                : vectorIndex_->updateBatch(applyCompression(entities), config_.vector_field);
        if (!status.ok) {
            THEMIS_ERROR("Failed to flush vector batch for {}: {}", buffer_key, status.message);
            if (error && error->ok) {
                *error = status;
            }
            break;
        }

        for (size_t i = 0; i < count; ++i) {
            const auto bytes = buffer.operations.front().memory_bytes;
            buffer.memory_bytes -= bytes;
            stats_.current_buffer_memory -= bytes;
            buffer.operations.pop_front();
        }
        stats_.current_buffer_size -= count;
        stats_.vectors_flushed += count;
        total_flushed += count;
        if (!buffer.operations.empty()) {
            buffer.first_op_time = buffer.operations.front().timestamp;
        }
    }

    return total_flushed;
}

bool VectorAutoBuffer::shouldFlushBuffer(const NamespaceBuffer& buffer) const {
    // Size threshold
    if (buffer.operations.size() >= config_.max_vectors_per_buffer) {
        return true;
    }
    
    // Time threshold
    auto age = std::chrono::steady_clock::now() - buffer.first_op_time;
    if (age >= config_.flush_interval) {
        return true;
    }
    
    return false;
}

bool VectorAutoBuffer::shouldFlushGlobal() const {
    if (stats_.current_buffer_size == 0) {
        return false;
    }
    // Total vectors threshold
    if (stats_.current_buffer_size >= config_.max_total_vectors) {
        return true;
    }
    
    // Memory threshold
    if (stats_.current_buffer_memory >= config_.max_memory_bytes) {
        return true;
    }
    
    // Time-based: check if oldest buffer is ready
    auto now = std::chrono::steady_clock::now();
    auto time_since_flush = now - stats_.last_flush_time;
    if (time_since_flush >= config_.flush_interval) {
        return true;
    }
    
    return false;
}

/**
 * @brief Flush Thread.
 * @details Calls: THEMIS_INFO(), load(), lock(), wait_for(), shouldFlushGlobal(), unlock(), flushInternal(), THEMIS_DEBUG().
 */
void VectorAutoBuffer::flushThread() {
    THEMIS_INFO("VectorAutoBuffer flush thread started");
    
    while (running_.load()) {
        std::unique_lock<std::mutex> lock(flush_mutex_);
        std::chrono::milliseconds interval;
        {
            std::lock_guard<std::timed_mutex> buffers_lock(buffers_mutex_);
            interval = config_.flush_interval;
        }
        if (!running_.load()) break;
        flush_cv_.wait_for(lock, interval);
        
        if (!running_.load()) {
            break;
        }
        
        bool should_flush;
        {
            std::lock_guard<std::timed_mutex> buffers_lock(buffers_mutex_);
            should_flush = shouldFlushGlobal();
        }
        lock.unlock();
        if (should_flush) {
            size_t flushed = flushInternal(false);
            if (flushed > 0) {
                stats_.auto_flush_count++;
                stats_.time_triggered_flush++;
                THEMIS_DEBUG("Auto-flushed {} vectors", flushed);
            }
        }
    }
    
    THEMIS_INFO("VectorAutoBuffer flush thread stopped");
}

VectorAutoBufferStats VectorAutoBuffer::getStats() const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(buffers_mutex_);

    VectorAutoBufferStats stats;
    stats.vectors_buffered.store(stats_.vectors_buffered.load());
    stats.vectors_flushed.store(stats_.vectors_flushed.load());
    stats.flush_count.store(stats_.flush_count.load());
    stats.auto_flush_count.store(stats_.auto_flush_count.load());
    stats.manual_flush_count.store(stats_.manual_flush_count.load());
    stats.size_triggered_flush.store(stats_.size_triggered_flush.load());
    stats.time_triggered_flush.store(stats_.time_triggered_flush.load());
    stats.buffer_overflow_count.store(stats_.buffer_overflow_count.load());
    stats.current_buffer_size = stats_.current_buffer_size;
    stats.current_buffer_memory = stats_.current_buffer_memory;
    stats.last_flush_time = stats_.last_flush_time;
    
    return stats;
}

/**
 * @brief Set Config.
 * @param[in] config Input parameter.
 * @details Calls: lock(), THEMIS_INFO(), count().
 */
VectorAutoBufferConfig VectorAutoBuffer::getConfig() const {
    std::lock_guard<std::timed_mutex> lock(buffers_mutex_);
    return config_;
}

void VectorAutoBuffer::setConfig(const VectorAutoBufferConfig& config) {
    {
        std::lock_guard<std::timed_mutex> lock(buffers_mutex_);
        config_ = config;
    }
    THEMIS_INFO("VectorAutoBuffer config updated: max_vectors={}, flush_interval={}ms",
                config.max_vectors_per_buffer,
                config.flush_interval.count());
    {
        std::lock_guard<std::mutex> lock(flush_mutex_);
        flush_cv_.notify_one();
    }
}

/**
 * @brief Apply Compression.
 * @param[in] entities Input parameter.
 * @return Return value.
 * @details Calls: empty(), THEMIS_DEBUG(), std::max(), reserve(), size(), extractVector(), has_value(), push_back().
 */
std::vector<BaseEntity> VectorAutoBuffer::applyCompression(const std::vector<BaseEntity>& entities) {
    if (entities.empty()) {
        THEMIS_DEBUG("VectorAutoBuffer::applyCompression: called with empty entities");
        return {};
    }

    const auto compression = config_.compression;
    if (compression == VectorAutoBufferConfig::Compression::None) {
        return entities;
    }

    // Scalar modes reconstruct float vectors before passing them to the index.
    // They are lossy preprocessing, not a compact persisted representation.

    if (compression == VectorAutoBufferConfig::Compression::ProductQuantization) {
        // Product Quantization: train a per-batch codebook and replace each
        // entity's embedding with the PQ-reconstructed (lossy) approximation.
        //
        // Pipeline:
        //   1. Collect all valid embeddings from the batch as training data.
        //   2. Validate that dim is divisible by pq_num_subvectors and that
        //      the batch is large enough to train (≥ pq_num_centroids vectors).
        //   3. Train a ProductQuantizer on the batch.
        //   4. For each entity: encode → decode → store reconstructed vector.
        //
        // Fallback: If preconditions are not met (empty batch, wrong dim, too
        // few training samples), the function logs a warning and returns the
        // original entities without modification, matching the behaviour of
        // the scalar-quantization path on zero-vectors.

        const std::string vec_field       = config_.vector_field;
        const int         num_subvectors  = std::max(1, config_.pq_num_subvectors);
        const int         num_centroids   = std::max(2, config_.pq_num_centroids);

        // Step 1: gather training vectors and determine dimensionality.
        std::vector<std::vector<float>> training_vecs;
        training_vecs.reserve(entities.size());
        for (const auto& entity : entities) {
            auto vec_opt = entity.extractVector(vec_field);
            if (vec_opt.has_value() && !vec_opt->empty()) {
                training_vecs.push_back(*vec_opt);
            }
        }

        if (training_vecs.empty()) {
            THEMIS_DEBUG("VectorAutoBuffer: PQ skipped — no valid training vectors in batch, returning entities unchanged");
            return entities;
        }

        const int dim = static_cast<int>(training_vecs[0].size());

        // Step 2: precondition checks.
        if (dim % num_subvectors != 0) {
            THEMIS_WARN("VectorAutoBuffer: PQ skipped — dim={} not divisible by "
                        "pq_num_subvectors={}; returning entities unchanged",
                        dim, num_subvectors);
            return entities;
        }
        if (training_vecs.size() < static_cast<size_t>(num_centroids)) {
            THEMIS_WARN("VectorAutoBuffer: PQ skipped — batch size={} < "
                        "pq_num_centroids={}; returning entities unchanged",
                        training_vecs.size(), num_centroids);
            return entities;
        }

        // Step 3: train.
        ProductQuantizer::Config pq_cfg;
        pq_cfg.num_subquantizers     = num_subvectors;
        pq_cfg.num_centroids         = num_centroids;
        pq_cfg.max_iterations        = 25;
        pq_cfg.convergence_threshold = 0.001f;

        ProductQuantizer pq(dim, pq_cfg);
        auto train_status = pq.train(training_vecs);
        if (!train_status.ok) {
            THEMIS_WARN("VectorAutoBuffer: PQ training failed — {}; "
                        "returning entities unchanged", train_status.message);
            return entities;
        }

        // Step 4: encode → decode each entity.
        std::vector<BaseEntity> result = {};

        result.reserve(entities.size());

        for (const auto& entity : entities) {
            auto vec_opt = entity.extractVector(vec_field);
            if (!vec_opt.has_value() || vec_opt->empty()) {
                result.push_back(entity);
                continue;
            }
            const auto codes        = pq.encode(*vec_opt);
            const auto reconstructed = pq.decode(codes);

            BaseEntity compressed = entity;
            compressed.setField(vec_field, Value{reconstructed});
            result.push_back(std::move(compressed));
        }

        THEMIS_DEBUG("VectorAutoBuffer: PQ compression applied — "
                     "entities={} dim={} subvectors={} centroids={}",
                     entities.size(), dim, num_subvectors, num_centroids);
        return result;
    }

    const bool use_int8 = (compression == VectorAutoBufferConfig::Compression::Quantization_Int8);
    const float max_quant_value = use_int8 ? 127.0f : 32767.0f;
    const std::string vec_field  = config_.vector_field;

    std::vector<BaseEntity> result = {};

    result.reserve(entities.size());

    for (const auto& entity : entities) {
        auto vec_opt = entity.extractVector(vec_field);
        if (!vec_opt.has_value() || vec_opt->empty()) {
            // No embedding field — pass through unchanged
            result.push_back(entity);
            continue;
        }

        const std::vector<float>& src = *vec_opt;
        const size_t dim = src.size();

        // Do not turn invalid inputs into valid-looking quantized values.
        if (!std::all_of(src.begin(), src.end(), [](float v) { return std::isfinite(v); })) {
            result.push_back(entity);
            continue;
        }

        // Find per-vector absolute maximum for scale computation
        float abs_max = 0.0f;
        for (float v : src) {
            abs_max = std::max(abs_max, std::fabs(v));
        }

        if (abs_max < std::numeric_limits<float>::epsilon()) {
            // Zero or very small vector – pass through unchanged.
            result.push_back(entity);
            continue;
        }

        // Quantize: map float → integer → reconstruct approximated float
        // We store the reconstructed floats so that the downstream index code
        // that calls extractVector() receives the quantised values transparently.
        std::vector<float> quantised;
        quantised.reserve(dim);
        const double scale = static_cast<double>(abs_max) / max_quant_value;
        for (size_t i = 0; i < dim; ++i) {
            double q = std::round(src[i] / scale);
            // Clamp to [-max_quant_value, max_quant_value]
            q = std::max(-static_cast<double>(max_quant_value),
                         std::min(static_cast<double>(max_quant_value), q));
            // Reconstruct approximate float (this IS the lossy compression)
            quantised.push_back(static_cast<float>(q * scale));
        }

        // Build a copy of the entity with the quantised vector
        BaseEntity compressed = entity;
        compressed.setField(vec_field, Value{quantised});

        THEMIS_DEBUG("VectorAutoBuffer: quantised {} dim={} abs_max={:.6f} type={}",
                     vec_field, dim, abs_max, use_int8 ? "Int8" : "Int16");

        result.push_back(std::move(compressed));
    }

    return result;
}

} // namespace themis
