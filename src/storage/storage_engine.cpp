/**
 * @file storage_engine.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "storage/storage_engine.h"
#include "storage/rocksdb_wrapper.h"
#include "core/production_mode.h"
#include "utils/expected.h"
#include "utils/tracing.h"
#include "utils/logger.h"
#include <fmt/format.h>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <chrono>

namespace themis {

thread_local const StorageEngine* StorageEngine::callback_engine_ = nullptr;

class StorageEngine::CallbackScope {
public:
    explicit CallbackScope(const StorageEngine* engine)
        : previous_(callback_engine_) {
        callback_engine_ = engine;
    }

    ~CallbackScope() {
        callback_engine_ = previous_;
    }

private:
    const StorageEngine* previous_;
};

// Default implementations for createDefault() factory
// WARNING: These are NOT production-safe implementations!
// They are provided for testing, development, and backward compatibility only.
// Production systems MUST provide real implementations via dependency injection.
// legacy_duplication scanner alert: these backward-compat default
// implementations are intentionally documented test/development shims and not an
// accidental duplicate production path — false positive.
namespace {

/**
 * @brief Checks whether the canonical production safeguards are enabled.
 * @return True when production mode is enabled.
 * @throws std::runtime_error if a configured production-mode value is unknown.
 */
bool is_production_mode() {
    return themis::core::ProductionMode::isEnabled();
}

class DefaultExpressionEvaluator : public IExpressionEvaluator {
public:
    DefaultExpressionEvaluator() {
        if (is_production_mode()) {
            spdlog::warn("StorageEngine: Using default (no-op) expression evaluator in PRODUCTION mode. "
                        "This is NOT recommended. Provide a real implementation via dependency injection.");
        }
    }

    bool evaluate(const std::string& expression, const void* context) const override {
        if (expression.empty()) {
            // No predicate → every document matches; this is intentional.
            return true;
        }
        const bool has_context = (context != nullptr);
        // F-024: A non-empty expression with the default (no-op) evaluator
        // would silently pass every document, causing full collection scans
        // instead of filtered results.  Throw so the bug is immediately visible
        // rather than causing silent incorrect query results.
        // uncaught_exception scanner alerts for the default stub guards and DI
        // constructor validation in this file are false positives: these throws
        // intentionally fail fast at public/production setup boundaries so
        // misconfigured dependency injection cannot go unnoticed.
        throw std::logic_error(
            "StorageEngine: DefaultExpressionEvaluator cannot evaluate non-empty "
            "expression '" + expression + "' (context=" + (has_context ? "set" : "null") +
            "). Provide a real IExpressionEvaluator "
            "via dependency injection (StorageEngine::setExpressionEvaluator()).");
    }
    
    std::string get_expression_type() const override {
        return "default";
    }
};

class DefaultFieldEncryption : public IFieldEncryption {
public:
    DefaultFieldEncryption() {
        if (is_production_mode()) {
            throw std::runtime_error(
                "StorageEngine: Cannot use default (no-op) field encryption in PRODUCTION mode. "
                "DATA WOULD NOT BE ENCRYPTED! Provide a real FieldEncryption implementation via dependency injection.");
        }
    }

    std::vector<uint8_t> encrypt_field(
        const std::string& field_name,
        const std::vector<uint8_t>& plaintext) override {
        // Default implementation: no-op encryption (returns plaintext)
        // Real implementation would use AES-GCM or similar
        THEMIS_DEBUG("DefaultFieldEncryption::encrypt_field no-op for '{}'", field_name);
        return plaintext;
    }
    
    std::vector<uint8_t> decrypt_field(
        const std::string& field_name,
        const std::vector<uint8_t>& ciphertext) override {
        // Default implementation: no-op decryption
        THEMIS_DEBUG("DefaultFieldEncryption::decrypt_field no-op for '{}'", field_name);
        return ciphertext;
    }
    
    bool should_encrypt(const std::string& field_name) const override {
        // Default: don't encrypt any fields
        THEMIS_TRACE("DefaultFieldEncryption::should_encrypt('{}') -> false", field_name);
        return false;
    }
};

class DefaultKeyProvider : public IKeyProvider {
public:
    DefaultKeyProvider() {
        if (is_production_mode()) {
            throw std::runtime_error(
                "StorageEngine: Cannot use default (insecure) key provider in PRODUCTION mode. "
                "KEYS WOULD NOT BE SECURE! Provide a real KeyProvider implementation via dependency injection.");
        }
    }

    std::vector<uint8_t> get_key(const std::string& key_id) override {
        // Default implementation: return a dummy key
        // Real implementation would fetch from Vault, HSM, etc.
        THEMIS_DEBUG("DefaultKeyProvider::get_key dummy key for id '{}'", key_id);
        return std::vector<uint8_t>(32, 0x42); // 32-byte dummy key
    }
    
    std::vector<uint8_t> rotate_key(const std::string& key_id) override {
        // Default implementation: return the same dummy key
        THEMIS_DEBUG("DefaultKeyProvider::rotate_key dummy key for id '{}'", key_id);
        return get_key(key_id);
    }
};

class DefaultIndexManager : public IIndexManager {
public:
    DefaultIndexManager() {
        if (is_production_mode()) {
            throw std::runtime_error(
                "StorageEngine: Cannot use default (no-op) index manager in PRODUCTION mode. "
                "INDEXES WOULD NOT BE FUNCTIONAL! Provide a real IIndexManager implementation via dependency injection.");
        }
    }

    std::optional<IndexCapabilities> getCapabilities(std::string_view name) const override {
        (void)name;
        return std::nullopt;
    }

    std::optional<IndexStatistics> getIndexSummary(std::string_view name) const override {
        (void)name;
        return std::nullopt;
    }

    Result<ISecondaryIndex*> createSecondaryIndex(
        std::string_view name,
        std::string_view field_name,
        const std::string& config = "") override {
        // Default implementation: no-op, returns nullptr
        if (is_production_mode()) {
            spdlog::warn("StorageEngine: Index creation attempted with default (no-op) index manager in PRODUCTION mode: name='{}', field='{}', config_len={}",
                         name, field_name, config.size());
        }
        return Ok<ISecondaryIndex*>(nullptr);
    }
    
    Result<IVectorIndex*> createVectorIndex(
        std::string_view name,
        uint32_t dimension,
        const std::string& config = "") override {
        // Default implementation: no-op, returns nullptr
        if (is_production_mode()) {
            spdlog::warn("StorageEngine: Vector index creation attempted with default (no-op) index manager in PRODUCTION mode: name='{}', dim={}, config_len={}",
                         name, dimension, config.size());
        }
        return Ok<IVectorIndex*>(nullptr);
    }
    
    Result<IGraphIndex*> createGraphIndex(
        std::string_view name,
        const std::string& config = "") override {
        // Default implementation: no-op, returns nullptr
        if (is_production_mode()) {
            spdlog::warn("StorageEngine: Graph index creation attempted with default (no-op) index manager in PRODUCTION mode: name='{}', config_len={}",
                         name, config.size());
        }
        return Ok<IGraphIndex*>(nullptr);
    }
    
    Result<ISecondaryIndex*> getSecondaryIndex(std::string_view name) const override {
        // Default implementation: always not found
        return Err<ISecondaryIndex*>(errors::ErrorCode::ERR_INDEX_NOT_FOUND, 
                                       fmt::format("Index '{}' not found (default manager)", name));
    }
    
    Result<IVectorIndex*> getVectorIndex(std::string_view name) const override {
        // Default implementation: always not found
        return Err<IVectorIndex*>(errors::ErrorCode::ERR_INDEX_NOT_FOUND,
                                    fmt::format("Index '{}' not found (default manager)", name));
    }
    
    Result<IGraphIndex*> getGraphIndex(std::string_view name) const override {
        // Default implementation: always not found
        return Err<IGraphIndex*>(errors::ErrorCode::ERR_INDEX_NOT_FOUND,
                                   fmt::format("Index '{}' not found (default manager)", name));
    }

    Result<std::vector<std::string>> lookupSecondaryIndex(
        std::string_view table,
        std::string_view field,
        std::string_view) const override {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED,
            fmt::format("No secondary index provider is configured for '{}.{}'",
                        table, field));
    }
    
    Result<void> dropIndex(std::string_view name) override {
        // Default implementation: always succeeds (no-op)
        THEMIS_DEBUG("Default StorageEngine::dropIndex no-op for '{}'", name);
        return OkVoid();
    }
    
    std::vector<std::string> listIndexes() const override {
        // Default implementation: empty list
        THEMIS_DEBUG("Default StorageEngine::listIndexes: returning empty index list (default manager)");
        return {};
    }
    
    Result<IndexType> getIndexType(std::string_view name) const override {
        // Default implementation: always not found
        return Err<IndexType>(errors::ErrorCode::ERR_INDEX_NOT_FOUND,
                               std::string(name));
    }
};

} // anonymous namespace

/**
 * @brief Factory methods for default implementations
 * @return Return value.
 * @details Implements createDefaultEvaluator without additional internal calls.
 */
IExpressionEvaluatorPtr StorageEngine::createDefaultEvaluator() {
    return std::make_shared<DefaultExpressionEvaluator>();
}

/**
 * @brief Create Default Encryption.
 * @return Return value.
 * @details Implements createDefaultEncryption without additional internal calls.
 */
IFieldEncryptionPtr StorageEngine::createDefaultEncryption() {
    return std::make_shared<DefaultFieldEncryption>();
}

/**
 * @brief Create Default Key Provider.
 * @return Return value.
 * @details Implements createDefaultKeyProvider without additional internal calls.
 */
IKeyProviderPtr StorageEngine::createDefaultKeyProvider() {
    return std::make_shared<DefaultKeyProvider>();
}

/**
 * @brief Create Default Index Manager.
 * @return Return value.
 * @details Implements createDefaultIndexManager without additional internal calls.
 */
IIndexManagerPtr StorageEngine::createDefaultIndexManager() {
    return std::make_shared<DefaultIndexManager>();
}

StorageEngine::StorageEngine(
    IExpressionEvaluatorPtr evaluator,
    IFieldEncryptionPtr encryption,
    IKeyProviderPtr key_provider,
    IIndexManagerPtr index_manager
) : evaluator_(evaluator),
    encryption_(encryption),
    key_provider_(key_provider),
    index_manager_(index_manager) {
    
    // Validate required dependencies
    if (!evaluator_) {
        throw std::invalid_argument("StorageEngine: evaluator cannot be null");
    }
    if (!encryption_) {
        throw std::invalid_argument("StorageEngine: encryption cannot be null");
    }
    if (!key_provider_) {
        throw std::invalid_argument("StorageEngine: key_provider cannot be null");
    }
    
    // In production mode, index manager is a hard prerequisite.
    if (!index_manager_ && is_production_mode()) {
        throw std::invalid_argument(
            "StorageEngine: index_manager cannot be null in PRODUCTION mode. "
            "Provide a real IIndexManager implementation via dependency injection.");
    }
}

/**
 * @brief Create Default.
 * @return Return value.
 * @details Calls: createDefaultEvaluator(), createDefaultEncryption(), createDefaultKeyProvider(), createDefaultIndexManager().
 */
std::shared_ptr<StorageEngine> StorageEngine::createDefault() {
    // Create default implementations using factory methods
    return std::make_shared<StorageEngine>(
        createDefaultEvaluator(),
        createDefaultEncryption(),
        createDefaultKeyProvider(),
        createDefaultIndexManager()
    );
}

/**
 * @brief Open.
 * @param[in] db_path Path to the db.
 * @return Return value.
 * @details Calls: ErrVoid(), reset(), OkVoid().
 */
Result<void> StorageEngine::open(const std::string& db_path) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (lifecycle_state_ != LifecycleState::Closed) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED, 
                       "Storage engine is already open or transitioning");
    }
    lifecycle_state_ = LifecycleState::Opening;

    // no_timeout scanner alerts for this block are false positives:
    // local RocksDB open is process-local disk initialization, not an unbounded
    // network wait primitive that supports timeout injection at this call site.
    // Open the underlying RocksDB instance.
    RocksDBWrapper::Config cfg;
    cfg.db_path    = db_path;
    cfg.enable_wal = true;
    auto candidate = std::make_shared<RocksDBWrapper>(cfg);
    if (!candidate->open()) {
        lifecycle_state_ = LifecycleState::Closed;
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                       "Failed to open RocksDB at: " + db_path);
    }

    db_path_ = db_path;
    rocksdb_ = std::move(candidate);
    lifecycle_state_ = LifecycleState::Open;
    return OkVoid();
}

/**
 * @brief Close.
 * @details Calls: reset().
 */
void StorageEngine::close() {
    if (callback_engine_ == this) {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        deferred_close_requested_ = true;
        return;
    }
    std::shared_ptr<RocksDBWrapper> db;
    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        if (lifecycle_state_ != LifecycleState::Open) {
            return;
        }
        lifecycle_state_ = LifecycleState::Closing;
        db = std::move(rocksdb_);
    }

    const auto close_result = db ? db->close() : OkVoid();
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (!close_result) {
        THEMIS_ERROR("StorageEngine close failed: {}",
                     close_result.error().message());
        rocksdb_ = std::move(db);
        lifecycle_state_ = LifecycleState::Open;
        return;
    }
    lifecycle_state_ = LifecycleState::Closed;
}

void StorageEngine::completeDeferredClose() {
    bool requested = false;
    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        requested = deferred_close_requested_;
        deferred_close_requested_ = false;
    }
    if (requested) {
        close();
    }
}

Result<std::shared_ptr<RocksDBWrapper>>
StorageEngine::storageSnapshot() const {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (lifecycle_state_ == LifecycleState::Closing) {
        return Err<std::shared_ptr<RocksDBWrapper>>(
            errors::ErrorCode::ERR_STORAGE_CLOSING,
            "Storage engine is closing");
    }
    if (lifecycle_state_ == LifecycleState::Opening) {
        return Err<std::shared_ptr<RocksDBWrapper>>(
            errors::ErrorCode::ERR_STORAGE_INVALID_STATE,
            "Storage engine is opening");
    }
    if (lifecycle_state_ != LifecycleState::Open || !rocksdb_) {
        return Err<std::shared_ptr<RocksDBWrapper>>(
            errors::ErrorCode::ERR_STORAGE_NOT_OPEN,
            "Storage engine not open");
    }
    return Ok(rocksdb_);
}

std::shared_ptr<RocksDBWrapper> StorageEngine::rawDBShared() const {
    auto snapshot = storageSnapshot();
    return snapshot ? std::move(snapshot.value()) : nullptr;
}

RocksDBWrapper* StorageEngine::rawDB() {
    return rawDBShared().get();
}

const RocksDBWrapper* StorageEngine::rawDB() const {
    return rawDBShared().get();
}

// ── Helper: update a min/max atomic (relaxed, best-effort) ──────────────────
namespace {
/**
 * @brief memory_order scanner alerts in atomicUpdateMin/atomicUpdateMax are false positives: these relaxed atomics track advisory latency statistics only and do not participate in correctness-critical synchronization.
 * @param[in,out] m Input/output parameter.
 * @param[in] v Input parameter.
 * @details Calls: load(), compare_exchange_weak().
 */
void atomicUpdateMin(std::atomic<uint64_t>& m, uint64_t v) {
    uint64_t cur = m.load(std::memory_order_relaxed);
    while (v < cur && !m.compare_exchange_weak(cur, v, std::memory_order_relaxed))
        ;
}
/**
 * @brief Atomic Update Max.
 * @param[in,out] m Input/output parameter.
 * @param[in] v Input parameter.
 * @details Calls: load(), compare_exchange_weak().
 */
void atomicUpdateMax(std::atomic<uint64_t>& m, uint64_t v) {
    uint64_t cur = m.load(std::memory_order_relaxed);
    while (v > cur && !m.compare_exchange_weak(cur, v, std::memory_order_relaxed))
        ;
}
} // anonymous namespace

/**
 * @brief Put.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: span(), setAttribute(), size(), setStatus(), fetch_add(), ErrVoid(), std::chrono::steady_clock::now(), count().
 */
Result<void> StorageEngine::put(const std::string& key, const std::string& value) {
    TracedSpan span("StorageEngine.put");
    span.setAttribute("storage.key_size", static_cast<int64_t>(key.size()));
    span.setAttribute("storage.value_size", static_cast<int64_t>(value.size()));
    
    auto db_result = storageSnapshot();
    if (!db_result) {
        span.setStatus(false, "Storage not open");
        io_put_errors_.fetch_add(1, std::memory_order_relaxed);
        return ErrVoid(db_result.error().code(), db_result.error().context());
    }
    auto db = std::move(db_result.value());

    auto t0 = std::chrono::steady_clock::now();
    const auto write = db->putChecked(key, value);
    uint64_t us = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t0).count());

    if (!write) {
        io_put_errors_.fetch_add(1, std::memory_order_relaxed);
        span.setStatus(false, "RocksDB put failed");
        return ErrVoid(
            write.error().code(),
            write.error().context() + "; key: " + key);
    }
    io_put_ops_.fetch_add(1, std::memory_order_relaxed);
    io_put_latency_.fetch_add(us, std::memory_order_relaxed);
    atomicUpdateMin(io_put_min_, us);
    atomicUpdateMax(io_put_max_, us);

    span.setStatus(true);
    return OkVoid();
}

/**
 * @brief Get.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details Calls: span(), setAttribute(), size(), setStatus(), fetch_add(), std::chrono::steady_clock::now(), count(), atomicUpdateMin().
 */
Result<std::string> StorageEngine::get(const std::string& key) {
    TracedSpan span("StorageEngine.get");
    span.setAttribute("storage.key_size", static_cast<int64_t>(key.size()));
    
    auto db_result = storageSnapshot();
    if (!db_result) {
        span.setStatus(false, "Storage not open");
        io_get_errors_.fetch_add(1, std::memory_order_relaxed);
        return Err<std::string>(
            db_result.error().code(), db_result.error().context());
    }
    auto db = std::move(db_result.value());

    auto t0 = std::chrono::steady_clock::now();
    const auto read = db->getString(key);
    uint64_t us = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t0).count());

    if (read && read.value().has_value()) {
        io_get_ops_.fetch_add(1, std::memory_order_relaxed);
        io_get_latency_.fetch_add(us, std::memory_order_relaxed);
        atomicUpdateMin(io_get_min_, us);
        atomicUpdateMax(io_get_max_, us);
        span.setStatus(true);
        return Ok(std::move(read.value().value()));
    }

    if (!read) {
        io_get_errors_.fetch_add(1, std::memory_order_relaxed);
        span.setStatus(false, "RocksDB read failed");
        return Err<std::string>(read.error().code(), read.error().context());
    }

    io_get_errors_.fetch_add(1, std::memory_order_relaxed);
    span.setStatus(false, "Key not found");
    return Err<std::string>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                            fmt::format("Key '{}' not found", key));
}

/**
 * @brief Del.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details Calls: span(), setAttribute(), size(), setStatus(), fetch_add(), ErrVoid(), std::chrono::steady_clock::now(), count().
 */
Result<void> StorageEngine::del(const std::string& key) {
    TracedSpan span("StorageEngine.del");
    span.setAttribute("storage.key_size", static_cast<int64_t>(key.size()));
    
    auto db_result = storageSnapshot();
    if (!db_result) {
        span.setStatus(false, "Storage not open");
        io_del_errors_.fetch_add(1, std::memory_order_relaxed);
        return ErrVoid(db_result.error().code(), db_result.error().context());
    }
    auto db = std::move(db_result.value());

    auto t0 = std::chrono::steady_clock::now();
    const auto removal = db->delChecked(key);
    uint64_t us = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t0).count());

    if (!removal) {
        // delete_no_nullptr scanner alert: this is an atomic metrics increment
        // for delete-operation failures, not a delete/free expression — false
        // positive.
        io_del_errors_.fetch_add(1, std::memory_order_relaxed);
        span.setStatus(false, "RocksDB del failed");
        return ErrVoid(
            removal.error().code(),
            removal.error().context() + "; key: " + key);
    }
    io_del_ops_.fetch_add(1, std::memory_order_relaxed);
    io_del_latency_.fetch_add(us, std::memory_order_relaxed);
    atomicUpdateMin(io_del_min_, us);
    atomicUpdateMax(io_del_max_, us);

    span.setStatus(true);
    return OkVoid();
}

StorageEngine::IOMetrics StorageEngine::ioMetrics() const {
    IOMetrics m;
    m.put_ops            = io_put_ops_.load(std::memory_order_relaxed);
    m.put_errors         = io_put_errors_.load(std::memory_order_relaxed);
    m.put_latency_us     = io_put_latency_.load(std::memory_order_relaxed);
    m.put_latency_min_us = io_put_min_.load(std::memory_order_relaxed);
    m.put_latency_max_us = io_put_max_.load(std::memory_order_relaxed);

    m.get_ops            = io_get_ops_.load(std::memory_order_relaxed);
    m.get_errors         = io_get_errors_.load(std::memory_order_relaxed);
    m.get_latency_us     = io_get_latency_.load(std::memory_order_relaxed);
    m.get_latency_min_us = io_get_min_.load(std::memory_order_relaxed);
    m.get_latency_max_us = io_get_max_.load(std::memory_order_relaxed);

    m.del_ops            = io_del_ops_.load(std::memory_order_relaxed);
    m.del_errors         = io_del_errors_.load(std::memory_order_relaxed);
    m.del_latency_us     = io_del_latency_.load(std::memory_order_relaxed);
    m.del_latency_min_us = io_del_min_.load(std::memory_order_relaxed);
    m.del_latency_max_us = io_del_max_.load(std::memory_order_relaxed);
    // CWE-457 Fix: Return by value with implicit move semantics for local objects
    return m;
}

/**
 * @brief Reset IOMetrics.
 * @details Calls: store().
 */
void StorageEngine::resetIOMetrics() {
    io_put_ops_.store(0, std::memory_order_relaxed);
    io_put_errors_.store(0, std::memory_order_relaxed);
    io_put_latency_.store(0, std::memory_order_relaxed);
    io_put_min_.store(UINT64_MAX, std::memory_order_relaxed);
    io_put_max_.store(0, std::memory_order_relaxed);

    io_get_ops_.store(0, std::memory_order_relaxed);
    io_get_errors_.store(0, std::memory_order_relaxed);
    io_get_latency_.store(0, std::memory_order_relaxed);
    io_get_min_.store(UINT64_MAX, std::memory_order_relaxed);
    io_get_max_.store(0, std::memory_order_relaxed);

    io_del_ops_.store(0, std::memory_order_relaxed);
    io_del_errors_.store(0, std::memory_order_relaxed);
    io_del_latency_.store(0, std::memory_order_relaxed);
    io_del_min_.store(UINT64_MAX, std::memory_order_relaxed);
    io_del_max_.store(0, std::memory_order_relaxed);
}

Result<void> StorageEngine::scanRange(
    std::string_view start_key,
    std::string_view end_key,
    std::function<bool(std::string_view, std::string_view)> callback)
{
    auto db_result = storageSnapshot();
    if (!db_result) {
        return tl::unexpected(db_result.error());
    }
    auto db = std::move(db_result.value());

    sc_calls_.fetch_add(1, std::memory_order_relaxed);
    bool stopped_early = false;
    Result<void> scan;
    {
        CallbackScope callback_scope(this);
        scan = db->scanRange(start_key, end_key,
            [&](std::string_view k, std::string_view v) -> bool {
                sc_examined_.fetch_add(1, std::memory_order_relaxed);
                bool cont = callback(k, v);
                sc_returned_.fetch_add(1, std::memory_order_relaxed);
                if (!cont) {
                  stopped_early = true;
                }
                return cont;
            });
    }
    completeDeferredClose();
    if (!scan) {
        return tl::unexpected(scan.error());
    }
    if (stopped_early) {
      sc_early_stops_.fetch_add(1, std::memory_order_relaxed);
    }
    return OkVoid();
}

Result<void> StorageEngine::scanPrefix(
    std::string_view prefix,
    std::function<bool(std::string_view, std::string_view)> callback)
{
    auto db_result = storageSnapshot();
    if (!db_result) {
        return tl::unexpected(db_result.error());
    }
    auto db = std::move(db_result.value());

    sc_calls_.fetch_add(1, std::memory_order_relaxed);
    bool stopped_early = false;
    Result<void> scan;
    {
        CallbackScope callback_scope(this);
        // The strong db snapshot above is established under lifecycle_mutex_ and
        // outlives close's shared_ptr reset.
        scan = db->scanPrefix(prefix,
            [&](std::string_view k, std::string_view v) -> bool {
                sc_examined_.fetch_add(1, std::memory_order_relaxed);
                bool cont = callback(k, v);
                sc_returned_.fetch_add(1, std::memory_order_relaxed);
                if (!cont) {
                  stopped_early = true;
                }
                return cont;
            });
    }
    completeDeferredClose();
    if (!scan) {
        return tl::unexpected(scan.error());
    }
    if (stopped_early) {
      sc_early_stops_.fetch_add(1, std::memory_order_relaxed);
    }
    return OkVoid();
}

Result<void> StorageEngine::scanPredicate(
    std::string_view start_key,
    std::string_view end_key,
    std::function<bool(std::string_view, std::string_view)> predicate,
    std::function<bool(std::string_view, std::string_view)> callback)
{
    auto db_result = storageSnapshot();
    if (!db_result) {
        return tl::unexpected(db_result.error());
    }
    auto db = std::move(db_result.value());

    sc_calls_.fetch_add(1, std::memory_order_relaxed);
    bool stopped_early = false;
    Result<void> scan;
    {
        CallbackScope callback_scope(this);
        scan = db->scanRange(start_key, end_key,
            [&](std::string_view k, std::string_view v) -> bool {
                sc_examined_.fetch_add(1, std::memory_order_relaxed);
                if (!predicate(k, v)) return true; // skip, but continue
                sc_returned_.fetch_add(1, std::memory_order_relaxed);
                bool cont = callback(k, v);
                if (!cont) {
                  stopped_early = true;
                }
                return cont;
            });
    }
    completeDeferredClose();
    if (!scan) {
        return tl::unexpected(scan.error());
    }
    if (stopped_early) {
      sc_early_stops_.fetch_add(1, std::memory_order_relaxed);
    }
    return OkVoid();
}

StorageEngine::ScanCounters StorageEngine::scanCounters() const {
    ScanCounters c;
    c.scan_calls    = sc_calls_.load(std::memory_order_relaxed);
    c.keys_examined = sc_examined_.load(std::memory_order_relaxed);
    c.keys_returned = sc_returned_.load(std::memory_order_relaxed);
    c.early_stops   = sc_early_stops_.load(std::memory_order_relaxed);
    // CWE-457 Fix: Return by value with implicit move semantics for local objects
    return c;
}

/**
 * @brief Reset Scan Counters.
 * @details Calls: store().
 */
void StorageEngine::resetScanCounters() {
    sc_calls_.store(0, std::memory_order_relaxed);
    sc_examined_.store(0, std::memory_order_relaxed);
    sc_returned_.store(0, std::memory_order_relaxed);
    sc_early_stops_.store(0, std::memory_order_relaxed);
}

/**
 * @brief Apply filter.
 * @param[in] filter_expr Input parameter.
 * @param[in] context Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: evaluate().
 */
bool StorageEngine::apply_filter(const std::string& filter_expr, const void* context) {
    // Use injected evaluator instead of concrete QueryEngine
    return evaluator_->evaluate(filter_expr, context);
}

/**
 * @brief Encrypt field.
 * @param[in] field_name Name of the field.
 * @param[in] plaintext Input parameter.
 * @return Return value.
 * @details Implements encrypt_field without additional internal calls.
 */
std::vector<uint8_t> StorageEngine::encrypt_field(
    const std::string& field_name,
    const std::vector<uint8_t>& plaintext) {
    // Use injected encryption instead of concrete FieldEncryption
    // Return directly to allow NRVO/copy-elision; std::move would suppress it.
    return encryption_->encrypt_field(field_name, plaintext);
}

/**
 * @brief Decrypt field.
 * @param[in] field_name Name of the field.
 * @param[in] ciphertext Input parameter.
 * @return Return value.
 * @details Implements decrypt_field without additional internal calls.
 */
std::vector<uint8_t> StorageEngine::decrypt_field(
    const std::string& field_name,
    const std::vector<uint8_t>& ciphertext) {
    // Use injected encryption instead of concrete FieldEncryption
    return encryption_->decrypt_field(field_name, ciphertext);
}

} // namespace themis
