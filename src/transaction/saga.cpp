/**
 * @file saga.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "transaction/saga.h"
#include <stdexcept>
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "utils/logger.h"
#include <algorithm>

namespace themis {

/**
 * @brief Add Step.
 * @param[in] operation_name Name of the operation.
 * @param[in] compensate Input parameter.
 * @details Calls: emplace_back(), std::move(), THEMIS_DEBUG(), back(), size().
 */
void Saga::addStep(std::string operation_name, CompensatingAction compensate) {
    steps_.emplace_back(std::move(operation_name), std::move(compensate));
    compensated_ = false;
    THEMIS_DEBUG("SAGA: Added step '{}' (total steps: {})", steps_.back().operation_name,steps_.size());
}

/**
 * @brief Compensate.
 * @details Calls: THEMIS_WARN(), THEMIS_INFO(), size(), rbegin(), rend(), THEMIS_DEBUG(), THEMIS_ERROR(), what().
 */
Saga::CompensationOutcome Saga::compensate() {
    if (compensated_) {
        THEMIS_WARN("SAGA: Already compensated, skipping");
        return CompensationOutcome::Complete;
    }
    
    THEMIS_INFO("SAGA: Compensating {} steps in reverse order",steps_.size());
    
    // Execute compensating actions in reverse order
    for (auto it = steps_.rbegin(); it != steps_.rend(); ++it) {
        if (it->compensated) {
            THEMIS_DEBUG("SAGA: Step '{}' already compensated, skipping", it->operation_name);
            continue;
        }
        
        try {
            THEMIS_DEBUG("SAGA: Compensating step '{}'", it->operation_name);
            it->compensate();
            it->compensated = true;
        } catch (const std::exception& e) {
            ++metrics_failed_;
            THEMIS_ERROR("SAGA: Compensation failed for '{}': {}", it->operation_name, e.what());
            // Continue with other compensations
        } catch (const std::string& e) {
            ++metrics_failed_;
            THEMIS_ERROR("SAGA: Compensation failed for '{}': {}", it->operation_name, e);
        } catch (const char* e) {
            ++metrics_failed_;
            THEMIS_ERROR("SAGA: Compensation failed for '{}': {}",
                         it->operation_name,
                         (e ? e : "<null>"));
        } catch (...) {
            ++metrics_failed_;
            THEMIS_ERROR("SAGA: Compensation failed for '{}' with a non-standard exception",
                         it->operation_name);
        }
    }

    compensated_ = compensatedCount() == steps_.size();
    THEMIS_INFO("SAGA: Compensation pass complete ({}/{} steps)",
                compensatedCount(), steps_.size());
    return compensated_
        ? CompensationOutcome::Complete
        : CompensationOutcome::RecoverableFailure;
}

/**
 * @brief Clear.
 * @details Calls: THEMIS_DEBUG(), size().
 */
void Saga::clear() {
    THEMIS_DEBUG("SAGA: Clearing {} steps",steps_.size());
    steps_.clear();
    compensated_ = false;
    // Note: metrics_failed_ and metrics_retried_ are intentionally preserved across
    // clear() so that getMetrics() reflects the cumulative lifetime counts.
    // They are only reset by the default constructor (i.e., when a new Saga is created).
}

/**
 * @brief Trim To Size.
 * @param[in] n Input parameter.
 * @details Calls: size(), THEMIS_DEBUG(), erase(), begin(), end().
 */
void Saga::trimToSize(size_t n) {
    if (n >= steps_.size()) {
      return;
    }
    THEMIS_DEBUG("SAGA: Trimming from {} to {} steps (discarding {} steps)",
                 steps_.size(), n, steps_.size() - n);
    steps_.erase(steps_.begin() + static_cast<ptrdiff_t>(n), steps_.end());
    compensated_ = compensatedCount() == steps_.size();
}

size_t Saga::compensatedCount() const {
    return std::count_if(steps_.begin(), steps_.end(), 
                        [](const Step& s) { return s.compensated; });
}

bool Saga::isFullyCompensated() const {
    return compensated_ && compensatedCount() == steps_.size();
}

std::vector<std::string> Saga::getStepHistory() const {
    std::vector<std::string> history = {};

    history.reserve(steps_.size());
    for (const auto& step : steps_) {
        std::string status = step.compensated ? "[COMPENSATED]" : "[ACTIVE]";
        history.push_back(status + " " + step.operation_name);
    }
    return history;
}

int64_t Saga::getDurationMs() const {
    if (steps_.empty()) {
      return 0;
    }
    auto now = std::chrono::system_clock::now();
    auto first_step_time = steps_[0].executed_at;
    return std::chrono::duration_cast<std::chrono::milliseconds>(now - first_step_time).count();
}

/**
 * @brief Compensate With Retry.
 * @param[in] max_retries Input parameter.
 * @param[in] backoff_ms Input parameter.
 * @details Calls: THEMIS_WARN(), std::min(), THEMIS_INFO(), size(), count(), rbegin(), rend(), THEMIS_DEBUG().
 */
Saga::CompensationOutcome Saga::compensateWithRetry(
    int max_retries,
    std::chrono::milliseconds backoff_ms) {
    if (compensated_) {
        THEMIS_WARN("SAGA: Already compensated, skipping");
        return CompensationOutcome::Complete;
    }

    static constexpr std::chrono::milliseconds MAX_BACKOFF{30000}; // 30 s cap
    max_retries = std::clamp(max_retries, 0, kMaxCompensationRetries);

    // Clamp input backoff to avoid overflow during doubling
    backoff_ms = std::clamp(backoff_ms,
                            std::chrono::milliseconds::zero(),
                            MAX_BACKOFF);

    THEMIS_INFO("SAGA: Compensating {} steps (max_retries={}, backoff={}ms)",
                steps_.size(), max_retries, backoff_ms.count());

    for (auto it = steps_.rbegin(); it != steps_.rend(); ++it) {
        if (it->compensated) {
          continue;
        }

        bool success = false;
        std::chrono::milliseconds current_backoff = backoff_ms;

        for (int attempt = 0; attempt <= max_retries; ++attempt) {
            try {
                if (attempt > 0) {
                    THEMIS_DEBUG("SAGA: Retrying '{}' (attempt {}/{})",
                                 it->operation_name, attempt, max_retries);
                    std::this_thread::sleep_for(current_backoff);
                    // Double backoff but cap at MAX_BACKOFF
                    current_backoff = std::min(current_backoff * 2, MAX_BACKOFF);
                }
                it->compensate();
                it->compensated = true;
                success = true;
                if (attempt > 0) {
                    ++metrics_retried_;
                }
                break;
            } catch (const std::exception& e) {
                THEMIS_WARN("SAGA: Compensation failed for '{}' (attempt {}): {}",
                            it->operation_name, attempt + 1, e.what());
            } catch (const std::string& e) {
                THEMIS_WARN("SAGA: Compensation failed for '{}' (attempt {}): {}",
                            it->operation_name, attempt + 1, e);
            } catch (const char* e) {
                THEMIS_WARN("SAGA: Compensation failed for '{}' (attempt {}): {}",
                            it->operation_name,
                            attempt + 1,
                            (e ? e : "<null>"));
            } catch (...) {
                THEMIS_WARN(
                    "SAGA: Compensation failed for '{}' (attempt {}) with a non-standard exception",
                    it->operation_name, attempt + 1);
            }
        }

        if (!success) {
            ++metrics_failed_;
            THEMIS_ERROR("SAGA: Compensation permanently failed for '{}' after {} attempts",
                         it->operation_name, max_retries + 1);
        }
    }

    compensated_ = compensatedCount() == steps_.size();
    THEMIS_INFO("SAGA: Retry-compensation complete – {}/{} steps, {} retried, {} failed",
                compensatedCount(),steps_.size(), metrics_retried_, metrics_failed_);
    return compensated_
        ? CompensationOutcome::Complete
        : CompensationOutcome::RecoverableFailure;
}

Saga::Metrics Saga::getMetrics() const {
    Metrics m;
    m.total_steps            = steps_.size();
    m.compensated_steps      = compensatedCount();
    m.failed_compensations   = metrics_failed_;
    m.retried_compensations  = metrics_retried_;
    m.duration_ms            = getDurationMs();
    return m;
}

/**
 * @brief ========== SAGA Operations ==========
 * @param[in,out] db Input/output parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @param[in,out] saga Input/output parameter.
 * @details Calls: get(), has_value(), std::move(), addStep(), put(), THEMIS_DEBUG(), del().
 */

void SagaOperation::putEntityWithCompensation(
    RocksDBWrapper& db,
    const std::string& key,
    const std::vector<uint8_t>& value,
    Saga& saga
) {
    // Check if key exists (for idempotency)
    auto existing = db.get(key);
    if (!existing) {
        throw std::runtime_error(
            "SAGA compensation read failed: " +
            existing.error().message());
    }
    
    // Compensating action: restore old value or delete
    if (existing.value()) {
        // Update case: restore old value
        std::vector<uint8_t> old_value =
            std::move(existing.value().value());
        saga.addStep("putEntity:" + key, [&db, key, old_value]() {
            if (!db.put(key, old_value)) {
                throw std::runtime_error(
                    "SAGA compensation failed to restore key '" + key + "'");
            }
            THEMIS_DEBUG("SAGA: Restored old value for key '{}'", key);
        });
    } else {
        // Insert case: delete on rollback
        saga.addStep("putEntity:" + key, [&db, key]() {
            if (!db.del(key)) {
                throw std::runtime_error(
                    "SAGA compensation failed to delete key '" + key + "'");
            }
            THEMIS_DEBUG("SAGA: Deleted key '{}' (compensating insert)", key);
        });
    }
}

/**
 * @brief Delete Entity With Compensation.
 * @param[in,out] db Input/output parameter.
 * @param[in] key Input parameter.
 * @param[in,out] saga Input/output parameter.
 * @details Calls: get(), has_value(), THEMIS_WARN(), std::move(), addStep(), put(), THEMIS_DEBUG().
 */
void SagaOperation::deleteEntityWithCompensation(
    RocksDBWrapper& db,
    const std::string& key,
    Saga& saga
) {
    // Save current value for restore
    auto existing = db.get(key);
    if (!existing) {
        throw std::runtime_error(
            "SAGA delete compensation read failed: " +
            existing.error().message());
    }
    
    if (!existing.value()) {
        THEMIS_WARN("SAGA: Delete of non-existent key '{}' - no compensation needed", key);
        return;
    }
    
    std::vector<uint8_t> old_value =
        std::move(existing.value().value());
    
    // Compensating action: restore deleted value
    saga.addStep("deleteEntity:" + key, [&db, key, old_value]() {
        if (!db.put(key, old_value)) {
            throw std::runtime_error(
                "SAGA compensation failed to restore deleted key '" + key + "'");
        }
        THEMIS_DEBUG("SAGA: Restored deleted key '{}'", key);
    });
}

/**
 * @brief Index Put With Compensation.
 * @param[in,out] idx Input/output parameter.
 * @param[in] table Input parameter.
 * @param[in] entity Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @param[in,out] saga Input/output parameter.
 * @details Calls: getPrimaryKey(), addStep(), erase(), THEMIS_WARN(), THEMIS_DEBUG().
 */
void SagaOperation::indexPutWithCompensation(
    SecondaryIndexManager& idx,
    const std::string& table,
    const BaseEntity& entity,
    RocksDBWrapper::WriteBatchWrapper& batch,
    Saga& saga
) {
    const std::string& pk = entity.getPrimaryKey();
    
    // Compensating action: remove from secondary index
    // Note: We don't need old values since we're just removing index entries
    saga.addStep("indexPut:" + table + ":" + pk, [&idx, table, pk]() {
        auto st = idx.erase(table, pk);
        if (!st.ok) {
            throw std::runtime_error(
                "SAGA index compensation failed for '" + table + "'::'" + pk +
                "': " + st.message);
        }
        THEMIS_DEBUG("SAGA: Removed secondary index entries for '{}'::'{}' (compensating indexPut)", table, pk);
    });
}
/**
 * @brief Graph Add With Compensation.
 * @param[in,out] graph Input/output parameter.
 * @param[in] edge Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @param[in,out] saga Input/output parameter.
 * @details Calls: getPrimaryKey(), addStep(), deleteEdge(), THEMIS_WARN(), THEMIS_DEBUG().
 */
void SagaOperation::graphAddWithCompensation(
    GraphIndexManager& graph,
    const BaseEntity& edge,
    RocksDBWrapper::WriteBatchWrapper& batch,
    Saga& saga
) {
    std::string edge_id = edge.getPrimaryKey();
    
    // Compensating action: delete graph edge
    saga.addStep("graphAdd:" + edge_id, [&graph, edge_id]() {
        auto st = graph.deleteEdge(edge_id);
        if (!st.ok) {
            throw std::runtime_error(
                "SAGA graph compensation failed for edge '" + edge_id +
                "': " + st.message);
        }
        THEMIS_DEBUG("SAGA: Deleted graph edge '{}' (compensating graphAdd)", edge_id);
    });
}

/**
 * @brief Vector Add With Compensation.
 * @param[in,out] vec Input/output parameter.
 * @param[in] entity Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @param[in] vectorField Input parameter.
 * @param[in,out] saga Input/output parameter.
 * @details Calls: getPrimaryKey(), addStep(), removeByPk(), THEMIS_WARN(), THEMIS_DEBUG().
 */
void SagaOperation::vectorAddWithCompensation(
    VectorIndexManager& vec,
    const BaseEntity& entity,
    RocksDBWrapper::WriteBatchWrapper& batch,
    const std::string& vectorField,
    Saga& saga
) {
    const std::string& pk = entity.getPrimaryKey();
    
    // Compensating action: remove from vector cache and HNSW
    saga.addStep("vectorAdd:" + pk, [&vec, pk]() {
        auto status = vec.removeByPk(pk);
        if (!status.ok) {
            throw std::runtime_error(
                "SAGA vector compensation failed for '" + pk + "': " +
                status.message);
        }
        THEMIS_DEBUG("SAGA: Removed vector '{}' from cache", pk);
    });
}

} // namespace themis

