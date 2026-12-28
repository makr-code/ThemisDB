/**
 * @file tenant_buffer_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/tenant_buffer_manager.h"

#include <algorithm>
#include <future>

#include "utils/logger.h"

#ifdef FAILURE
#undef FAILURE
#endif
#ifdef WARNING
#undef WARNING
#endif

namespace themis {
namespace cdc {

namespace {

ChangefeedBufferConfig effectiveBufferConfig(const TenantConfig& config) {
    auto buffer_config = config.buffer_config;
    buffer_config.enabled = config.enabled;
    if (!config.enable_quotas) {
        return buffer_config;
    }

    if (config.max_buffered_events > 0 &&
        (buffer_config.max_total_events == 0 ||
         config.max_buffered_events < buffer_config.max_total_events)) {
        buffer_config.max_total_events = config.max_buffered_events;
    }
    if (config.max_memory_bytes > 0 &&
        (buffer_config.max_memory_bytes == 0 ||
         config.max_memory_bytes < buffer_config.max_memory_bytes)) {
        buffer_config.max_memory_bytes = config.max_memory_bytes;
    }
    if (config.max_events_per_second > 0 &&
        (buffer_config.max_events_per_second == 0 ||
         config.max_events_per_second <
             buffer_config.max_events_per_second)) {
        buffer_config.enable_rate_limiting = true;
        buffer_config.max_events_per_second =
            config.max_events_per_second;
    }
    return buffer_config;
}

} // namespace

TenantBufferManager::OperationGuard::OperationGuard(TenantBufferManager& manager)
    : manager_(manager) {
    manager_.beginOperation();
    active_ = true;
}

TenantBufferManager::OperationGuard::~OperationGuard() {
    if (active_) {
        manager_.endOperation();
    }
}

TenantBufferManager::TenantBufferManager(Changefeed *changefeed, const ChangefeedBufferConfig &default_config)
    : changefeed_(changefeed), default_config_(default_config) {
    if (!changefeed_) {
        throw error::invalidArgument("changefeed", "Cannot be null");
    }
}

TenantBufferManager::~TenantBufferManager() noexcept {
    try {
        stop();
    } catch (...) {
        // Destructors must not throw while stopping tenant-owned buffers.
    }
}

/**
 * @brief Start.
 * @details Calls: exchange(), THEMIS_WARN(), lock(), THEMIS_INFO(), size().
 */
void TenantBufferManager::start() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (running_.load()) {
        THEMIS_WARN("TenantBufferManager already running");
        return;
    }

    std::vector<std::shared_ptr<TenantBufferState>> states;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        for (auto &[tenant_id, state] : tenant_buffers_) {
            if (state->config.enabled && state->buffer) {
                states.push_back(state);
            }
        }
    }
    for (const auto &state : states) {
        state->buffer->start();
    }

    running_.store(true);
    THEMIS_INFO("TenantBufferManager started with {} tenants", states.size());
}

/**
 * @brief Stop.
 * @details Calls: exchange(), lock(), THEMIS_INFO().
 */
void TenantBufferManager::stop() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    running_.store(false);

    {
        std::unique_lock<std::mutex> operation_lock(operation_mutex_);
        operation_cv_.wait(operation_lock, [this] { return active_operations_ == 0; });
    }

    std::vector<std::shared_ptr<TenantBufferState>> states;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        for (auto &[tenant_id, state] : tenant_buffers_) {
            states.push_back(state);
        }
    }

    std::vector<std::future<void>> completions;
    completions.reserve(states.size());
    for (const auto& state : states) {
        if (!state->buffer) {
            continue;
        }
        completions.emplace_back(std::async(std::launch::async, [state] {
            state->buffer->stop();
        }));
    }

    std::exception_ptr first_error;
    for (auto& completion : completions) {
        try {
            completion.get();
        } catch (...) {
            if (!first_error) {
                first_error = std::current_exception();
            }
        }
    }

    THEMIS_INFO("TenantBufferManager stopped");
    if (first_error) {
        std::rethrow_exception(first_error);
    }
}

/**
 * @brief Record Event.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] event Input parameter.
 * @return Return value.
 * @throws CDCException if an error occurs.
 * @throws error::invalidArgument if an error occurs.
 * @details Calls: empty(), lock(), getOrCreateTenantBuffer(), checkTenantQuota(), std::move(), std::chrono::steady_clock::now(), updateTenantStats().
 */
Changefeed::ChangeEvent TenantBufferManager::recordEvent(const std::string &tenant_id, Changefeed::ChangeEvent event) {
    OperationGuard operation_guard(*this);

    if (tenant_id.empty()) {
        throw error::invalidArgument("tenant_id", "Cannot be empty");
    }

    std::shared_ptr<TenantBufferState> state;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        state = getOrCreateTenantBuffer(tenant_id);
        if (!state->config.enabled || !state->buffer) {
            throw CDCException(ErrorCode::TENANT_UNAUTHORIZED, ErrorSeverity::FAILURE, "Tenant is disabled",
                               "tenant_id=" + tenant_id);
        }
        if (state->config.enable_quotas && !checkTenantQuota(tenant_id, *state)) {
            state->stats.quota_violations++;
            throw CDCException(ErrorCode::TENANT_QUOTA_EXCEEDED, ErrorSeverity::WARNING,
                               "Tenant quota exceeded", "tenant_id=" + tenant_id);
        }
    }

    try {
        auto recorded_event = state->buffer->recordEvent(std::move(event));
        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            state->stats.events_recorded++;
            state->last_event_time = std::chrono::steady_clock::now();
            updateTenantStats(tenant_id, *state);
        }

        return recorded_event;
    } catch (const std::string&) {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        state->stats.errors++;
        throw;
    } catch (const char*) {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        state->stats.errors++;
        throw;
    } catch (...) {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        state->stats.errors++;
        throw;
    }
}

/**
 * @brief Flush Tenant.
 * @param[in] tenant_id Identifier of the tenant.
 * @return Return value.
 * @details Calls: lock(), find(), end(), flush(), updateTenantStats().
 */
size_t TenantBufferManager::flushTenant(const std::string &tenant_id) {
    std::shared_ptr<TenantBufferState> state;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        auto it = tenant_buffers_.find(tenant_id);
        if (it == tenant_buffers_.end()) {
            return 0;
        }
        state = it->second;
    }
    if (!state->buffer) {
        return 0;
    }

    size_t flushed = state->buffer->flush();
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        state->stats.events_flushed += flushed;
        updateTenantStats(tenant_id, *state);
    }

    return flushed;
}

/**
 * @brief Flush All.
 * @return Return value.
 * @details Calls: lock(), flush(), updateTenantStats().
 */
size_t TenantBufferManager::flushAll() {
    std::vector<std::pair<std::string, std::shared_ptr<TenantBufferState>>> states;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        for (const auto &[tenant_id, state] : tenant_buffers_) {
            states.emplace_back(tenant_id, state);
        }
    }

    std::vector<std::future<size_t>> completions;
    completions.reserve(states.size());
    for (const auto& [tenant_id, state] : states) {
        if (state->buffer) {
            completions.emplace_back(std::async(
                std::launch::async,
                [this, tenant_id, state] {
                    const size_t flushed = state->buffer->flush();
                    {
                        std::lock_guard<std::mutex> lock(buffers_mutex_);
                        state->stats.events_flushed += flushed;
                        updateTenantStats(tenant_id, *state);
                    }
                    return flushed;
                }));
        }
    }

    size_t total_flushed = 0;
    std::exception_ptr first_error;
    for (auto& completion : completions) {
        try {
            total_flushed += completion.get();
        } catch (...) {
            if (!first_error) {
                first_error = std::current_exception();
            }
        }
    }

    if (first_error) {
        std::rethrow_exception(first_error);
    }
    return total_flushed;
}

/**
 * @brief Configure Tenant.
 * @param[in] config Input parameter.
 * @throws error::invalidArgument if an error occurs.
 * @details Calls: empty(), lock(), find(), end(), THEMIS_INFO(), start(), try_emplace(), std::move().
 */
void TenantBufferManager::configureTenant(const TenantConfig &config) {
    if (config.tenant_id.empty()) {
        throw error::invalidArgument("tenant_id", "Cannot be empty");
    }

    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::shared_ptr<TenantBufferState> state;

    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        removed_tenants_.erase(config.tenant_id);
        auto it = tenant_buffers_.find(config.tenant_id);
        if (it != tenant_buffers_.end()) {
            state = it->second;
        }
    }
    if (state) {
        if (config.enabled) {
            std::shared_ptr<ChangefeedBuffer> buffer;
            {
                std::lock_guard<std::mutex> lock(buffers_mutex_);
                buffer = state->buffer;
            }
            if (!buffer) {
                buffer = std::make_shared<ChangefeedBuffer>(
                    changefeed_, effectiveBufferConfig(config));
                if (running_) {
                    buffer->start();
                }
                std::lock_guard<std::mutex> lock(buffers_mutex_);
                if (!state->buffer) {
                    state->buffer = buffer;
                } else {
                    buffer = state->buffer;
                }
            } else {
                buffer->setConfig(effectiveBufferConfig(config));
                if (running_) {
                    buffer->start();
                }
            }
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            state->config = config;
        } else {
            std::exception_ptr stop_error;
            if (state->buffer) {
                try {
                    state->buffer->stop();
                } catch (...) {
                    stop_error = std::current_exception();
                }
            }
            if (stop_error) {
                std::rethrow_exception(stop_error);
            }
            if (state->buffer) {
                state->buffer->setConfig(effectiveBufferConfig(config));
            }
            {
                std::lock_guard<std::mutex> lock(buffers_mutex_);
                state->config = config;
            }
        }

        THEMIS_INFO("Updated config for tenant: {}", config.tenant_id);
    } else {
        // Create the buffer before publishing it into tenant state so ownership
        // stays within a local std::unique_ptr if construction/startup throws.
        std::shared_ptr<ChangefeedBuffer> buffer;
        if (config.enabled) {
            buffer = std::make_shared<ChangefeedBuffer>(
                changefeed_, effectiveBufferConfig(config));
            if (running_) {
                buffer->start();
            }
        }

        state = std::make_shared<TenantBufferState>();
        state->config = config;
        state->stats.tenant_id = config.tenant_id;
        state->buffer = std::move(buffer);
        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            auto [published_it, inserted] =
                tenant_buffers_.emplace(config.tenant_id, state);
            if (!inserted) {
                state = published_it->second;
                throw CDCException(
                    ErrorCode::INTERNAL_ERROR,
                    ErrorSeverity::FAILURE,
                    "Tenant configuration publication raced with automatic creation",
                    "tenant_id=" + config.tenant_id);
            }
        }

        THEMIS_INFO("Created new tenant: {}", config.tenant_id);
    }
}

std::optional<TenantConfig> TenantBufferManager::getTenantConfig(const std::string &tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(buffers_mutex_);

    auto it = tenant_buffers_.find(tenant_id);
    if (it != tenant_buffers_.end()) {
        return it->second->config;
    }
    return std::nullopt;
}

std::optional<TenantStats> TenantBufferManager::getTenantStats(const std::string &tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(buffers_mutex_);

    auto it = tenant_buffers_.find(tenant_id);
    if (it != tenant_buffers_.end()) {
        return it->second->stats;
    }
    return std::nullopt;
}

std::optional<nlohmann::json>
TenantBufferManager::getTenantMetrics(const std::string &tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::shared_ptr<ChangefeedBuffer> buffer;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        auto it = tenant_buffers_.find(tenant_id);
        if (it != tenant_buffers_.end() && it->second->buffer) {
            buffer = it->second->buffer;
        }
    }
    if (buffer) {
        return buffer->getMetricsSnapshot();
    }
    return std::nullopt;
}

nlohmann::json TenantBufferManager::getGlobalMetrics() const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::vector<std::shared_ptr<ChangefeedBuffer>> buffers;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        buffers.reserve(tenant_buffers_.size());
        for (const auto &[tenant_id, state] : tenant_buffers_) {
            if (state->buffer) {
                buffers.emplace_back(state->buffer);
            }
        }
    }
    std::vector<nlohmann::json> snapshots;
    snapshots.reserve(buffers.size());
    for (const auto& buffer : buffers) {
        snapshots.emplace_back(buffer->getMetricsSnapshot());
    }

    uint64_t events_recorded     = 0;
    uint64_t events_flushed      = 0;
    uint64_t flush_count         = 0;
    uint64_t compression_count   = 0;
    uint64_t decompression_count = 0;
    uint64_t errors              = 0;
    uint64_t retries             = 0;

    for (const auto& tenant_metrics : snapshots) {
        // Aggregate counters
        events_recorded += tenant_metrics["counters"]["events_recorded"].get<uint64_t>();
        events_flushed += tenant_metrics["counters"]["events_flushed"].get<uint64_t>();
        flush_count += tenant_metrics["counters"]["flush_count"].get<uint64_t>();
        compression_count += tenant_metrics["counters"]["compression_count"].get<uint64_t>();
        decompression_count +=
            tenant_metrics["counters"]["decompression_count"].get<uint64_t>();
        errors += tenant_metrics["counters"]["errors"].get<uint64_t>();
        retries += tenant_metrics["counters"]["retries"].get<uint64_t>();

        // Note: Histograms and throughput don't aggregate meaningfully
        // Would need weighted averaging or separate tracking
    }

    return {{"events_recorded", events_recorded},
            {"events_flushed", events_flushed},
            {"flush_count", flush_count},
            {"compression_count", compression_count},
            {"decompression_count", decompression_count},
            {"errors", errors},
            {"retries", retries}};
}

std::map<std::string, TenantStats> TenantBufferManager::getAllTenantStats() const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(buffers_mutex_);

    std::map<std::string, TenantStats> all_stats = {};

    for (const auto &[tenant_id, state] : tenant_buffers_) {
        all_stats[tenant_id] = state->stats;
    }

    return all_stats;
}

std::vector<std::string> TenantBufferManager::getActiveTenants() const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(buffers_mutex_);

    std::vector<std::string> tenants = {};

    tenants.reserve(tenant_buffers_.size());

    for (const auto &[tenant_id, state] : tenant_buffers_) {
        if (state->config.enabled && state->buffer) {
            tenants.push_back(tenant_id);
        }
    }

    return tenants;
}

bool TenantBufferManager::hasTenant(const std::string &tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] buffers_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(buffers_mutex_);
    return tenant_buffers_.find(tenant_id) != tenant_buffers_.end();
}

/**
 * @brief Disable Tenant.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: lock(), find(), end(), stop(), THEMIS_INFO().
 */
void TenantBufferManager::disableTenant(const std::string &tenant_id) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::shared_ptr<TenantBufferState> state;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        auto it = tenant_buffers_.find(tenant_id);
        if (it != tenant_buffers_.end()) {
            state = it->second;
        }
    }
    if (state) {
        std::exception_ptr stop_error;
        if (state->buffer) {
            try {
                state->buffer->stop();
            } catch (...) {
                stop_error = std::current_exception();
            }
        }
        if (stop_error) {
            std::rethrow_exception(stop_error);
        }
        if (state->buffer) {
            auto disabled_config = state->config;
            disabled_config.enabled = false;
            state->buffer->setConfig(effectiveBufferConfig(disabled_config));
        }
        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            state->config.enabled = false;
        }
        THEMIS_INFO("Disabled tenant: {}", tenant_id);
    }
}

/**
 * @brief Enable Tenant.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: lock(), find(), end(), start(), THEMIS_INFO().
 */
void TenantBufferManager::enableTenant(const std::string &tenant_id) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::shared_ptr<TenantBufferState> state;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        auto it = tenant_buffers_.find(tenant_id);
        if (it != tenant_buffers_.end()) {
            state = it->second;
        }
    }
    if (state) {
        std::shared_ptr<ChangefeedBuffer> buffer;
        {
            std::lock_guard<std::mutex> lock(buffers_mutex_);
            if (!state->buffer) {
                auto enabled_config = state->config;
                enabled_config.enabled = true;
                state->buffer = std::make_shared<ChangefeedBuffer>(
                    changefeed_, effectiveBufferConfig(enabled_config));
            }
            buffer = state->buffer;
            auto enabled_config = state->config;
            enabled_config.enabled = true;
            buffer->setConfig(effectiveBufferConfig(enabled_config));
        }
        if (running_) {
            buffer->start();
        }
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        removed_tenants_.erase(tenant_id);
        state->config.enabled = true;

        THEMIS_INFO("Enabled tenant: {}", tenant_id);
    } else {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        removed_tenants_.erase(tenant_id);
    }
}

/**
 * @brief Remove Tenant.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: lock(), find(), end(), flush(), stop(), erase(), THEMIS_INFO().
 */
void TenantBufferManager::removeTenant(const std::string &tenant_id) {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::shared_ptr<TenantBufferState> state;
    {
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        removed_tenants_.insert(tenant_id);
        auto it = tenant_buffers_.find(tenant_id);
        if (it != tenant_buffers_.end()) {
            state = it->second;
        }
    }

    if (state) {
        if (state->buffer) {
            // stop() drains after waiting for admitted producers. A failed
            // drain leaves the state published so no accepted event is lost.
            try {
                state->buffer->stop();
            } catch (...) {
                if (running_.load() && state->config.enabled) {
                    state->buffer->start();
                }
                {
                    std::lock_guard<std::mutex> lock(buffers_mutex_);
                    removed_tenants_.erase(tenant_id);
                }
                throw;
            }
        }
        std::lock_guard<std::mutex> lock(buffers_mutex_);
        auto it = tenant_buffers_.find(tenant_id);
        if (it != tenant_buffers_.end() && it->second == state) {
            tenant_buffers_.erase(it);
        }
        THEMIS_INFO("Removed tenant: {}", tenant_id);
    }
}

// Private helper methods

std::shared_ptr<TenantBufferManager::TenantBufferState>
TenantBufferManager::getOrCreateTenantBuffer(const std::string &tenant_id) {
    // Must be called with lock held

    if (removed_tenants_.find(tenant_id) != removed_tenants_.end()) {
        throw CDCException(
            ErrorCode::TENANT_UNAUTHORIZED,
            ErrorSeverity::FAILURE,
            "Tenant was removed and requires explicit configuration",
            "tenant_id=" + tenant_id);
    }

    auto it = tenant_buffers_.find(tenant_id);
    if (it != tenant_buffers_.end()) {
        return it->second;
    }

    // Create the buffer up front so any constructor/start failure occurs before
    // ownership is published into the tenant state map.
    auto buffer = std::make_shared<ChangefeedBuffer>(changefeed_, default_config_);
    if (running_) {
        buffer->start();
    }

    auto state = std::make_shared<TenantBufferState>();
    state->config.tenant_id = tenant_id;
    state->config.buffer_config = default_config_;
    state->stats.tenant_id = tenant_id;
    state->buffer = std::move(buffer);
    state->config.enabled = true;
    tenant_buffers_.emplace(tenant_id, state);

    THEMIS_INFO("Auto-created buffer for new tenant: {}", tenant_id);
    return state;
}

/**
 * @brief Check Tenant Quota.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in,out] state Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: getStats(), THEMIS_WARN().
 */
bool TenantBufferManager::checkTenantQuota(const std::string &tenant_id, TenantBufferState &state) {
    // Must be called with lock held

    if (!state.config.enable_quotas) {
        return true;
    }

    // Check buffer size quota
    if (state.config.max_buffered_events > 0) {
        const auto &buffer_stats = state.buffer->getStats();
        if (buffer_stats.current_buffer_size >= state.config.max_buffered_events) {
            THEMIS_WARN("Tenant {} exceeded max buffered events quota: {} >= {}", tenant_id,
                        buffer_stats.current_buffer_size, state.config.max_buffered_events);
            return false;
        }
    }

    // Check memory quota
    if (state.config.max_memory_bytes > 0) {
        const auto &buffer_stats = state.buffer->getStats();
        if (buffer_stats.current_buffer_memory >= state.config.max_memory_bytes) {
            THEMIS_WARN("Tenant {} exceeded memory quota: {} >= {} bytes", tenant_id,
                        buffer_stats.current_buffer_memory, state.config.max_memory_bytes);
            return false;
        }
    }

    // Rate limiting is handled by buffer's internal rate limiter
    // Could add additional per-tenant rate limiting here

    return true;
}

/**
 * @brief Update Tenant Stats.
 * @param[in] param Input parameter.
 * @param[in,out] state Input/output parameter.
 * @details Calls: getStats(), getMetrics(), eventsPerSecond().
 */
void TenantBufferManager::updateTenantStats(const std::string &/*tenant_id*/, TenantBufferState &state) {
    // Must be called with lock held

    if (!state.buffer) {
        return;
    }

    const auto &buffer_stats = state.buffer->getStats();
    const auto metrics       = state.buffer->getMetricsSnapshot();

    // Update stats from buffer
    state.stats.current_buffer_size  = buffer_stats.current_buffer_size;
    state.stats.current_memory_bytes = buffer_stats.current_buffer_memory;

    // Calculate rates
    state.stats.events_per_second =
        metrics["throughput"]["events_per_second"].get<double>();

    // Calculate memory usage percent
    if (state.config.max_memory_bytes > 0) {
        state.stats.memory_usage_percent
            = (static_cast<double>(state.stats.current_memory_bytes) / state.config.max_memory_bytes) * 100.0;
    }
}

void TenantBufferManager::beginOperation() {
    std::lock_guard<std::mutex> lock(operation_mutex_);
    if (!running_.load()) {
        throw CDCException(ErrorCode::BUFFER_NOT_RUNNING, ErrorSeverity::FAILURE,
                           "TenantBufferManager not running");
    }
    ++active_operations_;
}

void TenantBufferManager::endOperation() noexcept {
    {
        std::lock_guard<std::mutex> lock(operation_mutex_);
        if (active_operations_ > 0) {
            --active_operations_;
        }
    }
    operation_cv_.notify_all();
}

} // namespace cdc
} // namespace themis

