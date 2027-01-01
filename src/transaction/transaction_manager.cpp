/**
 * @file transaction_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 82/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "transaction/transaction_manager.h"
#include <stdexcept>
#include "transaction/crash_recovery_manager.h"
#include "transaction/snapshot_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/history_manager.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/entity_wal_outbox_schema.h"
#include "storage/key_schema.h"
#include "storage/detail/entity_table_namespace.h"
#include "cdc/outbox.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/saga.h"
#include "utils/logger.h"
#include <rocksdb/options.h>
#include <algorithm>
#include <charconv>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace themis {

static bool validEntityKeyComponents(std::string_view tenant,
                                     std::string_view table,
                                     std::string_view pk) {
    if (!tenant.empty() && !KeySchema::isValidNamespaceComponent(tenant)) {
        return false;
    }
    if (!KeySchema::isValidNamespaceComponent(table) ||
        !KeySchema::isValidNamespaceComponent(pk)) {
        return false;
    }
    if (tenant.empty() &&
        (table.starts_with("tenant:") ||
         detail::isTenantMappedRelationalTable(table))) {
        return false;
    }
    return true;
}

static bool validEntityTenant(std::string_view tenant) {
    return tenant.empty() || KeySchema::isValidNamespaceComponent(tenant);
}

static bool validEntityCDCContext(
    std::string_view transaction_tenant,
    const TransactionManager::Transaction::EntityCDCContext& context) {
    if (!validEntityTenant(context.tenant_id) ||
        (!transaction_tenant.empty() &&
         !context.tenant_id.empty() &&
         transaction_tenant != context.tenant_id)) {
        return false;
    }
    return context.batch_size == 0
        ? context.batch_id.empty() && context.batch_index == 0
        : !context.batch_id.empty() && context.batch_index < context.batch_size;
}

static bool rollbackStorageConfirmed(TransactionManager::RollbackOutcome outcome) {
    return outcome == TransactionManager::RollbackOutcome::RolledBack ||
        outcome ==
            TransactionManager::RollbackOutcome::RolledBackCompensationPending;
}

static TransactionManager::Status rollbackOperationError(
    std::string message, TransactionManager::RollbackOutcome cleanup) {
    auto status = TransactionManager::Status::Error(std::move(message));
    status.finalization_outcome = cleanup ==
            TransactionManager::RollbackOutcome::RolledBack
        ? TransactionManager::FinalizationOutcome::RolledBack
        : cleanup ==
              TransactionManager::RollbackOutcome::RolledBackCompensationPending
            ? TransactionManager::FinalizationOutcome::
                  RolledBackCompensationPending
            : TransactionManager::FinalizationOutcome::CleanupFailedOrUnknown;
    return status;
}

struct TransactionManager::OutboxSequenceAllocator {
    static constexpr size_t kReservationBlockSize = 1024;

    uint64_t reserve(RocksDBWrapper& db, size_t count) {
        if (count == 0) {
            throw std::invalid_argument(
                "outbox sequence reservation count must be greater than zero");
        }
        std::lock_guard<std::mutex> lock(mutex);
        const uint64_t required = static_cast<uint64_t>(count);
        if (next_sequence == 0 ||
            next_sequence > last_sequence ||
            last_sequence - next_sequence + 1 < required) {
            cdc::OutboxWriter writer(db.getRawDB());
            const size_t reservation_size =
                std::max(count, kReservationBlockSize);
            next_sequence = writer.reserveSequenceRange(reservation_size);
            last_sequence =
                next_sequence +
                static_cast<uint64_t>(reservation_size - 1);
        }
        const uint64_t first = next_sequence;
        next_sequence += required;
        return first;
    }

private:
    std::mutex mutex;
    uint64_t next_sequence{0};
    uint64_t last_sequence{0};
};

TransactionManager::OwnerLifetime::Call::Call(
    std::shared_ptr<OwnerLifetime> state)
    : state_(std::move(state)) {
    if (!state_) {
        return;
    }
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->accepting_calls && state_->manager) {
        manager_ = state_->manager;
        ++state_->active_calls;
    }
}

TransactionManager::OwnerLifetime::Call::~Call() {
    if (!manager_) {
        return;
    }
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->active_calls > 0) {
        --state_->active_calls;
    }
    if (state_->active_calls == 0) {
        state_->idle.notify_all();
    }
}

TransactionManager::OwnerLifetime::Call
TransactionManager::OwnerLifetime::acquireCall() {
    return Call(shared_from_this());
}

void TransactionManager::OwnerLifetime::shutdown() {
    std::unique_lock<std::mutex> lock(mutex);
    accepting_calls = false;
    manager = nullptr;
    idle.wait(lock, [this] { return active_calls == 0; });
}

TransactionManager::TransactionManager(RocksDBWrapper& db,
                                       SecondaryIndexManager& secIdx,
                                       GraphIndexManager& graphIdx,
                                       VectorIndexManager& vecIdx)
    : owner_lifetime_(std::make_shared<OwnerLifetime>(this)),
      outbox_sequence_allocator_(
          std::make_shared<OutboxSequenceAllocator>()),
      db_(db), secIdx_(secIdx), graphIdx_(graphIdx), vecIdx_(vecIdx) {
    try {
        deadlock_detector_running_ = true;
        // Create and start deadlock detector thread after run flag is set
        deadlock_detector_thread_ = std::make_unique<std::thread>(
            &TransactionManager::deadlockDetectorLoop, this);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Failed to start deadlock detector thread: {}", e.what());
        deadlock_detector_running_ = false;
        throw;  // Propagate constructor exception
    }
}

TransactionManager::~TransactionManager() {
    owner_lifetime_->shutdown();

    // Stop deadlock detector thread with proper synchronization
    deadlock_detector_running_ = false;
    
    // Notify with proper mutex locking
    {
        /**
         * @brief Lock.
         * @param[in] deadlock_detector_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(deadlock_detector_mutex_);
        deadlock_detector_cv_.notify_all();
    }
    
    if (deadlock_detector_thread_ && deadlock_detector_thread_->joinable()) {
        deadlock_detector_thread_->join();
    }

    std::vector<std::pair<TransactionId, std::shared_ptr<Transaction>>> outstanding;
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        outstanding.reserve(active_transactions_.size());
        for (const auto& [id, txn] : active_transactions_) {
            outstanding.emplace_back(id, txn);
        }
    }

    for (const auto& entry : outstanding) {
        // Shutdown only releases manager-owned storage authority. External SAGA
        // effects require an explicit rollback by a live manager caller and
        // must never run from manager destruction.
        {
            std::lock_guard<std::recursive_mutex> operation_lock(
                entry.second->operation_mutex_);
            entry.second->saga_->clear();
        }
        const auto outcome = rollbackTransactionOutcome(entry.first);
        if (!rollbackStorageConfirmed(outcome) &&
            outcome != RollbackOutcome::CompetingDecision) {
            THEMIS_WARN(
                "Transaction {} destruction-time rollback was not confirmed: {}",
                entry.first, static_cast<int>(outcome));
        }
    }

    std::vector<std::shared_ptr<Transaction>> unresolved;
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        unresolved.reserve(active_transactions_.size());
        for (const auto& [id, txn] : active_transactions_) {
            (void)id;
            unresolved.push_back(txn);
        }
    }
    for (const auto& txn : unresolved) {
        std::lock_guard<std::recursive_mutex> operation_lock(txn->operation_mutex_);
        // Retained handles remain callable for terminal-state inspection, but
        // manager destruction must remove the storage operation authority.
        txn->finished_.store(true, std::memory_order_release);
        txn->mvcc_txn_.reset();
        txn->captureDuration();
    }
}

// Deadlock detection methods
void TransactionManager::setDeadlockDetection([[maybe_unused]] bool enabled) {
    deadlock_detection_enabled_.store(enabled, std::memory_order_relaxed);
    if (enabled) {
        THEMIS_INFO("Deadlock detection enabled");
    } else {
        THEMIS_INFO("Deadlock detection disabled");
    }
}

/**
 * @brief Set Deadlock Timeout.
 * @param[in] timeout_ms Input parameter.
 * @details Calls: store(), count(), THEMIS_INFO(), lock(), notify_one().
 */
void TransactionManager::setDeadlockTimeout(std::chrono::milliseconds timeout_ms) {
    deadlock_timeout_ms_.store(timeout_ms.count(), std::memory_order_relaxed);
    THEMIS_INFO("Deadlock timeout set to {} ms", timeout_ms.count());
    
    // Wake up detector thread to use new timeout immediately
    {
        std::lock_guard<std::mutex> lock(deadlock_detector_mutex_);
        deadlock_detector_cv_.notify_one();
    }
}

/**
 * @brief Set Deadlock Victim Policy.
 * @param[in] policy Input parameter.
 * @details Calls: store(), THEMIS_INFO().
 */
void TransactionManager::setDeadlockVictimPolicy(DeadlockVictimPolicy policy) {
    victim_policy_.store(static_cast<int>(policy), std::memory_order_relaxed);
    const char* name =
        policy == DeadlockVictimPolicy::YOUNGEST        ? "YOUNGEST"        :
        policy == DeadlockVictimPolicy::OLDEST          ? "OLDEST"          :
        policy == DeadlockVictimPolicy::LEAST_EXPENSIVE ? "LEAST_EXPENSIVE" : "UNKNOWN";
    THEMIS_INFO("Deadlock victim policy set to {}", name);
}

TransactionManager::DeadlockVictimPolicy TransactionManager::getDeadlockVictimPolicy() const {
    return static_cast<DeadlockVictimPolicy>(victim_policy_.load(std::memory_order_relaxed));
}

TransactionManager::DeadlockMetrics TransactionManager::getDeadlockMetrics() const {
    DeadlockMetrics m;
    m.total_detected  = total_deadlocks_.load(std::memory_order_relaxed);
    m.total_resolved  = m.total_detected; // every detected deadlock is resolved
    m.max_cycle_length = deadlock_max_cycle_len_.load(std::memory_order_relaxed);
    if (m.total_detected > 0) {
        m.avg_cycle_length = static_cast<double>(
            deadlock_total_cycle_len_.load(std::memory_order_relaxed)) /
            static_cast<double>(m.total_detected);
    }
    m.active_policy = getDeadlockVictimPolicy();
    return m;
}

std::vector<TransactionManager::DeadlockInfo> TransactionManager::getDeadlocks(std::chrono::seconds max_age) const {
    /**
     * @brief Lock.
     * @param[in] lock_tracking_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(lock_tracking_mutex_);
    
    auto cutoff = std::chrono::system_clock::now() - max_age;
    std::vector<DeadlockInfo> result;
    
    for (const auto& deadlock : recent_deadlocks_) {
        if (deadlock.detected_at >= cutoff) {
            result.push_back(deadlock);
        }
    }
    
    return result;
}

/**
 * @brief Track Lock Acquired.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] key Input parameter.
 * @details Calls: load(), lock(), std::chrono::system_clock::now(), find(), end(), erase(), empty().
 */
void TransactionManager::trackLockAcquired(TransactionId txn_id, const std::string& key) {
    if (!deadlock_detection_enabled_.load(std::memory_order_relaxed)) {
      return;
    }
    
    std::lock_guard<std::mutex> lock(lock_tracking_mutex_);
    held_locks_[key] = LockInfo{txn_id, std::chrono::system_clock::now()};
    
    // Clear waiting status for this transaction
    auto it = waiting_for_.find(txn_id);
    if (it != waiting_for_.end()) {
        it->second.erase(key);
        if (it->second.empty()) {
            waiting_for_.erase(it);
        }
    }
}

/**
 * @brief Track Lock Released.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] key Input parameter.
 * @details Calls: load(), lock(), find(), end(), erase().
 */
void TransactionManager::trackLockReleased(TransactionId txn_id, const std::string& key) {
    if (!deadlock_detection_enabled_.load(std::memory_order_relaxed)) {
      return;
    }
    
    std::lock_guard<std::mutex> lock(lock_tracking_mutex_);
    auto it = held_locks_.find(key);
    if (it != held_locks_.end() && it->second.holder == txn_id) {
        held_locks_.erase(it);
    }
}

/**
 * @brief Track Lock Waiting.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] key Input parameter.
 * @details Calls: load(), lock(), insert().
 */
void TransactionManager::trackLockWaiting(TransactionId txn_id, const std::string& key) {
    if (!deadlock_detection_enabled_.load(std::memory_order_relaxed)) {
      return;
    }
    
    std::lock_guard<std::mutex> lock(lock_tracking_mutex_);
    waiting_for_[txn_id].insert(key);
}

/**
 * @brief Clear Waiting.
 * @param[in] txn_id Identifier of the txn.
 * @details Calls: load(), lock(), erase().
 */
void TransactionManager::clearWaiting(TransactionId txn_id) {
    if (!deadlock_detection_enabled_.load(std::memory_order_relaxed)) {
      return;
    }
    
    std::lock_guard<std::mutex> lock(lock_tracking_mutex_);
    waiting_for_.erase(txn_id);
}

/**
 * @brief Deadlock Detector Loop.
 * @details Calls: load(), lock(), std::chrono::milliseconds(), wait_for(), abortTimedOutTransactions(), detectDeadlockCycle(), THEMIS_WARN(), size().
 */
void TransactionManager::deadlockDetectorLoop() {
    while (deadlock_detector_running_.load(std::memory_order_relaxed)) {
        // Wait for the configured timeout period using separate mutex
        {
            std::unique_lock<std::mutex> lock(deadlock_detector_mutex_);
            auto timeout = std::chrono::milliseconds(deadlock_timeout_ms_.load(std::memory_order_relaxed));
            deadlock_detector_cv_.wait_for(lock, timeout, [this]() {
                return !deadlock_detector_running_.load(std::memory_order_relaxed);
            });
        }
        
        if (!deadlock_detector_running_.load(std::memory_order_relaxed)) {
          break;
        }

        // Check for timed-out transactions (independent of deadlock detection flag)
        abortTimedOutTransactions();

        if (!deadlock_detection_enabled_.load(std::memory_order_relaxed)) {
          continue;
        }
        
        // Check for deadlocks
        std::vector<TransactionId> cycle = {};

        if (detectDeadlockCycle(cycle)) {
            THEMIS_WARN("Deadlock detected involving {} transactions",cycle.size());
            resolveDeadlock(cycle);
            total_deadlocks_.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

/**
 * @brief Detect Deadlock Cycle.
 * @param[in,out] cycle Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), empty(), find(), end(), insert(), bool(), push_back(), count().
 */
bool TransactionManager::detectDeadlockCycle(std::vector<TransactionId>& cycle) {
    std::lock_guard<std::mutex> lock(lock_tracking_mutex_);
    
    if (waiting_for_.empty()) {
      return false;
    }
    
    // Build wait-for graph: txn -> transactions it's waiting for
    std::unordered_map<TransactionId, std::unordered_set<TransactionId>> wait_graph;
    
    for (const auto& [waiting_txn, keys] : waiting_for_) {
        for (const auto& key : keys) {
            auto lock_it = held_locks_.find(key);
            if (lock_it != held_locks_.end()) {
                TransactionId holding_txn = lock_it->second.holder;
                if (holding_txn != waiting_txn) {
                    wait_graph[waiting_txn].insert(holding_txn);
                }
            }
        }
    }
    
    // Detect cycle using DFS
    std::unordered_set<TransactionId> visited;
    std::unordered_set<TransactionId> rec_stack;
    std::vector<TransactionId> path;
    
    std::function<bool(TransactionId)> dfs = [&]([[maybe_unused]] TransactionId node) -> bool {
        visited.insert(node);
        rec_stack.insert(node);
        path.push_back(node);
        
        auto it = wait_graph.find(node);
        if (it != wait_graph.end()) {
            for (TransactionId neighbor : it->second) {
                if (rec_stack.count(neighbor)) {
                    // Found a cycle
                    auto cycle_start = std::find(path.begin(), path.end(), neighbor);
                    cycle.assign(cycle_start, path.end());
                    return true;
                }
                if (!visited.count(neighbor)) {
                    if (dfs(neighbor)) {
                      return true;
                    }
                }
            }
        }
        
        path.pop_back();
        rec_stack.erase(node);
        return false;
    };
    
    for (const auto& [txn_id, _] : wait_graph) {
        if (!visited.count(txn_id)) {
            if (dfs(txn_id)) {
                return true;
            }
        }
    }
    
    return false;
}

/**
 * @brief Resolve Deadlock.
 * @param[in] cycle Input parameter.
 * @details Calls: empty(), load(), std::min_element(), begin(), end(), THEMIS_WARN(), max(), lk().
 */
void TransactionManager::resolveDeadlock(const std::vector<TransactionId>& cycle) {
    if (cycle.empty()) {
      return;
    }

    auto policy = static_cast<DeadlockVictimPolicy>(
        victim_policy_.load(std::memory_order_relaxed));

    TransactionId victim_id;

    switch (policy) {
        case DeadlockVictimPolicy::OLDEST:
            // Abort the transaction with the smallest (oldest) ID
            victim_id = *std::min_element(cycle.begin(), cycle.end());
            THEMIS_WARN("Deadlock resolution: aborting transaction {} (oldest in cycle)", victim_id);
            break;

        case DeadlockVictimPolicy::LEAST_EXPENSIVE: {
            // Abort the transaction that holds the fewest locks (cheapest to restart)
            victim_id = cycle[0];
            size_t min_locks = std::numeric_limits<size_t>::max();
            {
                std::lock_guard<std::mutex> lk(lock_tracking_mutex_);
                for (TransactionId txn : cycle) {
                    size_t cnt = 0;
                    for (const auto& [key, info] : held_locks_) {
                        if (info.holder == txn) {
                          ++cnt;
                        }
                    }
                    if (cnt < min_locks) {
                        min_locks = cnt;
                        victim_id = txn;
                    }
                }
            }
            THEMIS_WARN("Deadlock resolution: aborting transaction {} (fewest locks={})", victim_id, min_locks);
            break;
        }

        case DeadlockVictimPolicy::YOUNGEST:
            [[fallthrough]];
        default:
            // Abort the transaction with the highest (newest) ID
            victim_id = *std::max_element(cycle.begin(), cycle.end());
            THEMIS_WARN("Deadlock resolution: aborting transaction {} (youngest in cycle)", victim_id);
            break;
    }

    // Update cumulative metrics
    uint64_t cycle_len = static_cast<uint64_t>(cycle.size());
    deadlock_total_cycle_len_.fetch_add(cycle_len, std::memory_order_relaxed);
    // Update max cycle length atomically using compare_exchange_strong to avoid
    // spurious failures on architectures where weak CAS is unreliable.
    uint64_t prev = deadlock_max_cycle_len_.load(std::memory_order_relaxed);
    while (cycle_len > prev &&
           !deadlock_max_cycle_len_.compare_exchange_strong(prev, cycle_len,
               std::memory_order_relaxed, std::memory_order_relaxed)) {}
    
    // Record deadlock info
    DeadlockInfo info;
    info.cycle = cycle;
    info.detected_at = std::chrono::system_clock::now();
    info.victim_id = victim_id;
    info.policy_used = policy;

    // Adaptive Deadlock Prevention: collect cycle keys BEFORE erasing the
    // victim's entries from held_locks_ / waiting_for_ so that all participants'
    // keys (including the victim's) are captured in the training data.
    std::vector<std::string> cycle_keys;
    {
        std::lock_guard<std::mutex> lock(lock_tracking_mutex_);

        // Collect for predictor (deduplicate via temporary set).
        if (deadlock_predictor_.load(std::memory_order_acquire)) {
            std::unordered_set<std::string> seen = {};

            for (const auto& txn_id : cycle) {
                for (const auto& [key, linfo] : held_locks_) {
                    if (linfo.holder == txn_id && seen.insert(key).second) {
                        cycle_keys.push_back(key);
                    }
                }
                auto wit = waiting_for_.find(txn_id);
                if (wit != waiting_for_.end()) {
                    for (const auto& wkey : wit->second) {
                        if (seen.insert(wkey).second) {
                            cycle_keys.push_back(wkey);
                        }
                    }
                }
            }
        }

        recent_deadlocks_.push_back(info);
        
        // Keep only last 100 deadlocks (use pop_front for efficiency with deque)
        if (recent_deadlocks_.size() > 100) {
            recent_deadlocks_.pop_front();
        }
        
        // Clear waiting and locks for victim
        waiting_for_.erase(victim_id);
        for (auto it = held_locks_.begin(); it != held_locks_.end();) {
            if (it->second.holder == victim_id) {
                it = held_locks_.erase(it);
            } else {
                ++it;
            }
        }
    }
    
    // Abort the victim transaction (outside lock to avoid potential deadlock)
    // Note: rollbackTransaction has its own internal locking
    rollbackTransaction(victim_id);

    // Adaptive Deadlock Prevention: notify the predictor about this deadlock so
    // it can increase the conflict weight for the keys involved in the cycle.
    if (!cycle_keys.empty()) {
        if (DeadlockPredictor* dp = deadlock_predictor_.load(std::memory_order_acquire)) {
            dp->recordDeadlock(cycle_keys);
        }
    }
}

/**
 * @brief Session-based transaction management
 * @return Return value.
 * @details Calls: fetch_add().
 */
TransactionManager::TransactionId TransactionManager::generateTransactionId() {
    return next_transaction_id_.fetch_add(1, std::memory_order_relaxed);
}

/**
 * @brief Begin Transaction.
 * @param[in] isolation Input parameter.
 * @return Return value.
 * @details Calls: generateTransactionId(), applyDefaultTimeout(), lock(), updateStatsWithSeqLock(), fetch_add(), THEMIS_INFO(), logBegin().
 */
TransactionManager::TransactionId TransactionManager::beginTransaction(IsolationLevel isolation) {
    auto txn_id = generateTransactionId();
    std::shared_ptr<Transaction> txn(new Transaction(
        txn_id, db_, secIdx_, graphIdx_, vecIdx_, isolation,
        &lock_manager_, std::string_view{}, owner_lifetime_,
        outbox_sequence_allocator_,
        entity_wal_outbox_required_.load(std::memory_order_acquire),
        cdc_outbox_enabled_.load(std::memory_order_acquire)));
    // Inject history/conflict managers so the transaction can record history entries
    // and build conflict artifacts.
    txn->history_mgr_  = history_mgr_;
    txn->conflict_mgr_ = conflict_mgr_;
    applyDefaultTimeout(*txn);

    if (crash_recovery_mgr_) {
        if (!crash_recovery_mgr_->logBegin(txn_id, isolation)) {
            THEMIS_ERROR("Transaction {} BEGIN record publication failed", txn_id);
            throw std::runtime_error(
                "transaction BEGIN recovery record publication failed");
        }
    }

    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        active_transactions_[txn_id] = txn;
    }

    updateStatsWithSeqLock([this]() {
        total_begun_.fetch_add(1, std::memory_order_relaxed);
    });
    THEMIS_DEBUG("Transaction {} begun (isolation: {})", txn_id,
               isolation == IsolationLevel::READ_UNCOMMITTED  ? "READ_UNCOMMITTED"  :
               isolation == IsolationLevel::READ_COMMITTED    ? "READ_COMMITTED"    :
               isolation == IsolationLevel::REPEATABLE_READ   ? "REPEATABLE_READ"   :
               isolation == IsolationLevel::SERIALIZABLE      ? "SERIALIZABLE"      :
                                                                "UNKNOWN");

    return txn_id;
}

/**
 * @brief Begin Transaction.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] isolation Input parameter.
 * @return Return value.
 */
TransactionManager::TransactionId TransactionManager::beginTransaction(
    std::string_view tenant_id, IsolationLevel isolation)
{
    // Delegate to the no-tenant overload when tenant_id is empty.
    if (tenant_id.empty()) {
      return beginTransaction(isolation);
    }
    if (!KeySchema::isValidNamespaceComponent(tenant_id)) {
        return 0;
    }

    auto txn_id = generateTransactionId();
    std::shared_ptr<Transaction> txn(new Transaction(
                                              txn_id, db_, secIdx_, graphIdx_, vecIdx_,
                                              isolation, &lock_manager_,
                                              std::string(tenant_id), owner_lifetime_,
                                              outbox_sequence_allocator_,
                                              entity_wal_outbox_required_.load(
                                                  std::memory_order_acquire),
                                              cdc_outbox_enabled_.load(
                                                  std::memory_order_acquire)));
    txn->history_mgr_  = history_mgr_;
    txn->conflict_mgr_ = conflict_mgr_;
    applyDefaultTimeout(*txn);

    if (crash_recovery_mgr_ &&
        !crash_recovery_mgr_->logBegin(txn_id, isolation)) {
        THEMIS_ERROR("Transaction {} tenant BEGIN record publication failed", txn_id);
        throw std::runtime_error(
            "tenant transaction BEGIN recovery record publication failed");
    }

    {
        /**
         * @brief Lock.
         * @param[in] sessions_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        active_transactions_[txn_id] = txn;
        tenant_stats_[std::string(tenant_id)].total_begun++;
    }

    updateStatsWithSeqLock([this]() {
        total_begun_.fetch_add(1, std::memory_order_relaxed);
    });
    THEMIS_DEBUG("Transaction {} begun for tenant '{}' (isolation: {})", txn_id, tenant_id,
               isolation == IsolationLevel::READ_UNCOMMITTED  ? "READ_UNCOMMITTED"  :
               isolation == IsolationLevel::READ_COMMITTED    ? "READ_COMMITTED"    :
               isolation == IsolationLevel::REPEATABLE_READ   ? "REPEATABLE_READ"   :
               isolation == IsolationLevel::SERIALIZABLE      ? "SERIALIZABLE"      :
                                                                "UNKNOWN");

    return txn_id;
}

/**
 * @brief Get Transaction.
 * @param[in] id Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end().
 */
std::shared_ptr<TransactionManager::Transaction> TransactionManager::getTransaction(TransactionId id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    auto it = active_transactions_.find(id);
    if (it != active_transactions_.end()) {
        return it->second;
    }
    return nullptr;
}

TransactionManager::SessionState
TransactionManager::getSessionState(TransactionId id) const {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    if (active_transactions_.contains(id)) {
        return SessionState::Active;
    }
    if (completed_transactions_.contains(id)) {
        return SessionState::Completed;
    }
    return SessionState::Unknown;
}

void TransactionManager::setEntityWALOutboxRequired(bool required) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    if (!active_transactions_.empty()) {
        throw std::runtime_error(
            "TransactionManager canonical entity-WAL policy cannot change "
            "while transactions are active");
    }
    entity_wal_outbox_required_.store(required, std::memory_order_release);
}

void TransactionManager::setCDCOutboxEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    if (!active_transactions_.empty()) {
        throw std::runtime_error(
            "TransactionManager CDC outbox policy cannot change while "
            "transactions are active");
    }
    cdc_outbox_enabled_.store(enabled, std::memory_order_release);
}

/**
 * @brief Commit Transaction.
 * @param[in] id Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), Status::Error(), commit(), updateStatsWithSeqLock(), fetch_add(), empty().
 */
TransactionManager::Status TransactionManager::commitTransaction(TransactionId id) {
    return commitTransactionImpl(id, [](Transaction& txn) {
        return txn.commitOwned();
    });
}

TransactionManager::Status TransactionManager::commitTransactionImpl(
    TransactionId id, const std::function<Status(Transaction&)>& finalize) {
    std::shared_ptr<Transaction> txn;
    {
        std::lock_guard<std::mutex> session_lock(sessions_mutex_);
        auto it = active_transactions_.find(id);
        if (it == active_transactions_.end()) {
            if (completed_transactions_.count(id) != 0) {
                auto status =
                    Status::Error("Transaction already completed");
                status.finalization_outcome = FinalizationOutcome::LostDecision;
                return status;
            }
            return Status::Error("Transaction not found");
        }
        txn = it->second;
    }
    Status status;
    try {
        status = finalize(*txn);
    } catch (const std::exception& e) {
        status = Status::Error(
            "commit: finalization threw; cleanup outcome is unknown: " +
            std::string(e.what()));
        status.finalization_outcome = FinalizationOutcome::CleanupFailedOrUnknown;
    } catch (...) {
        status = Status::Error(
            "commit: finalization threw; cleanup outcome is unknown");
        status.finalization_outcome = FinalizationOutcome::CleanupFailedOrUnknown;
    }
    if (status.finalization_outcome == FinalizationOutcome::LostDecision ||
        status.finalization_outcome == FinalizationOutcome::NotAttempted) {
        return status;
    }

    {
        std::lock_guard<std::recursive_mutex> operation_lock(
            txn->operation_mutex_);
        std::lock_guard<std::mutex> session_lock(sessions_mutex_);
        auto it = active_transactions_.find(id);
        if (it == active_transactions_.end() || it->second != txn) {
            return status;
        }

        const auto recovery_error = [&status](const char* message) {
            return Status::Error(status.ok
                ? std::string(message)
                : status.message + "; " + message);
        };
        if (status.finalization_outcome == FinalizationOutcome::Committed) {
            if (crash_recovery_mgr_) {
                auto& publication_state = txn->record_publication_state_;
                if (publication_state == Transaction::RecordPublicationState::Ambiguous) {
                    status = recovery_error(
                        "commit: RocksDB committed, recovery record publication outcome is unknown");
                    status.finalization_outcome =
                        FinalizationOutcome::RecoveryRecordUnknown;
                    return status;
                }
                if (publication_state != Transaction::RecordPublicationState::Published) {
                    auto publication =
                        transaction::CrashRecoveryManager::PublicationResult::UncertainFailure;
                    try {
                        publication = crash_recovery_mgr_->logCommitResult(id);
                    } catch (const std::exception& e) {
                        THEMIS_ERROR(
                            "Transaction {} COMMIT record publication threw: {}",
                            id, e.what());
                    } catch (...) {
                        THEMIS_ERROR(
                            "Transaction {} COMMIT record publication threw",
                            id);
                    }
                    if (publication !=
                        transaction::CrashRecoveryManager::PublicationResult::Published) {
                        const bool retryable =
                            publication ==
                            transaction::CrashRecoveryManager::PublicationResult::RetryableFailure;
                        publication_state = retryable
                            ? Transaction::RecordPublicationState::Retryable
                            : Transaction::RecordPublicationState::Ambiguous;
                        status = recovery_error(retryable
                            ? "commit: RocksDB committed, recovery record not yet published"
                            : "commit: RocksDB committed, recovery record publication outcome is unknown");
                        status.finalization_outcome = retryable
                            ? FinalizationOutcome::RecoveryRecordPending
                            : FinalizationOutcome::RecoveryRecordUnknown;
                        return status;
                    }
                    publication_state = Transaction::RecordPublicationState::Published;
                }
            }
        // SOLUTION 2B: Update statistics with sequence lock
            updateStatsWithSeqLock([this]() {
                total_committed_.fetch_add(1, std::memory_order_relaxed);
            });
            if (!txn->tenant_id_.empty()) {
                tenant_stats_[txn->tenant_id_].total_committed++;
            }
            THEMIS_DEBUG("Transaction {} committed (duration: {} ms)", id, txn->getDurationMs());
        } else if (status.finalization_outcome ==
                   FinalizationOutcome::CommitFailedRolledBack ||
                   status.finalization_outcome == FinalizationOutcome::RolledBack ||
                   status.finalization_outcome ==
                       FinalizationOutcome::RolledBackCompensationPending) {
            THEMIS_WARN("Transaction {} commit failed: {}", id, status.message);
            if (crash_recovery_mgr_) {
                auto& publication_state = txn->record_publication_state_;
                if (publication_state == Transaction::RecordPublicationState::Ambiguous) {
                    status = recovery_error(
                        "abort: rollback confirmed, recovery record publication outcome is unknown");
                    status.finalization_outcome =
                        FinalizationOutcome::RecoveryRecordUnknown;
                    return status;
                }
                if (publication_state != Transaction::RecordPublicationState::Published) {
                    auto publication =
                        transaction::CrashRecoveryManager::PublicationResult::UncertainFailure;
                    try {
                        publication = crash_recovery_mgr_->logAbortResult(id);
                    } catch (const std::exception& e) {
                        THEMIS_ERROR(
                            "Transaction {} ABORT record publication threw: {}",
                            id, e.what());
                    } catch (...) {
                        THEMIS_ERROR(
                            "Transaction {} ABORT record publication threw",
                            id);
                    }
                    if (publication !=
                        transaction::CrashRecoveryManager::PublicationResult::Published) {
                        const bool retryable =
                            publication ==
                            transaction::CrashRecoveryManager::PublicationResult::RetryableFailure;
                        publication_state = retryable
                            ? Transaction::RecordPublicationState::Retryable
                            : Transaction::RecordPublicationState::Ambiguous;
                        status = recovery_error(retryable
                            ? "abort: rollback confirmed, recovery record not yet published"
                            : "abort: rollback confirmed, recovery record publication outcome is unknown");
                        status.finalization_outcome = retryable
                            ? FinalizationOutcome::RecoveryRecordPending
                            : FinalizationOutcome::RecoveryRecordUnknown;
                        return status;
                    }
                    publication_state = Transaction::RecordPublicationState::Published;
                }
            }
            updateStatsWithSeqLock([this]() {
                total_aborted_.fetch_add(1, std::memory_order_relaxed);
            });
            if (!txn->tenant_id_.empty()) {
                tenant_stats_[txn->tenant_id_].total_aborted++;
            }
        } else if (status.finalization_outcome ==
                   FinalizationOutcome::CleanupFailedOrUnknown) {
            THEMIS_ERROR("Transaction {} commit failed with unconfirmed cleanup: {}",
                         id, status.message);
            return status;
        } else {
            THEMIS_ERROR("Transaction {} commit failed with unconfirmed cleanup: {}",
                         id, status.message);
        }
        moveToCompletedLocked(id);
    }

    // Adaptive Deadlock Prevention: feed the predictor with this transaction's
    // lock history so future probability estimates improve over time.
    try {
        if (DeadlockPredictor* dp =
                deadlock_predictor_.load(std::memory_order_acquire)) {
            std::vector<std::string> keys;
            {
                std::lock_guard<std::mutex> lk(lock_tracking_mutex_);
                for (const auto& [key, info] : held_locks_) {
                    if (info.holder == id) {
                      keys.push_back(key);
                    }
                }
            }
            auto duration_us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::milliseconds(txn->getDurationMs()));
            dp->recordTransaction(id, keys, duration_us);
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("Transaction {} commit observation failed: {}",
                     id, e.what());
    } catch (...) {
        THEMIS_ERROR("Transaction {} commit observation failed", id);
    }

    return status;
}

/**
 * @brief Rollback Transaction.
 * @param[in] id Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), rollback(), updateStatsWithSeqLock(), fetch_add(), empty(), THEMIS_INFO().
 */
TransactionManager::RollbackOutcome
TransactionManager::rollbackTransactionOutcome(TransactionId id) {
    std::shared_ptr<Transaction> txn;
    bool completed_session = false;
    {
        std::lock_guard<std::mutex> session_lock(sessions_mutex_);
        auto it = active_transactions_.find(id);
        if (it == active_transactions_.end()) {
            auto completed = completed_transactions_.find(id);
            if (completed == completed_transactions_.end()) {
                return RollbackOutcome::NotFound;
            }
            txn = completed->second;
            completed_session = true;
        } else {
            txn = it->second;
        }
    }
    if (completed_session) {
        std::lock_guard<std::recursive_mutex> operation_lock(
            txn->operation_mutex_);
        if (txn->terminal_decision_ !=
                Transaction::TerminalDecision::Rollback ||
            txn->confirmed_storage_outcome_ !=
                FinalizationOutcome::RolledBack ||
            txn->saga_->isFullyCompensated()) {
            return RollbackOutcome::AlreadyCompleted;
        }
    }
    RollbackOutcome outcome = RollbackOutcome::CleanupFailedOrUnknown;
    try {
        outcome = txn->rollbackOwned();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Transaction {} rollback threw; cleanup is unknown: {}",
                     id, e.what());
    } catch (...) {
        THEMIS_ERROR("Transaction {} rollback threw; cleanup is unknown", id);
    }
    if (outcome == RollbackOutcome::CompetingDecision) {
        return outcome;
    }
    if (outcome == RollbackOutcome::CleanupFailedOrUnknown) {
        THEMIS_ERROR("Transaction {} rollback cleanup was not confirmed", id);
        return outcome;
    }
    if (outcome == RollbackOutcome::CommitOutcomeUnknown) {
        THEMIS_ERROR(
            "Transaction {} cleanup was confirmed but the commit outcome remains unknown",
            id);
        return outcome;
    }

    {
        std::lock_guard<std::mutex> session_lock(sessions_mutex_);
        auto it = active_transactions_.find(id);
        if (it == active_transactions_.end() || it->second != txn) {
            return outcome;
        }

        if (outcome == RollbackOutcome::RolledBack ||
            outcome == RollbackOutcome::RolledBackCompensationPending) {
            if (crash_recovery_mgr_) {
                auto& publication_state = txn->record_publication_state_;
                if (publication_state == Transaction::RecordPublicationState::Ambiguous) {
                    return RollbackOutcome::RecoveryRecordUnknown;
                }
                if (publication_state != Transaction::RecordPublicationState::Published) {
                    auto publication =
                        transaction::CrashRecoveryManager::PublicationResult::UncertainFailure;
                    try {
                        publication = crash_recovery_mgr_->logAbortResult(id);
                    } catch (const std::exception& e) {
                        THEMIS_ERROR(
                            "Transaction {} abort record publication threw: {}",
                            id, e.what());
                    } catch (...) {
                        THEMIS_ERROR(
                            "Transaction {} abort record publication threw",
                            id);
                    }
                    if (publication !=
                        transaction::CrashRecoveryManager::PublicationResult::Published) {
                        if (publication ==
                            transaction::CrashRecoveryManager::PublicationResult::
                                RetryableFailure) {
                            publication_state =
                                Transaction::RecordPublicationState::Retryable;
                            return RollbackOutcome::RecoveryRecordPending;
                        }
                        publication_state =
                            Transaction::RecordPublicationState::Ambiguous;
                        return RollbackOutcome::RecoveryRecordUnknown;
                    }
                    publication_state = Transaction::RecordPublicationState::Published;
                }
            }
            updateStatsWithSeqLock([this]() {
                total_aborted_.fetch_add(1, std::memory_order_relaxed);
            });
            if (!txn->tenant_id_.empty()) {
                tenant_stats_[txn->tenant_id_].total_aborted++;
            }
            THEMIS_DEBUG("Transaction {} rolled back (duration: {} ms)",
                         id, txn->getDurationMs());
        }
        moveToCompletedLocked(id);
    }

    // Adaptive Deadlock Prevention: record rolled-back transaction's pattern.
    try {
        if (DeadlockPredictor* dp =
                deadlock_predictor_.load(std::memory_order_acquire)) {
            std::vector<std::string> keys;
            {
                std::lock_guard<std::mutex> lk(lock_tracking_mutex_);
                for (const auto& [key, info] : held_locks_) {
                    if (info.holder == id) {
                      keys.push_back(key);
                    }
                }
            }
            auto duration_us = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::milliseconds(txn->getDurationMs()));
            dp->recordTransaction(id, keys, duration_us);
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR("Transaction {} rollback observation failed: {}",
                     id, e.what());
    } catch (...) {
        THEMIS_ERROR("Transaction {} rollback observation failed", id);
    }

    return outcome;
}

bool TransactionManager::rollbackTransaction(TransactionId id) {
    return rollbackStorageConfirmed(rollbackTransactionOutcome(id));
}

/**
 * @brief Move To Completed.
 * @param[in] id Input parameter.
 * @details Calls: lock(), find(), end(), THEMIS_WARN(), erase(), std::move().
 */
void TransactionManager::moveToCompleted(TransactionId id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    moveToCompletedLocked(id);
}

void TransactionManager::moveToCompletedLocked(TransactionId id) {
    auto it = active_transactions_.find(id);
    if (it != active_transactions_.end()) {
        // RACE CONDITION FIX: Check if transaction already exists in completed map
        auto completed_it = completed_transactions_.find(id);
        if (completed_it != completed_transactions_.end()) {
            THEMIS_WARN("Transaction {} already in completed map, skipping duplicate move", id);
            active_transactions_.erase(it);
            return;
        }
        
        completed_transactions_[id] = std::move(it->second);
        active_transactions_.erase(it);
    }
}

TransactionManager::Stats TransactionManager::getStats() const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    Stats stats;
    stats.total_begun = total_begun_.load(std::memory_order_relaxed);
    stats.total_committed = total_committed_.load(std::memory_order_relaxed);
    stats.total_aborted = total_aborted_.load(std::memory_order_relaxed);
    stats.total_timed_out = total_timed_out_.load(std::memory_order_relaxed);
    stats.active_count = active_transactions_.size();
    
    // Calculate average and max duration
    uint64_t total_duration = 0;
    stats.max_duration_ms = 0;
    size_t count = 0;
    
    for (const auto& [id, txn] : completed_transactions_) {
        auto duration = txn->getDurationMs();
        total_duration += duration;
        stats.max_duration_ms = std::max(stats.max_duration_ms, duration);
        ++count;
    }
    
    stats.avg_duration_ms = count > 0 ? total_duration / count : 0;
    
    return stats;
}

// SOLUTION 2B: Lock-free statistics with sequence lock pattern
TransactionManager::Stats TransactionManager::getStatsLockFree() const {
    Stats stats;
    uint64_t seq1, seq2;
    
    // Optimistic read with retry on concurrent modification
    do {
        // Read sequence number (acquire semantics)
        seq1 = stats_sequence_.load(std::memory_order_acquire);
        
        // If sequence is odd, a writer is active - retry
        if ((seq1 & 1) != 0) {
            std::this_thread::yield();  // Give writer a chance to finish
            continue;
        }
        
        // Read all statistics atomically
        stats.total_begun = total_begun_.load(std::memory_order_relaxed);
        stats.total_committed = total_committed_.load(std::memory_order_relaxed);
        stats.total_aborted = total_aborted_.load(std::memory_order_relaxed);
        stats.total_timed_out = total_timed_out_.load(std::memory_order_relaxed);
        
        // For map sizes, we need a quick lock (cannot be done lock-free)
        // This is acceptable as the lock is held very briefly
        {
            /**
             * @brief Lock.
             * @param[in] sessions_mutex_ Input parameter.
             * @return Return value.
             */
            std::lock_guard<std::mutex> lock(sessions_mutex_);
            stats.active_count = active_transactions_.size();
            
            // Calculate duration stats
            uint64_t total_duration = 0;
            stats.max_duration_ms = 0;
            size_t count = 0;
            
            for (const auto& [id, txn] : completed_transactions_) {
                auto duration = txn->getDurationMs();
                total_duration += duration;
                stats.max_duration_ms = std::max(stats.max_duration_ms, duration);
                ++count;
            }
            
            stats.avg_duration_ms = count > 0 ? total_duration / count : 0;
        }
        
        // Read sequence number again (acquire semantics)
        seq2 = stats_sequence_.load(std::memory_order_acquire);
        
    } while (seq1 != seq2 || (seq1 & 1) != 0);  // Retry if modified during read
    
    return stats;
}

// Helper to update statistics with sequence lock protocol
void TransactionManager::updateStatsWithSeqLock(std::function<void()> update) {
    // Increment sequence (odd = writer active)
    stats_sequence_.fetch_add(1, std::memory_order_release);
    
    // Perform the update
    update();
    
    // Increment sequence again (even = no active writer)
    stats_sequence_.fetch_add(1, std::memory_order_release);
}

/**
 * @brief Cleanup Old Transactions.
 * @param[in] max_age Input parameter.
 * @details Calls: lock(), std::chrono::system_clock::now(), begin(), end(), getStartTime(), erase().
 */
void TransactionManager::cleanupOldTransactions(std::chrono::seconds max_age) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto now = std::chrono::system_clock::now();
    auto cutoff = now - max_age;
    
    for (auto it = completed_transactions_.begin(); it != completed_transactions_.end(); ) {
        if (it->second->getStartTime() < cutoff) {
            it = completed_transactions_.erase(it);
        } else {
            ++it;
        }
    }
}

// ── Per-tenant transaction namespace ─────────────────────────────────────────

size_t TransactionManager::countActiveTenantTransactionsLocked(std::string_view tenant_id) const {
    size_t count = 0;
    for (const auto& [txn_id, txn] : active_transactions_) {
        if (txn->tenant_id_ == tenant_id) {
            count++;
        }
    }
    return count;
}

TransactionManager::TenantTransactionStats
TransactionManager::getTenantTransactionStats(std::string_view tenant_id) const {
    TenantTransactionStats result;
    result.tenant_id = std::string(tenant_id);

    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);

    // Cumulative counters from the stats map
    auto it = tenant_stats_.find(std::string(tenant_id));
    if (it != tenant_stats_.end()) {
        result.total_begun     = it->second.total_begun;
        result.total_committed = it->second.total_committed;
        result.total_aborted   = it->second.total_aborted;
    }

    result.active_count = countActiveTenantTransactionsLocked(tenant_id);
    return result;
}

std::vector<TransactionManager::TenantTransactionStats>
TransactionManager::getAllTenantTransactionStats() const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);

    // Count active transactions per tenant
    std::unordered_map<std::string, uint64_t> active_counts = {};

    for (const auto& [txn_id, txn] : active_transactions_) {
        if (!txn->tenant_id_.empty()) {
            active_counts[txn->tenant_id_]++;
        }
    }

    std::vector<TenantTransactionStats> result = {};

    result.reserve(tenant_stats_.size());
    for (const auto& [tid, entry] : tenant_stats_) {
        TenantTransactionStats s;
        s.tenant_id       = tid;
        s.total_begun     = entry.total_begun;
        s.total_committed = entry.total_committed;
        s.total_aborted   = entry.total_aborted;
        auto ac = active_counts.find(tid);
        s.active_count = (ac != active_counts.end()) ? ac->second : 0;
        result.push_back(std::move(s));
    }
    return result;
}

size_t TransactionManager::getActiveTenantTransactionCount(std::string_view tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    return countActiveTenantTransactionsLocked(tenant_id);
}

std::vector<TransactionManager::TransactionId>
TransactionManager::listTenantTransactionIds(std::string_view tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    std::vector<TransactionId> ids = {};

    for (const auto& [txn_id, txn] : active_transactions_) {
        if (txn->tenant_id_ == tenant_id) {
            ids.push_back(txn_id);
        }
    }
    return ids;
}

/**
 * @brief Abort Tenant Transactions.
 * @param[in] tenant_id Identifier of the tenant.
 * @return Return value.
 * @details Calls: lock(), push_back(), rollbackTransaction(), THEMIS_INFO(), size().
 */
size_t TransactionManager::abortTenantTransactions(std::string_view tenant_id) {
    // Collect transaction IDs first to avoid rolling back while holding the lock.
    std::vector<TransactionId> to_abort;
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        for (const auto& [txn_id, txn] : active_transactions_) {
            if (txn->tenant_id_ == tenant_id) {
                to_abort.push_back(txn_id);
            }
        }
    }

    size_t aborted = 0;
    for (auto txn_id : to_abort) {
        if (rollbackStorageConfirmed(rollbackTransactionOutcome(txn_id))) {
            ++aborted;
        }
    }

    THEMIS_INFO("Aborted {} transaction(s) for tenant '{}'", aborted, tenant_id);
    return aborted;
}

/**
 * @brief ── Transaction Timeout / Auto-Rollback ──────────────────────────────────────
 * @param[in] timeout_ms Input parameter.
 * @details Calls: exchange(), count(), THEMIS_DEBUG().
 */

void TransactionManager::setTransactionTimeout(std::chrono::milliseconds timeout_ms) {
    const uint64_t prev = transaction_timeout_ms_.exchange(
        static_cast<uint64_t>(timeout_ms.count()),
        std::memory_order_relaxed);

    // Only log on transitions between disabled (0) and enabled, or value changes
    if (prev != static_cast<uint64_t>(timeout_ms.count())) {
        if (timeout_ms.count() == 0) {
            THEMIS_DEBUG("TransactionManager: transaction timeout disabled");
        } else {
            THEMIS_DEBUG("TransactionManager: transaction timeout set to {} ms",
                        timeout_ms.count());
        }
    }
}

std::chrono::milliseconds TransactionManager::getTransactionTimeout() const {
    return std::chrono::milliseconds(
        transaction_timeout_ms_.load(std::memory_order_relaxed));
}

uint64_t TransactionManager::getTimedOutCount() const {
    return total_timed_out_.load(std::memory_order_relaxed);
}

/**
 * @brief Abort Timed Out Transactions.
 * @return Return value.
 * @details Calls: load(), std::chrono::system_clock::now(), std::chrono::milliseconds(), lock(), isFinished(), getStartTime(), push_back(), THEMIS_WARN().
 */
size_t TransactionManager::abortTimedOutTransactions() {
    const uint64_t timeout_ms = transaction_timeout_ms_.load(std::memory_order_relaxed);
    if (timeout_ms == 0) return 0;   // feature disabled

    const auto now = std::chrono::system_clock::now();
    const auto limit = std::chrono::milliseconds(timeout_ms);

    // Snapshot the registry without holding sessions_mutex_ while taking a
    // transaction operation lock. This both avoids lock-order inversion and
    // includes an already-won rollback decision whose storage cleanup remains
    // pending.
    std::vector<std::pair<TransactionId, std::shared_ptr<Transaction>>> candidates;
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        candidates.reserve(active_transactions_.size());
        for (const auto& [id, txn] : active_transactions_) {
            candidates.emplace_back(id, txn);
        }
    }

    std::vector<TransactionId> expired;
    for (const auto& [id, txn] : candidates) {
        std::lock_guard<std::recursive_mutex> operation_lock(
            txn->operation_mutex_);
        if (txn->isFinished() && !txn->rollback_cleanup_pending_) {
            continue;
        }
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - txn->getStartTime());
        if (elapsed >= limit) {
            expired.push_back(id);
        }
    }

    size_t rolled_back = 0;
    for (TransactionId id : expired) {
        THEMIS_WARN("TransactionManager: aborting timed-out transaction {} ({}ms limit)",
                    id, timeout_ms);
        if (rollbackStorageConfirmed(rollbackTransactionOutcome(id))) {
            total_timed_out_.fetch_add(1, std::memory_order_relaxed);
            ++rolled_back;
        }
    }

    return rolled_back;
}

/**
 * @brief Direct transaction (legacy API)
 * @param[in] isolation Input parameter.
 * @return Return value.
 * @details Calls: generateTransactionId(), updateStatsWithSeqLock(), fetch_add(), txn(), applyDefaultTimeout().
 */
TransactionManager::Transaction TransactionManager::begin(IsolationLevel isolation) {
    auto txn_id = generateTransactionId();
    Transaction txn(
        txn_id, db_, secIdx_, graphIdx_, vecIdx_, isolation,
        &lock_manager_, std::string_view{}, nullptr,
        outbox_sequence_allocator_,
        entity_wal_outbox_required_.load(std::memory_order_acquire),
        cdc_outbox_enabled_.load(std::memory_order_acquire));
    txn.history_mgr_  = history_mgr_;
    txn.conflict_mgr_ = conflict_mgr_;
    applyDefaultTimeout(txn);
    return txn;
}

// ==== Transaction ==== 

TransactionManager::Transaction::Transaction(TransactionId id,
                                             RocksDBWrapper& db,
                                             SecondaryIndexManager& secIdx,
                                             GraphIndexManager& graphIdx,
                                             VectorIndexManager& vecIdx,
                                             IsolationLevel isolation,
                                             LockManager* lock_manager,
                                             std::string_view tenant_id)
    : Transaction(id, db, secIdx, graphIdx, vecIdx, isolation,
                  lock_manager, tenant_id, nullptr, nullptr, false, true) {}

TransactionManager::Transaction::Transaction(
    TransactionId id,
    RocksDBWrapper& db,
    SecondaryIndexManager& secIdx,
    GraphIndexManager& graphIdx,
    VectorIndexManager& vecIdx,
    IsolationLevel isolation,
    LockManager* lock_manager,
    std::string_view tenant_id,
    std::shared_ptr<OwnerLifetime> owner_lifetime,
    std::shared_ptr<OutboxSequenceAllocator> outbox_sequence_allocator,
    bool entity_wal_outbox_required,
    bool cdc_outbox_enabled)
    : id_(id), owner_lifetime_(std::move(owner_lifetime)),
      db_(db), secIdx_(secIdx), graphIdx_(graphIdx),
      vecIdx_(vecIdx), isolation_(isolation),
      start_time_(std::chrono::system_clock::now()),
      entity_wal_outbox_required_(entity_wal_outbox_required),
      cdc_outbox_enabled_(cdc_outbox_enabled),
      lock_manager_(lock_manager),
      outbox_sequence_allocator_(
          std::move(outbox_sequence_allocator)),
      tenant_id_(tenant_id) {
    if (db_.canonicalEntityWALRequired() &&
        !entity_wal_outbox_required_) {
        throw std::invalid_argument(
            "Transaction: direct construction is forbidden while canonical "
            "entity WAL coverage is required");
    }
    if (!validEntityTenant(tenant_id)) {
        throw std::invalid_argument(
            "Transaction: invalid tenant namespace component");
    }
    // Map ThemisDB IsolationLevel to the appropriate RocksDB isolation level.
    // SERIALIZABLE and REPEATABLE_READ use snapshot isolation at the storage layer;
    // additional write-conflict checks are performed at commit time.
    // READ_UNCOMMITTED uses ReadCommitted at the RocksDB level (dirty reads are
    // prevented by RocksDB itself; the isolation hint is used by higher layers).
    auto rocksdb_isolation =
        (isolation_ == IsolationLevel::REPEATABLE_READ ||
         isolation_ == IsolationLevel::Snapshot        ||
         isolation_ == IsolationLevel::SERIALIZABLE)
        ? RocksDBWrapper::TransactionIsolationLevel::Snapshot
        : RocksDBWrapper::TransactionIsolationLevel::ReadCommitted;

    mvcc_txn_ = db_.beginTransaction(rocksdb_isolation);
    if (!mvcc_txn_) {
        throw std::runtime_error("Failed to create MVCC transaction");
    }
    const auto ddl_generation = db_.get("idxddl:generation");
    if (!ddl_generation) {
        throw std::runtime_error(
            "Transaction initialization could not read DDL fence: " +
            ddl_generation.error().message());
    }
    if (ddl_generation.value()) {
        const std::string raw(ddl_generation.value()->begin(),
                              ddl_generation.value()->end());
        try {
            ddl_generation_snapshot_ =
                std::stoull(raw);
        } catch (...) {
            ddl_generation_snapshot_ = 0;
        }
    }
    saga_ = std::make_unique<Saga>();
    THEMIS_DEBUG("Transaction {} initialized with MVCC and SAGA support (isolation: {})",
               id_,
               isolation_ == IsolationLevel::READ_UNCOMMITTED ? "READ_UNCOMMITTED" :
               isolation_ == IsolationLevel::READ_COMMITTED   ? "READ_COMMITTED"   :
               isolation_ == IsolationLevel::REPEATABLE_READ  ? "REPEATABLE_READ"  :
               isolation_ == IsolationLevel::SERIALIZABLE     ? "SERIALIZABLE"     :
                                                                "UNKNOWN");
}

TransactionManager::Transaction::~Transaction() = default;

void TransactionManager::Transaction::captureDuration() noexcept {
    finished_duration_ms_.store(
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now() - start_time_).count()),
        std::memory_order_relaxed);
}

uint64_t TransactionManager::Transaction::getDurationMs() const {
    // Once the transaction is finished, return the frozen duration captured at
    // commit/rollback time.  Without this, getStats() would report ever-growing
    // durations for transactions sitting in completed_transactions_.
    if (finished_.load(std::memory_order_acquire)) {
        return finished_duration_ms_.load(std::memory_order_relaxed);
    }

    auto now = std::chrono::system_clock::now();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time_).count());
}

bool TransactionManager::Transaction::isReadOnly() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    return read_only_;
}

bool TransactionManager::Transaction::hasWrites() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    return !write_set_.empty();
}

void TransactionManager::Transaction::assertMovable() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (owner_lifetime_) {
        throw std::runtime_error(
            "Managed Transaction cannot be moved; use TransactionManager finalization");
    }
}

TransactionManager::Transaction::Transaction(Transaction&& other)
    : id_((other.assertMovable(), other.id_)),
      owner_lifetime_(nullptr),
      db_(other.db_),
      secIdx_(other.secIdx_),
      graphIdx_(other.graphIdx_),
      vecIdx_(other.vecIdx_),
      isolation_(other.isolation_),
      start_time_(other.start_time_),
      mvcc_txn_(std::move(other.mvcc_txn_)),
      saga_(std::move(other.saga_)),
      finished_(other.finished_.load(std::memory_order_acquire)),
      timeout_ms_(other.timeout_ms_.load(std::memory_order_acquire)),
      finished_duration_ms_(other.finished_duration_ms_.load(std::memory_order_acquire)),
      rollback_cleanup_pending_(other.rollback_cleanup_pending_),
      commit_outcome_unknown_(other.commit_outcome_unknown_),
      terminal_decision_(other.terminal_decision_),
      confirmed_storage_outcome_(other.confirmed_storage_outcome_),
      record_publication_state_(other.record_publication_state_),
      entity_wal_outbox_required_(other.entity_wal_outbox_required_),
      cdc_outbox_enabled_(other.cdc_outbox_enabled_),
      entity_mutation_count_(other.entity_mutation_count_),
      entity_wal_outbox_count_(other.entity_wal_outbox_count_),
      entity_wal_mutations_(std::move(other.entity_wal_mutations_)),
      graph_mutation_count_(other.graph_mutation_count_),
      graph_wal_outbox_count_(other.graph_wal_outbox_count_),
      graph_wal_mutations_(std::move(other.graph_wal_mutations_)),
      lock_manager_(other.lock_manager_),
      history_mgr_(other.history_mgr_),
      conflict_mgr_(other.conflict_mgr_),
      base_values_(std::move(other.base_values_)),
      our_values_(std::move(other.our_values_)),
      savepoints_(std::move(other.savepoints_)),
      savepoint_retry_(std::move(other.savepoint_retry_)),
#ifdef THEMIS_TEST_BUILD
      pending_test_storage_faults_(
          std::move(other.pending_test_storage_faults_)),
#endif
      write_set_(std::move(other.write_set_)),
      pending_outbox_records_(std::move(other.pending_outbox_records_)),
      outbox_sequence_allocator_(
          std::move(other.outbox_sequence_allocator_)),
      read_only_(other.read_only_),
      tenant_id_(std::move(other.tenant_id_)),
      ddl_generation_snapshot_(other.ddl_generation_snapshot_),
      ddl_fence_checked_(other.ddl_fence_checked_) {
    other.finished_.store(true, std::memory_order_release);
    other.rollback_cleanup_pending_ = false;
    other.commit_outcome_unknown_ = false;
    other.terminal_decision_ = TerminalDecision::None;
    other.confirmed_storage_outcome_ = FinalizationOutcome::NotAttempted;
    other.record_publication_state_ = RecordPublicationState::NotRequired;
    other.savepoint_retry_ = {};
#ifdef THEMIS_TEST_BUILD
    other.pending_test_storage_faults_.fill(0);
#endif
    other.lock_manager_ = nullptr;
    other.history_mgr_  = nullptr;
    other.conflict_mgr_ = nullptr;
}

TransactionManager::Transaction& TransactionManager::Transaction::operator=(Transaction&& other) {
    if (this != &other) {
        if (owner_lifetime_ || other.owner_lifetime_) {
            throw std::runtime_error(
                "Managed Transaction cannot be moved; use TransactionManager finalization");
        }
        std::unique_lock<std::recursive_mutex> left(operation_mutex_, std::defer_lock);
        std::unique_lock<std::recursive_mutex> right(other.operation_mutex_, std::defer_lock);
        std::lock(left, right);

        if (commit_outcome_unknown_ || rollback_cleanup_pending_) {
            throw std::runtime_error(
                "Transaction move assignment cannot replace unresolved finalization state");
        }
        if (&db_ != &other.db_ || &secIdx_ != &other.secIdx_ ||
            &graphIdx_ != &other.graphIdx_ || &vecIdx_ != &other.vecIdx_) {
            throw std::runtime_error(
                "Transaction move assignment requires identical storage and index owners");
        }

        if (!finished_.load(std::memory_order_acquire) && mvcc_txn_ && mvcc_txn_->isActive()) {
            mvcc_txn_->rollback();
            (void)saga_->compensate();
            if (lock_manager_) {
              lock_manager_->releasePredicateLocks(id_);
            }
        }
        // Anmerkung: db_, secIdx_, graphIdx_ sind Referenzen und können nicht erneut gebunden werden.
        // Diese werden in Konstruktor initialisiert und bleiben über Lebensdauer konstant.
        id_ = other.id_;
        isolation_ = other.isolation_;
        start_time_ = other.start_time_;
        mvcc_txn_ = std::move(other.mvcc_txn_);
        saga_ = std::move(other.saga_);
        savepoints_ = std::move(other.savepoints_);
        savepoint_retry_ = std::move(other.savepoint_retry_);
#ifdef THEMIS_TEST_BUILD
        pending_test_storage_faults_ =
            std::move(other.pending_test_storage_faults_);
#endif
        write_set_ = std::move(other.write_set_);
        pending_outbox_records_ = std::move(other.pending_outbox_records_);
        outbox_sequence_allocator_ =
            std::move(other.outbox_sequence_allocator_);
        lock_manager_ = other.lock_manager_;
        other.lock_manager_ = nullptr;
        history_mgr_  = other.history_mgr_;
        conflict_mgr_ = other.conflict_mgr_;
        other.history_mgr_  = nullptr;
        other.conflict_mgr_ = nullptr;
        base_values_ = std::move(other.base_values_);
        our_values_  = std::move(other.our_values_);
        read_only_ = other.read_only_;
        tenant_id_   = std::move(other.tenant_id_);
        ddl_generation_snapshot_ = other.ddl_generation_snapshot_;
        ddl_fence_checked_ = other.ddl_fence_checked_;
        timeout_ms_.store(other.timeout_ms_.load(std::memory_order_acquire), std::memory_order_release);
        finished_duration_ms_.store(other.finished_duration_ms_.load(std::memory_order_acquire), std::memory_order_release);
        rollback_cleanup_pending_ = other.rollback_cleanup_pending_;
        commit_outcome_unknown_ = other.commit_outcome_unknown_;
        terminal_decision_ = other.terminal_decision_;
        confirmed_storage_outcome_ = other.confirmed_storage_outcome_;
        record_publication_state_ = other.record_publication_state_;
        entity_wal_outbox_required_ = other.entity_wal_outbox_required_;
        cdc_outbox_enabled_ = other.cdc_outbox_enabled_;
        entity_mutation_count_ = other.entity_mutation_count_;
        entity_wal_outbox_count_ = other.entity_wal_outbox_count_;
        entity_wal_mutations_ = std::move(other.entity_wal_mutations_);
        graph_mutation_count_ = other.graph_mutation_count_;
        graph_wal_outbox_count_ = other.graph_wal_outbox_count_;
        graph_wal_mutations_ = std::move(other.graph_wal_mutations_);
        other.rollback_cleanup_pending_ = false;
        other.commit_outcome_unknown_ = false;
        other.terminal_decision_ = TerminalDecision::None;
        other.confirmed_storage_outcome_ = FinalizationOutcome::NotAttempted;
        other.record_publication_state_ = RecordPublicationState::NotRequired;
        other.savepoint_retry_ = {};
#ifdef THEMIS_TEST_BUILD
        other.pending_test_storage_faults_.fill(0);
#endif
        finished_.store(other.finished_.load(std::memory_order_acquire), std::memory_order_release);
        other.finished_.store(true, std::memory_order_release);
    }
    return *this;
}

// ---------------------------------------------------------------------------
// Read-Only Transaction Optimization
// ---------------------------------------------------------------------------

TransactionManager::Status TransactionManager::Transaction::setReadOnly([[maybe_unused]] bool read_only)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive())
        return Status::Error("setReadOnly: keine aktive Transaktion");
    if (read_only && !write_set_.empty())
        return Status::Error("setReadOnly: cannot set read-only flag after writes have been made");
    read_only_ = read_only;
    return Status::OK();
}

/**
 * @brief Put Entity.
 * @param[in] table Input parameter.
 * @param[in] entity Input parameter.
 * @return Return value.
 * @details Calls: isActive(), Status::Error(), isTimedOut(), serialize(), makeNamespacedKey(), std::string(), getPrimaryKey(), checkSerializableWriteConflict().
 */
TransactionManager::Status TransactionManager::Transaction::putEntity(
    std::string_view table,
    const BaseEntity& entity,
    const EntityCDCContext& cdc_context) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("putEntity: keine aktive Transaktion");
    }
    if (isTimedOut()) {
        return Status::Error("putEntity: transaction timed out");
    }
    if (read_only_) {
        return Status::Error("putEntity: transaction is read-only");
    }
    if (!cdc_outbox_enabled_) {
        return Status::Error(
            "putEntity: transactional CDC outbox capture is disabled");
    }

    const std::string pk = entity.getPrimaryKey();
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Status::Error("putEntity: invalid tenant, table, or primary key");
    }
    if (!validEntityCDCContext(tenant_id_, cdc_context)) {
        return Status::Error("putEntity: invalid CDC mutation context");
    }
    const std::string key = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);

    const auto ddl_generation = db_.get("idxddl:generation");
    if (!ddl_generation) {
        return Status::Error("putEntity: DDL fence read failed: " +
                             ddl_generation.error().message());
    }
    if (ddl_generation.value()) {
        const std::string raw(ddl_generation.value()->begin(),
                              ddl_generation.value()->end());
        try {
            const uint64_t current = std::stoull(raw);
            if (current != ddl_generation_snapshot_) {
                return Status::Error("putEntity: DDL fence blocks stale snapshot (snapshot=" +
                                     std::to_string(ddl_generation_snapshot_) +
                                     ", current=" + std::to_string(current) + ")");
            }
        } catch (...) {
            return Status::Error("putEntity: malformed DDL generation fence");
        }
    }

    // SSI: check for predicate conflict before writing
    auto conflict_msg = checkSerializableWriteConflict(key);
    if (!conflict_msg.empty()) {
      return Status::Error(conflict_msg);
    }

    const std::string ver_key =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));
    auto version_result = mvcc_txn_->getForUpdateChecked(ver_key);
    if (!version_result) {
        return Status::Error(
            "putEntity: failed to lock and read version marker: " +
            version_result.error().message());
    }
    const auto& raw_version = version_result.value();
    uint64_t current_version = 0;
    if (raw_version) {
        const auto decoded =
            storage::decodeEntityOCCVersion(*raw_version);
        if (!decoded) {
            return Status::Error("putEntity: malformed version marker");
        }
        current_version = *decoded;
    }

    auto preimage = mvcc_txn_->get(key);
    if (!preimage) {
        return Status::Error(
            "putEntity: failed to read entity preimage: " +
            preimage.error().message());
    }
    if (preimage.value() &&
        !BaseEntity::deserialize(pk, *preimage.value()).isParseSuccessful()) {
        return Status::Error("putEntity: malformed entity preimage");
    }

    if (current_version == std::numeric_limits<uint64_t>::max()) {
        return Status::Error("putEntity: version counter exhausted");
    }

    // A normal put is also the explicit migration point for an existing legacy
    // entity: the write and its first marker commit atomically.
    return stageEntityPut(
        table, entity, current_version + 1, cdc_context, &preimage.value());
}

/**
 * @brief Erase Entity.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: isActive(), Status::Error(), isTimedOut(), makeNamespacedKey(), std::string(), checkSerializableWriteConflict(), empty(), count().
 */
TransactionManager::Status TransactionManager::Transaction::eraseEntity(
    std::string_view table,
    std::string_view pk,
    const EntityCDCContext& cdc_context) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("eraseEntity: keine aktive Transaktion");
    }
    if (isTimedOut()) {
        return Status::Error("eraseEntity: transaction timed out");
    }
    if (read_only_) {
        return Status::Error("eraseEntity: transaction is read-only");
    }
    if (!cdc_outbox_enabled_) {
        return Status::Error(
            "eraseEntity: transactional CDC outbox capture is disabled");
    }
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Status::Error("eraseEntity: invalid tenant, table, or primary key");
    }
    if (!validEntityCDCContext(tenant_id_, cdc_context)) {
        return Status::Error("eraseEntity: invalid CDC mutation context");
    }
    const auto ddl_generation = db_.get("idxddl:generation");
    if (!ddl_generation) {
        return Status::Error(
            "eraseEntity: DDL fence read failed: " +
            ddl_generation.error().message());
    }
    if (ddl_generation.value()) {
        try {
            const std::string raw(
                ddl_generation.value()->begin(),
                ddl_generation.value()->end());
            const auto current = std::stoull(raw);
            if (current != ddl_generation_snapshot_) {
                return Status::Error(
                    "eraseEntity: DDL fence blocks stale snapshot (snapshot=" +
                    std::to_string(ddl_generation_snapshot_) +
                    ", current=" + std::to_string(current) + ")");
            }
        } catch (...) {
            return Status::Error(
                "eraseEntity: malformed DDL generation fence");
        }
    } else if (ddl_generation_snapshot_ != 0) {
        return Status::Error("eraseEntity: DDL fence blocks stale snapshot");
    }

    const std::string key = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);

    // SSI: check for predicate conflict before writing
    auto conflict_msg = checkSerializableWriteConflict(key);
    if (!conflict_msg.empty()) {
      return Status::Error(conflict_msg);
    }

    const std::string ver_key =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));
    if (!mvcc_txn_->getForUpdate(ver_key)) {
        return Status::Error("eraseEntity: failed to lock version marker");
    }

    auto version_result = mvcc_txn_->get(ver_key);
    if (!version_result) {
        return Status::Error(
            "eraseEntity: failed to read version marker: " +
            version_result.error().message());
    }
    const auto& raw_version = version_result.value();
    uint64_t current_version = 0;
    if (raw_version) {
        const auto decoded =
            storage::decodeEntityOCCVersion(*raw_version);
        if (!decoded) {
            return Status::Error("eraseEntity: malformed version marker");
        }
        current_version = *decoded;
    }
    const auto entity_result = mvcc_txn_->get(key);
    if (!entity_result) {
        return Status::Error(
            "eraseEntity: failed to read entity: " +
            entity_result.error().message());
    }

    const bool entity_exists = entity_result.value().has_value();
    if (entity_exists && current_version == std::numeric_limits<uint64_t>::max()) {
        return Status::Error("eraseEntity: version counter exhausted");
    }
    const uint64_t next_version = entity_exists ? current_version + 1 : current_version;

    return stageEntityErase(table, pk, next_version, cdc_context);
}

TransactionManager::Status
TransactionManager::Transaction::stageEntityWALOutbox(
    std::string_view operation_type,
    std::string_view payload_json,
    TransactionId& operation_id) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("stageEntityWALOutbox: transaction is not active");
    }
    if (isTimedOut()) {
        return Status::Error("stageEntityWALOutbox: transaction timed out");
    }
    if (read_only_) {
        return Status::Error("stageEntityWALOutbox: transaction is read-only");
    }
    if (operation_type != "INSERT" &&
        operation_type != "UPDATE" &&
        operation_type != "DELETE") {
        return Status::Error(
            "stageEntityWALOutbox: operation type must be INSERT, UPDATE, or DELETE");
    }

    nlohmann::json payload;
    try {
        payload = nlohmann::json::parse(payload_json.begin(), payload_json.end());
    } catch (const std::exception& error) {
        return Status::Error(
            "stageEntityWALOutbox: invalid payload JSON: " +
            std::string(error.what()));
    }
    if (!payload.is_object() ||
        payload.value("representation", std::string{}) != "entity-v1" ||
        payload.value("collection", std::string{}).empty() ||
        payload.value("primary_key", std::string{}).empty()) {
        return Status::Error(
            "stageEntityWALOutbox: invalid entity-v1 payload identity");
    }
    const bool has_any_batch_identity =
        payload.contains("batch_id") ||
        payload.contains("batch_index") ||
        payload.contains("batch_size");
    if (has_any_batch_identity &&
        (!payload.contains("batch_id") ||
         !payload.at("batch_id").is_string() ||
         payload.at("batch_id").get<std::string>().empty() ||
         !payload.contains("batch_index") ||
         !payload.at("batch_index").is_number_unsigned() ||
         !payload.contains("batch_size") ||
         !payload.at("batch_size").is_number_unsigned() ||
         payload.at("batch_size").get<uint64_t>() == 0 ||
         payload.at("batch_index").get<uint64_t>() >=
             payload.at("batch_size").get<uint64_t>())) {
        return Status::Error(
            "stageEntityWALOutbox: invalid entity-v1 batch identity");
    }
    if (operation_type != "DELETE" &&
        (!payload.contains("entity") || !payload.at("entity").is_object())) {
        return Status::Error(
            "stageEntityWALOutbox: PUT payload is missing its entity");
    }
    if (operation_type == "DELETE" && payload.contains("entity")) {
        return Status::Error(
            "stageEntityWALOutbox: DELETE payload must not contain an entity");
    }

    const auto entity_version = getEntityVersion(
        payload.at("collection").get_ref<const std::string&>(),
        payload.at("primary_key").get_ref<const std::string&>());
    if (!entity_version) {
        return Status::Error(
            "stageEntityWALOutbox: failed to read canonical entity version");
    }
    if (operation_type != "DELETE" &&
        (!entity_version.value() ||
         *entity_version.value() == 0)) {
        return Status::Error(
            "stageEntityWALOutbox: PUT entity version must be positive");
    }
    payload["entity_version"] =
        entity_version.value().value_or(uint64_t{0});

    const std::string collection =
        payload.at("collection").get<std::string>();
    const std::string primary_key =
        payload.at("primary_key").get<std::string>();
    const uint64_t version = payload.at("entity_version").get<uint64_t>();
    std::optional<size_t> matching_mutation_index;
    for (size_t index = 0; index < entity_wal_mutations_.size(); ++index) {
        const auto& mutation = entity_wal_mutations_[index];
        if (mutation.covered ||
            mutation.operation_type != operation_type ||
            mutation.collection != collection ||
            mutation.primary_key != primary_key ||
            mutation.entity_version != version) {
            continue;
        }
        if (operation_type == "DELETE") {
            if (!mutation.entity_json.has_value()) {
                matching_mutation_index = index;
                break;
            }
            continue;
        }
        if (!mutation.entity_json.has_value()) {
            continue;
        }
        try {
            if (nlohmann::json::parse(*mutation.entity_json) ==
                payload.at("entity")) {
                matching_mutation_index = index;
                break;
            }
        } catch (const std::exception&) {
            return Status::Error(
                "stageEntityWALOutbox: staged entity mutation has invalid JSON");
        }
    }
    if (entity_wal_outbox_required_ && !matching_mutation_index) {
        return Status::Error(
            "stageEntityWALOutbox: payload does not exactly match one staged "
            "entity mutation");
    }

    const std::string sequence_key(
        storage::kEntityWALOutboxSequenceKey);
    if (!mvcc_txn_->getForUpdate(sequence_key)) {
        return Status::Error(
            "stageEntityWALOutbox: failed to lock operation sequence");
    }
    constexpr size_t kMaximumOperationSequenceBytes = 32;
    const auto sequence =
        mvcc_txn_->getChecked(
            sequence_key, kMaximumOperationSequenceBytes);
    if (!sequence) {
        return Status::Error(
            "stageEntityWALOutbox: failed to read operation sequence: " +
            sequence.error().message());
    }

    uint64_t previous = 0;
    if (sequence.value()) {
        const std::string_view encoded(
            reinterpret_cast<const char*>(sequence.value()->data()),
            sequence.value()->size());
        const auto parsed = std::from_chars(
            encoded.data(), encoded.data() + encoded.size(), previous);
        if (encoded.empty() ||
            parsed.ec != std::errc{} ||
            parsed.ptr != encoded.data() + encoded.size() ||
            previous == 0) {
            return Status::Error(
                "stageEntityWALOutbox: malformed operation sequence");
        }
    }
    if (previous == std::numeric_limits<uint64_t>::max()) {
        return Status::Error(
            "stageEntityWALOutbox: operation sequence exhausted");
    }
    const uint64_t next = previous + 1;

    const auto now_ms = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    const nlohmann::json record = {
        {"codec", storage::kEntityWALOutboxCodec},
        {"operation_id", next},
        {"state", "pending"},
        {"created_at_ms", now_ms},
        {"wal_entry", {
            {"type", operation_type},
            {"transaction_id",
             storage::entityWALOutboxTransactionId(next)},
            {"data", std::move(payload)},
        }},
    };
    const std::string sequence_text = std::to_string(next);
    const std::vector<uint8_t> sequence_bytes(
        sequence_text.begin(), sequence_text.end());
    if (!mvcc_txn_->put(sequence_key, sequence_bytes)) {
        return Status::Error(
            "stageEntityWALOutbox: failed to stage operation sequence");
    }
    const auto record_text = record.dump();
    const std::vector<uint8_t> record_bytes(
        record_text.begin(), record_text.end());
    const auto pending_key = storage::entityWALOutboxPendingKey(next);
    if (!mvcc_txn_->put(pending_key, record_bytes)) {
        return Status::Error(
            "stageEntityWALOutbox: failed to stage pending record");
    }

    trackWrite(sequence_key, "put");
    trackWrite(pending_key, "put");
    if (matching_mutation_index) {
        entity_wal_mutations_[*matching_mutation_index].covered = true;
    }
    ++entity_wal_outbox_count_;
    operation_id = next;
    return Status::OK();
}

TransactionManager::Status
TransactionManager::Transaction::stageGraphWALOutbox(
    std::string_view operation_type,
    std::string_view payload_json,
    TransactionId& operation_id) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("stageGraphWALOutbox: transaction is not active");
    }
    if (isTimedOut()) {
        return Status::Error("stageGraphWALOutbox: transaction timed out");
    }
    if (read_only_) {
        return Status::Error("stageGraphWALOutbox: transaction is read-only");
    }
    if (operation_type != "INSERT" &&
        operation_type != "UPDATE" &&
        operation_type != "DELETE") {
        return Status::Error(
            "stageGraphWALOutbox: operation type is unsupported");
    }

    nlohmann::json payload;
    try {
        payload =
            nlohmann::json::parse(payload_json.begin(), payload_json.end());
    } catch (const std::exception& error) {
        return Status::Error(
            "stageGraphWALOutbox: invalid payload JSON: " +
            std::string(error.what()));
    }
    if (!payload.is_object() ||
        payload.value("representation", std::string{}) != "graph-v1" ||
        (payload.contains("graph_id") &&
         !payload.at("graph_id").is_string()) ||
        (operation_type != "DELETE" &&
         !payload.contains("graph_id")) ||
        !payload.contains("object_type") ||
        !payload.at("object_type").is_string() ||
        !payload.contains("object_id") ||
        !payload.at("object_id").is_string() ||
        payload.at("object_id").get_ref<const std::string&>().empty()) {
        return Status::Error(
            "stageGraphWALOutbox: invalid graph-v1 payload identity");
    }
    const bool has_batch_identity =
        payload.contains("batch_id") ||
        payload.contains("batch_index") ||
        payload.contains("batch_size");
    if (has_batch_identity &&
        (!payload.contains("batch_id") ||
         !payload.at("batch_id").is_string() ||
         payload.at("batch_id").get_ref<const std::string&>().empty() ||
         !payload.contains("batch_index") ||
         !payload.at("batch_index").is_number_unsigned() ||
         !payload.contains("batch_size") ||
         !payload.at("batch_size").is_number_unsigned() ||
         payload.at("batch_size").get<uint64_t>() == 0 ||
         payload.at("batch_index").get<uint64_t>() >=
             payload.at("batch_size").get<uint64_t>())) {
        return Status::Error(
            "stageGraphWALOutbox: invalid graph-v1 batch identity");
    }
    const auto object_type =
        payload.at("object_type").get<std::string>();
    if (object_type != "node" && object_type != "edge") {
        return Status::Error(
            "stageGraphWALOutbox: graph object type is unsupported");
    }
    if (operation_type == "DELETE") {
        if (payload.contains("entity")) {
            return Status::Error(
                "stageGraphWALOutbox: DELETE must not contain an entity");
        }
    } else if (!payload.contains("entity") ||
               !payload.at("entity").is_object()) {
        return Status::Error(
            "stageGraphWALOutbox: PUT operation is missing its entity");
    }
    const size_t expected_fields =
        3 + (payload.contains("graph_id") ? 1 : 0) +
        (operation_type != "DELETE" ? 1 : 0) +
        (has_batch_identity ? 3 : 0);
    if (payload.size() != expected_fields) {
        return Status::Error(
            "stageGraphWALOutbox: graph-v1 payload fields are not exact");
    }

    const std::string graph_id =
        payload.value("graph_id", std::string{});
    const std::string object_id =
        payload.at("object_id").get<std::string>();
    std::optional<size_t> matching_mutation_index;
    for (size_t index = 0; index < graph_wal_mutations_.size(); ++index) {
        const auto& mutation = graph_wal_mutations_[index];
        if (mutation.covered ||
            mutation.operation_type != operation_type ||
            mutation.object_type != object_type ||
            mutation.object_id != object_id ||
        (operation_type != "DELETE" &&
         mutation.graph_id != graph_id)) {
            continue;
        }
        if (operation_type == "DELETE") {
            if (!mutation.entity_json) {
                matching_mutation_index = index;
                payload["graph_id"] = mutation.graph_id;
                break;
            }
            continue;
        }
        if (!mutation.entity_json) {
            continue;
        }
        try {
            (void)nlohmann::json::parse(*mutation.entity_json);
            matching_mutation_index = index;
            payload["entity"] =
                nlohmann::json::parse(*mutation.entity_json);
            break;
        } catch (const std::exception&) {
            return Status::Error(
                "stageGraphWALOutbox: staged graph mutation has invalid JSON");
        }
    }
    if (entity_wal_outbox_required_ && !matching_mutation_index) {
        return Status::Error(
            "stageGraphWALOutbox: payload does not exactly match one staged "
            "graph mutation");
    }

    const std::string sequence_key(
        storage::kEntityWALOutboxSequenceKey);
    if (!mvcc_txn_->getForUpdate(sequence_key)) {
        return Status::Error(
            "stageGraphWALOutbox: failed to lock operation sequence");
    }
    constexpr size_t kMaximumOperationSequenceBytes = 32;
    const auto sequence =
        mvcc_txn_->getChecked(
            sequence_key, kMaximumOperationSequenceBytes);
    if (!sequence) {
        return Status::Error(
            "stageGraphWALOutbox: failed to read operation sequence: " +
            sequence.error().message());
    }
    uint64_t previous = 0;
    if (sequence.value()) {
        const std::string_view encoded(
            reinterpret_cast<const char*>(sequence.value()->data()),
            sequence.value()->size());
        const auto parsed = std::from_chars(
            encoded.data(), encoded.data() + encoded.size(), previous);
        if (encoded.empty() ||
            parsed.ec != std::errc{} ||
            parsed.ptr != encoded.data() + encoded.size() ||
            previous == 0) {
            return Status::Error(
                "stageGraphWALOutbox: malformed operation sequence");
        }
    }
    if (previous == std::numeric_limits<uint64_t>::max()) {
        return Status::Error(
            "stageGraphWALOutbox: operation sequence exhausted");
    }
    const uint64_t next = previous + 1;
    const auto now_ms = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    const nlohmann::json record = {
        {"codec", storage::kEntityWALOutboxCodec},
        {"operation_id", next},
        {"state", "pending"},
        {"created_at_ms", now_ms},
        {"wal_entry", {
            {"type", operation_type},
            {"transaction_id",
             storage::entityWALOutboxTransactionId(next)},
            {"data", std::move(payload)},
        }},
    };
    const std::string sequence_text = std::to_string(next);
    const std::vector<uint8_t> sequence_bytes(
        sequence_text.begin(), sequence_text.end());
    const std::string record_text = record.dump();
    const std::vector<uint8_t> record_bytes(
        record_text.begin(), record_text.end());
    if (!mvcc_txn_->put(sequence_key, sequence_bytes) ||
        !mvcc_txn_->put(
            storage::entityWALOutboxPendingKey(next),
            record_bytes)) {
        return Status::Error(
            "stageGraphWALOutbox: failed to stage operation record");
    }
    trackWrite(sequence_key, "put");
    trackWrite(storage::entityWALOutboxPendingKey(next), "put");
    if (matching_mutation_index) {
        graph_wal_mutations_[*matching_mutation_index].covered = true;
    }
    ++graph_wal_outbox_count_;
    operation_id = next;
    return Status::OK();
}

Result<void> TransactionManager::Transaction::scanPrefix(
    std::string_view prefix,
    std::function<bool(
        std::string_view key,
        std::string_view value)> callback) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Err<void>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "scanPrefix: transaction is inactive");
    }
    if (prefix.empty()) {
        return Err<void>(
            errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "scanPrefix: prefix must not be empty");
    }
    auto predicate_end = std::string(prefix);
    predicate_end.push_back(static_cast<char>(0xFF));
    const auto predicate_status =
        trackPredicateRead(std::string(prefix), predicate_end);
    if (!predicate_status.ok) {
        return Err<void>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            predicate_status.message);
    }

    rocksdb::ReadOptions read_options;
    if (isolation_ == IsolationLevel::REPEATABLE_READ ||
        isolation_ == IsolationLevel::Snapshot ||
        isolation_ == IsolationLevel::SERIALIZABLE) {
        const auto snapshot = mvcc_txn_->getSnapshot();
        if (!snapshot) {
            return Err<void>(
                snapshot.error().code(),
                snapshot.error().context());
        }
        read_options.snapshot = snapshot.value();
    }
    auto iterator = db_.newSafeIterator(&read_options);
    if (!iterator) {
        return Err<void>(
            iterator.error().code(),
            iterator.error().context());
    }
    iterator->Seek(std::string(prefix));
    while (iterator->Valid()) {
        const auto key = iterator->key();
        if (key.substr(0, std::min(prefix.size(), key.size())) != prefix) {
            break;
        }
        if (!write_set_.empty() &&
            std::any_of(
                write_set_.begin(), write_set_.end(),
                [&key](const ExplainWriteEntry& entry) {
                    return entry.key == key;
                })) {
            iterator->Next();
            continue;
        }
        if (!callback(key, iterator->value())) {
            break;
        }
        iterator->Next();
    }
    const auto iterator_status = iterator->status();
    if (!iterator_status) {
        return iterator_status;
    }
    if (iterator->Valid() &&
        iterator->key().substr(
            0, std::min(prefix.size(), iterator->key().size())) == prefix) {
        return OkVoid();
    }

    std::vector<std::pair<std::string, std::vector<uint8_t>>> staged;
    staged.reserve(our_values_.size());
    for (const auto& [key, value] : our_values_) {
        if (key.starts_with(prefix) && !value.empty()) {
            staged.emplace_back(key, value);
        }
    }
    std::sort(
        staged.begin(), staged.end(),
        [](const auto& left, const auto& right) {
            return left.first < right.first;
        });
    for (const auto& [key, value] : staged) {
        if (!callback(
                key,
                std::string_view(
                    reinterpret_cast<const char*>(value.data()),
                    value.size()))) {
            break;
        }
    }
    return OkVoid();
}

/**
 * @brief Read Entity Json.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: isActive(), makeNamespacedKey(), std::string(), get(), BaseEntity::deserialize(), toJson().
 */
Result<std::optional<std::string>>
TransactionManager::Transaction::readEntityJson(
    std::string_view table,
    std::string_view pk
) {
    return readEntityJsonChecked(table, pk);
}

Result<std::optional<std::string>>
TransactionManager::Transaction::readEntityJsonChecked(
    std::string_view table, std::string_view pk) {
    return readEntityJsonChecked(table, pk, std::numeric_limits<std::size_t>::max());
}

Result<std::optional<std::string>>
TransactionManager::Transaction::readEntityJsonChecked(
    std::string_view table, std::string_view pk,
    std::size_t max_entity_bytes) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Err<std::optional<std::string>>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "readEntityJsonChecked: transaction is inactive");
    }
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Err<std::optional<std::string>>(
            errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "readEntityJsonChecked: invalid tenant, table, or primary key");
    }

    if (max_entity_bytes == 0) {
        return Err<std::optional<std::string>>(
            errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "readEntityJsonChecked: invalid entity byte limit");
    }
    const auto key = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);
    auto value = mvcc_txn_->getChecked(key, max_entity_bytes);
    if (!value) {
        return ::tl::unexpected(value.error());
    }
    if (!*value) {
        return std::optional<std::string>{};
    }
    try {
        const auto entity = BaseEntity::deserialize(pk, **value);
        auto json = entity.toJson();
        if (json.size() > max_entity_bytes) {
            return Err<std::optional<std::string>>(
                errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED,
                "readEntityJsonChecked: entity JSON exceeds byte limit");
        }
        return std::optional<std::string>{std::move(json)};
    } catch (const nlohmann::json::exception&) {
        return Err<std::optional<std::string>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "readEntityJsonChecked: malformed entity content");
    } catch (const std::invalid_argument&) {
        return Err<std::optional<std::string>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "readEntityJsonChecked: malformed entity content");
    } catch (const std::runtime_error&) {
        return Err<std::optional<std::string>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "readEntityJsonChecked: malformed entity content");
    }
}

TransactionManager::Status TransactionManager::Transaction::addEdge(const BaseEntity& edgeEntity) {
    GraphMutationOutcome outcome;
    return addEdge(edgeEntity, outcome);
}

TransactionManager::Status TransactionManager::Transaction::addEdge(
    const BaseEntity& edgeEntity,
    GraphMutationOutcome& outcome) {
    outcome = {};
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
      return Status::Error("addEdge: keine aktive Transaktion");
    }
    if (isTimedOut()) {
      return Status::Error("addEdge: transaction timed out");
    }
    if (read_only_) {
      return Status::Error("addEdge: transaction is read-only");
    }
    if (!cdc_outbox_enabled_) {
        return Status::Error(
            "addEdge: transactional CDC outbox capture is disabled");
    }
    const auto edge_id = edgeEntity.getFieldAsString("id");
    if (!edge_id || edge_id->empty()) {
        return Status::Error("addEdge: edge ID is required");
    }
    std::optional<std::string> before_snapshot;
    const auto preimage =
        graphIdx_.readEdgeDocument(*edge_id, *mvcc_txn_);
    if (!preimage.first.ok) {
        return Status::Error(
            "addEdge: canonical graph preimage read failed: " +
            preimage.first.message);
    }
    if (preimage.second) {
        const auto previous =
            BaseEntity::deserialize(*edge_id, *preimage.second);
        if (!previous.isParseSuccessful()) {
            return Status::Error(
                "addEdge: stored edge cannot be decoded for CDC");
        }
        before_snapshot = previous.toJson();
    }
    GraphIndexManager::EdgeMutationResult graph_outcome;
    const auto status =
        graphIdx_.addEdge(edgeEntity, *mvcc_txn_, graph_outcome);
    if (!status.ok) {
        return Status::Error("addEdge: " + status.message);
    }
    outcome.edge_id = std::move(graph_outcome.edgeId);
    outcome.previous_from = std::move(graph_outcome.previousFrom);
    outcome.previous_to = std::move(graph_outcome.previousTo);
    outcome.previous_graph_id = std::move(graph_outcome.previousGraphId);
    const auto stored = graphIdx_.readEdgeDocument(*edge_id, *mvcc_txn_);
    if (!stored.first.ok || !stored.second) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "addEdge: canonical graph preimage read failed" +
            (rollbackStorageConfirmed(cleanup)
                 ? std::string{"; rollback confirmed"}
                 : std::string{"; rollback failed or is unknown"}),
            cleanup);
    }
    try {
        BaseEntity canonical =
            BaseEntity::deserialize(*edge_id, *stored.second);
        if (!canonical.isParseSuccessful()) {
            throw std::runtime_error("stored edge cannot be decoded");
        }
        const auto raw_graph_id =
            edgeEntity.getFieldAsString("_graph").value_or("default");
        const auto graph_id =
            raw_graph_id.empty() ? std::string{"default"} : raw_graph_id;
        cdc::OutboxRecord outbox;
        outbox.collection =
            "graph-v1/" + graph_id + "/edges";
        outbox.key = outbox.collection + ":" + *edge_id;
        outbox.event_type = Changefeed::ChangeEventType::EVENT_PUT;
        outbox.value = canonical.toJson();
        outbox.before_snapshot = std::move(before_snapshot);
        outbox.after_snapshot = outbox.value;
        outbox.metadata = {
            {"tx_id", id_},
            {"collection", outbox.collection},
            {"pk", *edge_id},
            {"cdc_operation",
             outbox.before_snapshot ? "UPDATE" : "INSERT"},
        };
        pending_outbox_records_.push_back(std::move(outbox));
        graph_wal_mutations_.push_back(GraphWALMutation{
            outcome.previous_from ? "UPDATE" : "INSERT",
            "edge",
            *edge_id,
            graph_id,
            canonical.toJson(),
            false,
        });
    } catch (const std::exception& exception) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "addEdge: transactional CDC write failed: " +
            std::string(exception.what()),
            cleanup);
    }
    ++graph_mutation_count_;
    return Status::OK();
}

TransactionManager::Status
TransactionManager::Transaction::putNode(const BaseEntity& node) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("putNode: transaction is not active");
    }
    if (isTimedOut()) {
        return Status::Error("putNode: transaction timed out");
    }
    if (read_only_) {
        return Status::Error("putNode: transaction is read-only");
    }
    if (!cdc_outbox_enabled_) {
        return Status::Error(
            "putNode: transactional CDC outbox capture is disabled");
    }
    const auto vertex_id = node.getPrimaryKey();
    if (vertex_id.empty()) {
        return Status::Error("putNode: node primary key is required");
    }
    const auto preimage =
        graphIdx_.readNodeDocument(vertex_id, *mvcc_txn_);
    if (!preimage.first.ok) {
        return Status::Error(
            "putNode: canonical node preimage read failed: " +
            preimage.first.message);
    }
    std::optional<std::string> before_snapshot;
    if (preimage.second) {
        const auto previous =
            BaseEntity::deserialize(vertex_id, *preimage.second);
        if (!previous.isParseSuccessful()) {
            return Status::Error(
                "putNode: stored node cannot be decoded for CDC");
        }
        before_snapshot = previous.toJson();
    }
    const auto status = graphIdx_.putNode(node, *mvcc_txn_);
    if (!status.ok) {
        return Status::Error("putNode: " + status.message);
    }
    const auto stored = graphIdx_.readNodeDocument(vertex_id, *mvcc_txn_);
    if (!stored.first.ok || !stored.second) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "putNode: canonical node preimage read failed",
            cleanup);
    }
    try {
        const auto canonical =
            BaseEntity::deserialize(vertex_id, *stored.second);
        if (!canonical.isParseSuccessful()) {
            throw std::runtime_error("stored node cannot be decoded");
        }
        cdc::OutboxRecord outbox;
        outbox.collection = "graph-v1/default/nodes";
        outbox.key = outbox.collection + ":" + vertex_id;
        outbox.event_type = Changefeed::ChangeEventType::EVENT_PUT;
        outbox.value = canonical.toJson();
        outbox.before_snapshot = std::move(before_snapshot);
        outbox.after_snapshot = outbox.value;
        outbox.metadata = {
            {"tx_id", id_},
            {"collection", outbox.collection},
            {"pk", vertex_id},
            {"cdc_operation",
             outbox.before_snapshot ? "UPDATE" : "INSERT"},
        };
        pending_outbox_records_.push_back(std::move(outbox));
        graph_wal_mutations_.push_back(GraphWALMutation{
            preimage.second ? "UPDATE" : "INSERT",
            "node",
            vertex_id,
            "default",
            canonical.toJson(),
            false,
        });
    } catch (const std::exception& exception) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "putNode: transactional CDC write failed: " +
            std::string(exception.what()),
            cleanup);
    }
    ++graph_mutation_count_;
    return Status::OK();
}

TransactionManager::Status TransactionManager::Transaction::deleteEdge(std::string_view edgeId) {
    GraphMutationOutcome outcome;
    return deleteEdge(edgeId, outcome);
}

TransactionManager::Status TransactionManager::Transaction::deleteEdge(
    std::string_view edgeId,
    GraphMutationOutcome& outcome) {
    outcome = {};
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
      return Status::Error("deleteEdge: keine aktive Transaktion");
    }
    if (isTimedOut()) {
      return Status::Error("deleteEdge: transaction timed out");
    }
    if (read_only_) {
      return Status::Error("deleteEdge: transaction is read-only");
    }
    if (!cdc_outbox_enabled_) {
        return Status::Error(
            "deleteEdge: transactional CDC outbox capture is disabled");
    }
    std::optional<std::string> before_snapshot;
    const auto preimage =
        graphIdx_.readEdgeDocument(edgeId, *mvcc_txn_);
    if (!preimage.first.ok) {
        return Status::Error(
            "deleteEdge: canonical graph preimage read failed: " +
            preimage.first.message);
    }
    if (preimage.second) {
        const auto previous =
            BaseEntity::deserialize(edgeId, *preimage.second);
        if (!previous.isParseSuccessful()) {
            return Status::Error(
                "deleteEdge: stored edge cannot be decoded for CDC");
        }
        before_snapshot = previous.toJson();
    } else {
        outcome.edge_id = std::string(edgeId);
        return Status::OK();
    }
    GraphIndexManager::EdgeMutationResult graph_outcome;
    const auto status =
        graphIdx_.deleteEdge(edgeId, *mvcc_txn_, graph_outcome);
    if (!status.ok) {
        return Status::Error("deleteEdge: " + status.message);
    }
    outcome.edge_id = std::move(graph_outcome.edgeId);
    outcome.previous_from = std::move(graph_outcome.previousFrom);
    outcome.previous_to = std::move(graph_outcome.previousTo);
    outcome.previous_graph_id = std::move(graph_outcome.previousGraphId);
    const auto graph_id =
        outcome.previous_graph_id.value_or(std::string{"default"});
    const bool had_preimage = before_snapshot.has_value();
    try {
        if (had_preimage) {
            cdc::OutboxRecord outbox;
            outbox.collection = "graph-v1/" + graph_id + "/edges";
            outbox.key = outbox.collection + ":" + std::string(edgeId);
            outbox.event_type = Changefeed::ChangeEventType::EVENT_DELETE;
            outbox.value = std::nullopt;
            outbox.before_snapshot = std::move(before_snapshot);
            outbox.metadata = {
                {"tx_id", id_},
                {"collection", outbox.collection},
                {"pk", std::string(edgeId)},
                {"cdc_operation", "DELETE"},
            };
            pending_outbox_records_.push_back(std::move(outbox));
        }
    } catch (const std::exception& exception) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "deleteEdge: transactional CDC write failed: " +
            std::string(exception.what()),
            cleanup);
    }
    if (had_preimage) {
        graph_wal_mutations_.push_back(GraphWALMutation{
            "DELETE", "edge", std::string(edgeId), graph_id,
            std::nullopt, false});
        ++graph_mutation_count_;
    }
    return Status::OK();
}

TransactionManager::Status
TransactionManager::Transaction::deleteNode(std::string_view vertexId) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("deleteNode: transaction is not active");
    }
    if (isTimedOut()) {
        return Status::Error("deleteNode: transaction timed out");
    }
    if (read_only_) {
        return Status::Error("deleteNode: transaction is read-only");
    }
    if (!cdc_outbox_enabled_) {
        return Status::Error(
            "deleteNode: transactional CDC outbox capture is disabled");
    }
    std::optional<std::string> before_snapshot;
    const auto preimage =
        graphIdx_.readNodeDocument(vertexId, *mvcc_txn_);
    if (!preimage.first.ok) {
        return Status::Error(
            "deleteNode: canonical node preimage read failed: " +
            preimage.first.message);
    }
    if (preimage.second) {
        const auto previous =
            BaseEntity::deserialize(vertexId, *preimage.second);
        if (!previous.isParseSuccessful()) {
            return Status::Error(
                "deleteNode: stored node cannot be decoded for CDC");
        }
        before_snapshot = previous.toJson();
    } else {
        return Status::OK();
    }
    const auto status =
        graphIdx_.deleteNode(vertexId, *mvcc_txn_);
    if (!status.ok) {
        return Status::Error("deleteNode: " + status.message);
    }
    const bool had_preimage = before_snapshot.has_value();
    try {
        if (had_preimage) {
            cdc::OutboxRecord outbox;
            outbox.collection = "graph-v1/default/nodes";
            outbox.key = outbox.collection + ":" + std::string(vertexId);
            outbox.event_type = Changefeed::ChangeEventType::EVENT_DELETE;
            outbox.value = std::nullopt;
            outbox.before_snapshot = std::move(before_snapshot);
            outbox.metadata = {
                {"tx_id", id_},
                {"collection", outbox.collection},
                {"pk", std::string(vertexId)},
                {"cdc_operation", "DELETE"},
            };
            pending_outbox_records_.push_back(std::move(outbox));
        }
    } catch (const std::exception& exception) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "deleteNode: transactional CDC write failed: " +
            std::string(exception.what()),
            cleanup);
    }
    if (had_preimage) {
        graph_wal_mutations_.push_back(GraphWALMutation{
            "DELETE", "node", std::string(vertexId), "default",
            std::nullopt, false});
        ++graph_mutation_count_;
    }
    return Status::OK();
}

/**
 * @brief Add Vector.
 * @param[in] entity Input parameter.
 * @param[in] vectorField Input parameter.
 * @return Return value.
 * @details Stages through the manager's exact scoped vector namespace. Cache
 *          and HNSW publication occurs only after confirmed commit.
 */
TransactionManager::Status TransactionManager::Transaction::addVector(const BaseEntity& entity, std::string_view vectorField) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
      return Status::Error("addVector: keine aktive Transaktion");
    }
    if (isTimedOut()) {
      return Status::Error("addVector: transaction timed out");
    }
    if (read_only_) {
      return Status::Error("addVector: transaction is read-only");
    }
    
    const auto status = vecIdx_.addEntity(
        entity, *mvcc_txn_, vectorField, tenant_id_);
    if (!status.ok) {
        auto result = Status::Error("addVector: " + status.message);
        if (status.write_staged) {
            const auto cleanup = rollbackOutcome();
            if (cleanup == RollbackOutcome::RolledBack ||
                cleanup == RollbackOutcome::RolledBackCompensationPending) {
                result.message += "; rollback confirmed";
                result.finalization_outcome = FinalizationOutcome::RolledBack;
            } else {
                result.message +=
                    "; rollback cleanup failed, is unknown, or commit outcome is unresolved";
                result.finalization_outcome =
                    FinalizationOutcome::CleanupFailedOrUnknown;
            }
        }
        return result;
    }
    trackWrite(
        "vector:" + entity.getPrimaryKey(),
        "put");
    return Status::OK();
}

/**
 * @brief Update Vector.
 * @param[in] entity Input parameter.
 * @param[in] vectorField Input parameter.
 * @return Return value.
 * @details Stages through the manager's exact scoped vector namespace. Cache
 *          and HNSW publication occurs only after confirmed commit.
 */
TransactionManager::Status TransactionManager::Transaction::updateVector(const BaseEntity& entity, std::string_view vectorField) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
      return Status::Error("updateVector: keine aktive Transaktion");
    }
    if (isTimedOut()) {
      return Status::Error("updateVector: transaction timed out");
    }
    if (read_only_) {
      return Status::Error("updateVector: transaction is read-only");
    }
    
    const auto status = vecIdx_.updateEntity(
        entity, *mvcc_txn_, vectorField, tenant_id_);
    if (!status.ok) {
        auto result = Status::Error("updateVector: " + status.message);
        if (status.write_staged) {
            const auto cleanup = rollbackOutcome();
            if (cleanup == RollbackOutcome::RolledBack ||
                cleanup == RollbackOutcome::RolledBackCompensationPending) {
                result.message += "; rollback confirmed";
                result.finalization_outcome = FinalizationOutcome::RolledBack;
            } else {
                result.message +=
                    "; rollback cleanup failed, is unknown, or commit outcome is unresolved";
                result.finalization_outcome =
                    FinalizationOutcome::CleanupFailedOrUnknown;
            }
        }
        return result;
    }
    trackWrite(
        "vector:" + entity.getPrimaryKey(),
        "update");
    return Status::OK();
}

/**
 * @brief Remove Vector.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Stages a scoped delete for confirmation-time cache publication.
 */
TransactionManager::Status TransactionManager::Transaction::removeVector(std::string_view pk) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
      return Status::Error("removeVector: keine aktive Transaktion");
    }
    if (isTimedOut()) {
      return Status::Error("removeVector: transaction timed out");
    }
    if (read_only_) {
      return Status::Error("removeVector: transaction is read-only");
    }
    
    const auto status = vecIdx_.removeByPk(pk, *mvcc_txn_, tenant_id_);
    if (!status.ok) {
        auto result = Status::Error("removeVector: " + status.message);
        if (status.write_staged) {
            const auto cleanup = rollbackOutcome();
            if (cleanup == RollbackOutcome::RolledBack ||
                cleanup == RollbackOutcome::RolledBackCompensationPending) {
                result.message += "; rollback confirmed";
                result.finalization_outcome = FinalizationOutcome::RolledBack;
            } else {
                result.message +=
                    "; rollback cleanup failed, is unknown, or commit outcome is unresolved";
                result.finalization_outcome =
                    FinalizationOutcome::CleanupFailedOrUnknown;
            }
        }
        return result;
    }
    trackWrite(
        "vector:" + std::string(pk),
        "delete");
    return Status::OK();
}

TransactionManager::Status TransactionManager::Transaction::stageEntityPut(
    std::string_view table,
    const BaseEntity& entity,
    uint64_t new_version,
    const EntityCDCContext& cdc_context,
    const std::optional<std::vector<uint8_t>>* preimage)
{
    const std::string pk = entity.getPrimaryKey();
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Status::Error("putEntity: invalid tenant, table, or primary key");
    }
    const auto relational_key = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);
    const std::string ver_key =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));
    const auto serialized = entity.serialize();

    if (preimage && *preimage &&
        !BaseEntity::deserialize(pk, **preimage).isParseSuccessful()) {
        return Status::Error("putEntity: malformed entity preimage");
    }

    std::string namespaced_table;
    std::string_view index_table = table;
    if (!tenant_id_.empty()) {
        namespaced_table = makeNamespacedTable(table);
        index_table = namespaced_table;
    }
    auto status = preimage
        ? secIdx_.put(
            index_table, entity, serialized,
            *preimage, *mvcc_txn_)
        : secIdx_.put(
            index_table, entity, serialized,
            *mvcc_txn_);
    if (!status.ok) {
        if (status.message.find("existing entity is corrupt") !=
            std::string::npos) {
            return Status::Error(
                "putEntity: malformed entity preimage: " + status.message);
        }
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "putEntity: secondary-index update failed: " + status.message +
            (cleanup == RollbackOutcome::RolledBack
                ? "; rollback confirmed"
                : "; rollback failed, unknown, or superseded"),
            cleanup);
    }

    if (history_mgr_ || conflict_mgr_) {
        captureSavepointEntityState(relational_key);
        if (base_values_.count(relational_key) == 0) {
            auto base = mvcc_txn_->get(relational_key);
            if (!base) {
                return Status::Error("putEntity: failed to capture base value: " +
                                     base.error().message());
            }
            base_values_[relational_key] = base.value()
                ? std::move(base.value().value())
                : std::vector<uint8_t>{};
        }
    }
    our_values_[relational_key] = serialized;

    if (!mvcc_txn_->put(
            ver_key,
            storage::encodeEntityOCCVersion(new_version))) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(rollbackStorageConfirmed(cleanup)
            ? "putEntity: MVCC conflict on version marker; rollback confirmed"
            : "putEntity: MVCC conflict on version marker; rollback failed, unknown, or superseded",
            cleanup);
    }
    if (!tenant_id_.empty()) {
        const std::string key = makeNamespacedKey(
            std::string("entity:") + std::string(table) + ":" + pk);
        if (!mvcc_txn_->put(key, serialized)) {
            const auto cleanup = rollbackOutcome();
            return rollbackOperationError(rollbackStorageConfirmed(cleanup)
                ? "putEntity: MVCC conflict detected; rollback confirmed"
                : "putEntity: MVCC conflict detected; rollback failed, unknown, or superseded",
                cleanup);
        }
    }
    if (history_mgr_ &&
        !history_mgr_->recordPut(
            *mvcc_txn_, relational_key, serialized, id_)) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(rollbackStorageConfirmed(cleanup)
            ? "putEntity: history write failed; rollback confirmed"
            : "putEntity: history write failed; rollback failed, unknown, or superseded",
            cleanup);
    }

    {
        try {
            cdc::OutboxRecord outbox;
            outbox.collection = std::string(table);
            outbox.key = std::string(table) + ":" + pk;
            outbox.event_type = Changefeed::ChangeEventType::EVENT_PUT;
            outbox.value = entity.toJson();
            if (preimage && *preimage) {
                outbox.before_snapshot =
                    BaseEntity::deserialize(pk, **preimage).toJson();
            }
            outbox.after_snapshot = outbox.value;
            outbox.metadata = {
                {"tx_id", id_},
                {"collection", std::string(table)},
                {"pk", pk},
                {"entity_version", new_version},
                {"cdc_operation",
                 preimage && *preimage ? "UPDATE" : "INSERT"},
            };
            const auto& tenant =
                !tenant_id_.empty() ? tenant_id_ : cdc_context.tenant_id;
            if (!tenant.empty()) {
                outbox.metadata["tenant_id"] = tenant;
            }
            if (!cdc_context.principal_id.empty()) {
                outbox.metadata["principal_id"] = cdc_context.principal_id;
            }
            if (cdc_context.batch_size > 0) {
                outbox.metadata["batch_id"] = cdc_context.batch_id;
                outbox.metadata["batch_index"] = cdc_context.batch_index;
                outbox.metadata["batch_size"] = cdc_context.batch_size;
            }
            pending_outbox_records_.push_back(std::move(outbox));
        } catch (const std::exception& e) {
            const auto cleanup = rollbackOutcome();
            return rollbackOperationError(
                "putEntity: transactional CDC outbox write failed: " +
                std::string(e.what()) +
                (rollbackStorageConfirmed(cleanup)
                    ? "; rollback confirmed"
                    : "; rollback failed, unknown, or superseded"),
                cleanup);
        }
    }

    trackWrite(relational_key, "put");
    ++entity_mutation_count_;
    entity_wal_mutations_.push_back(EntityWALMutation{
        preimage && *preimage ? "UPDATE" : "INSERT",
        std::string(table),
        entity.getPrimaryKey(),
        new_version,
        entity.toJson(),
        false,
    });
    return Status::OK();
}

TransactionManager::Status TransactionManager::Transaction::stageEntityErase(
    std::string_view table,
    std::string_view pk,
    uint64_t new_version,
    const EntityCDCContext& cdc_context)
{
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Status::Error("eraseEntity: invalid tenant, table, or primary key");
    }
    const auto relational_key = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);
    const auto preimage = mvcc_txn_->get(relational_key);
    if (!preimage) {
        return Status::Error("eraseEntity: failed to read entity preimage: " +
                             preimage.error().message());
    }
    if (preimage.value() &&
        !BaseEntity::deserialize(pk, *preimage.value()).isParseSuccessful()) {
        return Status::Error("eraseEntity: malformed entity preimage");
    }
    if (!preimage.value()) {
        return Status::OK();
    }

    const std::string ver_key =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));

    if (history_mgr_ || conflict_mgr_) {
        captureSavepointEntityState(relational_key);
        if (base_values_.count(relational_key) == 0) {
            auto base = mvcc_txn_->get(relational_key);
            if (!base) {
                return Status::Error("eraseEntity: failed to capture base value: " +
                                     base.error().message());
            }
            base_values_[relational_key] = base.value()
                ? std::move(base.value().value())
                : std::vector<uint8_t>{};
        }
    }
    our_values_[relational_key] = {};

    if (new_version != 0 &&
        !mvcc_txn_->put(
            ver_key,
            storage::encodeEntityOCCVersion(new_version))) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(rollbackStorageConfirmed(cleanup)
            ? "eraseEntity: MVCC conflict on version marker; rollback confirmed"
            : "eraseEntity: MVCC conflict on version marker; rollback failed, unknown, or superseded",
            cleanup);
    }
    if (history_mgr_ &&
        !history_mgr_->recordDel(*mvcc_txn_, relational_key, id_)) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(rollbackStorageConfirmed(cleanup)
            ? "eraseEntity: history write failed; rollback confirmed"
            : "eraseEntity: history write failed; rollback failed, unknown, or superseded",
            cleanup);
    }

    auto status = secIdx_.erase(makeNamespacedTable(table), pk, *mvcc_txn_);
    if (!status.ok) {
        const auto cleanup = rollbackOutcome();
        return rollbackOperationError(
            "eraseEntity: secondary-index update failed: " + status.message +
            (rollbackStorageConfirmed(cleanup)
                ? "; rollback confirmed"
                : "; rollback failed, unknown, or superseded"),
            cleanup);
    }

    if (preimage.value()) {
        try {
            cdc::OutboxRecord outbox;
            outbox.collection = std::string(table);
            outbox.key = std::string(table) + ":" + std::string(pk);
            outbox.event_type = Changefeed::ChangeEventType::EVENT_DELETE;
            outbox.value = std::nullopt;
            outbox.before_snapshot =
                BaseEntity::deserialize(pk, *preimage.value()).toJson();
            outbox.metadata = {
                {"tx_id", id_},
                {"collection", std::string(table)},
                {"pk", std::string(pk)},
                {"entity_version", new_version},
                {"cdc_operation", "DELETE"},
            };
            const auto& tenant =
                !tenant_id_.empty() ? tenant_id_ : cdc_context.tenant_id;
            if (!tenant.empty()) {
                outbox.metadata["tenant_id"] = tenant;
            }
            if (!cdc_context.principal_id.empty()) {
                outbox.metadata["principal_id"] = cdc_context.principal_id;
            }
            if (cdc_context.batch_size > 0) {
                outbox.metadata["batch_id"] = cdc_context.batch_id;
                outbox.metadata["batch_index"] = cdc_context.batch_index;
                outbox.metadata["batch_size"] = cdc_context.batch_size;
            }
            pending_outbox_records_.push_back(std::move(outbox));
        } catch (const std::exception& e) {
            const auto cleanup = rollbackOutcome();
            return rollbackOperationError(
                "eraseEntity: transactional CDC outbox write failed: " +
                std::string(e.what()) +
                (rollbackStorageConfirmed(cleanup)
                    ? "; rollback confirmed"
                    : "; rollback failed, unknown, or superseded"),
                cleanup);
        }
    }

    trackWrite(relational_key, "delete");
    if (preimage.value()) {
        ++entity_mutation_count_;
        entity_wal_mutations_.push_back(EntityWALMutation{
            "DELETE",
            std::string(table),
            std::string(pk),
            new_version,
            std::nullopt,
            false,
        });
    }
    return Status::OK();
}

// ---------------------------------------------------------------------------
// OCC public API
// ---------------------------------------------------------------------------

/**
 * @brief Reads the OCC version marker for an entity.
 * @param[in] table Entity table name.
 * @param[in] pk Entity primary key.
 * @return A live or tombstone version; zero only when neither entity nor marker
 *         exists. A present malformed marker is storage corruption. An
 *         existing legacy entity without a marker returns nullopt.
 */
Result<std::optional<uint64_t>>
TransactionManager::Transaction::getEntityVersion(
    std::string_view table, std::string_view pk)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Err<std::optional<uint64_t>>(
            errors::ErrorCode::ERR_STORAGE_INVALID_STATE,
            "getEntityVersion requires an active transaction");
    }
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        THEMIS_WARN("getEntityVersion: invalid tenant, table, or primary key");
        return Err<std::optional<uint64_t>>(
            errors::ErrorCode::ERR_API_INVALID_REQUEST,
            "getEntityVersion: invalid tenant, table, or primary key");
    }

    const std::string ver_key =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));
    constexpr size_t kEntityOCCVersionBytes = 8;
    auto version_result =
        mvcc_txn_->getChecked(ver_key, kEntityOCCVersionBytes);
    if (!version_result) {
        if (version_result.error().code() ==
            errors::ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED) {
            return Err<std::optional<uint64_t>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "getEntityVersion: OCC marker exceeds canonical byte length");
        }
        return tl::unexpected(version_result.error());
    }
    if (version_result.value()) {
        const auto decoded =
            storage::decodeEntityOCCVersion(*version_result.value());
        if (!decoded) {
            return Err<std::optional<uint64_t>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "getEntityVersion: malformed or reserved-zero OCC marker");
        }
        return decoded;
    }

    const auto relational_key = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);
    auto entity_result = mvcc_txn_->get(relational_key);
    if (!entity_result) {
        return tl::unexpected(entity_result.error());
    }
    if (entity_result.value()) {
        return std::optional<uint64_t>{};
    }

    const std::string legacy_key = makeNamespacedKey(
        std::string("entity:") + std::string(table) + ":" + std::string(pk));
    auto legacy_result = mvcc_txn_->get(legacy_key);
    if (!legacy_result) {
        return tl::unexpected(legacy_result.error());
    }
    if (legacy_result.value()) {
        return std::optional<uint64_t>{};
    }
    return std::optional<uint64_t>{0};
}

/**
 * @brief Optimistic Put.
 * @param[in] table Input parameter.
 * @param[in] entity Input parameter.
 * @param[in] expected_version Input parameter.
 * @return Return value.
 */
TransactionManager::Status TransactionManager::Transaction::optimisticPut(
    std::string_view table, const BaseEntity& entity, uint64_t expected_version)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive())
        return Status::Error("optimisticPut: keine aktive Transaktion");
    if (isTimedOut())
        return Status::Error("optimisticPut: transaction timed out");
    if (read_only_)
        return Status::Error("optimisticPut: transaction is read-only");
    if (!cdc_outbox_enabled_)
        return Status::Error(
            "optimisticPut: transactional CDC outbox capture is disabled");

    const std::string pk = entity.getPrimaryKey();
    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Status::Error("optimisticPut: invalid tenant, table, or primary key");
    }
    const std::string verKey =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));
    const std::string entKey = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);

    // Lock the version marker so concurrent OCC writers cannot both validate
    // the same version before either stages its update.
    if (!mvcc_txn_->getForUpdate(verKey)) {
        return Status::Error("optimisticPut: failed to lock version marker");
    }
    auto raw_result = mvcc_txn_->get(verKey);
    if (!raw_result) {
        return Status::Error(
            "optimisticPut: failed to read version marker: " +
            raw_result.error().message());
    }
    const auto& raw = raw_result.value();
    uint64_t current_version = 0;
    if (raw) {
        const auto decoded =
            storage::decodeEntityOCCVersion(*raw);
        if (!decoded) {
            return Status::Error("optimisticPut: malformed version marker");
        }
        current_version = *decoded;
    }

    auto entity_result = mvcc_txn_->get(entKey);
    if (!entity_result) {
        return Status::Error(
            "optimisticPut: failed to read entity: " +
            entity_result.error().message());
    }
    const bool entity_exists = entity_result.value().has_value();
    if (!raw && entity_exists) {
        return Status::Error(
            "optimisticPut: existing legacy entity has no OCC version marker");
    }
    const std::string legacy_key = makeNamespacedKey(
        std::string("entity:") + std::string(table) + ":" + pk);
    auto legacy_result = mvcc_txn_->get(legacy_key);
    if (!legacy_result) {
        return Status::Error(
            "optimisticPut: failed to read legacy entity: " +
            legacy_result.error().message());
    }
    if (!raw && legacy_result.value()) {
        return Status::Error(
            "optimisticPut: existing legacy entity has no OCC version marker");
    }

    // Version check
    if (expected_version == 0 && current_version != 0) {
        return Status::Error(
            "OCC entity already exists: table=" + std::string(table) +
            " pk=" + pk + " stored_version=" + std::to_string(current_version));
    }
    if (expected_version != current_version) {
        return Status::Error(
            "OCC version conflict: table=" + std::string(table) +
            " pk=" + pk +
            " expected=" + std::to_string(expected_version) +
            " actual=" + std::to_string(current_version));
    }
    if (expected_version == std::numeric_limits<uint64_t>::max()) {
        return Status::Error("optimisticPut: version counter exhausted");
    }

    // SSI: check for predicate conflict
    auto conflict = checkSerializableWriteConflict(entKey);
    if (!conflict.empty()) {
      return Status::Error(conflict);
    }

    auto status =
        stageEntityPut(table, entity, expected_version + 1, {}, &entity_result.value());
    if (status.ok) {
        THEMIS_DEBUG("OCC optimisticPut: table={} pk={} version {} -> {}",
                     table, pk, expected_version, expected_version + 1);
    }
    return status;
}

/**
 * @brief Optimistic Erase.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in] expected_version Input parameter.
 * @return Return value.
 */
TransactionManager::Status TransactionManager::Transaction::optimisticErase(
    std::string_view table, std::string_view pk, uint64_t expected_version)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive())
        return Status::Error("optimisticErase: keine aktive Transaktion");
    if (isTimedOut())
        return Status::Error("optimisticErase: transaction timed out");
    if (read_only_)
        return Status::Error("optimisticErase: transaction is read-only");
    if (!cdc_outbox_enabled_)
        return Status::Error(
            "optimisticErase: transactional CDC outbox capture is disabled");

    if (!validEntityKeyComponents(tenant_id_, table, pk)) {
        return Status::Error("optimisticErase: invalid tenant, table, or primary key");
    }
    const std::string verKey =
        makeNamespacedKey(storage::makeEntityOCCVersionKey(table, pk));
    const std::string entKey = tenant_id_.empty()
        ? KeySchema::makeRelationalKey(table, pk)
        : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);

    // Read current version
    if (!mvcc_txn_->getForUpdate(verKey)) {
        return Status::Error("optimisticErase: failed to lock version marker");
    }
    auto raw_result = mvcc_txn_->get(verKey);
    if (!raw_result) {
        return Status::Error(
            "optimisticErase: failed to read version marker: " +
            raw_result.error().message());
    }
    const auto& raw = raw_result.value();
    uint64_t current_version = 0;
    if (raw) {
        const auto decoded =
            storage::decodeEntityOCCVersion(*raw);
        if (!decoded) {
            return Status::Error("optimisticErase: malformed version marker");
        }
        current_version = *decoded;
    }

    auto entity_result = mvcc_txn_->get(entKey);
    if (!entity_result) {
        return Status::Error(
            "optimisticErase: failed to read entity: " +
            entity_result.error().message());
    }
    const bool entity_exists = entity_result.value().has_value();
    if (!raw && entity_exists) {
        return Status::Error(
            "optimisticErase: existing legacy entity has no OCC version marker");
    }
    const std::string legacy_key = makeNamespacedKey(
        std::string("entity:") + std::string(table) + ":" +
        std::string(pk));
    auto legacy_result = mvcc_txn_->get(legacy_key);
    if (!legacy_result) {
        return Status::Error(
            "optimisticErase: failed to read legacy entity: " +
            legacy_result.error().message());
    }
    if (!raw && legacy_result.value()) {
        return Status::Error(
            "optimisticErase: existing legacy entity has no OCC version marker");
    }
    if (current_version == 0 || !entity_exists) {
        return Status::Error(
            "OCC entity not found: table=" + std::string(table) +
            " pk=" + std::string(pk));
    }
    if (expected_version != current_version) {
        return Status::Error(
            "OCC version conflict: table=" + std::string(table) +
            " pk=" + std::string(pk) +
            " expected=" + std::to_string(expected_version) +
            " actual=" + std::to_string(current_version));
    }

    if (current_version == std::numeric_limits<uint64_t>::max()) {
        return Status::Error("optimisticErase: version counter exhausted");
    }

    // SSI: check for predicate conflict
    auto conflict = checkSerializableWriteConflict(entKey);
    if (!conflict.empty()) {
      return Status::Error(conflict);
    }

    auto status = stageEntityErase(table, pk, current_version + 1, {});
    if (status.ok) {
        THEMIS_DEBUG("OCC optimisticErase: table={} pk={} version={} tombstone={}",
                     table, pk, expected_version, current_version + 1);
    }
    return status;
}

// ---------------------------------------------------------------------------
// Bulk API
// ---------------------------------------------------------------------------

/**
 * @brief Bulk Put Entities.
 * @param[in] table Input parameter.
 * @param[in] entities Input parameter.
 * @return Return value.
 */
TransactionManager::Status TransactionManager::Transaction::bulkPutEntities(
    std::string_view table, const std::vector<BaseEntity>& entities)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive())
        return Status::Error("bulkPutEntities: keine aktive Transaktion");
    if (isTimedOut())
        return Status::Error("bulkPutEntities: transaction timed out");
    if (read_only_)
        return Status::Error("bulkPutEntities: transaction is read-only");
    if (!cdc_outbox_enabled_)
        return Status::Error(
            "bulkPutEntities: transactional CDC outbox capture is disabled");
    if (entities.empty())
        return Status::OK();

    if (!ddl_fence_checked_) {
        const auto ddl_generation =
            mvcc_txn_->getChecked(
                "idxddl:generation",
                std::numeric_limits<std::size_t>::max());
        if (!ddl_generation) {
            return Status::Error(
                "bulkPutEntities: failed to read DDL generation fence: " +
                ddl_generation.error().message());
        }
        if (ddl_generation.value()) {
            try {
                const uint64_t current = std::stoull(
                    std::string(ddl_generation.value()->begin(),
                                ddl_generation.value()->end()));
                if (current != ddl_generation_snapshot_) {
                    return Status::Error(
                        "bulkPutEntities: DDL fence blocks stale snapshot");
                }
            } catch (...) {
                return Status::Error(
                    "bulkPutEntities: malformed DDL generation fence");
            }
        } else if (ddl_generation_snapshot_ != 0) {
            return Status::Error(
                "bulkPutEntities: DDL fence blocks stale snapshot");
        }
        ddl_fence_checked_ = true;
    }

    std::vector<std::string> version_keys;
    std::vector<std::string> relational_keys;
    std::unordered_map<std::string, uint64_t> versions;
    std::unordered_map<std::string, size_t> remaining_keys;
    version_keys.reserve(entities.size());
    relational_keys.reserve(entities.size());
    for (size_t i = 0; i < entities.size(); ++i) {
        const std::string pk = entities[i].getPrimaryKey();
        if (pk.empty()) {
            return Status::Error(
                "bulkPutEntities: entity[" + std::to_string(i) +
                "] has an empty primary key");
        }
        if (!validEntityKeyComponents(tenant_id_, table, pk)) {
            return Status::Error("bulkPutEntities: entity[" + std::to_string(i) +
                                 "] has invalid tenant, table, or primary key");
        }
        version_keys.push_back(makeNamespacedKey(
            storage::makeEntityOCCVersionKey(table, pk)));
        relational_keys.push_back(tenant_id_.empty()
            ? KeySchema::makeRelationalKey(table, pk)
            : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk));
        ++remaining_keys[relational_keys.back()];
    }

    std::sort(version_keys.begin(), version_keys.end());
    version_keys.erase(std::unique(version_keys.begin(), version_keys.end()),
                       version_keys.end());
    for (const auto& key : version_keys) {
        auto result = mvcc_txn_->getForUpdateChecked(key);
        if (!result) {
            return Status::Error("bulkPutEntities: failed to lock version marker");
        }
        uint64_t current_version = 0;
        if (result.value()) {
            const auto decoded =
                storage::decodeEntityOCCVersion(*result.value());
            if (!decoded) {
                return Status::Error(
                    "bulkPutEntities: malformed version marker");
            }
            current_version = *decoded;
        }
        versions.emplace(key, current_version);
    }

    auto preimage_result = mvcc_txn_->multiGetChecked(relational_keys);
    if (!preimage_result) {
        return Status::Error(
            "bulkPutEntities: failed to batch-read entity preimages: " +
            preimage_result.error().message());
    }
    std::unordered_map<
        std::string,
        std::optional<std::vector<uint8_t>>> current_preimages;
    current_preimages.reserve(relational_keys.size());
    for (size_t i = 0; i < relational_keys.size(); ++i) {
        current_preimages.insert_or_assign(
            relational_keys[i],
            std::move(preimage_result.value()[i]));
    }

    const size_t initial_write_count = write_set_.size();
    for (size_t i = 0; i < entities.size(); ++i) {
        const auto& entity = entities[i];
        const std::string pk = entity.getPrimaryKey();
        const std::string relational_key = tenant_id_.empty()
            ? KeySchema::makeRelationalKey(table, pk)
            : "rel:" + makeNamespacedTable(table) + ":" + std::string(pk);
        if (isolation_ == IsolationLevel::SERIALIZABLE) {
            const auto conflict =
                checkSerializableWriteConflict(relational_key);
            if (!conflict.empty()) {
                return Status::Error(
                    "bulkPutEntities[" + std::to_string(i) + "]: " + conflict);
            }
        }
        const std::string ver_key = makeNamespacedKey(
            storage::makeEntityOCCVersionKey(table, pk));
        auto version = versions.find(ver_key);
        if (version == versions.end() ||
            version->second == std::numeric_limits<uint64_t>::max()) {
            return Status::Error(
                "bulkPutEntities[" + std::to_string(i) +
                "]: version marker unavailable or exhausted");
        }
        auto& current_preimage = current_preimages.at(relational_key);
        const auto status = stageEntityPut(
            table, entity, ++version->second, {}, &current_preimage);
        if (!status.ok) {
            if (!isFinished() && write_set_.size() > initial_write_count) {
                rollback();
            }
            auto error = Status::Error(
                "bulkPutEntities[" + std::to_string(i) + "]: " + status.message);
            error.finalization_outcome = status.finalization_outcome;
            return error;
        }
        auto remaining = remaining_keys.find(relational_key);
        if (remaining != remaining_keys.end() && --remaining->second > 0) {
            current_preimage = entity.serialize();
        }
    }

    THEMIS_DEBUG("bulkPutEntities: table={} count={}", table,entities.size());
    return Status::OK();
}

/**
 * @brief Bulk Erase Entities.
 * @param[in] table Input parameter.
 * @param[in] pks Input parameter.
 * @return Return value.
 */
TransactionManager::Status TransactionManager::Transaction::bulkEraseEntities(
    std::string_view table, const std::vector<std::string>& pks)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (!mvcc_txn_ || !mvcc_txn_->isActive())
        return Status::Error("bulkEraseEntities: keine aktive Transaktion");
    if (isTimedOut())
        return Status::Error("bulkEraseEntities: transaction timed out");
    if (read_only_)
        return Status::Error("bulkEraseEntities: transaction is read-only");
    if (pks.empty())
        return Status::OK();

    std::vector<std::string> version_keys;
    version_keys.reserve(pks.size());
    for (size_t i = 0; i < pks.size(); ++i) {
        const auto& pk = pks[i];
        if (pk.empty()) {
            return Status::Error(
                "bulkEraseEntities: pk[" + std::to_string(i) +
                "] has an empty primary key");
        }
        if (!validEntityKeyComponents(tenant_id_, table, pk)) {
            return Status::Error("bulkEraseEntities: pk[" + std::to_string(i) +
                                 "] has invalid tenant, table, or primary key");
        }
        version_keys.push_back(makeNamespacedKey(
            storage::makeEntityOCCVersionKey(table, pk)));
    }

    std::sort(version_keys.begin(), version_keys.end());
    version_keys.erase(std::unique(version_keys.begin(), version_keys.end()),
                       version_keys.end());
    for (const auto& key : version_keys) {
        if (!mvcc_txn_->getForUpdate(key)) {
            return Status::Error("bulkEraseEntities: failed to lock version marker");
        }
    }

    const size_t initial_write_count = write_set_.size();
    for (size_t i = 0; i < pks.size(); ++i) {
        const auto status = eraseEntity(table, pks[i]);
        if (!status.ok) {
            if (!isFinished() && write_set_.size() > initial_write_count) {
                rollback();
            }
            auto error = Status::Error(
                "bulkEraseEntities[" + std::to_string(i) + "]: " + status.message);
            error.finalization_outcome = status.finalization_outcome;
            return error;
        }
    }

    THEMIS_DEBUG("bulkEraseEntities: table={} count={}", table,pks.size());
    return Status::OK();
}

/**
 * @brief Track Predicate Read.
 * @param[in] start_key Input parameter.
 * @param[in] end_key Input parameter.
 * @return Return value.
 */
TransactionManager::Status TransactionManager::Transaction::trackPredicateRead(
    const std::string& start_key, const std::string& end_key)
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("trackPredicateRead: transaction already finished");
    }
    if (isolation_ != IsolationLevel::SERIALIZABLE) {
        return Status::OK(); // no-op for non-serializable isolation levels
    }
    if (!lock_manager_) {
        return Status::Error("trackPredicateRead: no LockManager available");
    }
    if (lock_manager_->isPredicateLockingEnabled() &&
        !lock_manager_->acquirePredicateLock(id_, start_key, end_key)) {
        return Status::Error(
            "trackPredicateRead: predicate lock capacity is exhausted; "
            "the SERIALIZABLE read cannot proceed safely");
    }
    THEMIS_DEBUG("Transaction {} acquired predicate lock on [{}, {}]", id_, start_key, end_key);
    return Status::OK();
}

std::string TransactionManager::Transaction::checkSerializableWriteConflict(
    const std::string& key) const
{
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (isolation_ != IsolationLevel::SERIALIZABLE) return {};
    if (!lock_manager_) return {};
    auto conflicting_txn = lock_manager_->checkPredicateConflict(id_, key);
    if (conflicting_txn != 0) {
        THEMIS_WARN("Transaction {} write to '{}' conflicts with predicate lock held by txn {}",
                    id_, key, conflicting_txn);
        return "serialization failure: write conflicts with predicate lock held by txn " +
               std::to_string(conflicting_txn) + ", transaction must be retried";
    }
    return {};
}

/**
 * @brief Commit.
 * @return Return value.
 * @details Calls: compare_exchange_strong(), Status::Error(), captureDuration(), isActive(), isTimedOut(), THEMIS_WARN(), getDurationMs(), rollback().
 */
TransactionManager::Status TransactionManager::Transaction::commit() {
    if (owner_lifetime_) {
        auto owner_call = owner_lifetime_->acquireCall();
        if (auto* owner = owner_call.get()) {
            return owner->commitTransaction(id_);
        }
        auto status = Status::Error(
            "commit: owning TransactionManager is no longer active");
        std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
        status.finalization_outcome =
            rollback_cleanup_pending_ || commit_outcome_unknown_
                ? FinalizationOutcome::CleanupFailedOrUnknown
                : FinalizationOutcome::LostDecision;
        return status;
    }
    return commitOwned();
}

#ifdef THEMIS_TEST_BUILD
void TransactionManager::Transaction::failNextTestStorageOperation(
    TestStorageFault fault) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    ++pending_test_storage_faults_[static_cast<size_t>(fault)];
}

size_t TransactionManager::Transaction::pendingTestStorageFaults() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    return std::accumulate(
        pending_test_storage_faults_.begin(),
        pending_test_storage_faults_.end(), size_t{0});
}

bool TransactionManager::Transaction::consumeTestStorageFault(
    TestStorageFault fault) {
    auto& pending =
        pending_test_storage_faults_[static_cast<size_t>(fault)];
    if (pending == 0) {
        return false;
    }
    --pending;
    return true;
}
#endif

void TransactionManager::Transaction::reportFenceAcquisitionFailure() const noexcept {
    try {
        THEMIS_ERROR("Transaction {} authorization fence acquisition threw", id_);
    } catch (...) {
        // Logging is best-effort; the returned status still reports the failure.
    }
}

void TransactionManager::Transaction::reportFenceRollbackFailure() const noexcept {
    try {
        THEMIS_ERROR("Transaction {} rollback after fence rejection threw", id_);
    } catch (...) {
        // Logging is best-effort; the returned status still reports unknown cleanup.
    }
}

TransactionManager::Status TransactionManager::Transaction::commitOwned() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (savepoint_retry_.operation != SavepointRetryOperation::None) {
        auto status = Status::Error(
            "commit: unresolved savepoint storage operation must be retried "
            "or the transaction rolled back");
        status.finalization_outcome = FinalizationOutcome::NotAttempted;
        return status;
    }
    // RACE CONDITION FIX: Use atomic compare-exchange to prevent double commit
    bool expected = false;
    if (!finished_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        if (terminal_decision_ == TerminalDecision::Commit &&
            (confirmed_storage_outcome_ == FinalizationOutcome::Committed ||
             confirmed_storage_outcome_ == FinalizationOutcome::RolledBack ||
             confirmed_storage_outcome_ == FinalizationOutcome::CommitFailedRolledBack)) {
            auto status = confirmed_storage_outcome_ == FinalizationOutcome::Committed
                ? Status::OK()
                : Status::Error(
                    "commit: rollback confirmed; recovery publication remains pending");
            status.finalization_outcome =
                confirmed_storage_outcome_ == FinalizationOutcome::RolledBack &&
                        !saga_->isFullyCompensated()
                    ? FinalizationOutcome::RolledBackCompensationPending
                    : confirmed_storage_outcome_;
            return status;
        }
        auto status = Status::Error("commit: transaction already finalized");
        status.finalization_outcome = FinalizationOutcome::LostDecision;
        return status;
    }
    terminal_decision_ = TerminalDecision::Commit;

    // Capture the actual run duration now that we are the exclusive owner.
    // getDurationMs() returns this frozen value once finished_ is true, so that
    // Stats::avg_duration_ms / max_duration_ms reflect real transaction runtimes
    // rather than "time since start" measured at arbitrary query time.
    captureDuration();

    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        auto status = Status::Error("commit: no active RocksDB transaction");
        status.finalization_outcome = FinalizationOutcome::CleanupFailedOrUnknown;
        return status;
    }

    // Timeout check: refuse commit on an expired transaction
    if (isTimedOut()) {
        THEMIS_WARN("Transaction {} timed out ({} ms), aborting commit", id_, getDurationMs());
        rollback_cleanup_pending_ = true;
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        const auto compensation = saga_->compensate();
        if (cleanup_ok) {
            pending_outbox_records_.clear();
            savepoints_.clear();
            clearSavepointRetryOperation();
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
              lock_manager_->releasePredicateLocks(id_);
            }
        }
        auto status = Status::Error(cleanup_ok
            ? "commit: transaction timed out; rollback confirmed"
            : "commit: transaction timed out; rollback cleanup failed or is unknown");
        status.finalization_outcome = cleanup_ok
            ? compensation == Saga::CompensationOutcome::Complete
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::RolledBackCompensationPending
            : FinalizationOutcome::CleanupFailedOrUnknown;
        if (cleanup_ok) {
            confirmed_storage_outcome_ = FinalizationOutcome::RolledBack;
            record_publication_state_ = RecordPublicationState::AwaitingAttempt;
        }
        return status;
    }

    const auto ddl_generation = db_.get("idxddl:generation");
    if (!ddl_generation) {
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        auto status = Status::Error(
            cleanup_ok
                ? "commit: DDL fence read failed; rollback confirmed: " +
                      ddl_generation.error().message()
                : "commit: DDL fence read failed and rollback outcome is unknown: " +
                      ddl_generation.error().message());
        status.finalization_outcome =
            cleanup_ok
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::CleanupFailedOrUnknown;
        return status;
    }
    bool ddl_matches = true;
    if (ddl_generation.value()) {
        try {
            const std::string raw(
                ddl_generation.value()->begin(),
                ddl_generation.value()->end());
            ddl_matches =
                std::stoull(raw) == ddl_generation_snapshot_;
        } catch (...) {
            ddl_matches = false;
        }
    } else {
        ddl_matches = ddl_generation_snapshot_ == 0;
    }
    if (!ddl_matches) {
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        const auto compensation = saga_->compensate();
        auto status = Status::Error(
            cleanup_ok
                ? "commit: DDL generation changed; rollback confirmed"
                : "commit: DDL generation changed; rollback outcome is unknown");
        status.finalization_outcome =
            cleanup_ok
                ? compensation == Saga::CompensationOutcome::Complete
                    ? FinalizationOutcome::RolledBack
                    : FinalizationOutcome::RolledBackCompensationPending
                : FinalizationOutcome::CleanupFailedOrUnknown;
        if (cleanup_ok) {
            mvcc_txn_.reset();
            if (lock_manager_) {
                lock_manager_->releasePredicateLocks(id_);
            }
            confirmed_storage_outcome_ =
                FinalizationOutcome::RolledBack;
            record_publication_state_ =
                RecordPublicationState::AwaitingAttempt;
        }
        return status;
    }

    if (entity_wal_outbox_required_ &&
        entity_mutation_count_ != entity_wal_outbox_count_) {
        rollback_cleanup_pending_ = true;
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        const auto compensation = saga_->compensate();
        if (cleanup_ok) {
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
                lock_manager_->releasePredicateLocks(id_);
            }
        }
        auto status = Status::Error(
            cleanup_ok
                ? "commit: canonical entity WAL outbox coverage mismatch; "
                  "rollback confirmed"
                : "commit: canonical entity WAL outbox coverage mismatch; "
                  "rollback cleanup failed or is unknown");
        status.message += " (entity mutations=" +
            std::to_string(entity_mutation_count_) +
            ", staged outbox records=" +
            std::to_string(entity_wal_outbox_count_) + ")";
        status.finalization_outcome = cleanup_ok
            ? compensation == Saga::CompensationOutcome::Complete
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::RolledBackCompensationPending
            : FinalizationOutcome::CleanupFailedOrUnknown;
        if (cleanup_ok) {
            confirmed_storage_outcome_ = FinalizationOutcome::RolledBack;
            record_publication_state_ =
                RecordPublicationState::AwaitingAttempt;
        }
        return status;
    }
    if (entity_wal_outbox_required_ &&
        graph_mutation_count_ != graph_wal_outbox_count_) {
        rollback_cleanup_pending_ = true;
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        const auto compensation = saga_->compensate();
        if (cleanup_ok) {
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
                lock_manager_->releasePredicateLocks(id_);
            }
        }
        auto status = Status::Error(
            cleanup_ok
                ? "commit: canonical graph WAL outbox coverage mismatch; "
                  "rollback confirmed"
                : "commit: canonical graph WAL outbox coverage mismatch; "
                  "rollback cleanup failed or is unknown");
        status.message += " (graph mutations=" +
            std::to_string(graph_mutation_count_) +
            ", staged outbox records=" +
            std::to_string(graph_wal_outbox_count_) + ")";
        status.finalization_outcome = cleanup_ok
            ? compensation == Saga::CompensationOutcome::Complete
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::RolledBackCompensationPending
            : FinalizationOutcome::CleanupFailedOrUnknown;
        if (cleanup_ok) {
            confirmed_storage_outcome_ = FinalizationOutcome::RolledBack;
            record_publication_state_ =
                RecordPublicationState::AwaitingAttempt;
        }
        return status;
    }

    const auto pending_cdc_count = pending_outbox_records_.size();
    if (pending_cdc_count !=
        entity_mutation_count_ + graph_mutation_count_) {
        rollback_cleanup_pending_ = true;
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        const auto compensation = saga_->compensate();
        if (cleanup_ok) {
            pending_outbox_records_.clear();
            savepoints_.clear();
            clearSavepointRetryOperation();
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
                lock_manager_->releasePredicateLocks(id_);
            }
            confirmed_storage_outcome_ = FinalizationOutcome::RolledBack;
            record_publication_state_ = RecordPublicationState::AwaitingAttempt;
        }
        auto status = Status::Error(
            cleanup_ok
                ? "commit: canonical CDC outbox coverage mismatch; rollback confirmed"
                : "commit: canonical CDC outbox coverage mismatch; rollback cleanup failed or is unknown");
        status.message += " (entity mutations=" +
            std::to_string(entity_mutation_count_) +
            ", graph mutations=" +
            std::to_string(graph_mutation_count_) +
            ", CDC outbox records=" +
            std::to_string(pending_cdc_count) + ")";
        status.finalization_outcome = cleanup_ok
            ? compensation == Saga::CompensationOutcome::Complete
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::RolledBackCompensationPending
            : FinalizationOutcome::CleanupFailedOrUnknown;
        return status;
    }

    // Read-only fast path: release the snapshot without writing to the WAL.
    // Both entity-index bookkeeping and graph mutations must be absent before
    // an empty transaction can release its snapshot without committing.
    if (read_only_ ||
        (write_set_.empty() && graph_mutation_count_ == 0)) {
        THEMIS_DEBUG(
            "Transaction {} has no staged writes — skipping WAL commit (duration: {} ms)",
            id_, getDurationMs());
        rollback_cleanup_pending_ = true;
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus(); // releases the RocksDB snapshot; no data is written
        if (!cleanup_ok) {
            auto status = Status::Error(
                "commit: read-only snapshot cleanup failed or is unknown");
            status.finalization_outcome = FinalizationOutcome::CleanupFailedOrUnknown;
            return status;
        }
        rollback_cleanup_pending_ = false;
        mvcc_txn_.reset();
        if (lock_manager_) {
          lock_manager_->releasePredicateLocks(id_);
        }
        auto status = Status::OK();
        status.finalization_outcome = FinalizationOutcome::Committed;
        confirmed_storage_outcome_ = FinalizationOutcome::Committed;
        record_publication_state_ = RecordPublicationState::AwaitingAttempt;
        return status;
    }

    // DDL fencing applies only when this transaction staged writes. A rejected
    // write may leave an otherwise empty transaction valid for finalization.
    if (!write_set_.empty()) {
        const auto ddl_generation = db_.get("idxddl:generation");
        if (!ddl_generation) {
            rollback_cleanup_pending_ = true;
            const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
                !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
                mvcc_txn_->rollbackWithStatus();
            if (cleanup_ok) {
                pending_outbox_records_.clear();
                savepoints_.clear();
                clearSavepointRetryOperation();
                rollback_cleanup_pending_ = false;
                mvcc_txn_.reset();
            }
            auto status = Status::Error(
                "commit: DDL fence read failed: " +
                ddl_generation.error().message());
            status.finalization_outcome = cleanup_ok
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::CleanupFailedOrUnknown;
            return status;
        }
        if (ddl_generation.value()) {
            try {
                const uint64_t current =
                    std::stoull(std::string(
                        ddl_generation.value()->begin(),
                        ddl_generation.value()->end()));
                if (current != ddl_generation_snapshot_) {
                    rollback_cleanup_pending_ = true;
                    const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
                        !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
                        mvcc_txn_->rollbackWithStatus();
                    if (cleanup_ok) {
                        pending_outbox_records_.clear();
                        rollback_cleanup_pending_ = false;
                        mvcc_txn_.reset();
                        if (lock_manager_) {
                            lock_manager_->releasePredicateLocks(id_);
                        }
                    }
                    auto status = Status::Error(
                        "commit: DDL fence blocks stale snapshot (snapshot=" +
                        std::to_string(ddl_generation_snapshot_) +
                        ", current=" + std::to_string(current) + ")");
                    status.finalization_outcome = cleanup_ok
                        ? FinalizationOutcome::RolledBack
                        : FinalizationOutcome::CleanupFailedOrUnknown;
                    return status;
                }
            } catch (...) {
                rollback_cleanup_pending_ = true;
                const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
                    !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
                    mvcc_txn_->rollbackWithStatus();
                if (cleanup_ok) {
                    pending_outbox_records_.clear();
                    rollback_cleanup_pending_ = false;
                    mvcc_txn_.reset();
                }
                auto status = Status::Error("commit: malformed DDL generation fence");
                status.finalization_outcome = cleanup_ok
                    ? FinalizationOutcome::RolledBack
                    : FinalizationOutcome::CleanupFailedOrUnknown;
                return status;
            }
        } else if (ddl_generation_snapshot_ != 0) {
            rollback_cleanup_pending_ = true;
            const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
                !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
                mvcc_txn_->rollbackWithStatus();
            if (cleanup_ok) {
                pending_outbox_records_.clear();
                rollback_cleanup_pending_ = false;
                mvcc_txn_.reset();
            }
            auto status = Status::Error("commit: DDL fence blocks stale snapshot");
            status.finalization_outcome = cleanup_ok
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::CleanupFailedOrUnknown;
            return status;
        }
    }

    bool prepare_failed = false;
#ifdef THEMIS_TEST_BUILD
    prepare_failed = consumeTestStorageFault(TestStorageFault::Prepare);
#endif
    if (prepare_failed) {
        rollback_cleanup_pending_ = true;
        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        const auto compensation = saga_->compensate();
        if (cleanup_ok) {
            pending_outbox_records_.clear();
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
                lock_manager_->releasePredicateLocks(id_);
            }
            confirmed_storage_outcome_ = FinalizationOutcome::RolledBack;
            record_publication_state_ = RecordPublicationState::AwaitingAttempt;
        }
        auto status = Status::Error(cleanup_ok
            ? "commit: finalization preparation failed; rollback confirmed"
            : "commit: finalization preparation and rollback cleanup failed or are unknown");
        status.finalization_outcome = cleanup_ok
            ? compensation == Saga::CompensationOutcome::Complete
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::RolledBackCompensationPending
            : FinalizationOutcome::CleanupFailedOrUnknown;
        return status;
    }

    if (!pending_outbox_records_.empty()) {
        try {
            cdc::OutboxWriter outbox_writer(db_.getRawDB());
            const uint64_t first_sequence = outbox_sequence_allocator_
                ? outbox_sequence_allocator_->reserve(
                    db_, pending_outbox_records_.size())
                : outbox_writer.reserveSequenceRange(
                    pending_outbox_records_.size());
            for (size_t i = 0; i < pending_outbox_records_.size(); ++i) {
                outbox_writer.writeReservedToOutbox(
                    *mvcc_txn_, pending_outbox_records_[i],
                    first_sequence + static_cast<uint64_t>(i));
            }
        } catch (const std::exception& e) {
            rollback_cleanup_pending_ = true;
            const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
                !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
                mvcc_txn_->rollbackWithStatus();
            if (cleanup_ok) {
                pending_outbox_records_.clear();
                rollback_cleanup_pending_ = false;
                mvcc_txn_.reset();
            }
            auto status = Status::Error(
                "commit: outbox reservation or staging failed: " +
                std::string(e.what()));
            status.finalization_outcome = cleanup_ok
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::CleanupFailedOrUnknown;
            return status;
        }
    }

    THEMIS_DEBUG("Committing MVCC transaction {} with {} SAGA steps (duration: {} ms)", 
                id_, saga_->stepCount(), getDurationMs());
    
    bool commit_injected_failure = false;
#ifdef THEMIS_TEST_BUILD
    commit_injected_failure =
        consumeTestStorageFault(TestStorageFault::Commit);
#endif
    if (commit_injected_failure || !mvcc_txn_->commit()) {
        // A false commit result is not, by itself, evidence of a conflict or
        // proof that the commit did not persist.
        THEMIS_ERROR(
            "Transaction {} commit did not return confirmed success; "
            "outcome unresolved, attempting cleanup", id_);
        // A failed Commit() is not sufficient evidence that the commit did not
        // persist. Preserve the indeterminate decision independently from the
        // retryable storage-cleanup state.
        commit_outcome_unknown_ = true;
        rollback_cleanup_pending_ = true;

        // Determine the conflict type from the underlying RocksDB failure reason.
        auto failure_type = mvcc_txn_->getLastCommitFailureType();
        std::string conflict_type = {};
        switch (failure_type) {
            case RocksDBWrapper::TransactionWrapper::CommitFailureType::Busy:
                conflict_type = "busy"; break;
            case RocksDBWrapper::TransactionWrapper::CommitFailureType::TimedOut:
                conflict_type = "timeout"; break;
            case RocksDBWrapper::TransactionWrapper::CommitFailureType::TryAgain:
                conflict_type = "try_again"; break;
            default:
                conflict_type = "commit_error"; break;
        }
        // Build and persist ConflictRecord(s) if a ConflictManager is available.
        std::vector<std::string> conflict_record_ids;
        std::vector<std::string> conflict_keys;
        std::string conflict_set_id = {};
        if (conflict_mgr_ && !our_values_.empty()) {
            for (const auto& [key, ours] : our_values_) {
                conflict_keys.push_back(key);
                ConflictRecord crec;
                crec.base_key    = key;
                crec.txn_id      = id_;
                crec.type        = conflict_type;
                // base = snapshot value at txn start (captured once per key)
                auto base_it = base_values_.find(key);
                crec.base_value  = (base_it != base_values_.end()) ? base_it->second : std::vector<uint8_t>{};
                crec.ours_value  = ours;
                // theirs = current committed value after conflict
                auto theirs_raw = db_.get(key);
                if (!theirs_raw) {
                    THEMIS_ERROR(
                        "Conflict diagnostic read failed for {}: {}",
                        key, theirs_raw.error().message());
                    continue;
                }
                if (theirs_raw.value()) {
                    crec.theirs_value = std::move(*theirs_raw.value());
                }
                auto conflict_result = conflict_mgr_->storeConflict(crec);
                if (conflict_result) {
                    conflict_record_ids.push_back(
                        std::move(conflict_result.value()));
                }
            }

            // Persist a ConflictSet grouping all per-key ConflictRecords.
            ConflictSet cset;
            cset.txn_id              = id_;
            cset.conflict_record_ids = conflict_record_ids;
            cset.affected_keys       = conflict_keys;
            if (!conflict_record_ids.empty()) {
                auto conflict_set_result =
                    conflict_mgr_->storeConflictSet(cset);
                if (conflict_set_result) {
                    conflict_set_id =
                        std::move(conflict_set_result.value());
                }
            }
        }

        const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
            mvcc_txn_->rollbackWithStatus();
        if (cleanup_ok) {
            pending_outbox_records_.clear();
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
              lock_manager_->releasePredicateLocks(id_);
            }
        }
        if (!conflict_set_id.empty()) {
            auto status = Status::Conflict(
                "commit: outcome unresolved; cleanup and conflict diagnostics recorded",
                conflict_set_id,
                std::move(conflict_keys)
            );
            status.message += cleanup_ok
                ? "; rollback cleanup confirmed, commit outcome is not established"
                : "; rollback cleanup failed or is unknown";
            status.finalization_outcome =
                FinalizationOutcome::CleanupFailedOrUnknown;
            return status;
        }
        auto status = Status::Error(cleanup_ok
            ? "commit: commit outcome unknown; rollback cleanup confirmed"
            : "commit: commit outcome and rollback cleanup are unknown");
        status.finalization_outcome =
            FinalizationOutcome::CleanupFailedOrUnknown;
        return status;
    }
    
    // Success - clear SAGA (no compensation needed)
    saga_->clear();
    pending_outbox_records_.clear();
    // Completed sessions remain queryable, but must not retain RocksDB's
    // operation guard and block database shutdown.
    mvcc_txn_.reset();
    if (lock_manager_) {
      lock_manager_->releasePredicateLocks(id_);
    }
    THEMIS_DEBUG("Transaction {} committed successfully (MVCC)", id_);
    auto status = Status::OK();
    status.finalization_outcome = FinalizationOutcome::Committed;
    confirmed_storage_outcome_ = FinalizationOutcome::Committed;
    record_publication_state_ = RecordPublicationState::AwaitingAttempt;
    return status;
}

/**
 * @brief Rollback.
 * @details Calls: compare_exchange_strong(), THEMIS_WARN(), captureDuration(), THEMIS_DEBUG(), stepCount(), isActive(), compensate(), releasePredicateLocks().
 */
void TransactionManager::Transaction::rollback() {
    (void)rollbackOutcome();
}

TransactionManager::RollbackOutcome
TransactionManager::Transaction::rollbackOutcome() {
    if (owner_lifetime_) {
        auto owner_call = owner_lifetime_->acquireCall();
        if (auto* owner = owner_call.get()) {
            return owner->rollbackTransactionOutcome(id_);
        }
        std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
        if (commit_outcome_unknown_) {
            return RollbackOutcome::CommitOutcomeUnknown;
        }
        if (rollback_cleanup_pending_) {
            return RollbackOutcome::CleanupFailedOrUnknown;
        }
        return RollbackOutcome::CompetingDecision;
    }
    return rollbackOwned();
}

TransactionManager::RollbackOutcome
TransactionManager::Transaction::rollbackOwned() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (commit_outcome_unknown_) {
        // Cleanup is retryable, but the successful return from RocksDB
        // Rollback() cannot resolve whether the preceding Commit() persisted.
        // Never convert this state into a terminal rollback or publish it.
        if (rollback_cleanup_pending_) {
            if (!mvcc_txn_) {
                return RollbackOutcome::CleanupFailedOrUnknown;
            }
            const bool cleanup_ok =
#ifdef THEMIS_TEST_BUILD
                !consumeTestStorageFault(TestStorageFault::Rollback) &&
#endif
                mvcc_txn_->rollbackWithStatus();
            if (!cleanup_ok) {
                return RollbackOutcome::CleanupFailedOrUnknown;
            }
            pending_outbox_records_.clear();
            rollback_cleanup_pending_ = false;
            mvcc_txn_.reset();
            if (lock_manager_) {
                lock_manager_->releasePredicateLocks(id_);
            }
        }
        return RollbackOutcome::CommitOutcomeUnknown;
    }

    // A rollback decision remains retryable until RocksDB confirms cleanup.
    // The finished flag still prevents a later commit from superseding it.
    bool expected = false;
    if (!finished_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        if (terminal_decision_ == TerminalDecision::Rollback &&
            confirmed_storage_outcome_ == FinalizationOutcome::RolledBack) {
            return saga_->isFullyCompensated()
                ? RollbackOutcome::RolledBack
                : saga_->compensate() == Saga::CompensationOutcome::Complete
                    ? RollbackOutcome::RolledBack
                    : RollbackOutcome::RolledBackCompensationPending;
        }
        if (!rollback_cleanup_pending_) {
            THEMIS_WARN("Transaction {} already finished, rollback skipped", id_);
            return RollbackOutcome::CompetingDecision;
        }
    } else {
        terminal_decision_ = TerminalDecision::Rollback;
        rollback_cleanup_pending_ = true;
        captureDuration();
    }

    THEMIS_DEBUG("Rolling back MVCC transaction {} with {} SAGA steps", id_, saga_->stepCount());
    
    bool cleanup_ok = false;
    if (mvcc_txn_) {
#ifdef THEMIS_TEST_BUILD
        cleanup_ok =
            !consumeTestStorageFault(TestStorageFault::Rollback) &&
            mvcc_txn_->rollbackWithStatus();
#else
        cleanup_ok = mvcc_txn_->rollbackWithStatus();
#endif
    }
    
    const auto compensation = saga_->compensate();
    
    if (cleanup_ok) {
        pending_outbox_records_.clear();
        savepoints_.clear();
        clearSavepointRetryOperation();
        rollback_cleanup_pending_ = false;
        mvcc_txn_.reset();
        if (lock_manager_) {
          lock_manager_->releasePredicateLocks(id_);
        }
        THEMIS_INFO("Transaction {} rolled back, {} steps compensated",
                    id_, saga_->compensatedCount());
        confirmed_storage_outcome_ = FinalizationOutcome::RolledBack;
        record_publication_state_ = RecordPublicationState::AwaitingAttempt;
        return compensation == Saga::CompensationOutcome::Complete
            ? RollbackOutcome::RolledBack
            : RollbackOutcome::RolledBackCompensationPending;
    }
    THEMIS_ERROR("Transaction {} rollback cleanup failed or is unknown", id_);
    return RollbackOutcome::CleanupFailedOrUnknown;
}

bool TransactionManager::Transaction::beginSavepointRetryOperation(
    SavepointRetryOperation operation, std::string_view name) {
    const bool matches = savepoint_retry_.operation == operation &&
        (operation != SavepointRetryOperation::RollbackNamed &&
         operation != SavepointRetryOperation::ReleaseNamed ||
         savepoint_retry_.name == name);
    if (savepoint_retry_.operation != SavepointRetryOperation::None &&
        !matches) {
        return false;
    }
    savepoint_retry_.operation = operation;
    savepoint_retry_.name.assign(name);
    return true;
}

void TransactionManager::Transaction::clearSavepointRetryOperation() {
    savepoint_retry_.operation = SavepointRetryOperation::None;
    savepoint_retry_.name.clear();
}

/**
 * @brief Set Save Point.
 * @return Return value.
 * @details Calls: load(), Status::Error(), isActive(), Status::OK().
 */
TransactionManager::Status TransactionManager::Transaction::setSavePoint() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("setSavePoint: transaction already finished");
    }
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("setSavePoint: no active transaction");
    }
    if (savepoint_retry_.operation != SavepointRetryOperation::None) {
        return Status::Error(
            "setSavePoint: failed savepoint storage operation must be retried");
    }
    SavepointEntry savepoint;
    savepoint.write_set_size = write_set_.size();
    savepoint.pending_outbox_size = pending_outbox_records_.size();
    savepoint.entity_mutation_count = entity_mutation_count_;
    savepoint.entity_wal_outbox_count = entity_wal_outbox_count_;
    savepoint.entity_wal_mutations = entity_wal_mutations_;
    savepoint.graph_mutation_count = graph_mutation_count_;
    savepoint.graph_wal_outbox_count = graph_wal_outbox_count_;
    savepoint.graph_wal_mutations = graph_wal_mutations_;
    savepoints_.reserve(savepoints_.size() + 1);
    mvcc_txn_->setSavePoint();
    savepoints_.push_back(std::move(savepoint));
    return Status::OK();
}

void TransactionManager::Transaction::captureSavepointEntityState(
    const std::string& key) {
    for (auto& savepoint : savepoints_) {
        if (savepoint.entity_values.contains(key)) {
            continue;
        }

        SavepointEntityState state;
        if (const auto it = base_values_.find(key); it != base_values_.end()) {
            state.base_value = it->second;
        }
        if (const auto it = our_values_.find(key); it != our_values_.end()) {
            state.our_value = it->second;
        }
        savepoint.entity_values.emplace(key, std::move(state));
    }
}

bool TransactionManager::Transaction::restoreSavepointBookkeeping(
    SavepointEntry& savepoint) {
    if (write_set_.size() < savepoint.write_set_size) {
        return false;
    }
    if (pending_outbox_records_.size() < savepoint.pending_outbox_size) {
        return false;
    }
    if (entity_mutation_count_ < savepoint.entity_mutation_count ||
        entity_wal_outbox_count_ < savepoint.entity_wal_outbox_count ||
        graph_mutation_count_ < savepoint.graph_mutation_count ||
        graph_wal_outbox_count_ < savepoint.graph_wal_outbox_count) {
        return false;
    }
    for (const auto& [key, state] : savepoint.entity_values) {
        if ((state.base_value && base_values_.find(key) == base_values_.end()) ||
            (state.our_value && our_values_.find(key) == our_values_.end())) {
            return false;
        }
    }

    for (auto& [key, state] : savepoint.entity_values) {
        if (state.base_value) {
            base_values_.find(key)->second = std::move(*state.base_value);
        } else {
            base_values_.erase(key);
        }
        if (state.our_value) {
            our_values_.find(key)->second = std::move(*state.our_value);
        } else {
            our_values_.erase(key);
        }
    }
    write_set_.resize(savepoint.write_set_size);
    pending_outbox_records_.resize(savepoint.pending_outbox_size);
    entity_mutation_count_ = savepoint.entity_mutation_count;
    entity_wal_outbox_count_ = savepoint.entity_wal_outbox_count;
    entity_wal_mutations_ = std::move(savepoint.entity_wal_mutations);
    graph_mutation_count_ = savepoint.graph_mutation_count;
    graph_wal_outbox_count_ = savepoint.graph_wal_outbox_count;
    graph_wal_mutations_ = std::move(savepoint.graph_wal_mutations);
    return true;
}

/**
 * @brief Rollback To Save Point.
 * @return Return value.
 * @details Calls: load(), Status::Error(), isActive(), Status::OK().
 */
TransactionManager::Status TransactionManager::Transaction::rollbackToSavePoint() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("rollbackToSavePoint: transaction already finished");
    }
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("rollbackToSavePoint: no active transaction");
    }
    if (savepoints_.empty()) {
        return Status::Error("rollbackToSavePoint: no savepoint to roll back to");
    }
    if (!beginSavepointRetryOperation(
            SavepointRetryOperation::RollbackTop)) {
        return Status::Error(
            "rollbackToSavePoint: a different savepoint storage retry is pending");
    }
#ifdef THEMIS_TEST_BUILD
    if (consumeTestStorageFault(TestStorageFault::SavepointRollback)) {
        return Status::Error(
            "rollbackToSavePoint: storage rollback failed; retry is required");
    }
#endif
    if (!mvcc_txn_->rollbackToSavePoint()) {
        return Status::Error("rollbackToSavePoint: no savepoint to roll back to");
    }
    const bool bookkeeping_restored =
        restoreSavepointBookkeeping(savepoints_.back());
    savepoints_.pop_back();
    clearSavepointRetryOperation();
    if (!bookkeeping_restored) {
        return Status::Error(
            "rollbackToSavePoint: storage rolled back but transaction bookkeeping was inconsistent");
    }
    return Status::OK();
}

/**
 * @brief Pop Save Point.
 * @return Return value.
 * @details Calls: load(), Status::Error(), isActive(), Status::OK().
 */
TransactionManager::Status TransactionManager::Transaction::popSavePoint() {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("popSavePoint: transaction already finished");
    }
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("popSavePoint: no active transaction");
    }
    if (savepoints_.empty()) {
        return Status::Error("popSavePoint: no tracked savepoint to pop");
    }
    if (!beginSavepointRetryOperation(SavepointRetryOperation::PopTop)) {
        return Status::Error(
            "popSavePoint: a different savepoint storage retry is pending");
    }
#ifdef THEMIS_TEST_BUILD
    if (consumeTestStorageFault(TestStorageFault::SavepointPop)) {
        return Status::Error(
            "popSavePoint: storage release failed; retry is required");
    }
#endif
    if (!mvcc_txn_->popSavePoint()) {
        return Status::Error("popSavePoint: no savepoint to pop");
    }
    savepoints_.pop_back();
    clearSavepointRetryOperation();
    return Status::OK();
}

/**
 * @brief Create Savepoint.
 * @param[in] name Input parameter.
 * @return Return value.
 * @details Calls: load(), Status::Error(), isActive(), empty(), sname(), reserve(), size(), setSavePoint().
 */
TransactionManager::Status TransactionManager::Transaction::createSavepoint(std::string_view name) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("createSavepoint: transaction already finished");
    }
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("createSavepoint: no active transaction");
    }
    if (name.empty()) {
        return Status::Error("createSavepoint: savepoint name must not be empty");
    }
    if (savepoint_retry_.operation != SavepointRetryOperation::None) {
        return Status::Error(
            "createSavepoint: failed savepoint storage operation must be retried");
    }
    std::string sname(name);
    for (const auto& e : savepoints_) {
        if (!e.name.empty() && e.name == sname) {
            return Status::Error("createSavepoint: savepoint '" + sname + "' already exists");
        }
    }
    SavepointEntry savepoint;
    savepoint.name = std::move(sname);
    savepoint.write_set_size = write_set_.size();
    savepoint.pending_outbox_size = pending_outbox_records_.size();
    savepoint.entity_mutation_count = entity_mutation_count_;
    savepoint.entity_wal_outbox_count = entity_wal_outbox_count_;
    savepoint.entity_wal_mutations = entity_wal_mutations_;
    savepoint.graph_mutation_count = graph_mutation_count_;
    savepoint.graph_wal_outbox_count = graph_wal_outbox_count_;
    savepoint.graph_wal_mutations = graph_wal_mutations_;
    savepoints_.reserve(savepoints_.size() + 1);
    mvcc_txn_->setSavePoint();
    savepoints_.push_back(std::move(savepoint));
    return Status::OK();
}

/**
 * @brief Rollback To Savepoint.
 * @param[in] name Input parameter.
 * @return Return value.
 * @details Calls: load(), Status::Error(), isActive(), sname(), std::find_if(), begin(), end(), popSavePoint().
 */
TransactionManager::Status TransactionManager::Transaction::rollbackToSavepoint(std::string_view name) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("rollbackToSavepoint: transaction already finished");
    }
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("rollbackToSavepoint: no active transaction");
    }
    if (name.empty()) {
        return Status::Error("rollbackToSavepoint: savepoint name must not be empty");
    }
    std::string sname(name);
    auto it = std::find_if(savepoints_.begin(), savepoints_.end(),
                           [&sname](const SavepointEntry& e) {
                               return !e.name.empty() && e.name == sname;
                           });
    if (it == savepoints_.end()) {
        return Status::Error("rollbackToSavepoint: no savepoint named '" + sname + "'");
    }
    if (!beginSavepointRetryOperation(
            SavepointRetryOperation::RollbackNamed, sname)) {
        return Status::Error(
            "rollbackToSavepoint: a different savepoint storage retry is pending");
    }
    const size_t target_index =
        static_cast<size_t>(std::distance(savepoints_.begin(), it));
    while (savepoints_.size() > target_index + 1) {
#ifdef THEMIS_TEST_BUILD
        if (consumeTestStorageFault(TestStorageFault::SavepointPop)) {
            return Status::Error(
                "rollbackToSavepoint: failed to remove a newer savepoint before '" +
                sname + "'; retry is required");
        }
#endif
        if (!mvcc_txn_->popSavePoint()) {
            return Status::Error(
                "rollbackToSavepoint: failed to remove a newer savepoint before '" +
                sname + "'");
        }
        savepoints_.pop_back();
    }
#ifdef THEMIS_TEST_BUILD
    if (consumeTestStorageFault(TestStorageFault::SavepointRollback)) {
        return Status::Error(
            "rollbackToSavepoint: rollback failed for '" + sname +
            "'; retry is required");
    }
#endif
    if (!mvcc_txn_->rollbackToSavePoint()) {
        return Status::Error("rollbackToSavepoint: rollback failed for '" + sname + "'");
    }
    const bool bookkeeping_restored =
        restoreSavepointBookkeeping(savepoints_.back());
    savepoints_.pop_back();
    clearSavepointRetryOperation();
    if (!bookkeeping_restored) {
        return Status::Error(
            "rollbackToSavepoint: storage rolled back but transaction bookkeeping was inconsistent for '" +
            sname + "'");
    }
    return Status::OK();
}

/**
 * @brief Release Savepoint.
 * @param[in] name Input parameter.
 * @return Return value.
 * @details Calls: load(), Status::Error(), isActive(), sname(), std::find_if(), begin(), end(), popSavePoint().
 */
TransactionManager::Status TransactionManager::Transaction::releaseSavepoint(std::string_view name) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    if (finished_.load(std::memory_order_acquire)) {
        return Status::Error("releaseSavepoint: transaction already finished");
    }
    if (!mvcc_txn_ || !mvcc_txn_->isActive()) {
        return Status::Error("releaseSavepoint: no active transaction");
    }
    if (name.empty()) {
        return Status::Error("releaseSavepoint: savepoint name must not be empty");
    }
    std::string sname(name);
    auto it = std::find_if(savepoints_.begin(), savepoints_.end(),
                           [&sname](const SavepointEntry& e) {
                               return !e.name.empty() && e.name == sname;
                           });
    if (it == savepoints_.end()) {
        return Status::Error("releaseSavepoint: no savepoint named '" + sname + "'");
    }
    if (!beginSavepointRetryOperation(
            SavepointRetryOperation::ReleaseNamed, sname)) {
        return Status::Error(
            "releaseSavepoint: a different savepoint storage retry is pending");
    }
    const size_t target_index =
        static_cast<size_t>(std::distance(savepoints_.begin(), it));
    while (savepoints_.size() > target_index) {
#ifdef THEMIS_TEST_BUILD
        if (consumeTestStorageFault(TestStorageFault::SavepointPop)) {
            return Status::Error(
                "releaseSavepoint: storage failed while releasing '" + sname +
                "'; retry is required");
        }
#endif
        if (!mvcc_txn_->popSavePoint()) {
            return Status::Error(
                "releaseSavepoint: storage failed while releasing '" + sname + "'");
        }
        savepoints_.pop_back();
    }
    clearSavepointRetryOperation();
    return Status::OK();
}

std::vector<std::string> TransactionManager::Transaction::getSavepoints() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    std::vector<std::string> names = {};

    names.reserve(savepoints_.size());
    for (const auto& e : savepoints_) {
        if (!e.name.empty()) {
            names.push_back(e.name);
        }
    }
    return names;
}

bool TransactionManager::Transaction::hasSavepoint(std::string_view name) const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    /**
     * @brief Sname.
     * @param[in] name Input parameter.
     * @return Return value.
     */
    std::string sname(name);
    if (sname.empty()) {
        return false;
    }
    return std::any_of(savepoints_.begin(), savepoints_.end(),
                       [&sname](const SavepointEntry& e) { return e.name == sname; });
}

// ── Transaction timeout ───────────────────────────────────────────────────────

void TransactionManager::applyDefaultTimeout(Transaction& txn) const {
    uint64_t tms = default_transaction_timeout_ms_.load(std::memory_order_relaxed);
    if (tms > 0) {
        txn.setTimeout(std::chrono::milliseconds(tms));
    }
}

/**
 * @brief Set Default Transaction Timeout.
 * @param[in] timeout Input parameter.
 * @details Calls: count(), store(), THEMIS_INFO().
 */
void TransactionManager::setDefaultTransactionTimeout(std::chrono::milliseconds timeout) {
    // Clamp to 0: a negative duration is treated the same as "no timeout".
    auto ms = timeout.count();
    default_transaction_timeout_ms_.store(ms > 0 ? static_cast<uint64_t>(ms) : 0,
                                          std::memory_order_relaxed);
    THEMIS_INFO("Default transaction timeout set to {} ms", ms > 0 ? ms : 0);
}

std::chrono::milliseconds TransactionManager::getDefaultTransactionTimeout() const {
    return std::chrono::milliseconds(
        default_transaction_timeout_ms_.load(std::memory_order_relaxed));
}

/**
 * @brief Timeout Expired Transactions.
 * @details Calls: lock(), isFinished(), isTimedOut(), push_back(), THEMIS_WARN(), rollbackTransaction(), fetch_add().
 */
void TransactionManager::timeoutExpiredTransactions() {
    // Collect IDs of timed-out transactions while holding the lock (read-only scan),
    // then release the lock before calling rollbackTransaction() to avoid re-entrancy.
    std::vector<TransactionId> expired;
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        for (const auto& [id, txn] : active_transactions_) {
            if (txn && !txn->isFinished() && txn->isTimedOut()) {
                expired.push_back(id);
            }
        }
    }
    for (TransactionId id : expired) {
        THEMIS_WARN("Transaction {} exceeded its timeout — auto-rolling back", id);
        if (rollbackStorageConfirmed(rollbackTransactionOutcome(id))) {
            // Only count transactions that were actually rolled back by the monitor.
            // If the transaction was already completed by user code between the scan
            // and this call, rollbackTransaction returns false and we must not inflate
            // the counter.
            total_timed_out_.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

/**
 * @brief ── Phase 8: Durability & Crash-Recovery ─────────────────────────────────────
 * @param[in] wal_path Path to the wal.
 * @param[in] sync_on_write Input parameter.
 * @details Calls: lock(), THEMIS_INFO().
 */

void TransactionManager::enableCrashRecovery(const std::string& wal_path,
                                              bool sync_on_write) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    crash_recovery_mgr_ = std::make_unique<transaction::CrashRecoveryManager>(
        wal_path, sync_on_write);
    THEMIS_INFO("CrashRecoveryManager enabled (wal_path='{}', sync={})",
                wal_path, sync_on_write);
}

bool TransactionManager::needsCrashRecovery() const {
    if (!crash_recovery_mgr_) {
      return false;
    }
    return crash_recovery_mgr_->needsRecovery();
}

transaction::CrashRecoveryManager::RecoveryResult
TransactionManager::crashRecover() {
    if (!crash_recovery_mgr_) {
        transaction::CrashRecoveryManager::RecoveryResult r;
        r.success = true;
        r.message = "Crash recovery not enabled (call enableCrashRecovery first).";
        return r;
    }
    return crash_recovery_mgr_->recover(db_);
}

/**
 * @brief ── Transaction Explain ───────────────────────────────────────────────────────
 * @param[in] key Input parameter.
 * @param[in] operation Input parameter.
 * @details Calls: push_back(), std::move().
 */

void TransactionManager::Transaction::trackWrite(std::string key, std::string operation) {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    write_set_.push_back({std::move(key), std::move(operation)});
}

/**
 * @brief Isolation Level Name.
 * @param[in] level Input parameter.
 * @return Return value.
 * @details Implements isolationLevelName without additional internal calls.
 */
static std::string isolationLevelName(IsolationLevel level) {
    switch (level) {
    case IsolationLevel::READ_UNCOMMITTED: return "READ_UNCOMMITTED";
    case IsolationLevel::READ_COMMITTED:   return "READ_COMMITTED";
    case IsolationLevel::REPEATABLE_READ:  return "REPEATABLE_READ";
    case IsolationLevel::SERIALIZABLE:     return "SERIALIZABLE";
    default:                               return "UNKNOWN";
    }
}

/**
 * @brief Lock Type Name.
 * @param[in] t Input parameter.
 * @return Return value.
 * @details Implements lockTypeName without additional internal calls.
 */
static std::string lockTypeName(LockType t) {
    switch (t) {
    case LockType::SHARED:           return "SHARED";
    case LockType::EXCLUSIVE:        return "EXCLUSIVE";
    case LockType::INTENT_SHARED:    return "INTENT_SHARED";
    case LockType::INTENT_EXCLUSIVE: return "INTENT_EXCLUSIVE";
    default:                         return "UNKNOWN";
    }
}

TransactionManager::Transaction::ExplainResult
TransactionManager::Transaction::explain() const {
    std::lock_guard<std::recursive_mutex> operation_lock(operation_mutex_);
    ExplainResult result;
    result.txn_id         = id_;
    result.isolation_level = isolationLevelName(isolation_);
    result.duration_ms    = getDurationMs();
    result.is_finished    = finished_.load(std::memory_order_acquire);

    // Collect locks held via LockManager
    if (lock_manager_) {
        for (const auto& [key, lock_type] : lock_manager_->getLocksHeld(id_)) {
            result.locks_held.push_back({key, lockTypeName(lock_type)});
        }
    }

    // Copy the write set (MVCC version chain entries)
    result.write_set = write_set_;

    return result;
}

std::optional<TransactionManager::Transaction::ExplainResult>
TransactionManager::explainTransaction(TransactionId id) const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    auto it = active_transactions_.find(id);
    if (it != active_transactions_.end() && it->second) {
        return it->second->explain();
    }
    auto cit = completed_transactions_.find(id);
    if (cit != completed_transactions_.end() && cit->second) {
        return cit->second->explain();
    }
    return std::nullopt;
}

// ── Time-travel queries ────────────────────────────────────────────────────────

namespace {
/**
 * @brief To Time Travel Record.
 * @param[in] rec Input parameter.
 * @return Return value.
 * @details Implements toTimeTravelRecord without additional internal calls.
 */
TransactionManager::TimeTravelRecord toTimeTravelRecord(const HistoryRecord& rec) {
    TransactionManager::TimeTravelRecord r;
    r.base_key  = rec.base_key;
    r.timestamp = rec.timestamp;
    r.op        = rec.op;
    r.value     = rec.value;
    r.txn_id    = rec.txn_id;
    return r;
}
} // anonymous namespace

Result<std::optional<TransactionManager::TimeTravelRecord>>
TransactionManager::readEntityAtTimestamp(
    std::string_view table,
    std::string_view pk,
    HLCTimestamp ts) const
{
    if (!history_mgr_) {
      return std::optional<TimeTravelRecord>{};
    }
    const std::string live_key =
        std::string("entity:") + std::string(table) + ":" + std::string(pk);
    auto rec = history_mgr_->getAtTimestamp(live_key, ts);
    if (!rec) {
      return tl::unexpected(rec.error());
    }
    if (!rec.value()) {
      return std::optional<TimeTravelRecord>{};
    }
    return std::optional<TimeTravelRecord>{
        toTimeTravelRecord(rec.value().value())};
}

Result<std::optional<TransactionManager::TimeTravelRecord>>
TransactionManager::readEntityAtUnixMs(
    std::string_view table,
    std::string_view pk,
    int64_t unix_ms) const
{
    if (unix_ms < 0) {
      return Err<std::optional<TimeTravelRecord>>(
          errors::ErrorCode::ERR_API_INVALID_REQUEST,
          "Unix timestamp cannot be negative");
    }
    // Build an HLC upper-bound: physical = unix_ms, logical = MAX_LOGICAL.
    // Using MAX_LOGICAL ensures this timestamp is strictly greater than any
    // real HLC timestamp recorded at the same wall-clock millisecond (real
    // logical counters are always < MAX_LOGICAL), so getAtTimestamp() will
    // return the latest entry at or before unix_ms as required.
    HLCTimestamp ts = HLCTimestamp::from(
        static_cast<uint64_t>(unix_ms), HLCTimestamp::MAX_LOGICAL);
    return readEntityAtTimestamp(table, pk, ts);
}

Result<std::optional<TransactionManager::TimeTravelRecord>>
TransactionManager::readEntityAtSnapshot(
    std::string_view table,
    std::string_view pk,
    const std::string& tag_name) const
{
    if (!snapshot_mgr_) {
      return std::optional<TimeTravelRecord>{};
    }
    auto ts_opt = snapshot_mgr_->getTimestampForTag(tag_name);
    if (!ts_opt) {
      return std::optional<TimeTravelRecord>{};
    }
    return readEntityAtUnixMs(table, pk, *ts_opt);
}

Result<std::vector<TransactionManager::TimeTravelRecord>>
TransactionManager::listEntityVersions(
    std::string_view table,
    std::string_view pk) const
{
    if (!history_mgr_) return Ok(std::vector<TimeTravelRecord>{});
    const std::string live_key =
        std::string("entity:") + std::string(table) + ":" + std::string(pk);
    auto records = history_mgr_->listVersions(live_key);
    if (!records) {
        return tl::unexpected(records.error());
    }
    std::vector<TimeTravelRecord> result = {};

    result.reserve(records.value().size());
    for (const auto& rec : records.value()) {
        result.push_back(toTimeTravelRecord(rec));
    }
    return result;
}

/**
 * @brief ── Adaptive Deadlock Prevention (v1.
 * @param[in,out] predictor Input/output parameter.
 * @details 9.0) ──────────────────────────────────── Calls: store().
 */

void TransactionManager::setDeadlockPredictor(DeadlockPredictor* predictor) {
    // Release store so that any writes made to *predictor before this call are
    // visible to threads that subsequently load the pointer with acquire order.
    deadlock_predictor_.store(predictor, std::memory_order_release);
}

DeadlockPredictor* TransactionManager::getDeadlockPredictor() const {
    return deadlock_predictor_.load(std::memory_order_acquire);
}

double TransactionManager::predictDeadlockProbability(
        const std::vector<std::string>& proposed_locks) const
{
    DeadlockPredictor* p = deadlock_predictor_.load(std::memory_order_acquire);
    if (!p || proposed_locks.empty()) {
        return 0.0;
    }

    // Build the set of currently active transaction IDs.
    std::set<DeadlockPredictor::TransactionId> active_ids;
    {
        /**
         * @brief Lock.
         * @param[in] sessions_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        for (const auto& [id, _] : active_transactions_) {
            active_ids.insert(id);
        }
    }
    return p->predictDeadlockProbability(proposed_locks, active_ids);
}

std::vector<std::string> TransactionManager::recommendLockOrder(
        const std::vector<std::string>& keys) const
{
    DeadlockPredictor* p = deadlock_predictor_.load(std::memory_order_acquire);
    if (!p) {
        // Fall back to lexicographic order for determinism.
        std::vector<std::string> sorted = keys;
        std::sort(sorted.begin(), sorted.end());
        return sorted;
    }
    return p->recommendLockOrder(keys);
}

std::chrono::milliseconds TransactionManager::recommendTimeout(
        const std::vector<std::string>& keys) const
{
    DeadlockPredictor* p = deadlock_predictor_.load(std::memory_order_acquire);
    if (!p) {
        return std::chrono::milliseconds(
            deadlock_timeout_ms_.load(std::memory_order_relaxed));
    }
    return p->recommendTimeout(keys);
}

/**
 * @brief ── Serializable Snapshot Isolation (SSI) ─────────────────────────────────────
 * @param[in] config Input parameter.
 * @details Calls: lock(), setPredicateLockingEnabled(), setMaxPredicateLocks(), THEMIS_INFO(), count().
 */

void TransactionManager::setSSIConfig(const SSIConfig& config) {
    std::lock_guard<std::mutex> lock(ssi_config_mutex_);
    ssi_config_ = config;
    // Propagate settings to the shared LockManager.
    lock_manager_.setPredicateLockingEnabled(config.enable_predicate_locking);
    lock_manager_.setMaxPredicateLocks(config.enable_predicate_locking
                                       ? config.max_predicate_locks
                                       : 0);
    THEMIS_INFO("SSIConfig updated: enable_predicate_locking={}, max_predicate_locks={}, "
                "conflict_detection_interval={}ms",
                config.enable_predicate_locking,
                config.max_predicate_locks,
                config.conflict_detection_interval.count());
}

TransactionManager::SSIConfig TransactionManager::getSSIConfig() const {
    /**
     * @brief Lock.
     * @param[in] ssi_config_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(ssi_config_mutex_);
    return ssi_config_;
}

std::vector<TransactionManager::SerializationConflict>
TransactionManager::detectConflicts(TransactionId txn_id) const
{
    // Read current config so we can honour enable_predicate_locking.
    SSIConfig cfg;
    {
        /**
         * @brief Cfg Lock.
         * @param[in] ssi_config_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> cfgLock(ssi_config_mutex_);
        cfg = ssi_config_;
    }

    std::vector<SerializationConflict> result;

    if (!cfg.enable_predicate_locking) {
        return result;
    }

    // Fetch the target transaction.
    std::shared_ptr<Transaction> target_txn;
    {
        /**
         * @brief Lock.
         * @param[in] sessions_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        auto it = active_transactions_.find(txn_id);
        if (it == active_transactions_.end()) {
            return result; // transaction not found or already completed
        }
        target_txn = it->second;
    }

    // Only SERIALIZABLE transactions maintain predicate locks.
    if (target_txn->isolation_ != IsolationLevel::SERIALIZABLE) {
        return result;
    }

    // Retrieve all predicate-lock ranges owned by txn_id.
    auto my_ranges = lock_manager_.getPredicateLockRanges(txn_id);
    if (my_ranges.empty()) {
        return result;
    }

    // Collect other active SERIALIZABLE transactions and their predicate ranges.
    std::vector<std::pair<TransactionId,
                          std::vector<std::pair<std::string, std::string>>>>
        others;
    {
        /**
         * @brief Lock.
         * @param[in] sessions_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        for (const auto& [id, txn] : active_transactions_) {
            if (id != txn_id && txn &&
                txn->isolation_ == IsolationLevel::SERIALIZABLE)
            {
                others.emplace_back(id, lock_manager_.getPredicateLockRanges(id));
            }
        }
    }

    // For each of our ranges, check for overlap with every range of every other
    // active SERIALIZABLE transaction.  Overlapping predicate ranges signal a
    // potential read-write conflict: both transactions have read overlapping key
    // sets, so a write by either could violate serializability.
    //
    // Two ranges [s1, e1] and [s2, e2] overlap iff s1 <= e2 && s2 <= e1.
    for (const auto& [s1, e1] : my_ranges) {
        for (const auto& [other_id, other_ranges] : others) {
            for (const auto& [s2, e2] : other_ranges) {
                if (s1 <= e2 && s2 <= e1) {
                    SerializationConflict sc;
                    sc.other_txn_id  = other_id;
                    sc.key           = s1;  // representative key (start of our range)
                    sc.conflict_type = "read-write";
                    sc.message       = "predicate lock [" + s1 + ", " + e1 +
                                       "] held by txn " + std::to_string(txn_id) +
                                       " overlaps with predicate lock [" + s2 + ", " +
                                       e2 + "] held by txn " +
                                       std::to_string(other_id) +
                                       "; serialization failure – transaction must be retried";
                    result.push_back(std::move(sc));
                    // Report one conflict per (our_range, other_txn) pair to
                    // avoid flooding the caller with duplicates.
                    break;
                }
            }
        }
    }

    return result;
}

} // namespace themis
