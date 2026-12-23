/**
 * @file cross_shard_transaction.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// TwoPhaseCommitCoordinator owns new 2PC decisions and their durable recovery.
// TransactionWAL remains the separate lifecycle backend for other protocols.
// Old unresolved TransactionWAL 2PC records require operator resolution; no
// decisions are invented and no WAL formats are merged.
// CrossShardTransactionCoordinator is the multi-protocol facade. Its 2PC
// lifecycle delegates prepare, decision, participant dispatch, and recovery to
// TwoPhaseCommitCoordinator; CrossShard TransactionWAL/snapshots remain for
// non-2PC protocols. Unresolved legacy CrossShard 2PC records fail startup
// rather than being replayed through a second decision authority.
// → Architecture reference: docs/architecture/transaction_coordinators.md

#include "sharding/cross_shard_transaction.h"
#include "sharding/two_phase_commit_coordinator.h"
#include "sharding/raft_two_phase_commit_decision_store.h"
#include "sharding/raft_shard_manager.h"
#include "sharding/detail/two_phase_commit_contract.h"
#include <stdexcept>
#include "sharding/shard_rpc_client.h"
#include "sharding/truetime.h"
#include "sharding/transaction_wal.h"
#include "sharding/transaction_snapshot.h"
#include "utils/thread_join_utils.h"
#include "utils/expected.h"
#include <spdlog/spdlog.h>
#include <algorithm>
#include <iterator>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <thread>
#include <chrono>
#include <filesystem>
#include <limits>
#include <random>

// ── Wave 2-D: Canonical Lock-Hierarchy for CrossShardTransactionCoordinator ──
//
// Three mutexes are used in this translation unit.  They MUST always be
// acquired in the order shown below to prevent deadlock:
//
//   LEVEL 1 — transactions_mutex_  (std::timed_mutex)
//     Guards the main transaction table and coordinator lifecycle state.
//     Any code that needs both L1 and a lower-level mutex must acquire L1
//     first.  Use try_lock_for with LOCK_TIMEOUT_MS when entering from a
//     non-critical path.
//
//   LEVEL 2 — callbacks_mutex_  (std::mutex)
//     Guards registered completion/failure callbacks.
//     May be acquired while L1 is held.  Never hold L2 and then attempt
//     to acquire L1 (would invert the hierarchy).
//     See: failClosedAbortAllParticipants (line ~1724) which explicitly
//     requires that callbacks_mutex_ is NOT held on entry.
//
//   LEVEL 3 — deferred_mutex_  (std::mutex)
//     Guards the deferred-execution queue.
//     MUST NOT be acquired while transactions_mutex_ (L1) is held
//     (enforced by usage pattern: deferred_mutex_ is only accessed from
//     paths that have already released L1).
//     May be acquired while callbacks_mutex_ (L2) is held.
//
// Summary table:
//   Hierarchy  | transactions_mutex_ | callbacks_mutex_ | deferred_mutex_
//   Acquire if | (always first)      | after L1 or solo | after L2 or solo; NEVER under L1
//
// Verification: Wave 2-D / LKO-D1 — grep for mutex acquisition sites and
//   confirm no call site inverts this ordering.
// ─────────────────────────────────────────────────────────────────────────────

namespace themisdb {
namespace sharding {

namespace {
// A phase-two flag is evidence of an actual canonical participant ACK, not
// merely of the facade's terminal state or the selected durable decision.
void applyCanonicalAcknowledgements(
    CrossShardTransaction& txn,
    const std::optional<themis::sharding::CoordinatorTxnRecord>& record) {
    if (!record ||
        (record->state != themis::sharding::CoordinatorTxnState::COMMIT_DECIDED &&
         record->state != themis::sharding::CoordinatorTxnState::ABORT_DECIDED &&
         record->state != themis::sharding::CoordinatorTxnState::COMPLETED)) {
        return;
    }
    for (const auto& shard : record->phase2_acked) {
        const auto participant = txn.participants.find(shard);
        if (participant != txn.participants.end()) {
            if (record->decision_commit) {
                participant->second.committed = true;
            } else {
                participant->second.aborted = true;
            }
        }
    }
}

// Returns one set of nodes per independent deadlock cycle (Tarjan's SCC,
// only components with size > 1 or a self-loop are considered cycles).
std::vector<std::unordered_set<std::string>> collectCycles(
    const std::map<std::string, std::vector<std::string>>& graph
) {
    std::vector<std::unordered_set<std::string>> cycles;
    std::unordered_map<std::string, int> index;
    std::unordered_map<std::string, int> lowlink;
    std::vector<std::string> stack;
    std::unordered_set<std::string> on_stack;
    int next_index = 0;

    std::function<void(const std::string&)> strong_connect =
        [&](const std::string& node) {
        index[node] = next_index;
        lowlink[node] = next_index;
        ++next_index;
        stack.push_back(node);
        on_stack.insert(node);

        auto it = graph.find(node);
        if (it != graph.end()) {
            for (const auto& neighbor : it->second) {
                if (graph.find(neighbor) == graph.end()) {
                    continue;
                }
                if (index.find(neighbor) == index.end()) {
                    strong_connect(neighbor);
                    lowlink[node] = std::min(lowlink[node], lowlink[neighbor]);
                } else if (on_stack.count(neighbor) > 0) {
                    lowlink[node] = std::min(lowlink[node], index[neighbor]);
                }
            }
        }

        if (lowlink[node] != index[node]) {
            return;
        }

        std::vector<std::string> component = {};

        while (!stack.empty()) {
            const auto current = stack.back();
            stack.pop_back();
            on_stack.erase(current);
            component.push_back(current);
            if (current == node) {
                break;
            }
        }

        bool is_cycle_component = component.size() > 1;
        if (!is_cycle_component && !component.empty()) {
            const auto self_it = graph.find(component.front());
            if (self_it != graph.end()) {
                is_cycle_component = std::find(
                    self_it->second.begin(),
                    self_it->second.end(),
                    component.front()) != self_it->second.end();
            }
        }

        if (is_cycle_component) {
            cycles.push_back(
                std::unordered_set<std::string>(component.begin(), component.end()));
        }
    };

    for (const auto& [node, _] : graph) {
        if (index.find(node) == index.end()) {
            strong_connect(node);
        }
    }

    return cycles;
}

std::unordered_set<std::string> collectCycleNodes(
    const std::map<std::string, std::vector<std::string>>& graph
) {
    std::unordered_set<std::string> cycle_nodes = {};

    for (auto& cycle : collectCycles(graph)) {
        cycle_nodes.insert(cycle.begin(), cycle.end());
    }
    return cycle_nodes;
}
}  // namespace

themis::Result<CrossShardWALComposition>
composeCrossShardWAL(
    const themis::sharding::WALManagerSharedConfig& owner_config,
    CrossShardTransactionConfig config,
    std::shared_ptr<ConsensusModule> consensus
) {
    if (!consensus) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires a consensus provider");
    }
    if (!config.enable_persistence) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires enable_persistence=true");
    }
    if (config.shared_wal_owner) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition rejects a preconfigured shared owner");
    }
    if (config.coordinator_id.empty()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires coordinator_id");
    }
    if (config.shared_wal_stream_id.empty() ||
        config.shared_transaction_wal_stream_id.empty()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires coordinator and transaction stream IDs");
    }
    if (config.shared_wal_stream_id ==
        config.shared_transaction_wal_stream_id ||
        (!config.shared_raft_wal_stream_id.empty() &&
         (config.shared_raft_wal_stream_id ==
              config.shared_wal_stream_id ||
          config.shared_raft_wal_stream_id ==
              config.shared_transaction_wal_stream_id))) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard coordinator and transaction stream IDs must differ");
    }
    if (!config.raft_decision_store) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires a Raft decision store");
    }
    if (!config.fencing_token_provider) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires a fencing token provider");
    }
    if (!config.participant_endpoint_resolver) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires a trusted participant endpoint resolver");
    }
    if (config.data_dir.empty() ||
        !std::filesystem::path(config.data_dir).is_absolute()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires an absolute data_dir");
    }
    if (config.transaction_log_path.empty() ||
        !std::filesystem::path(config.transaction_log_path).is_absolute()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires an absolute transaction_log_path");
    }
    if (!owner_config.sync_on_write) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires synchronous shared writes");
    }
    if (owner_config.wal_directory.empty()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires an exclusive owner directory");
    }

    bool coordinator_registered = false;
    bool transaction_registered = false;
    bool raft_registered =
        config.shared_raft_wal_stream_id.empty();
    for (const auto& stream : owner_config.streams) {
        if (stream.stream_id == config.shared_wal_stream_id) {
            coordinator_registered =
                stream.codec_id ==
                    std::string(themis::sharding::kCoordinator2PCSharedWALCodec) &&
                stream.shard_id == config.coordinator_id;
        }
        if (stream.stream_id == config.shared_transaction_wal_stream_id) {
            transaction_registered =
                stream.codec_id ==
                    std::string(themis::sharding::kTransactionSharedWALCodec) &&
                stream.shard_id == config.coordinator_id;
        }
        if (!config.shared_raft_wal_stream_id.empty() &&
            stream.stream_id == config.shared_raft_wal_stream_id) {
            raft_registered =
                stream.codec_id ==
                    std::string(themis::sharding::kRaftSharedWALCodec) &&
                stream.shard_id == config.coordinator_id;
        }
    }
    if (!coordinator_registered || !transaction_registered ||
        !raft_registered) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard owner manifest lacks exact coordinator/transaction codec and shard bindings");
    }

    auto opened = themis::sharding::WALManagerSharedOwner::open(owner_config);
    if (!opened) {
        return themis::Err<CrossShardWALComposition>(
            opened.error().code(),
            "cannot strictly open CrossShard shared WAL owner: " +
                opened.error().message());
    }

    config.shared_wal_owner = *opened;
    return CrossShardWALComposition{
        .wal_owner = *opened,
        .config = std::move(config),
        .consensus = std::move(consensus)};
}

themis::Result<CrossShardWALComposition>
composeCrossShardWAL(
    const themis::sharding::WALManagerSharedConfig& owner_config,
    CrossShardTransactionConfig config,
    std::shared_ptr<ConsensusModule> consensus,
    themisdb::sharding::RaftShardManager& raft_manager,
    const themisdb::sharding::RaftSnapshotManager& snapshot_manager,
    const std::string& raft_shard_id
) {
    if (raft_shard_id.empty()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard WAL composition requires a Raft shard ID");
    }
    if (!config.shared_raft_wal_stream_id.empty()) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard composition cannot bind Raft storage to an already "
            "constructed RaftShardManager; configure its shared owner before initialization");
    }

    try {
        config.raft_decision_store =
            raft_manager.createTwoPhaseCommitDecisionStore(
                raft_shard_id, snapshot_manager);
    } catch (const std::exception& error) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "cannot create CrossShard Raft decision store: " +
                std::string(error.what()));
    }
    if (!config.raft_decision_store) {
        return themis::Err<CrossShardWALComposition>(
            themis::errors::ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "CrossShard Raft decision store creation returned null");
    }

    return composeCrossShardWAL(owner_config, std::move(config),
                                std::move(consensus));
}

CrossShardTransactionCoordinator::CrossShardTransactionCoordinator(
    const CrossShardTransactionConfig& config,
    std::shared_ptr<ConsensusModule> consensus,
    std::shared_ptr<themis::sharding::TrueTime> truetime
)
    : config_(config)
    , consensus_(consensus)
    , truetime_(truetime)
    , ssi_manager_(config.ssi_config)
    , transaction_log_path_(config.transaction_log_path)
    , running_(false)
    , total_transactions_(0)
    , committed_transactions_(0)
    , aborted_transactions_(0)
    , deadlocked_transactions_(0)
{
    // If log path is not absolute, use a safe default
    // CST-4 fix: Reject startup if transaction_log_path_ is not an absolute
    // path.  A /tmp fallback could silently lose transaction logs after a
    // reboot and mask misconfiguration in production.
    if (transaction_log_path_.empty() ||
        !std::filesystem::path(transaction_log_path_).is_absolute()) {
        const std::string msg =
            "CrossShardTransactionCoordinator: transaction_log_path is not "
            "configured with an absolute path (got: '" + transaction_log_path_ +
            "'). Set CrossShardTransactionConfig::transaction_log_path to an "
            "absolute filesystem path before constructing the coordinator.";
        spdlog::error("{}", msg);
        /**
         * @brief Invalid argument.
         * @param[in] msg Input parameter.
         * @return Return value.
         */
        throw std::invalid_argument(msg);
    }

    // Create TrueTime instance if not provided (for MVCC timestamp guarantees)
    if (!truetime_) {
        themis::sharding::TrueTime::Config tt_config;
        tt_config.base_uncertainty_us = 1000;  // 1ms base uncertainty
        truetime_ = std::make_shared<themis::sharding::TrueTime>(tt_config);
        spdlog::info("Created TrueTime instance for MVCC timestamp management");
    }

    themis::sharding::TwoPhaseCommitCoordinator::Config canonical_2pc_config;
    canonical_2pc_config.prepare_timeout = config_.prepare_timeout;
    canonical_2pc_config.commit_timeout = config_.commit_timeout;
    canonical_2pc_config.abort_timeout = config_.abort_timeout;
    canonical_2pc_config.fencing_token_provider = config_.fencing_token_provider;
    if (config_.raft_decision_store) {
        canonical_2pc_config.decision_writer = config_.raft_decision_store->writer();
        canonical_2pc_config.decision_lookup = config_.raft_decision_store->lookup();
    }
    canonical_2pc_config.in_process_response_handler =
        config_.in_process_rpc_response_handler;
    canonical_2pc_config.shared_wal_owner = config_.shared_wal_owner;
    canonical_2pc_config.shared_wal_stream_id = config_.shared_wal_stream_id;
    canonical_2pc_config.commit_timestamp_provider = [this](const std::string& id)
        -> std::optional<int64_t> {
        CrossShardTransaction snapshot;
        {
            std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
            const auto txn = transactions_.find(id);
            if (txn == transactions_.end()) {
                return std::nullopt;
            }
            if (txn->second.commit_timestamp != 0) {
                return txn->second.commit_timestamp;
            }
            snapshot = txn->second;
        }
        const auto timestamp = generateCommitTimestamp(snapshot);
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        auto& txn = transactions_.at(id);
        if (txn.commit_timestamp == 0) {
            txn.commit_timestamp = timestamp;
        }
        return txn.commit_timestamp;
    };
    canonical_2pc_config.participant_endpoint_resolver = [this](const std::string& shard)
        -> std::optional<themis::sharding::ShardRPCClient::Config> {
        if (config_.participant_endpoint_resolver) {
            return config_.participant_endpoint_resolver(shard);
        }
        const auto found = config_.shard_endpoints.find(shard);
        if (found == config_.shard_endpoints.end()) {
            return std::nullopt;
        }
        themis::sharding::ShardRPCClient::Config rpc;
        rpc.endpoint = found->second;
        rpc.shard_id = shard;
        rpc.timeout_ms = static_cast<int>(config_.prepare_timeout.count());
        return rpc;
    };
    if (!config_.shared_wal_owner &&
        config_.enable_persistence && !config_.data_dir.empty()) {
        canonical_2pc_config.wal_directory =
            config_.data_dir + "/2pc-coordinator-wal";
    }
    canonical_2pc_coordinator_ =
        std::make_unique<themis::sharding::TwoPhaseCommitCoordinator>(
            config_.coordinator_id, canonical_2pc_config);
    
    // Phase 2.3.3: Initialize WAL and Snapshot if persistence enabled
    if (config_.enable_persistence) {
        if (config_.data_dir.empty()) {
            throw std::invalid_argument(
                "CrossShardTransactionCoordinator: enable_persistence requires data_dir");
        }
        if (config_.shared_wal_owner &&
            config_.shared_transaction_wal_stream_id.empty()) {
            throw std::invalid_argument(
                "CrossShardTransactionCoordinator: shared transaction persistence "
                "requires shared_transaction_wal_stream_id");
        }
        
        try {
            // Initialize Transaction WAL
            ::sharding::TransactionWALConfig wal_config;
            wal_config.snapshot_directory = config_.data_dir + "/snapshots";
            wal_config.segment_size = 16 * 1024 * 1024;  // 16 MB
            wal_config.snapshot_interval = config_.snapshot_interval;
            wal_config.max_snapshots = config_.max_snapshots;
            wal_config.sync_on_write = true;
            if (config_.shared_wal_owner) {
                wal_config.shared_wal_owner = config_.shared_wal_owner;
                wal_config.shared_wal_stream_id =
                    config_.shared_transaction_wal_stream_id;
                wal_config.shared_wal_shard_id = config_.coordinator_id;
            } else {
                wal_config.wal_directory = config_.data_dir + "/wal";
            }
            
            transaction_wal_ = std::make_unique<TransactionWAL>(wal_config);
            
            // Initialize Snapshot Manager
            snapshot_manager_ = std::make_unique<TransactionSnapshotManager>(
                wal_config.snapshot_directory,
                config_.max_snapshots
            );
            
            spdlog::info("Transaction WAL and Snapshot initialized at: {}", config_.data_dir);
        } catch (const std::exception& e) {
            spdlog::error("Failed to initialize transaction persistence: {}", e.what());
            transaction_wal_.reset();
            snapshot_manager_.reset();
        }
    }
}

CrossShardTransactionCoordinator::~CrossShardTransactionCoordinator() {
    stop();
}

/**
 * @brief Initialize.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::error(), reset(), runRecoveryBackend(), spdlog::info().
 */
bool CrossShardTransactionCoordinator::initialize() {
    if (!consensus_) {
        spdlog::error("Consensus module required for cross-shard transactions");
        return false;
    }

    try {
        static_cast<void>(canonical_2pc_coordinator_->recoverInDoubtTransactions());
        if (!canonical_2pc_coordinator_->getRecoverableTransactions().empty()) {
            spdlog::error(
                "Canonical 2PC coordinator recovery left unresolved transactions; "
                "CrossShard startup remains unavailable");
            return false;
        }
    } catch (const std::exception& e) {
        spdlog::error("Canonical 2PC coordinator recovery failed: {}", e.what());
        return false;
    }
    
    // Phase 2.3.3: Initialize WAL if available
    if (transaction_wal_ && !transaction_wal_->initialize()) {
        spdlog::error("Failed to initialize transaction WAL");
        return false;
    }
    if (config_.enable_persistence && (!transaction_wal_ || !snapshot_manager_)) {
        spdlog::error("Configured transaction persistence is unavailable; startup blocked");
        return false;
    }
    
    if (config_.enable_persistence && !canonical_2pc_coordinator_->isReady()) {
        return false;
    }
    const auto recovery_result = runRecoveryBackend("initialize");
    if (!recovery_result.ok || legacy_two_phase_recovery_blocked_) {
        return false;
    }

    spdlog::info(
        "Cross-shard transaction coordinator initialized "
        "(backend={}, backend_available={}, recovery_ms={}, pending={}, "
        "snapshot_restored={}, wal_replayed={}, stale={}, resume={}, failures={}, in_doubt={})",
        recovery_result.backend,
        recovery_result.backend_available,
        recovery_result.elapsed_ms,
        recovery_result.details.pending_transactions,
        recovery_result.details.snapshot_transactions_restored,
        recovery_result.details.wal_entries_replayed,
        recovery_result.details.stale_transactions_detected,
        recovery_result.details.resume_candidates,
        recovery_result.details.failed_operations,
        recovery_result.details.in_doubt_transactions);
    return true;
}

/**
 * @brief Report Distributed Wait.
 * @param[in] waiting_transaction_id Identifier of the waiting transaction.
 * @param[in] blocking_transaction_id Identifier of the blocking transaction.
 * @param[in] shard_id Identifier of the shard.
 * @details Calls: empty(), lock(), find(), end(), spdlog::error(), insert(), spdlog::trace().
 */
void CrossShardTransactionCoordinator::reportDistributedWait(
    const std::string& waiting_transaction_id,
    const std::string& blocking_transaction_id,
    const std::string& shard_id
) {
    if (waiting_transaction_id.empty() || blocking_transaction_id.empty() ||
        waiting_transaction_id == blocking_transaction_id) {
        return;
    }

    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
    auto waiting_it = transactions_.find(waiting_transaction_id);
    auto blocking_it = transactions_.find(blocking_transaction_id);
    if (waiting_it == transactions_.end() || blocking_it == transactions_.end()) {
        return;
    }

    const auto waiting_state = waiting_it->second.state;
    const auto blocking_state = blocking_it->second.state;
    const bool waiting_live = waiting_state == TransactionState::ACTIVE ||
                              waiting_state == TransactionState::PREPARING;
    const bool blocking_live = blocking_state == TransactionState::ACTIVE ||
                               blocking_state == TransactionState::PREPARING ||
                               blocking_state == TransactionState::PREPARED;
    if (!waiting_live || !blocking_live) {
        return;
    }

    // W2-S06: Consensus validation — validate transaction IDs before recording wait edge
    if (waiting_transaction_id.empty()) {
        spdlog::error("recordDistributedWaitEdge: waiting_transaction_id is empty, rejecting edge");
        return;
    }
    
    if (blocking_transaction_id.empty()) {
        spdlog::error("recordDistributedWaitEdge: blocking_transaction_id is empty, rejecting edge");
        return;
    }
    
    distributed_wait_for_edges_[waiting_transaction_id].insert(blocking_transaction_id);
    spdlog::trace("Recorded distributed wait edge: {} -> {} (shard={})",
                  waiting_transaction_id, blocking_transaction_id, shard_id);
}

/**
 * @brief Clear Distributed Waits.
 * @param[in] transaction_id Identifier of the transaction.
 * @details Calls: lock(), clearDistributedWaitEdgesLocked().
 */
void CrossShardTransactionCoordinator::clearDistributedWaits(
    const std::string& transaction_id
) {
    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
    clearDistributedWaitEdgesLocked(transaction_id);
}

/**
 * @brief Try Start Terminal Decision.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: lock(), insert().
 */
bool CrossShardTransactionCoordinator::tryStartTerminalDecision(
    const std::string& transaction_id
) {
    std::lock_guard<std::mutex> lock(decision_mutex_);
    return terminal_decisions_in_progress_.insert(transaction_id).second;
}

/**
 * @brief Finish Terminal Decision.
 * @param[in] transaction_id Identifier of the transaction.
 * @details Calls: lock(), erase().
 */
void CrossShardTransactionCoordinator::finishTerminalDecision(
    const std::string& transaction_id
) {
    std::lock_guard<std::mutex> lock(decision_mutex_);
    terminal_decisions_in_progress_.erase(transaction_id);
}

/**
 * @brief Start.
 * @return True when the operation succeeds.
 * @details Calls: load(), spdlog::warn(), store(), std::thread(), lk(), spdlog::info().
 */
bool CrossShardTransactionCoordinator::start() {
    if (legacy_two_phase_recovery_blocked_ ||
        (config_.enable_persistence && !canonical_2pc_coordinator_->isReady())) {
        return false;
    }
    if (running_.load()) {
        spdlog::warn("Cross-shard transaction coordinator already running");
        return false;
    }
    
    running_.store(true);
    
    // Start deadlock detection thread if enabled
    if (config_.enable_deadlock_detection) {
        deadlock_detection_thread_ = std::thread(
            &CrossShardTransactionCoordinator::deadlockDetectionThread, this
        );
    }
    
    // Start PreCommit retry thread for non-blocking 3PC
    // Only start if deferred PreCommit callback is configured
    {
        std::lock_guard<std::mutex> lk(callbacks_mutex_);
        if (deferred_precommit_callback_) {
            precommit_retry_thread_ = std::thread(
                &CrossShardTransactionCoordinator::preCommitRetryThread, this
            );
        }
    }
    
    spdlog::info("Cross-shard transaction coordinator started");
    return true;
}

/**
 * @brief Recover In Doubt Transactions.
 * @return Return value.
 * @details Calls: lock(), std::count_if(), begin(), end(), count_in_doubt(), runRecoveryBackend(), spdlog::warn(), spdlog::info().
 */
size_t CrossShardTransactionCoordinator::recoverInDoubtTransactions() {
    const auto canonical_resolved = canonical_2pc_coordinator_->recoverInDoubtTransactions();
    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        for (auto& [id, txn] : transactions_) {
            if (txn.protocol != TransactionProtocol::TWO_PHASE_COMMIT) {
                continue;
            }
            if (canonical_2pc_coordinator_->getTransactionState(id) ==
                themis::sharding::CoordinatorTxnState::COMPLETED) {
                const auto decision = canonical_2pc_coordinator_->getTransactionDecision(id);
                if (decision) {
                    txn.state = *decision ? TransactionState::COMMITTED
                                          : TransactionState::ABORTED;
                }
            }
        }
    }
    const auto count_in_doubt = [this]() -> size_t {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        return static_cast<size_t>(std::count_if(
            transactions_.begin(),
            transactions_.end(),
            [](const auto& kv) {
                const auto state = kv.second.state;
                return state != TransactionState::COMMITTED &&
                       state != TransactionState::ABORTED;
            }));
    };

    const auto before = count_in_doubt();
    const auto recovery_result = runRecoveryBackend("recoverInDoubtTransactions");
    const auto* backend = recovery_result.backend;
    if (!recovery_result.ok) {
        throw std::runtime_error(
            "cross-shard lifecycle recovery failed; service must remain unavailable");
    }

    const auto after = count_in_doubt();
    if (after > before) {
        spdlog::warn(
            "CrossShardTransactionCoordinator: in-doubt count increased during recovery "
            "(backend={}, before={}, after={}, recovery_ms={}, pending={}, "
            "snapshot_restored={}, wal_replayed={}, stale={}, resume={}, failures={}, in_doubt={}); "
            "returning conservative resolved=0",
            backend,
            before,
            after,
            recovery_result.elapsed_ms,
            recovery_result.details.pending_transactions,
            recovery_result.details.snapshot_transactions_restored,
            recovery_result.details.wal_entries_replayed,
            recovery_result.details.stale_transactions_detected,
            recovery_result.details.resume_candidates,
            recovery_result.details.failed_operations,
            recovery_result.details.in_doubt_transactions);
        return canonical_resolved;
    }

    const auto resolved = before - after;
    spdlog::info(
        "CrossShardTransactionCoordinator: in-doubt recovery finished "
        "(backend={}, before={}, after={}, resolved={}, recovery_ms={}, pending={}, "
        "snapshot_restored={}, wal_replayed={}, stale={}, resume={}, failures={}, in_doubt={})",
        backend,
        before,
        after,
        resolved,
        recovery_result.elapsed_ms,
        recovery_result.details.pending_transactions,
        recovery_result.details.snapshot_transactions_restored,
        recovery_result.details.wal_entries_replayed,
        recovery_result.details.stale_transactions_detected,
        recovery_result.details.resume_candidates,
        recovery_result.details.failed_operations,
        recovery_result.details.in_doubt_transactions);

    return std::max(resolved, canonical_resolved);
}

std::string CrossShardTransactionCoordinator::recoveryCoordinatorName() const {
    return "CrossShardTransactionCoordinator";
}

std::string CrossShardTransactionCoordinator::recoveryBackendName() const {
    return (transaction_wal_ && snapshot_manager_)
        ? "canonical WAL + lifecycle WAL/snapshot" : "disabled";
}

std::vector<themis::transaction::RecoverableTwoPhaseTransaction>
CrossShardTransactionCoordinator::getRecoverableTransactions() const {
    auto recoverable = canonical_2pc_coordinator_->getRecoverableTransactions();
    std::set<std::string> canonical_ids;
    for (const auto& txn : recoverable) {
        canonical_ids.insert(txn.transaction_id);
    }

    /**
     * @brief Lock.
     * @param[in] transactions_mutex_ Input parameter.
     * @return Return value.
     */
    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        recoverable.reserve(recoverable.size() + transactions_.size());
        for (const auto& [txn_id, txn] : transactions_) {
            if (canonical_ids.count(txn_id) ||
                txn.state == TransactionState::COMMITTED ||
                txn.state == TransactionState::ABORTED) {
                continue;
            }

            // The canonical non-final snapshot wins when present. Otherwise
            // retain the facade's non-final state even if the canonical record
            // has already completed: the two snapshots are not atomic.
            themis::transaction::RecoverableTwoPhaseTransaction info;
            info.transaction_id = txn_id;
            switch (txn.state) {
                case TransactionState::ACTIVE:
                    info.state = themis::transaction::RecoverableTwoPhaseState::ACTIVE;
                    break;
                case TransactionState::PREPARING:
                    info.state = themis::transaction::RecoverableTwoPhaseState::PREPARING;
                    break;
                case TransactionState::PREPARED:
                    info.state = themis::transaction::RecoverableTwoPhaseState::PREPARED;
                    break;
                case TransactionState::COMMITTING:
                    if (txn.protocol != TransactionProtocol::TWO_PHASE_COMMIT) {
                        info.state = themis::transaction::RecoverableTwoPhaseState::COMMITTING;
                        info.decision_recorded = true;
                        info.decision_commit = true;
                    }
                    break;
                case TransactionState::ABORTING:
                    if (txn.protocol != TransactionProtocol::TWO_PHASE_COMMIT) {
                        info.state = themis::transaction::RecoverableTwoPhaseState::ABORTING;
                        info.decision_recorded = true;
                        info.decision_commit = false;
                    }
                    break;
                case TransactionState::UNKNOWN:
                    info.state = themis::transaction::RecoverableTwoPhaseState::UNKNOWN;
                    break;
                case TransactionState::COMMITTED:
                [[fallthrough]];
                case TransactionState::ABORTED:
                    info.state = themis::transaction::RecoverableTwoPhaseState::COMPLETED;
                    break;
                default: break;
            }
            recoverable.push_back(std::move(info));
        }
    }
    return recoverable;
}

CrossShardTransactionCoordinator::RecoveryRunResult
CrossShardTransactionCoordinator::runRecoveryBackend(const char* context) {
    RecoveryRunResult result;
    result.backend_available = static_cast<bool>(transaction_wal_ && snapshot_manager_);

    const auto start = std::chrono::steady_clock::now();
    if (!result.backend_available) {
        result.ok = true;
        result.elapsed_ms = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start)
                .count());
        spdlog::warn(
            "Recovery backend unavailable during {} "
            "(backend={}, persistence_enabled={}, wal_initialized={}, snapshot_initialized={}); "
            "skipping recovery",
            context,
            result.backend,
            config_.enable_persistence,
            static_cast<bool>(transaction_wal_),
            static_cast<bool>(snapshot_manager_));
        return result;
    }

    result.ok = recoverFromWAL(&result.details);
    result.elapsed_ms = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start)
            .count());

    if (!result.ok) {
        spdlog::error(
            "Recovery backend failed (backend={}, context={}, elapsed_ms={})",
            result.backend,
            context,
            result.elapsed_ms);
    } else {
        spdlog::info(
            "Recovery backend completed successfully "
            "(backend={}, context={}, elapsed_ms={}, pending={}, snapshot_restored={}, "
            "wal_replayed={}, stale={}, resume={}, failures={}, in_doubt={})",
            result.backend,
            context,
            result.elapsed_ms,
            result.details.pending_transactions,
            result.details.snapshot_transactions_restored,
            result.details.wal_entries_replayed,
            result.details.stale_transactions_detected,
            result.details.resume_candidates,
            result.details.failed_operations,
            result.details.in_doubt_transactions);
    }

    return result;
}

/**
 * @brief Stop.
 * @details Calls: load(), store(), joinable(), themis::utils::joinThreadWithin(), spdlog::warn(), spdlog::info().
 */
void CrossShardTransactionCoordinator::stop() {
    if (!running_.load()) {
        return;
    }
    
    running_.store(false);
    
    if (deadlock_detection_thread_.joinable()) {
        const bool deadlock_joined = themis::utils::joinThreadWithin(deadlock_detection_thread_);
        if (!deadlock_joined) {
            spdlog::warn("CrossShardTransactionCoordinator: deadlock detection thread did not join within timeout");
        }
    }
    
    // Stop PreCommit retry thread
    if (precommit_retry_thread_.joinable()) {
        const bool precommit_joined = themis::utils::joinThreadWithin(precommit_retry_thread_);
        if (!precommit_joined) {
            spdlog::warn("CrossShardTransactionCoordinator: precommit retry thread did not join within timeout");
        }
    }
    
    spdlog::info("Cross-shard transaction coordinator stopped");
}

/**
 * @brief Begin Transaction.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] protocol Input parameter.
 * @param[in] isolation_level Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), lock(), find(), end(), spdlog::warn(), std::chrono::system_clock::now(), now().
 */
bool CrossShardTransactionCoordinator::beginTransaction(
    const std::string& transaction_id,
    TransactionProtocol protocol,
    IsolationLevel isolation_level
) {
    // W2-S04: Fail-closed on empty transaction_id
    if (transaction_id.empty()) {
        spdlog::error("Cannot begin transaction with empty transaction_id");
        return false;
    }
    if (legacy_two_phase_recovery_blocked_ ||
        (protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
         !canonical_2pc_coordinator_->isReady())) {
        spdlog::error("Durable 2PC recovery is unavailable or unresolved");
        return false;
    }
    
    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);

        // Check if transaction already exists
        if (transactions_.find(transaction_id) != transactions_.end()) {
            spdlog::warn("Transaction {} already exists", transaction_id);
            return false;
        }

        // Create new transaction
        CrossShardTransaction txn;
        txn.transaction_id = transaction_id;
        txn.protocol = protocol;
        txn.isolation_level = isolation_level;
        txn.state = TransactionState::ACTIVE;
        txn.start_time = std::chrono::system_clock::now();

        // Assign snapshot timestamp for MVCC isolation
        // For snapshot isolation, use TrueTime to get a globally consistent timestamp
        if ((truetime_ && (isolation_level == IsolationLevel::SNAPSHOT_ISOLATION ||
                          isolation_level == IsolationLevel::SERIALIZABLE))) {
            auto tt_now = truetime_->now();
            // Use the latest bound to ensure we read the most recent committed data
            txn.snapshot_timestamp = tt_now.latest.count();

            spdlog::info("Transaction {} assigned snapshot timestamp {} (MVCC enabled)",
                        transaction_id, txn.snapshot_timestamp);
        } else {
            // For other isolation levels, use system time
            txn.snapshot_timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::system_clock::now().time_since_epoch()
            ).count();
        }

        transactions_[transaction_id] = txn;
        total_transactions_++;
    }
    
    // CrossShard's transaction WAL is not an authority for 2PC decisions.
    // The canonical coordinator writes its own BEGIN before any PREPARE RPC.
    if (transaction_wal_ && protocol != TransactionProtocol::TWO_PHASE_COMMIT) {
        try {
            std::vector<std::string> participants;  // Empty at begin, will add later
            last_applied_lsn_ = transaction_wal_->logBegin(
                transaction_id,
                static_cast<::sharding::TransactionProtocol>(protocol),
                participants
            );
            operations_since_snapshot_++;
        } catch (const std::exception& e) {
            spdlog::error("Failed to log BEGIN to WAL; refusing transaction start: {}",
                          e.what());
            transactions_.erase(transaction_id);
            if (total_transactions_.load() > 0) {
                total_transactions_--;
            }
            return false;
        }
    }
    
    // Persist transaction state
    persistTransactionState(transaction_id, TransactionState::ACTIVE);
    
    // Replicate transaction metadata via consensus
    if (consensus_) {
        nlohmann::json data = {
            {"transaction_id", transaction_id},
            {"protocol", static_cast<int>(protocol)},
            {"isolation_level", static_cast<int>(isolation_level)},
            {"state", static_cast<int>(TransactionState::ACTIVE)}
        };
        
        static_cast<void>(consensus_->propose("BEGIN_TRANSACTION", data));
    }
    
    spdlog::info("Transaction {} started with protocol {}", 
                 transaction_id, static_cast<int>(protocol));
    return true;
}

/**
 * @brief Add Participant.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] endpoint Input parameter.
 * @param[in] operations Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), lock(), try_lock_for(), find(), end(), spdlog::debug().
 */
bool CrossShardTransactionCoordinator::addParticipant(
    const std::string& transaction_id,
    const std::string& shard_id,
    const std::string& endpoint,
    const std::vector<std::string>& operations
) {
    // W2-S04: Fail-closed on empty inputs
    if (transaction_id.empty()) {
        spdlog::error("Cannot add participant with empty transaction_id");
        return false;
    }
    
    if (shard_id.empty()) {
        spdlog::error("Cannot add participant with empty shard_id to transaction {}", transaction_id);
        return false;
    }
    
    if (endpoint.empty()) {
        spdlog::error("Cannot add participant {} to transaction {} with empty endpoint", 
                      shard_id, transaction_id);
        return false;
    }
    
    if (operations.empty()) {
        spdlog::error("Cannot add participant {} to transaction {} with empty operations list", 
                      shard_id, transaction_id);
        return false;
    }
    
    std::optional<themis::sharding::ShardRPCClient::Config> resolved_rpc_config;
    for (;;) {
        std::unique_lock<std::timed_mutex> lock(transactions_mutex_, std::defer_lock);
        if (!lock.try_lock_for(config_.lock_timeout)) {
            spdlog::error("Lock acquisition timeout adding participant to transaction {}", transaction_id);
            return false;
        }

        auto it = transactions_.find(transaction_id);
        if (it == transactions_.end()) {
            spdlog::error("Transaction {} not found", transaction_id);
            return false;
        }

        auto& txn = it->second;
        if (txn.state != TransactionState::ACTIVE) {
            spdlog::error("Transaction {} is not active", transaction_id);
            return false;
        }

        if (txn.participants.find(shard_id) != txn.participants.end()) {
            spdlog::error("Participant {} already exists in transaction {}", shard_id, transaction_id);
            return false;
        }

        if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
            const auto endpoint_it = canonical_2pc_endpoints_.find(shard_id);
            if (endpoint_it != canonical_2pc_endpoints_.end() &&
                endpoint_it->second != endpoint) {
                const bool endpoint_in_use = std::any_of(
                    transactions_.begin(), transactions_.end(),
                    [&shard_id](const auto& entry) {
                        const auto& existing_txn = entry.second;
                        return existing_txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
                            existing_txn.state != TransactionState::COMMITTED &&
                            existing_txn.state != TransactionState::ABORTED &&
                            existing_txn.participants.find(shard_id) !=
                                existing_txn.participants.end();
                    });
                if (endpoint_in_use) {
                    spdlog::error(
                        "2PC participant {} endpoint {} is still required by an unresolved transaction; "
                        "refusing change to {}",
                        shard_id, endpoint_it->second, endpoint);
                    return false;
                }
            }
            if (endpoint_it == canonical_2pc_endpoints_.end() ||
                endpoint_it->second != endpoint) {
                if (config_.participant_endpoint_resolver && !resolved_rpc_config) {
                    lock.unlock();
                    try {
                        resolved_rpc_config = config_.participant_endpoint_resolver(shard_id);
                    } catch (const std::exception& e) {
                        spdlog::error("Failed to resolve 2PC participant {}: {}", shard_id, e.what());
                        return false;
                    }
                    if (!resolved_rpc_config || resolved_rpc_config->endpoint != endpoint) {
                        spdlog::error("Trusted endpoint missing or mismatched for 2PC participant {} at {}",
                                      shard_id, endpoint);
                        return false;
                    }
                    // Recheck transaction and participant state after calling external code.
                    continue;
                }
                try {
                    themis::sharding::ShardRPCClient::Config rpc_config;
                    if (resolved_rpc_config) {
                        rpc_config = *resolved_rpc_config;
                    } else {
                        rpc_config.endpoint = endpoint;
                        rpc_config.shard_id = shard_id;
                        rpc_config.timeout_ms =
                            static_cast<int>(config_.prepare_timeout.count());
                    }
                    canonical_2pc_coordinator_->registerParticipantByEndpoint(
                        shard_id, rpc_config);
                    canonical_2pc_endpoints_[shard_id] = endpoint;
                } catch (const std::exception& e) {
                    spdlog::error(
                        "Failed to register canonical 2PC participant {} at {}: {}",
                        shard_id, endpoint, e.what());
                    return false;
                }
            }
        }

        ShardParticipant participant;
        participant.shard_id = shard_id;
        participant.endpoint = endpoint;
        participant.operations = operations;
        txn.participants[shard_id] = participant;

        spdlog::debug("Added participant {} to transaction {}", shard_id, transaction_id);
        return true;
    }
}

/**
 * @brief Prepare.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: empty(), spdlog::error(), tx_lock(), find(), end(), emplace_back(), cb_lock(), validate().
 */
bool CrossShardTransactionCoordinator::prepare(const std::string& transaction_id) {
    if (!tryStartTerminalDecision(transaction_id)) {
        return false;
    }
    const auto decision_guard =
        std::unique_ptr<void, std::function<void(void*)>>(
            reinterpret_cast<void*>(1),
            [this, &transaction_id](void*) {
                finishTerminalDecision(transaction_id);
            });
    return prepareImpl(transaction_id);
}

bool CrossShardTransactionCoordinator::prepareImpl(const std::string& transaction_id) {
    // W2-S04: Fail-closed on empty transaction_id
    if (transaction_id.empty()) {
        spdlog::error("Cannot prepare transaction with empty transaction_id");
        return false;
    }
    
    // Snapshot the transaction and validator under a single short critical
    // section, then do all validation and RPC work outside the transaction lock.
    // This avoids the self-deadlock pattern where a std::unique_lock is
    // re-locked while still owned by the same thread.
    std::shared_ptr<CrossShardForeignKeyValidator> fk_validator;
    std::map<std::string, std::vector<std::string>> shard_ops;
    std::vector<std::pair<std::string, ShardParticipant>> participants_snapshot;
    TransactionProtocol protocol = TransactionProtocol::TWO_PHASE_COMMIT;
    {
        std::unique_lock<std::timed_mutex> tx_lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it == transactions_.end()) {
            spdlog::error("Transaction {} not found", transaction_id);
            return false;
        }

        auto& txn = it->second;
        protocol = txn.protocol;
        if (txn.state != TransactionState::ACTIVE) {
            spdlog::error("Transaction {} is not active", transaction_id);
            return false;
        }

        if (txn.participants.empty()) {
            spdlog::error("Cannot prepare transaction {} with no participants", transaction_id);
            return false;
        }

        for (const auto& [shard_id, participant] : txn.participants) {
            shard_ops[shard_id] = participant.operations;
            participants_snapshot.emplace_back(shard_id, participant);
        }

        {
            std::lock_guard<std::mutex> cb_lock(callbacks_mutex_);
            fk_validator = fk_validator_;
        }
    }

    if (fk_validator) {
        const auto violations = fk_validator->validate(transaction_id, shard_ops);
        bool has_blocking = false;
        for (const auto& v : violations) {
            if (!v.deferrable) {
                has_blocking = true;
                spdlog::error(
                    "CrossShardFK: non-deferrable violation blocks prepare of txn {}: {}",
                    transaction_id, v.message);
            }
        }
        if (has_blocking) {
            // Resting in ACTIVE is the fail-closed state observed by callers.
            return false;
        }
    }

    {
        std::unique_lock<std::timed_mutex> tx_lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it == transactions_.end()) {
            spdlog::error("Transaction {} disappeared during prepare", transaction_id);
            return false;
        }
        if (it->second.state != TransactionState::ACTIVE) {
            spdlog::error("Transaction {} changed state unexpectedly during prepare", transaction_id);
            return false;
        }
        it->second.state = TransactionState::PREPARING;
    }

    // The persistence helper also locks transactions_mutex_.  Do not call it while
    // the same mutex remains owned in this thread, otherwise std::timed_mutex
    // throws std::system_error(resource_deadlock_would_occur).
    persistTransactionState(transaction_id, TransactionState::PREPARING);

    bool all_prepared = true;
    auto canonical_prepare_result =
        themis::sharding::TwoPhaseCommitCoordinator::AdapterPrepareResult::FAILED;
    bool canonical_has_no_record = false;
    IsolationLevel isolation = IsolationLevel::SNAPSHOT_ISOLATION;
    if (protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
        std::map<std::string, nlohmann::json> canonical_ops;
        for (const auto& [shard_id, participant] : participants_snapshot) {
            canonical_ops[shard_id] = participant.operations;
        }
        canonical_prepare_result =
            canonical_2pc_coordinator_->prepareForAdapter(
                transaction_id, canonical_ops);
        all_prepared =
            canonical_prepare_result ==
            themis::sharding::TwoPhaseCommitCoordinator::AdapterPrepareResult::PREPARED;
        canonical_has_no_record =
            canonical_prepare_result ==
                themis::sharding::TwoPhaseCommitCoordinator::AdapterPrepareResult::FAILED &&
            !canonical_2pc_coordinator_->getTransactionState(transaction_id);
        const auto canonical_record =
            canonical_2pc_coordinator_->getTransactionRecord(transaction_id);
        std::unique_lock<std::timed_mutex> tx_lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it != transactions_.end()) {
            applyCanonicalAcknowledgements(it->second, canonical_record);
            for (auto& [shard_id, participant] : it->second.participants) {
                (void)shard_id;
                participant.prepared = all_prepared;
                participant.error_message = all_prepared ? "" : "Prepare failed";
            }
        }
    } else {
    for (const auto& [shard_id, participant] : participants_snapshot) {
        // Phase 2.3.3: Log PREPARE to WAL.
        if (transaction_wal_) {
            try {
                nlohmann::json prepare_data = {
                    {"shard_id", shard_id},
                    {"operations", participant.operations}
                };
                transaction_wal_->logPrepare(transaction_id, shard_id, prepare_data);
                operations_since_snapshot_++;
            } catch (const std::exception& e) {
                spdlog::warn("Failed to log PREPARE to WAL: {}", e.what());
            }
        }

        bool prepared = false;
        try {
            prepared = sendPrepare(shard_id, transaction_id);
        } catch (...) {
            spdlog::error("sendPrepare threw for shard {} in transaction {}",
                         shard_id, transaction_id);
            prepared = false;
        }

        {
            std::unique_lock<std::timed_mutex> tx_lock(transactions_mutex_);
            auto it = transactions_.find(transaction_id);
            if (it != transactions_.end()) {
                auto participant_it = it->second.participants.find(shard_id);
                if (participant_it != it->second.participants.end()) {
                    participant_it->second.prepared = prepared;
                    participant_it->second.error_message = prepared ? "" : "Prepare failed";
                }
            }
        }

        if (transaction_wal_) {
            try {
                std::string response = prepared ? "prepared" : "aborted";
                transaction_wal_->logPrepared(transaction_id, shard_id, prepared, response);
                operations_since_snapshot_++;
            } catch (const std::exception& e) {
                spdlog::warn("Failed to log PREPARED to WAL: {}", e.what());
            }
        }

        if (!prepared) {
            all_prepared = false;
            spdlog::error("Prepare failed for shard {} in transaction {}",
                         shard_id, transaction_id);
        }
    }
    }

    bool canonical_prepare_aborted = false;
    {
        std::unique_lock<std::timed_mutex> tx_lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it != transactions_.end()) {
            isolation = it->second.isolation_level;
            if (all_prepared) {
                it->second.state = TransactionState::PREPARED;
            } else if (protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
                       canonical_prepare_result ==
                           themis::sharding::TwoPhaseCommitCoordinator::AdapterPrepareResult::ABORTED) {
                it->second.state = TransactionState::ABORTED;
                it->second.end_time = std::chrono::system_clock::now();
                canonical_prepare_aborted = true;
            } else if (protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
                       canonical_has_no_record) {
                it->second.state = TransactionState::ACTIVE;
            } else if (protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
                it->second.state = TransactionState::UNKNOWN;
                it->second.end_time = std::chrono::system_clock::now();
            } else {
                it->second.state = TransactionState::ACTIVE;
            }
        }
    }

    if (canonical_prepare_aborted) {
        ssi_manager_.clearTransaction(transaction_id);
    }

    if (all_prepared) {
        persistTransactionState(transaction_id, TransactionState::PREPARED);
        spdlog::info("Transaction {} prepared successfully", transaction_id);
    }

    // ── Distributed SSI validation (SERIALIZABLE transactions only) ──────────
    // Perform cross-shard conflict detection after all participants have
    // prepared but before we confirm the PREPARED state to the caller.
    // If a serialization conflict is detected the transaction is aborted.
    if (all_prepared && isolation == IsolationLevel::SERIALIZABLE) {
        auto conflicts = ssi_manager_.validateAtPrepare(transaction_id);
        if (!conflicts.empty()) {
            spdlog::warn(
                "Transaction {} aborted due to cross-shard SSI conflict: {}",
                transaction_id, conflicts.front().message);
            // abortImpl clears SSI only after a confirmed terminal abort.
            abortImpl(transaction_id);
            return false;
        }
    }
    
    // Replicate prepare state via consensus
    if (consensus_ && all_prepared) {
        static_cast<void>(consensus_->propose("PREPARE_TRANSACTION", {
            {"transaction_id", transaction_id},
            {"state", static_cast<int>(TransactionState::PREPARED)}
        }));
    }
    
    return all_prepared;
}

/**
 * @brief Commit.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: tryStartTerminalDecision(), spdlog::warn(), void(), finishTerminalDecision(), lock(), find(), end(), spdlog::error().
 */
bool CrossShardTransactionCoordinator::commit(const std::string& transaction_id) {
    if (!tryStartTerminalDecision(transaction_id)) {
        spdlog::warn("Transaction {} already has a terminal decision in progress",
                     transaction_id);
        return false;
    }
    const auto decision_guard =
        std::unique_ptr<void, std::function<void(void*)>>(
            reinterpret_cast<void*>(1),
            [this, &transaction_id](void*) {
                finishTerminalDecision(transaction_id);
            });

    std::unique_lock<std::timed_mutex> lock(transactions_mutex_, std::defer_lock);
    if (!lock.try_lock_for(config_.lock_timeout)) {
        spdlog::error("Lock acquisition timeout acquiring commit decision for transaction {}",
                      transaction_id);
        return false;
    }
    
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
        spdlog::error("Transaction {} not found", transaction_id);
        return false;
    }

    if (it->second.state == TransactionState::COMMITTED) {
        spdlog::info("Transaction {} already committed", transaction_id);
        return true;
    }
    if (it->second.state == TransactionState::ABORTED) {
        spdlog::error("Transaction {} has already been aborted", transaction_id);
        return false;
    }
    if (it->second.state != TransactionState::ACTIVE &&
        it->second.state != TransactionState::PREPARED) {
        spdlog::error("Transaction {} is not committable from state {}",
                      transaction_id,
                      static_cast<int>(it->second.state));
        return false;
    }
    
    // Copy the transaction by value before releasing the lock to avoid a dangling
    // reference: a concurrent abort() could erase the map entry while we are
    // executing the protocol outside the lock (CST-1).
    auto txn = it->second;
    
    // Execute protocol-specific commit
    bool success = false;
    lock.unlock();
    
    switch (txn.protocol) {
        case TransactionProtocol::TWO_PHASE_COMMIT:
            success = execute2PC(txn);
            break;
        case TransactionProtocol::THREE_PHASE_COMMIT:
            success = execute3PC(txn);
            break;
        case TransactionProtocol::PERCOLATOR:
            success = executePercolator(txn);
            break;
        case TransactionProtocol::CALVIN:
            success = executeCalvin(txn);
            break;
        case TransactionProtocol::SAGA:
            // SAGA commit handled by executeSaga
            spdlog::error("SAGA transactions should use executeSaga method");
            return false;
        default:
            spdlog::error("Unknown transaction protocol");
            return false;
    }

    const auto canonical_record = txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT
        ? canonical_2pc_coordinator_->getTransactionRecord(transaction_id)
        : std::nullopt;
    if (!lock.try_lock_for(config_.lock_timeout)) {
        spdlog::error("Lock acquisition timeout updating commit state for transaction {}",
                      transaction_id);
        return false;
    }
    // Re-look-up the entry after re-acquiring the lock; the entry may have been
    // erased by a concurrent operation while the lock was released.
    auto it2 = transactions_.find(transaction_id);
    auto final_state = TransactionState::UNKNOWN;
    const bool transaction_still_tracked = it2 != transactions_.end();
    if (it2 != transactions_.end()) {
        auto& live_txn = it2->second;
        applyCanonicalAcknowledgements(live_txn, canonical_record);
        if (success) {
            final_state = live_txn.state = TransactionState::COMMITTED;
            live_txn.end_time = std::chrono::system_clock::now();
            committed_transactions_++;
            spdlog::info("Transaction {} committed successfully", transaction_id);
        } else if (txn.state == TransactionState::UNKNOWN) {
            final_state = live_txn.state = TransactionState::UNKNOWN;
            live_txn.end_time = std::chrono::system_clock::now();
            spdlog::error(
                "Transaction {} has an unresolved canonical 2PC decision; "
                "registered participant recovery is required",
                transaction_id);
        } else {
            final_state = live_txn.state = TransactionState::ABORTED;
            live_txn.end_time = std::chrono::system_clock::now();
            aborted_transactions_++;
            spdlog::error("Transaction {} commit failed, aborted", transaction_id);
        }
        clearDistributedWaitEdgesLocked(transaction_id);
    }
    lock.unlock();
    if (transaction_still_tracked) {
        static_cast<void>(persistTransactionState(transaction_id, final_state));
    }
    
    // Replicate final state via consensus
    if (consensus_) {
        static_cast<void>(consensus_->propose("FINALIZE_TRANSACTION", {
            {"transaction_id", transaction_id},
            {"state", static_cast<int>(final_state)}
        }));
    }

    if (final_state == TransactionState::COMMITTED || final_state == TransactionState::ABORTED) {
        ssi_manager_.clearTransaction(transaction_id);
    }

    return success;
}

/**
 * @brief Abort.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: tryStartTerminalDecision(), spdlog::warn(), void(), finishTerminalDecision(), lock(), try_lock_for(), spdlog::error(), find().
 */
bool CrossShardTransactionCoordinator::abort(const std::string& transaction_id) {
    if (!tryStartTerminalDecision(transaction_id)) {
        spdlog::warn("Transaction {} already has a terminal decision in progress",
                     transaction_id);
        return false;
    }
    const auto decision_guard =
        std::unique_ptr<void, std::function<void(void*)>>(
            reinterpret_cast<void*>(1),
            [this, &transaction_id](void*) {
                finishTerminalDecision(transaction_id);
            });

    return abortImpl(transaction_id);
}

bool CrossShardTransactionCoordinator::abortImpl(const std::string& transaction_id) {
    // W2-S07: Enforce lock timeout during abort decision phase
    std::unique_lock<std::timed_mutex> lock(transactions_mutex_, std::defer_lock);
    if (!lock.try_lock_for(config_.lock_timeout)) {
        spdlog::error("Lock acquisition timeout acquiring abort decision for transaction {}",
                      transaction_id);
        return false;
    }
    
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
        spdlog::error("Transaction {} not found", transaction_id);
        return false;
    }

    if (it->second.state == TransactionState::ABORTED) {
        spdlog::info("Transaction {} already aborted", transaction_id);
        ssi_manager_.clearTransaction(transaction_id);
        return true;
    }
    if (it->second.state == TransactionState::COMMITTED) {
        spdlog::error("Transaction {} has already been committed", transaction_id);
        return false;
    }
    const bool canonical_2pc_unknown =
        it->second.protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
        it->second.state == TransactionState::UNKNOWN;
    if (it->second.state != TransactionState::ACTIVE &&
        it->second.state != TransactionState::PREPARING &&
        it->second.state != TransactionState::PREPARED &&
        !canonical_2pc_unknown) {
        spdlog::error("Transaction {} is not abortable from state {}",
                      transaction_id,
                      static_cast<int>(it->second.state));
        return false;
    }
    
    // Copy the transaction by value before releasing the lock to avoid a dangling
    // reference: a concurrent commit() could erase the map entry while we are
    // sending abort RPCs outside the lock (CST-2).
    auto txn = it->second;
    if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
        std::vector<std::string> shards;
        shards.reserve(txn.participants.size());
        for (const auto& [shard_id, _] : txn.participants) {
            shards.push_back(shard_id);
        }
        lock.unlock();

        const auto outcome =
            canonical_2pc_coordinator_->abortForAdapter(transaction_id, shards);
        const bool all_aborted =
            outcome.result == themis::sharding::CoordinatorTxnResult::ABORTED;
        const auto canonical_record =
            canonical_2pc_coordinator_->getTransactionRecord(transaction_id);
        if (!lock.try_lock_for(config_.lock_timeout)) {
            spdlog::error(
                "Lock acquisition timeout updating canonical 2PC abort state for transaction {}",
                transaction_id);
            return false;
        }
        auto it2 = transactions_.find(transaction_id);
        if (it2 != transactions_.end()) {
            applyCanonicalAcknowledgements(it2->second, canonical_record);
            it2->second.state = all_aborted
                ? TransactionState::ABORTED
                : TransactionState::UNKNOWN;
            it2->second.end_time = std::chrono::system_clock::now();
            if (all_aborted) {
                aborted_transactions_++;
            }
            clearDistributedWaitEdgesLocked(transaction_id);
        }
        lock.unlock();
        if (all_aborted) {
            ssi_manager_.clearTransaction(transaction_id);
        }
        if (consensus_ && all_aborted) {
            static_cast<void>(consensus_->propose("ABORT_TRANSACTION", {
                {"transaction_id", transaction_id},
                {"state", static_cast<int>(TransactionState::ABORTED)}
            }));
        }
        return all_aborted;
    }

    txn.state = TransactionState::ABORTING;
    it->second.state = TransactionState::ABORTING;
    lock.unlock();

    const auto outcome = themis::sharding::detail::executeTwoPhaseCommit(
        [] { return false; }, // This public call explicitly selects ABORT.
        [this, &txn](bool do_commit) {
            if (do_commit) {
                return false;
            }
            try {
                if (transaction_wal_) {
                    transaction_wal_->logAbort(txn.transaction_id, "coordinator_decision");
                    operations_since_snapshot_++;
                }
                return persistTransactionState(txn.transaction_id, TransactionState::ABORTING);
            } catch (const std::exception& e) {
                spdlog::error("Failed to persist ABORT decision for txn {}: {}",
                              txn.transaction_id, e.what());
                return false;
            }
        },
        [this, &txn, &transaction_id](bool do_commit) {
            if (do_commit) {
                return false;
            }
            bool all_aborted = true;
            for (auto& [shard_id, participant] : txn.participants) {
                participant.aborted = sendAbort(shard_id, transaction_id);
                all_aborted = participant.aborted && all_aborted;
                if (transaction_wal_ && participant.aborted) {
                    try {
                        transaction_wal_->logAborted(transaction_id, shard_id);
                        operations_since_snapshot_++;
                    } catch (const std::exception& e) {
                        spdlog::warn("Failed to log ABORTED acknowledgement for {}: {}",
                                     shard_id, e.what());
                        all_aborted = false;
                    }
                }
            }
            return all_aborted;
        });
    const bool all_aborted =
        outcome == themis::sharding::detail::TwoPhaseCommitExecutionResult::ABORTED;

    if (!lock.try_lock_for(config_.lock_timeout)) {
        spdlog::error("Lock acquisition timeout updating abort state for transaction {}",
                      transaction_id);
        return false;
    }
    bool should_persist_aborted = false;
    // Re-look-up after re-acquiring the lock so we update the live entry, not the copy.
    auto it2 = transactions_.find(transaction_id);
    if (it2 != transactions_.end()) {
        it2->second.state = all_aborted
            ? TransactionState::ABORTED
            : TransactionState::UNKNOWN;
        it2->second.end_time = std::chrono::system_clock::now();
        if (all_aborted) {
            aborted_transactions_++;
        }
        clearDistributedWaitEdgesLocked(transaction_id);
        should_persist_aborted = true;
    }
    lock.unlock();

    if (should_persist_aborted) {
        persistTransactionState(
            transaction_id,
            all_aborted ? TransactionState::ABORTED : TransactionState::UNKNOWN);
    }
    
    // Phase 2.3.4: Check if snapshot needed
    if (transaction_wal_ && transaction_wal_->shouldCreateSnapshot(operations_since_snapshot_.load())) {
        createPeriodicSnapshot();
    }
    
    // Replicate abort state via consensus
    if (consensus_ && all_aborted) {
        static_cast<void>(consensus_->propose("ABORT_TRANSACTION", {
            {"transaction_id", transaction_id},
            {"state", static_cast<int>(TransactionState::ABORTED)}
        }));
    }
    
    if (!all_aborted) {
        spdlog::error(
            "Transaction {} has an unresolved ABORT decision; "
            "protocol-specific recovery is required "
            "(execution result={})",
            transaction_id,
            outcome == themis::sharding::detail::TwoPhaseCommitExecutionResult::EXECUTION_FAILED
                ? "FAILURE"
                : "UNKNOWN");
        return false;
    }
    spdlog::info("Transaction {} aborted", transaction_id);

    // Release SSI bookkeeping for this transaction.
    ssi_manager_.clearTransaction(transaction_id);

    return true;
}

/**
 * @brief Execute Saga.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] steps Input parameter.
 * @param[in] compensations Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: size(), spdlog::error(), lock(), find(), end(), unlock(), spdlog::info(), contains().
 */
bool CrossShardTransactionCoordinator::executeSaga(
    const std::string& transaction_id,
    const std::vector<nlohmann::json>& steps,
    const std::vector<nlohmann::json>& compensations
) {
    // Validate input early before acquiring locks
    if (steps.size() != compensations.size()) {
        spdlog::error("SAGA transaction {} has mismatched steps ({}) and compensations ({})", 
                     transaction_id,steps.size(),compensations.size());
        return false;
    }
    
    std::unique_lock<std::timed_mutex> lock(transactions_mutex_, std::defer_lock);
    
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
        spdlog::error("Transaction {} not found", transaction_id);
        return false;
    }
    
    // Validate the protocol on the live entry while locked, then release.
    if (it->second.protocol != TransactionProtocol::SAGA) {
        spdlog::error("Transaction {} is not a SAGA transaction", transaction_id);
        return false;
    }
    
    // Do NOT hold a reference across the lock release (CST-3): after unlock a
    // concurrent call could erase the map entry.  The only field needed during
    // the unlocked section is the transaction_id (already a local string).
    lock.unlock();
    
    spdlog::info("Executing SAGA transaction {} with {} steps", 
                transaction_id,steps.size());
    
    // Execute steps sequentially
    size_t completed_steps = 0;
    std::vector<nlohmann::json> executed_steps;
    
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto& step = steps[i];
        
        // Extract shard_id and operation from step
        if (!step.contains("shard_id") || !step.contains("operation")) {
            spdlog::error("SAGA step {} missing shard_id or operation", i);
            
            // Execute compensations for completed steps
            executeCompensations(transaction_id, executed_steps, compensations);
            
            return false;
        }
        
        std::string shard_id = step["shard_id"];
        nlohmann::json operation = step["operation"];
        
        spdlog::info("Executing SAGA step {} on shard {} for transaction {}", 
                    i, shard_id, transaction_id);
        
        // Execute step - send operation to shard via RPC
        try {
            if (!lock.try_lock_for(config_.lock_timeout)) {
                spdlog::error("Lock acquisition timeout during SAGA step {} for transaction {}",
                              i, transaction_id);
                executeCompensations(transaction_id, executed_steps, compensations);
                return false;
            }
            // Re-look-up the live transaction (txn reference was not kept across the lock
            // release to avoid the CST-3 dangling reference).
            auto saga_participant_it = transactions_.find(transaction_id);
            if (saga_participant_it == transactions_.end()) {
                lock.unlock();
                spdlog::error("Transaction {} disappeared while executing SAGA step {}",
                             transaction_id, i);
                executeCompensations(transaction_id, executed_steps, compensations);
                return false;
            }
            auto participant_it = saga_participant_it->second.participants.find(shard_id);
            if (participant_it == saga_participant_it->second.participants.end()) {
                lock.unlock();
                spdlog::error("Shard {} not found in transaction {} participants", 
                            shard_id, transaction_id);
                
                // Execute compensations
                executeCompensations(transaction_id, executed_steps, compensations);
                
                return false;
            }
            
            std::string endpoint = participant_it->second.endpoint;
            const std::string target_shard_id = participant_it->first;
            lock.unlock();
            
            // Create RPC client for this shard
            themis::sharding::ShardRPCClient::Config rpc_config;
            rpc_config.endpoint = endpoint;
            rpc_config.timeout_ms = static_cast<int>(config_.saga_step_timeout.count());
            rpc_config.max_retries = 2;  // SAGA steps should be idempotent
            rpc_config.retry_delay_ms = 100;
            
            themis::sharding::ShardRPCClient rpc_client(rpc_config);
            
            // Execute the step with timeout
            auto step_start = std::chrono::steady_clock::now();
            bool success = false;
            
            // For SAGA, we use a simplified execution model
            // In production, this would be a specific SAGA operation RPC
            nlohmann::json operations = nlohmann::json::array();
            operations.push_back(operation);
            
            // Try to execute the step
            int retries = 0;
            while (retries <= rpc_config.max_retries) {
                try {
                    // Check timeout
                    auto elapsed = std::chrono::steady_clock::now() - step_start;
                    if (elapsed > config_.saga_step_timeout) {
                        spdlog::error("SAGA step {} timed out after {}ms", 
                                    i, 
                                    std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
                        break;
                    }
                    
                    // Execute step (using prepare as proxy for step execution)
                    if (!config_.fencing_token_provider) {
                        spdlog::error("SAGA step {} rejected: fencing token provider not configured", i);
                        break;
                    }
                    auto fencing_token = config_.fencing_token_provider(target_shard_id);
                    if (!fencing_token || fencing_token->epoch == 0 ||
                        fencing_token->shard_id != target_shard_id ||
                        fencing_token->issuer.empty()) {
                        spdlog::error("SAGA step {} rejected: fencing token unavailable or invalid", i);
                        break;
                    }
                    success = rpc_client.prepare(transaction_id + "_step_" + std::to_string(i),
                                                 operations, *fencing_token);
                    
                    if (success) {
                        break;
                    }
                    
                } catch (const std::exception& e) {
                    if (retries < rpc_config.max_retries) {
                        spdlog::warn("SAGA step {} execution failed (attempt {}/{}): {}. Retrying", 
                                   i, retries + 1, rpc_config.max_retries + 1, e.what());
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(rpc_config.retry_delay_ms * (1 << retries))
                        );
                        retries++;
                    } else {
                        spdlog::error("SAGA step {} execution failed after {} retries: {}", 
                                    i, rpc_config.max_retries, e.what());
                        break;
                    }
                }
            }
            
            if (!success) {
                spdlog::error("SAGA step {} failed, executing compensations", i);
                
                // Phase 2.3.4: Log COMPENSATE decision before compensation
                if (transaction_wal_) {
                    try {
                        nlohmann::json compensate_data = {
                            {"step", i},
                            {"reason", "step_failed"}
                        };
                        transaction_wal_->logCompensate(transaction_id, shard_id, compensate_data);
                        operations_since_snapshot_++;
                    } catch (const std::exception& e) {
                        spdlog::warn("Failed to log COMPENSATE to WAL: {}", e.what());
                    }
                }
                
                // Execute compensations for completed steps in reverse order
                executeCompensations(transaction_id, executed_steps, compensations);
                
                abort(transaction_id);
                return false;
            }
            
            executed_steps.push_back(step);
            completed_steps++;
            
            // Phase 2.3.4: Log successful step execution to WAL
            if (transaction_wal_) {
                try {
                    nlohmann::json step_data = {
                        {"step", i},
                        {"shard_id", shard_id},
                        {"operation", operation}
                    };
                    transaction_wal_->logPrepared(transaction_id, shard_id, true, "step_completed");
                    operations_since_snapshot_++;
                } catch (const std::exception& e) {
                    spdlog::warn("Failed to log SAGA step to WAL: {}", e.what());
                }
            }
            
            spdlog::info("SAGA step {} completed successfully", i);
            
        } catch (const std::exception& e) {
            spdlog::error("SAGA step {} failed with exception: {}", i, e.what());
            
            // Execute compensations
            executeCompensations(transaction_id, executed_steps, compensations);
            
            abort(transaction_id);
            return false;
        }
    }
    
    // All steps completed successfully
    if (!lock.try_lock_for(config_.lock_timeout)) {
        spdlog::error("Lock acquisition timeout finalizing SAGA transaction {}",
                      transaction_id);
        return false;
    }
    // Re-look-up the live entry; it may have been erased during the unlocked
    // execution of the SAGA steps (CST-3 fix).
    auto saga_it = transactions_.find(transaction_id);
    if (saga_it != transactions_.end()) {
        saga_it->second.state = TransactionState::COMMITTED;
        saga_it->second.end_time = std::chrono::system_clock::now();
        committed_transactions_++;
    }
    lock.unlock();
    
    spdlog::info("SAGA transaction {} completed successfully with {} steps", 
                transaction_id, completed_steps);
    return true;
}

std::optional<TransactionState> CrossShardTransactionCoordinator::getTransactionState(
    const std::string& transaction_id
) const {
    /**
     * @brief Lock.
     * @param[in] transactions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
    
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
        return std::nullopt;
    }
    
    return it->second.state;
}

std::optional<CrossShardTransaction> CrossShardTransactionCoordinator::getTransaction(
    const std::string& transaction_id
) const {
    /**
     * @brief Lock.
     * @param[in] transactions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
    
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
        return std::nullopt;
    }
    
    return it->second;
}

bool CrossShardTransactionCoordinator::isDeadlocked(
    const std::string& transaction_id
) const {
    // Build wait-for graph
    auto graph = buildWaitForGraph();
    const auto cycle_nodes = collectCycleNodes(graph);
    return cycle_nodes.count(transaction_id) > 0;
}

std::vector<CrossShardTransaction> CrossShardTransactionCoordinator::getActiveTransactions() const {
    /**
     * @brief Lock.
     * @param[in] transactions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
    
    std::vector<CrossShardTransaction> active = {};

    for (const auto& [id, txn] : transactions_) {
        if (txn.state == TransactionState::ACTIVE ||
            txn.state == TransactionState::PREPARING ||
            txn.state == TransactionState::PREPARED) {
            active.push_back(txn);
        }
    }
    
    return active;
}

nlohmann::json CrossShardTransactionCoordinator::getStatistics() const {
    return {
        {"total_transactions", total_transactions_.load()},
        {"committed_transactions", committed_transactions_.load()},
        {"aborted_transactions", aborted_transactions_.load()},
        {"deadlocked_transactions", deadlocked_transactions_.load()},
        {"active_transactions", getActiveTransactions().size()},
        {"two_phase_ready", !legacy_two_phase_recovery_blocked_ &&
                            canonical_2pc_coordinator_->isReady()},
        {"legacy_two_phase_recovery_blocked", legacy_two_phase_recovery_blocked_.load()},
        {"two_phase", canonical_2pc_coordinator_->getStatistics()}
    };
}

void CrossShardTransactionCoordinator::onTransactionStateChange(
    std::function<void(const std::string&, TransactionState, TransactionState)> callback
) {
    /**
     * @brief Lock.
     * @param[in] callbacks_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(callbacks_mutex_);
    on_state_change_callback_ = std::move(callback);
}

/**
 * @brief Set Pre Commit Callback.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void CrossShardTransactionCoordinator::setPreCommitCallback(PreCommitRpcFn fn) {
    std::lock_guard<std::mutex> lock(callbacks_mutex_);
    precommit_callback_ = std::move(fn);
}

/**
 * @brief Set Deferred Pre Commit Callback.
 * @param[in] fn Input parameter.
 * @details Calls: lock(), std::move().
 */
void CrossShardTransactionCoordinator::setDeferredPreCommitCallback(DeferredPreCommitFn fn) {
    std::lock_guard<std::mutex> lock(callbacks_mutex_);
    deferred_precommit_callback_ = std::move(fn);
}

/**
 * @brief Set Foreign Key Validator.
 * @param[in] validator Input parameter.
 */
void CrossShardTransactionCoordinator::setForeignKeyValidator(
    std::shared_ptr<CrossShardForeignKeyValidator> validator)
{
    /**
     * @brief Lock.
     * @param[in] callbacks_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(callbacks_mutex_);
    fk_validator_ = std::move(validator);
}

// Private methods

/**
 * @brief Delegate 2PC decisions and recovery to the canonical coordinator.
 * @param[in,out] txn Snapshot of the transaction and its participant payloads.
 * @return True only when the configured COMMIT decision record and every
 *         participant COMMIT acknowledgement complete. Prepare failure
 *         completes ABORT and returns false; unresolved decision/phase-two
 *         failures set UNKNOWN. Missing durable WAL rejects writes before RPC.
 */
bool CrossShardTransactionCoordinator::execute2PC(CrossShardTransaction& txn) {
    if (txn.participants.empty()) {
        // No participant was enlisted, so there is no distributed decision to
        // record or deliver. Preserve the local empty-transaction abort lifecycle.
        txn.state = TransactionState::ABORTED;
        return false;
    }
    if (txn.state != TransactionState::PREPARED) {
        const bool prepared = prepareImpl(txn.transaction_id);
        const auto current_state = getTransactionState(txn.transaction_id);
        if (!prepared && current_state == TransactionState::ABORTED) {
            txn.state = TransactionState::ABORTED;
            return false;
        }
        if (!prepared) {
            const auto selected_decision =
                canonical_2pc_coordinator_->getTransactionDecision(txn.transaction_id);
            if (selected_decision && !*selected_decision) {
                txn.state = TransactionState::UNKNOWN;
                return false;
            }
            std::vector<std::string> shards;
            for (const auto& [shard_id, _] : txn.participants) {
                shards.push_back(shard_id);
            }
            const auto aborted =
                canonical_2pc_coordinator_->abortForAdapter(txn.transaction_id, shards);
            txn.state = aborted.result == themis::sharding::CoordinatorTxnResult::ABORTED
                ? TransactionState::ABORTED
                : TransactionState::UNKNOWN;
            return false;
        }
    }

    txn.state = TransactionState::COMMITTING;
    const auto outcome =
        canonical_2pc_coordinator_->commitPreparedForAdapter(txn.transaction_id);
    if (outcome.result == themis::sharding::CoordinatorTxnResult::COMMITTED) {
        txn.state = TransactionState::COMMITTED;
        return true;
    }
    if (outcome.result == themis::sharding::CoordinatorTxnResult::ABORTED) {
        txn.state = TransactionState::ABORTED;
    } else {
        txn.state = TransactionState::UNKNOWN;
    }
    return false;
}

/**
 * @brief Execute3 PC.
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: sendAbort(), spdlog::error(), logAbort(), std::string(), what(), lk(), prepare(), failClosedAbortAllParticipants().
 */
bool CrossShardTransactionCoordinator::execute3PC(CrossShardTransaction& txn) {
    const auto failClosedAbortAllParticipants = [this, &txn](const char* abort_reason) {
        txn.state = TransactionState::ABORTING;
        for (auto& [shard_id, participant] : txn.participants) {
            const bool aborted = sendAbort(shard_id, txn.transaction_id);
            participant.aborted = aborted;
            if (!aborted) {
                spdlog::error("execute3PC [{}]: fail-closed abort RPC failed for shard {}",
                              txn.transaction_id, shard_id);
            }
        }

        if (transaction_wal_) {
            try {
                transaction_wal_->logAbort(txn.transaction_id, std::string(abort_reason));
                operations_since_snapshot_++;
            } catch (const std::exception& e) {
                spdlog::error("execute3PC [{}]: failed to log fail-closed ABORT to WAL: {}",
                              txn.transaction_id, e.what());
            }
        }
    };

    // Snapshot the PreCommit callback under the lock so the lock is not held
    // during the (potentially blocking) RPC fan-out.
    PreCommitRpcFn precommit_cb;
    {
        std::lock_guard<std::mutex> lk(callbacks_mutex_);
        precommit_cb = precommit_callback_;
    }

    // Phase 1: Prepare (CanCommit)
    if (txn.state != TransactionState::PREPARED) {
        if (!prepareImpl(txn.transaction_id)) {
            spdlog::error("3PC Phase 1 (Prepare) failed for transaction {}",
                         txn.transaction_id);
            return false;
        }
    }

    // Phase 2: PreCommit
    //
    // Each participant must durably persist PREPARED state before Phase 3.
    // Missing PreCommit callback is treated as hard misconfiguration and
    // therefore fails closed.
    if (!precommit_cb) {
        spdlog::error("execute3PC [{}]: missing PreCommit RPC callback; failing closed",
                      txn.transaction_id);
        failClosedAbortAllParticipants("precommit_callback_missing");
        return false;
    }

    txn.state = TransactionState::COMMITTING;
    spdlog::info("3PC Phase 2 (PreCommit) starting for transaction {}",
                txn.transaction_id);

    if (transaction_wal_) {
        try {
            nlohmann::json precommit_data = {
                {"protocol", "3PC"},
                {"phase", "PRE_COMMIT"},
                {"participants", nlohmann::json::array()}
            };
            for (const auto& [shard_id, participant] : txn.participants) {
                precommit_data["participants"].push_back(shard_id);
            }
            transaction_wal_->logCommit(txn.transaction_id, precommit_data);
            operations_since_snapshot_++;
        } catch (const std::exception& e) {
            spdlog::error("Failed to log PRE_COMMIT to WAL for txn={}: {}",
                          txn.transaction_id, e.what());
            return false;
        }
    }

    bool all_precommitted = true;
    for (auto& [shard_id, participant] : txn.participants) {
        bool precommitted = false;
        // Invoke the real PreCommit RPC for this participant.
        // Exceptions are treated as NACK per the contract documented on
        // setPreCommitCallback(): "must not throw; exceptions treated as NACK".
        try {
            precommitted = precommit_cb(shard_id, txn.transaction_id);
        } catch (const std::exception& ex) {
            spdlog::error("PreCommit callback threw for shard {} txn={}: {} — treating as NACK",
                          shard_id, txn.transaction_id, ex.what());
            precommitted = false;
        } catch (...) {
            spdlog::error("PreCommit callback threw unknown exception for shard {} txn={} — treating as NACK",
                          shard_id, txn.transaction_id);
            precommitted = false;
        }

        // Update participant state
        participant.precommitted = precommitted;

        if (transaction_wal_ && precommitted) {
            try {
                transaction_wal_->logPrepared(txn.transaction_id, shard_id, true, "pre_committed");
                operations_since_snapshot_++;
            } catch (const std::exception& e) {
                spdlog::error("Failed to log PRE_COMMITTED to WAL for txn={} shard={}: {}",
                              txn.transaction_id, shard_id, e.what());
            }
        }

        if (!precommitted) {
            all_precommitted = false;
            spdlog::error("PreCommit failed for shard {} in transaction {}",
                         shard_id, txn.transaction_id);
        }
    }

    if (!all_precommitted) {
        // Check if we have deferred PreCommit callback for non-blocking behavior
        std::vector<std::string> failed_shards = {};

        for (const auto& [shard_id, participant] : txn.participants) {
            if (!participant.precommitted) {
                failed_shards.push_back(shard_id);
            }
        }

        // Non-blocking mode: snapshot the deferred callback under the lock, then
        // release before invoking it — mirroring the precommit_cb snapshot pattern
        // above so callbacks_mutex_ is never held while failClosedAbortAllParticipants
        // calls sendAbort (which acquires transactions_mutex_).  Holding both locks
        // simultaneously in this order would invert the lock order established in
        // prepare(), which takes transactions_mutex_ before callbacks_mutex_.
        DeferredPreCommitFn deferred_cb;
        {
            std::lock_guard<std::mutex> lk(callbacks_mutex_);
            deferred_cb = deferred_precommit_callback_;
        }

        if (deferred_cb && !failed_shards.empty()) {
            spdlog::warn("3PC Phase 2 (PreCommit) partial failure for transaction {}: "
                       "{} failed shards, scheduling deferred retry",
                       txn.transaction_id,failed_shards.size());

            // Store deferred PreCommit for retry tracking before invoking the
            // callback so a concurrent retry thread can observe the entry.
            {
                std::lock_guard<std::mutex> def_lk(deferred_mutex_);
                deferred_precommits_[txn.transaction_id] = failed_shards;
            }

            // Schedule async retry via callback (non-blocking).
            // Contract: callback must not throw. Any exception is treated as
            // fatal orchestration failure and triggers fail-closed handling.
            try {
                deferred_cb(txn.transaction_id, failed_shards);
            } catch (const std::exception& ex) {
                spdlog::error("execute3PC [{}]: deferred PreCommit callback threw: {} - failing closed",
                              txn.transaction_id, ex.what());
                // Remove the stale entry so the retry thread cannot re-attempt
                // a transaction that has already been decided-abort.
                {
                    std::lock_guard<std::mutex> def_lk(deferred_mutex_);
                    deferred_precommits_.erase(txn.transaction_id);
                }
                failClosedAbortAllParticipants("deferred_precommit_callback_threw");
                return false;
            } catch (...) {
                spdlog::error("execute3PC [{}]: deferred PreCommit callback threw unknown exception - failing closed",
                              txn.transaction_id);
                {
                    std::lock_guard<std::mutex> def_lk(deferred_mutex_);
                    deferred_precommits_.erase(txn.transaction_id);
                }
                failClosedAbortAllParticipants("deferred_precommit_callback_unknown_exception");
                return false;
            }

            // Continue to Phase 3 with successful shards
            // Transaction will be in a "PRE_COMMIT_PENDING" state
            txn.state = TransactionState::COMMITTING;
            spdlog::info("3PC Phase 2 (PreCommit) scheduled deferred retry for transaction {}",
                       txn.transaction_id);

            // Only proceed with shards that successfully pre-committed
            // This allows partial progress in Converged Storage-Inference scenarios
            return true;  // Non-blocking: continue with available shards
        }

        // Fallback: Traditional fail-closed behavior when no deferred callback
        spdlog::error("3PC Phase 2 (PreCommit) failed for transaction {}",
                     txn.transaction_id);
        for (auto& [shard_id, participant] : txn.participants) {
            sendAbort(shard_id, txn.transaction_id);
            participant.aborted = true;
        }
        return false;
    }

    spdlog::info("3PC Phase 2 (PreCommit) succeeded for transaction {}",
                txn.transaction_id);

    // Phase 3: DoCommit
    spdlog::info("3PC Phase 3 (DoCommit) starting for transaction {}",
                txn.transaction_id);

    if (transaction_wal_) {
        try {
            nlohmann::json commit_data = {
                {"protocol", "3PC"},
                {"phase", "DO_COMMIT"},
                {"participants", nlohmann::json::array()}
            };
            for (const auto& [shard_id, participant] : txn.participants) {
                commit_data["participants"].push_back(shard_id);
            }
            transaction_wal_->logCommit(txn.transaction_id, commit_data);
            operations_since_snapshot_++;
        } catch (const std::exception& e) {
            spdlog::error("Failed to log DO_COMMIT to WAL for txn={}: {}",
                          txn.transaction_id, e.what());
            return false;
        }
    }
    
    bool all_committed = true;
    for (auto& [shard_id, participant] : txn.participants) {
        bool committed = sendCommit(shard_id, txn.transaction_id);
        participant.committed = committed;
        
        if (transaction_wal_ && committed) {
            try {
                transaction_wal_->logCommitted(txn.transaction_id, shard_id);
                operations_since_snapshot_++;
            } catch (const std::exception& e) {
                spdlog::warn("Failed to log COMMITTED to WAL: {}", e.what());
            }
        }
        
        if (!committed) {
            all_committed = false;
            spdlog::error("Commit failed for shard {} in transaction {}", 
                         shard_id, txn.transaction_id);
        }
    }
    
    if (transaction_wal_ && transaction_wal_->shouldCreateSnapshot(operations_since_snapshot_.load())) {
        createPeriodicSnapshot();
    }
    
    if (all_committed) {
        spdlog::info("3PC completed successfully for transaction {}", 
                    txn.transaction_id);
    } else {
        spdlog::error("3PC Phase 3 (DoCommit) had failures for transaction {}", 
                     txn.transaction_id);
    }
    
    return all_committed;
}

/**
 * @brief Execute Percolator.
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::chrono::seconds(), perc_coord(), get(), execute(), sendPrepare(), sendCommit(), sendAbort(), size().
 */
bool CrossShardTransactionCoordinator::executePercolator(CrossShardTransaction& txn) {
    // Delegate to the PercolatorCoordinator class which provides:
    //   - TrueTime-based commit-wait via now_with_uncertainty()
    //   - WAL-backed coordinator state persistence
    //   - Clean separation of the Percolator protocol logic
    //
    // The callbacks wire the coordinator's private shard RPC methods into the
    // PercolatorCoordinator so it can perform lock acquisition and release
    // without breaking the coordinator's encapsulation.

    PercolatorCoordinator::Config perc_cfg;
    perc_cfg.lock_timeout         = config_.percolator_lock_timeout;
    perc_cfg.max_retries          = config_.percolator_max_retries;
    perc_cfg.stale_lock_threshold = std::chrono::seconds(30);

    // Pass transaction_wal_.get() so PercolatorCoordinator can log PREPARE/COMMIT
    // records using the coordinator's own WAL without taking ownership.
    PercolatorCoordinator perc_coord(perc_cfg, truetime_, transaction_wal_.get());

    auto result = perc_coord.execute(
        txn,
        /*prepare_fn=*/[this](const std::string& shard_id, const std::string& txn_id) {
            return sendPrepare(shard_id, txn_id);
        },
        /*commit_fn=*/[this](const std::string& shard_id, const std::string& txn_id) {
            return sendCommit(shard_id, txn_id);
        },
        /*abort_fn=*/[this](const std::string& shard_id, const std::string& txn_id) {
            return sendAbort(shard_id, txn_id);
        }
    );

    // Log to coordinator-level WAL and check snapshot threshold.
    if (transaction_wal_) {
        try {
            if (result) {
                operations_since_snapshot_ += static_cast<uint64_t>(txn.participants.size());
            } else {
                transaction_wal_->logAbort(txn.transaction_id, "percolator_failed");
                operations_since_snapshot_++;
            }
        } catch (const std::exception& e) {
            spdlog::warn("Failed to log Percolator result to WAL: {}", e.what());
        }
        if (transaction_wal_->shouldCreateSnapshot(operations_since_snapshot_.load())) {
            createPeriodicSnapshot();
        }
    }

    return result;
}

/**
 * @brief Execute Calvin.
 * @param[in,out] txn Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::info(), empty(), spdlog::error(), logPrepare(), spdlog::warn(), what(), propose(), reserve().
 */
bool CrossShardTransactionCoordinator::executeCalvin(CrossShardTransaction& txn) {
    // Calvin deterministic distributed transaction protocol
    // Based on Thomson et al., "Calvin: Fast Distributed Transactions for Partitioned
    // Database Systems" (SIGMOD 2012).
    //
    // Key insight: by pre-ordering transactions before execution, all participants
    // apply the same deterministic sequence – eliminating the prepare/vote round
    // of 2PC and guaranteeing identical outcomes on every replica.
    //
    // Three phases:
    //   1. Sequencing  – assign a globally unique, monotonically increasing sequence
    //                    number that establishes the execution order for this epoch.
    //   2. Lock Acquisition – pre-acquire all read/write set locks in a canonical
    //                    (sorted) order to prevent deadlocks without a lock manager.
    //   3. Execution   – each participant executes and commits in sequence order;
    //                    no voting is required because the order is deterministic.

    spdlog::info("Starting Calvin transaction {}", txn.transaction_id);

    if (txn.participants.empty()) {
        spdlog::error("No participants in Calvin transaction {}", txn.transaction_id);
        return false;
    }

    // -------------------------------------------------------------------------
    // Phase 1: Sequencing
    // Assign a monotonically increasing sequence number within the current epoch.
    // In a full deployment the sequence number would come from a dedicated
    // replicated sequencer layer (as described in the Calvin paper) to guarantee
    // strict monotonicity across all coordinators regardless of clock skew.
    // Here we use the transaction's snapshot timestamp as a practical approximation
    // that provides relative ordering within a single coordinator instance.
    // -------------------------------------------------------------------------
    txn.state = TransactionState::PREPARING;

    int64_t sequence_number = txn.snapshot_timestamp;  // Relative ordering key for this coordinator

    spdlog::info("Calvin transaction {} assigned sequence number {}", 
                 txn.transaction_id, sequence_number);

    // Log sequencing decision to WAL for crash recovery
    if (transaction_wal_) {
        try {
            nlohmann::json seq_data = {
                {"protocol", "Calvin"},
                {"phase", "SEQUENCING"},
                {"sequence_number", sequence_number}
            };
            transaction_wal_->logPrepare(txn.transaction_id, "sequencer", seq_data);
            operations_since_snapshot_++;
        } catch (const std::exception& e) {
            spdlog::warn("Failed to log Calvin sequencing to WAL: {}", e.what());
        }
    }

    // Replicate the sequence decision via consensus so all nodes agree
    if (consensus_) {
        static_cast<void>(consensus_->propose("CALVIN_SEQUENCE", {
            {"transaction_id", txn.transaction_id},
            {"sequence_number", sequence_number}
        }));
    }

    // -------------------------------------------------------------------------
    // Phase 2: Lock Acquisition
    // Pre-acquire locks on all participants in a deterministic (sorted) order.
    // Sorting by shard_id removes any possibility of circular wait, making
    // deadlocks structurally impossible during the Calvin execution phase.
    // -------------------------------------------------------------------------
    std::vector<std::string> shard_order = {};

    shard_order.reserve(txn.participants.size());
    for (const auto& [shard_id, _] : txn.participants) {
        shard_order.push_back(shard_id);
    }
    if (config_.calvin_enable_deterministic_lock_order) {
        std::sort(shard_order.begin(), shard_order.end());
    }

    spdlog::info("Calvin transaction {}: acquiring locks on {} shards in deterministic order",
                 txn.transaction_id,shard_order.size());

    std::vector<std::string> locked_shards;
    bool all_locked = true;

    for (const auto& shard_id : shard_order) {
        spdlog::debug("Calvin: acquiring lock on shard {} for transaction {}",
                      shard_id, txn.transaction_id);

        bool locked = sendPrepare(shard_id, txn.transaction_id);
        if (locked) {
            txn.participants[shard_id].prepared = true;
            locked_shards.push_back(shard_id);

            if (transaction_wal_) {
                try {
                    transaction_wal_->logPrepared(txn.transaction_id, shard_id, true, "calvin_locked");
                    operations_since_snapshot_++;
                } catch (const std::exception& e) {
                    spdlog::warn("Failed to log Calvin lock to WAL: {}", e.what());
                }
            }
        } else {
            all_locked = false;
            spdlog::error("Calvin: failed to acquire lock on shard {} for transaction {}",
                          shard_id, txn.transaction_id);
            break;
        }
    }

    if (!all_locked) {
        spdlog::error("Calvin: lock acquisition failed for transaction {}, aborting",
                      txn.transaction_id);
        for (const auto& shard_id : locked_shards) {
            sendAbort(shard_id, txn.transaction_id);
            txn.participants[shard_id].prepared = false;
        }
        return false;
    }

    txn.state = TransactionState::PREPARED;
    spdlog::info("Calvin transaction {}: all locks acquired, proceeding to execution phase",
                 txn.transaction_id);

    // -------------------------------------------------------------------------
    // Phase 3: Execution
    // Execute and commit on every participant in the pre-determined sequence
    // order.  Because the order was agreed upon during sequencing, no voting
    // round is required – participants simply apply the transaction and report
    // success.  A commit timestamp derived from TrueTime ensures MVCC
    // correctness across shards.
    // -------------------------------------------------------------------------
    txn.state = TransactionState::COMMITTING;

    int64_t commit_timestamp = generateCommitTimestamp(txn);
    txn.commit_timestamp = commit_timestamp;

    if (transaction_wal_) {
        try {
            nlohmann::json exec_data = {
                {"protocol", "Calvin"},
                {"phase", "EXECUTION"},
                {"sequence_number", sequence_number},
                {"commit_timestamp", commit_timestamp}
            };
            transaction_wal_->logCommit(txn.transaction_id, exec_data);
            operations_since_snapshot_++;
        } catch (const std::exception& e) {
            spdlog::warn("Failed to log Calvin execution phase to WAL: {}", e.what());
        }
    }

    bool all_executed = true;
    for (const auto& shard_id : shard_order) {
        spdlog::debug("Calvin: executing on shard {} for transaction {} (seq={})",
                      shard_id, txn.transaction_id, sequence_number);

        bool committed = sendCommit(shard_id, txn.transaction_id);
        txn.participants[shard_id].committed = committed;

        if (transaction_wal_ && committed) {
            try {
                transaction_wal_->logCommitted(txn.transaction_id, shard_id);
                operations_since_snapshot_++;
            } catch (const std::exception& e) {
                spdlog::warn("Failed to log Calvin committed shard to WAL: {}", e.what());
            }
        }

        if (!committed) {
            all_executed = false;
            spdlog::error("Calvin: execution failed on shard {} for transaction {}",
                          shard_id, txn.transaction_id);
        }
    }

    if (transaction_wal_ && transaction_wal_->shouldCreateSnapshot(operations_since_snapshot_.load())) {
        createPeriodicSnapshot();
    }

    if (all_executed) {
        spdlog::info("Calvin transaction {} completed successfully (seq={}, commit_ts={})",
                     txn.transaction_id, sequence_number, commit_timestamp);
    } else {
        spdlog::error("Calvin transaction {} execution had failures (seq={})",
                      txn.transaction_id, sequence_number);
    }

    return all_executed;
}

/**
 * @brief Send Prepare.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::debug(), nlohmann::json::array(), lock(), find(), end(), spdlog::error(), count(), push_back().
 */
bool CrossShardTransactionCoordinator::sendPrepare(
    const std::string& shard_id,
    const std::string& transaction_id
) {
    spdlog::debug("Sending prepare to shard {} for transaction {}", 
                  shard_id, transaction_id);

    // Snapshot all data needed for the RPC under the lock, then release before
    // doing any network I/O or exponential-backoff sleeps.
    themis::sharding::ShardRPCClient::Config rpc_config;
    nlohmann::json operations = nlohmann::json::array();
    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it == transactions_.end()) {
            spdlog::error("Transaction {} not found", transaction_id);
            return false;
        }
        auto& txn = it->second;
        auto participant_it = txn.participants.find(shard_id);
        if (participant_it == txn.participants.end()) {
            spdlog::error("Shard {} is not a participant in transaction {}", 
                         shard_id, transaction_id);
            return false;
        }
        auto& participant = participant_it->second;
        rpc_config.endpoint    = participant.endpoint;
        rpc_config.timeout_ms  = static_cast<int>(config_.prepare_timeout.count());
        rpc_config.max_retries = 3;
        rpc_config.retry_delay_ms = 100;
        for (const auto& op : participant.operations) {
            operations.push_back(op);
        }
    }
    // Lock released – all network + sleep work happens outside transactions_mutex_.
    try {
        themis::sharding::ShardRPCClient rpc_client(rpc_config);
        if (config_.in_process_rpc_response_handler) {
            rpc_client.setInProcessResponseHandler(config_.in_process_rpc_response_handler);
        }

        int retries  = 0;
        int delay_ms = rpc_config.retry_delay_ms;

        while (retries <= rpc_config.max_retries) {
            try {
                if (!config_.fencing_token_provider) {
                    spdlog::error("Prepare rejected for shard {}: fencing token provider not configured",
                                  shard_id);
                    return false;
                }
                auto fencing_token = config_.fencing_token_provider(shard_id);
                if (!fencing_token || fencing_token->epoch == 0 ||
                    fencing_token->shard_id != shard_id ||
                    fencing_token->issuer.empty()) {
                    spdlog::error("Prepare rejected for shard {}: fencing token unavailable or invalid",
                                  shard_id);
                    return false;
                }
                bool vote = rpc_client.prepare(transaction_id, operations, *fencing_token);
                if (vote) {
                    spdlog::info("Shard {} voted COMMIT for transaction {}", 
                               shard_id, transaction_id);
                    return true;
                } else {
                    spdlog::warn("Shard {} voted ABORT for transaction {}", 
                               shard_id, transaction_id);
                    return false;
                }
            } catch (const std::exception& e) {
                if (retries < rpc_config.max_retries) {
                    spdlog::warn("Prepare RPC to shard {} failed (attempt {}/{}): {}. Retrying in {}ms", 
                               shard_id, retries + 1, rpc_config.max_retries + 1, 
                               e.what(), delay_ms);
                    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                    delay_ms *= 2;
                    retries++;
                } else {
                    spdlog::error("Prepare RPC to shard {} failed after {} retries: {}", 
                                shard_id, rpc_config.max_retries, e.what());
                    return false;
                }
            }
        }
        spdlog::error("Unexpected exit from prepare retry loop");
        return false;
    } catch (const std::exception& e) {
        spdlog::error("Failed to create RPC client for shard {}: {}", 
                     shard_id, e.what());
        return false;
    }
}

/**
 * @brief Send Commit.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::debug(), lock(), find(), end(), spdlog::error(), generateCommitTimestamp(), count(), rpc_client().
 */
bool CrossShardTransactionCoordinator::sendCommit(
    const std::string& shard_id,
    const std::string& transaction_id
) {
    spdlog::debug("Sending commit to shard {} for transaction {}", 
                  shard_id, transaction_id);

    // Snapshot all data needed for the RPC under the lock, then release before
    // doing any network I/O or exponential-backoff sleeps.
    themis::sharding::ShardRPCClient::Config rpc_config;
    int64_t commit_timestamp = 0;
    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it == transactions_.end()) {
            spdlog::error("Transaction {} not found", transaction_id);
            return false;
        }
        auto& txn = it->second;
        auto participant_it = txn.participants.find(shard_id);
        if (participant_it == txn.participants.end()) {
            spdlog::error("Shard {} is not a participant in transaction {}", 
                         shard_id, transaction_id);
            return false;
        }
        auto& participant = participant_it->second;

        // Resolve / allocate the MVCC commit timestamp while still under the lock
        // so all participants for this transaction share the same value.
        commit_timestamp = txn.commit_timestamp;
        if (commit_timestamp == 0) {
            commit_timestamp = generateCommitTimestamp(txn);
            txn.commit_timestamp = commit_timestamp;
        }

        rpc_config.endpoint       = participant.endpoint;
        rpc_config.timeout_ms     = static_cast<int>(config_.commit_timeout.count());
        rpc_config.max_retries    = 3;
        rpc_config.retry_delay_ms = 100;
    }
    // Lock released – all network + sleep work happens outside transactions_mutex_.
    try {
        themis::sharding::ShardRPCClient rpc_client(rpc_config);
        if (config_.in_process_rpc_response_handler) {
            rpc_client.setInProcessResponseHandler(config_.in_process_rpc_response_handler);
        }

        int retries  = 0;
        int delay_ms = rpc_config.retry_delay_ms;

        while (retries <= rpc_config.max_retries) {
            try {
                bool success = rpc_client.commit(
                    transaction_id, commit_timestamp, config_.coordinator_id);
                if (success) {
                    spdlog::info("Shard {} committed transaction {} at timestamp {}", 
                               shard_id, transaction_id, commit_timestamp);
                    return true;
                } else {
                    spdlog::error("Shard {} failed to commit transaction {}", 
                                shard_id, transaction_id);
                    return false;
                }
            } catch (const std::exception& e) {
                if (retries < rpc_config.max_retries) {
                    spdlog::warn("Commit RPC to shard {} failed (attempt {}/{}): {}. Retrying in {}ms", 
                               shard_id, retries + 1, rpc_config.max_retries + 1, 
                               e.what(), delay_ms);
                    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                    delay_ms *= 2;
                    retries++;
                } else {
                    spdlog::error("Commit RPC to shard {} failed after {} retries: {}", 
                                shard_id, rpc_config.max_retries, e.what());
                    return false;
                }
            }
        }
        spdlog::error("Unexpected exit from commit retry loop");
        return false;
    } catch (const std::exception& e) {
        spdlog::error("Failed to create RPC client for shard {}: {}", 
                     shard_id, e.what());
        return false;
    }
}

/**
 * @brief Send Abort.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] transaction_id Identifier of the transaction.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::debug(), lock(), find(), end(), spdlog::error(), count(), rpc_client(), abort().
 */
bool CrossShardTransactionCoordinator::sendAbort(
    const std::string& shard_id,
    const std::string& transaction_id
) {
    spdlog::debug("Sending abort to shard {} for transaction {}", 
                  shard_id, transaction_id);

    // Snapshot all data needed for the RPC under the lock, then release before
    // doing any network I/O or exponential-backoff sleeps.
    themis::sharding::ShardRPCClient::Config rpc_config;
    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        auto it = transactions_.find(transaction_id);
        if (it == transactions_.end()) {
            spdlog::error("Transaction {} not found", transaction_id);
            return false;
        }
        auto& txn = it->second;
        auto participant_it = txn.participants.find(shard_id);
        if (participant_it == txn.participants.end()) {
            spdlog::error("Shard {} is not a participant in transaction {}", 
                         shard_id, transaction_id);
            return false;
        }
        auto& participant = participant_it->second;
        rpc_config.endpoint       = participant.endpoint;
        rpc_config.timeout_ms     = static_cast<int>(config_.abort_timeout.count());
        rpc_config.max_retries    = 3;
        rpc_config.retry_delay_ms = 100;
    }
    // Lock released – all network + sleep work happens outside transactions_mutex_.
    try {
        themis::sharding::ShardRPCClient rpc_client(rpc_config);
        if (config_.in_process_rpc_response_handler) {
            rpc_client.setInProcessResponseHandler(config_.in_process_rpc_response_handler);
        }

        int retries  = 0;
        int delay_ms = rpc_config.retry_delay_ms;

        while (retries <= rpc_config.max_retries) {
            try {
                bool success = rpc_client.abort(transaction_id, config_.coordinator_id);
                if (success) {
                    spdlog::info("Shard {} aborted transaction {}", 
                               shard_id, transaction_id);
                    return true;
                } else {
                    spdlog::warn("Shard {} reported abort failure for transaction {}", 
                               shard_id, transaction_id);
                    return false;
                }
            } catch (const std::exception& e) {
                if (retries < rpc_config.max_retries) {
                    spdlog::warn("Abort RPC to shard {} failed (attempt {}/{}): {}. Retrying in {}ms", 
                               shard_id, retries + 1, rpc_config.max_retries + 1, 
                               e.what(), delay_ms);
                    std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                    delay_ms *= 2;
                    retries++;
                } else {
                    spdlog::error("Abort RPC to shard {} failed after {} retries: {}", 
                                shard_id, rpc_config.max_retries, e.what());
                    return false;
                }
            }
        }
        spdlog::warn("Unexpected exit from abort retry loop");
        return false;
    } catch (const std::exception& e) {
        spdlog::error("Failed to create RPC client for shard {}: {}", 
                     shard_id, e.what());
        return false;
    }
}

/**
 * @brief Deadlock Detection Thread.
 * @details Calls: spdlog::debug(), load(), std::this_thread::sleep_for(), buildWaitForGraph(), empty(), polled_wait_for_edge_collector(), count(), max().
 */
void CrossShardTransactionCoordinator::deadlockDetectionThread() {
    spdlog::debug("Deadlock detection thread started");
    
    while (running_.load()) {
        std::this_thread::sleep_for(config_.deadlock_detection_interval);
        
        // Build wait-for graph from explicitly-reported push edges.
        auto graph = buildWaitForGraph();

        // Additionally, pull wait-for edges from all configured shard endpoints.
        // This supplements the push-based reportDistributedWait() mechanism and
        // enables detection of deadlocks involving shards that have not yet (or
        // cannot) proactively report their local lock-wait state.
        if (!config_.shard_endpoints.empty()) {
            for (const auto& [shard_id, endpoint] : config_.shard_endpoints) {
                try {
                    std::vector<CrossShardTransactionConfig::PolledWaitForEdge> remote_edges = {};

                    if (config_.polled_wait_for_edge_collector) {
                        remote_edges = config_.polled_wait_for_edge_collector(shard_id, endpoint);
                    } else {
                        themis::sharding::ShardRPCClient::Config rpc_cfg;
                        rpc_cfg.endpoint = endpoint;
                        rpc_cfg.shard_id = shard_id;
                        const auto timeout_ms = std::max<int64_t>(
                            1, config_.deadlock_detection_interval.count() / 2);
                        rpc_cfg.timeout_ms = static_cast<int>(
                            std::min<int64_t>(timeout_ms, std::numeric_limits<int>::max()));
                        rpc_cfg.max_retries  = 1;
                        rpc_cfg.enable_circuit_breaker = false;

                        themis::sharding::ShardRPCClient client(rpc_cfg);
                        const auto rpc_edges = client.collectWaitForEdges();
                        remote_edges.reserve(rpc_edges.size());
                        for (const auto& edge : rpc_edges) {
                            remote_edges.push_back({
                                edge.waiting_transaction_id,
                                edge.blocking_transaction_id
                            });
                        }
                    }

                    for (const auto& edge : remote_edges) {
                        if (edge.waiting_transaction_id.empty() ||
                            edge.blocking_transaction_id.empty() ||
                            edge.waiting_transaction_id == edge.blocking_transaction_id) {
                            continue;
                        }

                        // Only merge remote edges that reference known live
                        // transactions tracked by this coordinator. Unknown or
                        // finished transaction IDs cannot be resolved locally
                        // and would otherwise create false-positive cycles.
                        bool include_edge = false;
                        {
                            std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
                            const auto waiting_it = transactions_.find(edge.waiting_transaction_id);
                            const auto blocking_it = transactions_.find(edge.blocking_transaction_id);
                            if (waiting_it != transactions_.end() &&
                                blocking_it != transactions_.end()) {
                                const auto waiting_state = waiting_it->second.state;
                                const auto blocking_state = blocking_it->second.state;
                                const bool waiting_live =
                                    waiting_state == TransactionState::ACTIVE ||
                                    waiting_state == TransactionState::PREPARING;
                                const bool blocking_live =
                                    blocking_state == TransactionState::ACTIVE ||
                                    blocking_state == TransactionState::PREPARING ||
                                    blocking_state == TransactionState::PREPARED;
                                include_edge = waiting_live && blocking_live;
                            }
                        }
                        if (!include_edge) {
                            continue;
                        }

                        graph[edge.waiting_transaction_id].push_back(
                            edge.blocking_transaction_id);
                        spdlog::trace(
                            "Wait-for edge (polled from {}): {} -> {}",
                            shard_id,
                            edge.waiting_transaction_id,
                            edge.blocking_transaction_id);
                    }
                } catch (const std::exception& ex) {
                    spdlog::debug(
                        "Deadlock polling from shard {} ({}) skipped: {}",
                        shard_id, endpoint, ex.what());
                }
            }
        }

        if (graph.empty()) {
            continue;  // No active transactions with potential conflicts
        }

        // collectCycles() returns one set per independent cycle (SCC). Each
        // independent deadlock requires its own victim; selecting one global
        // victim would leave concurrent independent cycles unresolved until
        // the next detection round.
        const auto cycles = collectCycles(graph);

        for (const auto& cycle_nodes : cycles) {
            std::vector<std::string> deadlocked_txns(
                cycle_nodes.begin(), cycle_nodes.end());

            spdlog::warn("Deadlock detected involving {} transactions",
                        deadlocked_txns.size());

            deadlocked_transactions_++;

            // Select deadlock victim according to configured policy.
            std::string victim_id = {};
            std::vector<std::pair<std::string, std::chrono::system_clock::time_point>> candidates;
            {
                std::lock_guard<std::timed_mutex> lock(transactions_mutex_);

                for (const auto& txn_id : deadlocked_txns) {
                    auto it = transactions_.find(txn_id);
                    if (it != transactions_.end()) {
                        candidates.emplace_back(txn_id, it->second.start_time);
                    }
                }
            }

            if (!candidates.empty()) {
                switch (config_.deadlock_victim_policy) {
                    case DeadlockVictimPolicy::YOUNGEST: {
                        victim_id = std::max_element(
                            candidates.begin(),
                            candidates.end(),
                            [](const auto& lhs, const auto& rhs) {
                                return lhs.second < rhs.second;
                            })->first;
                        break;
                    }
                    case DeadlockVictimPolicy::OLDEST: {
                        victim_id = std::min_element(
                            candidates.begin(),
                            candidates.end(),
                            [](const auto& lhs, const auto& rhs) {
                                return lhs.second < rhs.second;
                            })->first;
                        break;
                    }
                    case DeadlockVictimPolicy::RANDOM: {
                        thread_local std::mt19937 rng{std::random_device{}()};
                        std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
                        victim_id = candidates[dist(rng)].first;
                        break;
                    }
                    default:
                        break;
                    }
                }

            if (!victim_id.empty()) {
                spdlog::warn("Aborting transaction {} to resolve deadlock", victim_id);
                abort(victim_id);
            }
        }
    }
    
    spdlog::debug("Deadlock detection thread stopped");
}

std::map<std::string, std::vector<std::string>> 
CrossShardTransactionCoordinator::buildWaitForGraph() const {
    std::map<std::string, std::vector<std::string>> graph;
    
    /**
     * @brief Lock.
     * @param[in] transactions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);

    // Build wait-for graph from explicit cross-shard wait reports.
    // Edge: waiting_txn -> blocking_txn.
    for (const auto& [waiting_txn_id, blockers] : distributed_wait_for_edges_) {
        const auto waiting_it = transactions_.find(waiting_txn_id);
        if (waiting_it == transactions_.end()) {
            continue;
        }
        const auto waiting_state = waiting_it->second.state;
        if (waiting_state != TransactionState::ACTIVE &&
            waiting_state != TransactionState::PREPARING) {
            continue;
        }

        for (const auto& blocking_txn_id : blockers) {
            const auto blocking_it = transactions_.find(blocking_txn_id);
            if (blocking_it == transactions_.end()) {
                continue;
            }
            const auto blocking_state = blocking_it->second.state;
            if (blocking_state != TransactionState::ACTIVE &&
                blocking_state != TransactionState::PREPARING &&
                blocking_state != TransactionState::PREPARED) {
                continue;
            }

            graph[waiting_txn_id].push_back(blocking_txn_id);
            spdlog::trace("Wait-for edge (distributed): {} -> {}",
                          waiting_txn_id, blocking_txn_id);
        }
    }
    
    spdlog::debug("Built wait-for graph with {} nodes",graph.size());
    
    return graph;
}

/**
 * @brief Clear Distributed Wait Edges Locked.
 * @param[in] transaction_id Identifier of the transaction.
 * @details Calls: erase(), begin(), end(), empty().
 */
void CrossShardTransactionCoordinator::clearDistributedWaitEdgesLocked(
    const std::string& transaction_id
) {
    distributed_wait_for_edges_.erase(transaction_id);
    for (auto it = distributed_wait_for_edges_.begin();
         it != distributed_wait_for_edges_.end();) {
        it->second.erase(transaction_id);
        if (it->second.empty()) {
            it = distributed_wait_for_edges_.erase(it);
        } else {
            ++it;
        }
    }
}

bool CrossShardTransactionCoordinator::detectCycle(
    const std::map<std::string, std::vector<std::string>>& graph,
    const std::string& start_node,
    std::set<std::string>& visited,
    std::set<std::string>& rec_stack
) const {
    if (rec_stack.find(start_node) != rec_stack.end()) {
        return true;  // Cycle detected
    }
    
    if (visited.find(start_node) != visited.end()) {
        return false;  // Already visited, no cycle from here
    }
    
    visited.insert(start_node);
    rec_stack.insert(start_node);
    
    auto it = graph.find(start_node);
    if (it != graph.end()) {
        for (const auto& neighbor : it->second) {
            if (detectCycle(graph, neighbor, visited, rec_stack)) {
                return true;
            }
        }
    }
    
    rec_stack.erase(start_node);
    return false;
}

/**
 * @brief Execute Compensations.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] executed_steps Input parameter.
 * @param[in] compensations Input parameter.
 * @details Calls: spdlog::info(), size(), empty(), contains(), spdlog::error(), wal_lock(), logCompensate(), spdlog::warn().
 */
void CrossShardTransactionCoordinator::executeCompensations(
    const std::string& transaction_id,
    const std::vector<nlohmann::json>& executed_steps,
    const std::vector<nlohmann::json>& compensations
) {
    spdlog::info("Executing compensations for SAGA transaction {} ({} steps to compensate)", 
                transaction_id,executed_steps.size());
    
    // Execute compensations in reverse order
    // Using index-based loop to access both executed_steps and compensations arrays
    // Reverse iterators not used here because we need synchronized access to both arrays
    if (!executed_steps.empty()) {
        for (size_t j = executed_steps.size(); j > 0; --j) {
            const size_t idx = j - 1;
            const auto& compensation = compensations[idx];
            
            if (!compensation.contains("shard_id") || !compensation.contains("operation")) {
                spdlog::error("Compensation {} missing shard_id or operation", idx);
                continue;
            }
            
            std::string shard_id = compensation["shard_id"];
            nlohmann::json operation = compensation["operation"];
            
            spdlog::info("Executing compensation {} on shard {} for transaction {}", 
                        idx, shard_id, transaction_id);
            
            // Phase 2.3.4: Log compensation to WAL
            {
                std::lock_guard<std::timed_mutex> wal_lock(transactions_mutex_);
                if (transaction_wal_) {
                    try {
                        nlohmann::json comp_data = {
                            {"step", idx},
                            {"operation", operation}
                        };
                        transaction_wal_->logCompensate(transaction_id, shard_id, comp_data);
                        operations_since_snapshot_++;
                    } catch (const std::exception& e) {
                        spdlog::warn("Failed to log COMPENSATE to WAL: {}", e.what());
                    }
                }
            }
            
            try {
            // Snapshot endpoint under lock, then release before RPC + sleep.
            themis::sharding::ShardRPCClient::Config rpc_config;
            {
                std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
                auto it = transactions_.find(transaction_id);
                if (it == transactions_.end()) {
                    spdlog::error("Transaction {} not found during compensation", transaction_id);
                    continue;
                }
                auto& txn = it->second;
                auto participant_it = txn.participants.find(shard_id);
                if (participant_it == txn.participants.end()) {
                    spdlog::error("Shard {} not found in transaction {} participants", 
                                shard_id, transaction_id);
                    continue;
                }
                auto& participant = participant_it->second;
                rpc_config.endpoint       = participant.endpoint;
                rpc_config.timeout_ms     = static_cast<int>(config_.saga_step_timeout.count());
                rpc_config.max_retries    = 3;
                rpc_config.retry_delay_ms = 100;
            }
            // Lock released – all RPC + sleep work happens outside transactions_mutex_.
            themis::sharding::ShardRPCClient rpc_client(rpc_config);

            // Execute the SAGA compensation operation via a dedicated compensate RPC.
            // The operation JSON carries the reverse action (e.g., DELETE to undo INSERT)
            // that the shard will apply idempotently.
            int retries = 0;
            bool success = false;
            
            while (retries <= rpc_config.max_retries) {
                try {
                    success = rpc_client.compensate(transaction_id, operation);
                    
                    if (success) {
                        spdlog::info("Compensation {} completed successfully", idx);
                        break;
                    }
                    
                    // RPC returned a non-success status without throwing — count as
                    // a failed attempt so the bounded retry loop terminates correctly.
                    if (retries < rpc_config.max_retries) {
                        spdlog::warn("Compensation {} not acknowledged (attempt {}/{}). Retrying",
                                   idx, retries + 1, rpc_config.max_retries + 1);
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(rpc_config.retry_delay_ms * (1 << retries))
                        );
                    }
                    retries++;
                    
                } catch (const std::exception& e) {
                    if (retries < rpc_config.max_retries) {
                        spdlog::warn("Compensation {} execution failed (attempt {}/{}): {}. Retrying", 
                                   idx, retries + 1, rpc_config.max_retries + 1, e.what());
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(rpc_config.retry_delay_ms * (1 << retries))
                        );
                        retries++;
                    } else {
                        spdlog::error("Compensation {} execution failed after {} retries: {}", 
                                    idx, rpc_config.max_retries, e.what());
                        break;
                    }
                }
            }
            
            if (!success) {
                spdlog::error("Compensation {} failed - manual intervention may be required", idx);
                // In production, this would be logged to a persistent compensation log
                // for manual intervention or retry
            }
            
            } catch (const std::exception& e) {
                spdlog::error("Failed to execute compensation {}: {}", idx, e.what());
            }
        }
    }
    
    spdlog::info("Compensation execution completed for SAGA transaction {}", 
                transaction_id);
}

/**
 * @brief Generate Commit Timestamp.
 * @param[in] txn Input parameter.
 * @return Return value.
 * @details Calls: now(), count(), waitUntil(), std::chrono::nanoseconds(), spdlog::debug(), getUncertainty(), std::chrono::system_clock::now(), time_since_epoch().
 */
int64_t CrossShardTransactionCoordinator::generateCommitTimestamp(
    const CrossShardTransaction& txn
) {
    int64_t commit_timestamp = 0;
    
    // Use TrueTime for MVCC isolation levels
    if ((truetime_ && (txn.isolation_level == IsolationLevel::SNAPSHOT_ISOLATION ||
                      txn.isolation_level == IsolationLevel::SERIALIZABLE))) {
        auto tt_now = truetime_->now();
        commit_timestamp = tt_now.earliest.count();
        
        // Wait until the commit timestamp is definitely after the snapshot timestamp
        // This ensures external consistency: if T1 commits before T2 starts, T2 sees T1's writes
        if (txn.snapshot_timestamp > 0 && commit_timestamp <= txn.snapshot_timestamp) {
            truetime_->waitUntil(std::chrono::nanoseconds(txn.snapshot_timestamp + 1));
            tt_now = truetime_->now();
            commit_timestamp = tt_now.earliest.count();
        }
        
        spdlog::debug("Generated MVCC commit timestamp {} (snapshot: {}, uncertainty: {}ns)",
                     commit_timestamp, txn.snapshot_timestamp,
                     truetime_->getUncertainty().count());
    } else {
        // Fallback to system time for other isolation levels
        commit_timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count();
    }
    
    return commit_timestamp;
}

/**
 * @brief Persist Transaction State.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] state Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), spdlog::error(), log_file(), is_open(), std::chrono::system_clock::now(), time_since_epoch().
 */
bool CrossShardTransactionCoordinator::persistTransactionState(
    const std::string& transaction_id,
    TransactionState state
) {
    std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
    
    auto it = transactions_.find(transaction_id);
    if (it == transactions_.end()) {
        spdlog::error("Cannot persist state for non-existent transaction {}", transaction_id);
        return false;
    }
    
    const auto& txn = it->second;
    if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
        return true;
    }
    
    try {
        // Open transaction log file in append mode
        std::ofstream log_file(transaction_log_path_, std::ios::app);
        if (!log_file.is_open()) {
            spdlog::error("Failed to open transaction log file: {}", transaction_log_path_);
            return false;
        }
        
        // Create log entry
        nlohmann::json log_entry = {
            {"timestamp", std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count()},
            {"transaction_id", transaction_id},
            {"state", static_cast<int>(state)},
            {"protocol", static_cast<int>(txn.protocol)},
            {"isolation_level", static_cast<int>(txn.isolation_level)},
            {"snapshot_timestamp", txn.snapshot_timestamp},
            {"commit_timestamp", txn.commit_timestamp}
        };
        
        // Add participant information
        nlohmann::json participants_json = nlohmann::json::array();
        for (const auto& [shard_id, participant] : txn.participants) {
            participants_json.push_back({
                {"shard_id", shard_id},
                {"endpoint", participant.endpoint},
                {"prepared", participant.prepared},
                {"committed", participant.committed},
                {"aborted", participant.aborted}
            });
        }
        log_entry["participants"] = participants_json;
        
        // Write log entry as a single line (JSONL format)
        log_file << log_entry.dump() << std::endl;
        log_file.close();
        
        spdlog::debug("Persisted transaction {} state: {}", 
                     transaction_id, static_cast<int>(state));
        
        return true;
        
    } catch (const std::exception& e) {
        spdlog::error("Failed to persist transaction state: {}", e.what());
        return false;
    }
}

/**
 * @brief Phase 2.
 * @param[in,out] stats Input/output parameter.
 * @return True when the operation succeeds.
 * @details 3.3: Recover from WAL and snapshot Calls: spdlog::warn(), spdlog::info(), loadLatestSnapshot(), has_value(), value(), verifySnapshot(), spdlog::error(), lock().
 */
bool CrossShardTransactionCoordinator::recoverFromWAL(
    BackendRecoveryStats* stats
) {
    if (!transaction_wal_ || !snapshot_manager_) {
        spdlog::warn("WAL or snapshot manager not available, skipping WAL recovery");
        return true;
    }
    
    spdlog::info("Starting recovery from WAL and snapshot...");
    
    // Step 1: Load latest snapshot
    auto snapshot_opt = snapshot_manager_->loadLatestSnapshot();
    if (snapshot_opt.has_value()) {
        const auto& snapshot = snapshot_opt.value();
        
        // Verify snapshot integrity
        if (!snapshot_manager_->verifySnapshot(snapshot)) {
            spdlog::error("Snapshot integrity check failed, cannot recover");
            return false;
        }
        
        spdlog::info("Loaded snapshot {} with {} active transactions", 
                    snapshot.snapshot_id, snapshot.total_transactions);
        
        auto from_snapshot_protocol = [](::sharding::TransactionProtocol p) -> TransactionProtocol {
            switch (p) {
                case ::sharding::TransactionProtocol::TWO_PHASE_COMMIT:
                    return TransactionProtocol::TWO_PHASE_COMMIT;
                case ::sharding::TransactionProtocol::THREE_PHASE_COMMIT:
                    return TransactionProtocol::THREE_PHASE_COMMIT;
                case ::sharding::TransactionProtocol::SAGA:
                    return TransactionProtocol::SAGA;
                case ::sharding::TransactionProtocol::PERCOLATOR:
                    return TransactionProtocol::PERCOLATOR;
                case ::sharding::TransactionProtocol::CALVIN:
                    return TransactionProtocol::CALVIN;
                default: break;
            }
            return TransactionProtocol::TWO_PHASE_COMMIT;
        };

        auto from_snapshot_state = [](::sharding::TransactionState s) -> TransactionState {
            switch (s) {
                case ::sharding::TransactionState::INITIATED:
                    return TransactionState::ACTIVE;
                case ::sharding::TransactionState::PREPARING:
                    return TransactionState::PREPARING;
                case ::sharding::TransactionState::PREPARED:
                    return TransactionState::PREPARED;
                case ::sharding::TransactionState::PRE_COMMITTING:
                [[fallthrough]];
                case ::sharding::TransactionState::PRE_COMMITTED:
                [[fallthrough]];
                case ::sharding::TransactionState::COMMITTING:
                    return TransactionState::COMMITTING;
                case ::sharding::TransactionState::COMMITTED:
                    return TransactionState::COMMITTED;
                case ::sharding::TransactionState::ABORTING:
                    return TransactionState::ABORTING;
                case ::sharding::TransactionState::ABORTED:
                [[fallthrough]];
                case ::sharding::TransactionState::COMPENSATING:
                [[fallthrough]];
                case ::sharding::TransactionState::COMPENSATED:
                    return TransactionState::ABORTED;
                default: break;
            }
            return TransactionState::UNKNOWN;
        };

        // Restore active transactions from snapshot
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        uint64_t restored_from_snapshot = 0;
        for (const auto& txn_entry : snapshot.active_transactions) {
            CrossShardTransaction txn;
            txn.transaction_id = txn_entry.transaction_id;
            txn.protocol = from_snapshot_protocol(txn_entry.protocol);
            txn.state = from_snapshot_state(txn_entry.state);
            txn.start_time = std::chrono::system_clock::from_time_t(
                txn_entry.start_timestamp / 1000000000);  // Convert from nanoseconds
            
            // Restore participants
            for (const auto& [part_id, part_status] : txn_entry.participant_status) {
                ShardParticipant participant;
                participant.shard_id = part_id;
                participant.prepared = part_status.prepared;
                participant.committed = part_status.committed;
                participant.aborted = part_status.aborted;
                txn.participants[part_id] = participant;
            }
            
            transactions_[txn.transaction_id] = txn;
            if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
                legacy_two_phase_transaction_ids_.insert(txn.transaction_id);
            }
            ++restored_from_snapshot;
        }

        if (stats) {
            stats->snapshot_transactions_restored = restored_from_snapshot;
        }
        
        last_applied_lsn_ = snapshot.last_applied_lsn;
        spdlog::info("Restored {} transactions from snapshot, last LSN: {}", 
                snapshot.total_transactions, last_applied_lsn_.toString());
    } else {
        spdlog::info("No snapshot found, starting with empty state");
        last_applied_lsn_ = LSN(0, 0);
    }
    
    // Step 2: Replay WAL from last_applied_lsn
    try {
        auto wal_entries = transaction_wal_->readEntries(last_applied_lsn_);
        if (!config_.shared_wal_owner) {
            const auto first_required = last_applied_lsn_.offset == 0
                ? LSN{1, 1}
                : LSN{last_applied_lsn_.segment, last_applied_lsn_.offset + 1};
            const auto current = transaction_wal_->getCurrentLSN();
            if ((!wal_entries.empty() && wal_entries.front().lsn > first_required) ||
                (wal_entries.empty() && current > first_required)) {
                legacy_two_phase_recovery_blocked_ = true;
                spdlog::error(
                    "Lifecycle WAL history has a gap after {}; operator reconciliation "
                    "is required before canonical 2PC can accept work",
                    last_applied_lsn_.toString());
                return false;
            }
        }
        if (stats) {
            stats->wal_entries_replayed = wal_entries.size();
        }
        spdlog::info("Replaying {} WAL entries from LSN {}", 
                wal_entries.size(), last_applied_lsn_.toString());
        
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        const auto snapshot_lsn = last_applied_lsn_;
        for (const auto& entry : wal_entries) {
            if (entry.lsn <= snapshot_lsn) {
                continue;
            }
            // Update last_applied_lsn
            last_applied_lsn_ = entry.lsn;
            
            // Find or create transaction
            auto it = transactions_.find(entry.transaction_id);
            if (it == transactions_.end() &&
                entry.type != ::sharding::TransactionWALEntryType::BEGIN &&
                !entry.transaction_id.empty()) {
                legacy_two_phase_recovery_blocked_ = true;
                spdlog::error("Lifecycle WAL record {} has no BEGIN/snapshot identity",
                              entry.transaction_id);
                return false;
            }
            
            switch (entry.type) {
                case ::sharding::TransactionWALEntryType::BEGIN:
                    if (it == transactions_.end()) {
                        CrossShardTransaction txn;
                        txn.transaction_id = entry.transaction_id;
                        txn.protocol = static_cast<TransactionProtocol>(entry.protocol);
                        txn.state = TransactionState::ACTIVE;
                        txn.start_time = std::chrono::system_clock::from_time_t(
                            entry.timestamp / 1000);
                        if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
                            for (const auto& shard : entry.participants) {
                                txn.participants[shard].shard_id = shard;
                            }
                        }
                        transactions_[entry.transaction_id] = txn;
                        if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
                            legacy_two_phase_transaction_ids_.insert(txn.transaction_id);
                        }
                        spdlog::debug("Replayed BEGIN for transaction {}", entry.transaction_id);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::PREPARE:
                    if (it != transactions_.end()) {
                        it->second.state = TransactionState::PREPARING;
                        if (it->second.protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
                            !entry.participant_id.empty()) {
                            it->second.participants[entry.participant_id].shard_id =
                                entry.participant_id;
                        }
                        spdlog::debug("Replayed PREPARE for transaction {}", entry.transaction_id);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::PREPARED:
                    if (it != transactions_.end()) {
                        auto& participant = it->second.participants[entry.participant_id];
                        participant.prepared = entry.vote;
                        spdlog::debug("Replayed PREPARED for transaction {}, participant {}, vote: {}", 
                                    entry.transaction_id, entry.participant_id, entry.vote);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::COMMIT:
                    if (it != transactions_.end()) {
                        if (it->second.protocol == TransactionProtocol::TWO_PHASE_COMMIT &&
                            entry.data.contains("participants")) {
                            for (const auto& shard :
                                 entry.data.at("participants").get<std::vector<std::string>>()) {
                                it->second.participants[shard].shard_id = shard;
                            }
                        }
                        it->second.state = TransactionState::COMMITTING;
                        spdlog::debug("Replayed COMMIT for transaction {}", entry.transaction_id);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::COMMITTED:
                    if (it != transactions_.end()) {
                        auto& participant = it->second.participants[entry.participant_id];
                        participant.committed = true;
                        // Check if all committed
                        bool all_committed = true;
                        for (const auto& [_, p] : it->second.participants) {
                            if (!p.committed) {
                                all_committed = false;
                                break;
                            }
                        }
                        if (all_committed) {
                            it->second.state = TransactionState::COMMITTED;
                            it->second.end_time = std::chrono::system_clock::now();
                        }
                        spdlog::debug("Replayed COMMITTED for transaction {}, participant {}", 
                                    entry.transaction_id, entry.participant_id);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::ABORT:
                    if (it != transactions_.end()) {
                        it->second.state = TransactionState::ABORTING;
                        spdlog::debug("Replayed ABORT for transaction {}", entry.transaction_id);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::ABORTED:
                    if (it != transactions_.end()) {
                        bool all_aborted = true;
                        if (it->second.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
                            if (!entry.participant_id.empty()) {
                                it->second.participants[entry.participant_id].aborted = true;
                            }
                            all_aborted = !it->second.participants.empty() &&
                                std::all_of(
                                    it->second.participants.begin(), it->second.participants.end(),
                                    [](const auto& participant) {
                                        return participant.second.aborted;
                                    });
                        }
                        it->second.state = all_aborted
                            ? TransactionState::ABORTED : TransactionState::ABORTING;
                        if (all_aborted) {
                            it->second.end_time = std::chrono::system_clock::now();
                        }
                        spdlog::debug("Replayed ABORTED for transaction {}", entry.transaction_id);
                    }
                    break;
                    
                case ::sharding::TransactionWALEntryType::COMPENSATE:
                    if (it != transactions_.end()) {
                        spdlog::debug("Replayed COMPENSATE for transaction {}", entry.transaction_id);
                        // SAGA compensation - store in metadata
                        it->second.compensations[entry.participant_id] = entry.data;
                    }
                    break;
                default: break;
            }
        }
        
        spdlog::info("WAL replay complete, {} transactions in memory",transactions_.size());
        
    } catch (const std::exception& e) {
        spdlog::error("Failed to replay WAL: {}", e.what());
        return false;
    }
    
    // Step 3: Classify in-flight transactions and report resume candidates.
    auto now = std::chrono::system_clock::now();
    std::vector<std::string> transactions_to_resume;
    std::vector<std::string> transactions_to_timeout;

    {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        for (const auto& [txn_id, txn] : transactions_) {
            if ((legacy_two_phase_transaction_ids_.count(txn_id) ||
                 txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) &&
                txn.state != TransactionState::COMMITTED &&
                txn.state != TransactionState::ABORTED) {
                legacy_two_phase_recovery_blocked_ = true;
                if (stats) {
                    ++stats->in_doubt_transactions;
                    ++stats->pending_transactions;
                }
                spdlog::error(
                    "Legacy 2PC transaction {} has unresolved TransactionWAL state; "
                    "operator resolution is required, canonical replay cannot invent a decision",
                    txn_id);
                continue;
            }
            // Check for timeout (default: 5 minutes)
            auto age = std::chrono::duration_cast<std::chrono::seconds>(now - txn.start_time);
            if (age.count() > 300) {  // 5 minutes
                spdlog::warn("Transaction {} is stale (age: {}s); recording timeout handling "
                             "candidate",
                             txn_id, age.count());
                transactions_to_timeout.push_back(txn_id);
                continue;
            }

            switch (txn.state) {
                case TransactionState::PREPARING:
                    spdlog::info("Transaction {} recovered in PREPARING state; resume candidate only",
                                txn_id);
                    transactions_to_resume.push_back(txn_id);
                    break;
                case TransactionState::PREPARED:
                    spdlog::info("Transaction {} recovered in PREPARED state; resume candidate only",
                                txn_id);
                    transactions_to_resume.push_back(txn_id);
                    break;
                case TransactionState::COMMITTING:
                    spdlog::info("Transaction {} recovered in COMMITTING state; resume candidate only",
                                txn_id);
                    transactions_to_resume.push_back(txn_id);
                    break;
                case TransactionState::ABORTING:
                    spdlog::info("Transaction {} recovered in ABORTING state; resume candidate only",
                                txn_id);
                    transactions_to_resume.push_back(txn_id);
                    break;
                case TransactionState::COMMITTED:
                [[fallthrough]];
                case TransactionState::ABORTED:
                    // Final states - can be cleaned up eventually
                    break;
                default:
                    break;
            }
        }

        if (stats) {
            stats->in_doubt_transactions = static_cast<uint64_t>(std::count_if(
                transactions_.begin(),
                transactions_.end(),
                [](const auto& kv) {
                    const auto state = kv.second.state;
                    return state != TransactionState::COMMITTED &&
                           state != TransactionState::ABORTED;
                }));
        }
    }
    
    // Phase 2.3.4: Actually resume transactions (done outside lock to avoid deadlock)
    if (!transactions_to_timeout.empty()) {
        spdlog::info("Aborting {} stale transactions",transactions_to_timeout.size());
        for (const auto& txn_id : transactions_to_timeout) {
            try {
                // Log timeout abort
                if (transaction_wal_) {
                    transaction_wal_->logAbort(txn_id, "recovery_timeout");
                }
                // Will be aborted in background
            } catch (const std::exception& e) {
                if (stats) {
                    ++stats->failed_operations;
                }
                spdlog::error("Failed to abort stale transaction {}: {}", txn_id, e.what());
            }
        }
    }
    
    if (!transactions_to_resume.empty()) {
        spdlog::info("{} in-flight transactions require external protocol resumption; "
                     "automatic phase-two re-drive is not implemented",
                     transactions_to_resume.size());
        // The current recovery backend only reports these candidates; it does
        // not automatically restart the protocol or re-send phase-two RPCs.
    }
    
    if (stats) {
        stats->stale_transactions_detected = transactions_to_timeout.size();
        stats->resume_candidates = transactions_to_resume.size();
        stats->pending_transactions +=
            stats->stale_transactions_detected + stats->resume_candidates;
    }

    spdlog::info("Transaction coordinator recovery complete");
    return !legacy_two_phase_recovery_blocked_;
}

/**
 * @brief Phase 2.
 * @details 3.3: Create periodic snapshot Calls: lock(), to_snapshot_protocol(), to_snapshot_state(), time_since_epoch(), count(), empty(), push_back(), std::chrono::system_clock::now().
 */
void CrossShardTransactionCoordinator::createPeriodicSnapshot() {
    if (!transaction_wal_ || !snapshot_manager_) {
        return;
    }
    
    try {
        std::lock_guard<std::timed_mutex> lock(transactions_mutex_);
        
        // Convert active transactions to snapshot format
        auto to_snapshot_protocol = [](TransactionProtocol p) -> ::sharding::TransactionProtocol {
            switch (p) {
                case TransactionProtocol::TWO_PHASE_COMMIT:
                    return ::sharding::TransactionProtocol::TWO_PHASE_COMMIT;
                case TransactionProtocol::THREE_PHASE_COMMIT:
                    return ::sharding::TransactionProtocol::THREE_PHASE_COMMIT;
                case TransactionProtocol::SAGA:
                    return ::sharding::TransactionProtocol::SAGA;
                case TransactionProtocol::PERCOLATOR:
                    return ::sharding::TransactionProtocol::PERCOLATOR;
                case TransactionProtocol::CALVIN:
                    return ::sharding::TransactionProtocol::CALVIN;
                default: break;
            }
            return ::sharding::TransactionProtocol::TWO_PHASE_COMMIT;
        };

        auto to_snapshot_state = [](TransactionState s) -> ::sharding::TransactionState {
            switch (s) {
                case TransactionState::ACTIVE:
                    return ::sharding::TransactionState::INITIATED;
                case TransactionState::PREPARING:
                    return ::sharding::TransactionState::PREPARING;
                case TransactionState::PREPARED:
                    return ::sharding::TransactionState::PREPARED;
                case TransactionState::COMMITTING:
                    return ::sharding::TransactionState::COMMITTING;
                case TransactionState::COMMITTED:
                    return ::sharding::TransactionState::COMMITTED;
                case TransactionState::ABORTING:
                    return ::sharding::TransactionState::ABORTING;
                case TransactionState::ABORTED:
                    return ::sharding::TransactionState::ABORTED;
                case TransactionState::UNKNOWN:
                    return ::sharding::TransactionState::ABORTING;
                default: break;
            }
            return ::sharding::TransactionState::INITIATED;
        };

        std::vector<::sharding::TransactionSnapshotEntry> active_txns = {};

        for (const auto& [txn_id, txn] : transactions_) {
            if (txn.protocol == TransactionProtocol::TWO_PHASE_COMMIT) {
                continue;
            }
            // Only snapshot non-final transactions
            if (txn.protocol != TransactionProtocol::TWO_PHASE_COMMIT &&
                txn.state != TransactionState::COMMITTED &&
                txn.state != TransactionState::ABORTED) {
                
                ::sharding::TransactionSnapshotEntry entry;
                entry.transaction_id = txn.transaction_id;
                entry.protocol = to_snapshot_protocol(txn.protocol);
                entry.state = to_snapshot_state(txn.state);
                entry.start_timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    txn.start_time.time_since_epoch()).count();
                entry.coordinator_id = config_.coordinator_id.empty()
                    ? "unknown-coordinator"
                    : config_.coordinator_id;
                
                // Add participants
                for (const auto& [shard_id, participant] : txn.participants) {
                    entry.participants.push_back(shard_id);
                    
                    ::sharding::ParticipantStatus status;
                    status.participant_id = shard_id;
                    status.prepared = participant.prepared;
                    status.committed = participant.committed;
                    status.aborted = participant.aborted;
                    status.response_data = participant.error_message;
                    status.timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count();
                    
                    entry.participant_status[shard_id] = status;
                }
                
                active_txns.push_back(entry);
            }
        }
        
        // Create snapshot
        auto snapshot_lsn = transaction_wal_->getCurrentLSN();
        if (snapshot_lsn.offset > 0) {
            snapshot_lsn.offset--;
        }
        auto snapshot_id = snapshot_manager_->createSnapshot(
            config_.coordinator_id.empty() ? "unknown-coordinator" : config_.coordinator_id,
            snapshot_lsn,
            active_txns
        );
        
        if (snapshot_id.has_value()) {
            operations_since_snapshot_ = 0;
            spdlog::info("Created transaction snapshot {} with {} active transactions", 
                        snapshot_id.value(),active_txns.size());
        } else {
            spdlog::error("Failed to create transaction snapshot");
        }
         
    } catch (const std::exception& e) {
        spdlog::error("Failed to create periodic snapshot: {}", e.what());
    }
 }

// ============================================================================
// PercolatorCoordinator implementation
// ============================================================================

PercolatorCoordinator::PercolatorCoordinator(
    const Config& config,
    std::shared_ptr<themis::sharding::TrueTime> truetime,
    TransactionWAL* wal
)
    : config_(config)
    , truetime_(std::move(truetime))
    , wal_(wal)
{
}

int64_t PercolatorCoordinator::computeCommitTimestamp() const {
    if (truetime_) {
        // Use the *latest* bound so that the commit timestamp is definitely
        // after any concurrent read that obtained a snapshot.
        return truetime_->now_with_uncertainty().latest.count();
    }
    // Fallback: wall clock in nanoseconds.
    return static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count()
    );
}

void PercolatorCoordinator::commitWait(int64_t commit_ts_ns) const {
    if (!truetime_) {
        return; // No TrueTime → no commit-wait required.
    }

    // Percolator commit-wait: wait until commit_ts is definitely in the past.
    // commit_ts_ns was drawn from now_with_uncertainty().latest, which already
    // incorporates the uncertainty bound.  Calling waitUntil(commit_ts) is
    // therefore sufficient to guarantee TT.now().earliest > commit_ts.
    truetime_->waitUntil(std::chrono::nanoseconds(commit_ts_ns));
}

/**
 * @brief Execute.
 * @param[in,out] txn Input/output parameter.
 * @param[in] prepare_fn Input parameter.
 * @param[in] commit_fn Input parameter.
 * @param[in] abort_fn Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::info(), empty(), spdlog::error(), std::min(), std::chrono::milliseconds(), spdlog::debug(), count(), std::this_thread::sleep_for().
 */
bool PercolatorCoordinator::execute(
    CrossShardTransaction& txn,
    SendPrepareFn prepare_fn,
    SendCommitFn  commit_fn,
    SendAbortFn   abort_fn
) {
    spdlog::info("[Percolator] Starting Percolator commit for transaction {}",
                 txn.transaction_id);

    if (txn.participants.empty()) {
        spdlog::error("[Percolator] No participants in transaction {}",
                      txn.transaction_id);
        return false;
    }

    // Base retry delay and maximum shift for exponential backoff.
    // Backoff = BASE_RETRY_DELAY_MS * 2^(attempt-1), capped at lock_timeout.
    static constexpr uint32_t BASE_RETRY_DELAY_MS  = 10;
    static constexpr uint32_t MAX_BACKOFF_SHIFT     = 20; // caps at ~10 s before lock_timeout clip

    // Helper: acquire a lock on one shard with retry/backoff honoring
    // config_.max_retries and config_.lock_timeout.
    auto acquire_lock = [&](const std::string& shard_id) -> bool {
        for (uint32_t attempt = 0; attempt <= config_.max_retries; ++attempt) {
            if (attempt > 0) {
                // Exponential backoff capped at lock_timeout.
                // Guard the left-shift against overflow by capping the exponent.
                const uint32_t shift = std::min(attempt - 1, MAX_BACKOFF_SHIFT);
                auto delay = std::min(
                    config_.lock_timeout,
                    std::chrono::milliseconds(BASE_RETRY_DELAY_MS) * (1 << shift)
                );
                spdlog::debug("[Percolator] Retry {} for lock on shard {} (delay {}ms)",
                              attempt, shard_id, delay.count());
                std::this_thread::sleep_for(delay);
            }
            if (prepare_fn(shard_id, txn.transaction_id)) {
                return true;
            }
        }
        return false;
    };

    // ------------------------------------------------------------------
    // Phase 1 – PreWrite: acquire locks (secondary shards first, primary last).
    // ------------------------------------------------------------------
    const std::string primary_shard_id = txn.participants.begin()->first;

    std::vector<std::string> locked_shards;

    // Lock secondary shards first.
    for (auto& [shard_id, participant] : txn.participants) {
        if (shard_id == primary_shard_id) {
            continue;
        }

        spdlog::debug("[Percolator] Acquiring lock on secondary shard {} for txn {}",
                      shard_id, txn.transaction_id);

        bool locked = acquire_lock(shard_id);
        if (!locked) {
            spdlog::error("[Percolator] Lock acquisition failed on shard {} for txn {} "
                          "after {} retries",
                          shard_id, txn.transaction_id, config_.max_retries);
            for (const auto& ls : locked_shards) {
                abort_fn(ls, txn.transaction_id);
            }
            return false;
        }

        locked_shards.push_back(shard_id);
        participant.prepared = true;
    }

    // Lock the primary shard.
    spdlog::debug("[Percolator] Acquiring lock on primary shard {} for txn {}",
                  primary_shard_id, txn.transaction_id);

    bool primary_locked = acquire_lock(primary_shard_id);
    if (!primary_locked) {
        spdlog::error("[Percolator] Primary shard lock failed for txn {} after {} retries",
                      txn.transaction_id, config_.max_retries);
        for (const auto& ls : locked_shards) {
            abort_fn(ls, txn.transaction_id);
        }
        return false;
    }

    locked_shards.push_back(primary_shard_id);
    txn.participants.begin()->second.prepared = true;
    txn.state = TransactionState::PREPARED;

    // Log PREPARED state to WAL for crash-recovery.
    if (wal_) {
        try {
            nlohmann::json lock_meta = {
                {"protocol", "Percolator"},
                {"primary", primary_shard_id},
                {"locks_acquired", locked_shards}
            };
            wal_->logPrepare(txn.transaction_id, primary_shard_id, lock_meta);
        } catch (const std::exception& e) {
            spdlog::warn("[Percolator] WAL logPrepare failed: {}", e.what());
        }
    }

    spdlog::info("[Percolator] All locks acquired for txn {}", txn.transaction_id);

    // ------------------------------------------------------------------
    // Phase 2 – Assign TrueTime commit timestamp and perform commit-wait.
    // ------------------------------------------------------------------
    txn.state = TransactionState::COMMITTING;

    const int64_t commit_ts = computeCommitTimestamp();
    txn.commit_timestamp = commit_ts;

    spdlog::info("[Percolator] Commit timestamp for txn {} = {}",
                 txn.transaction_id, commit_ts);

    // Log commit decision to WAL (primary commit record).
    if (wal_) {
        try {
            nlohmann::json commit_meta = {
                {"protocol", "Percolator"},
                {"primary", primary_shard_id},
                {"commit_timestamp", commit_ts}
            };
            wal_->logCommit(txn.transaction_id, commit_meta);
        } catch (const std::exception& e) {
            spdlog::warn("[Percolator] WAL logCommit failed: {}", e.what());
        }
    }

    // Commit-wait: ensure commit_ts is definitely in the past before revealing it.
    commitWait(commit_ts);

    // ------------------------------------------------------------------
    // Phase 3 – Commit primary, then secondaries (releases locks).
    // ------------------------------------------------------------------
    bool primary_committed = commit_fn(primary_shard_id, txn.transaction_id);
    if (!primary_committed) {
        spdlog::error("[Percolator] Primary shard commit failed for txn {}",
                      txn.transaction_id);
        for (const auto& ls : locked_shards) {
            abort_fn(ls, txn.transaction_id);
        }
        return false;
    }

    txn.participants.begin()->second.committed = true;
    spdlog::info("[Percolator] Primary committed for txn {}", txn.transaction_id);

    // Commit secondaries (lock cleanup; can be retried asynchronously).
    for (auto& [shard_id, participant] : txn.participants) {
        if (shard_id == primary_shard_id) {
            continue;
        }

        bool committed = commit_fn(shard_id, txn.transaction_id);
        participant.committed = committed;

        if (committed) {
            // Log COMMITTED only after the RPC succeeds to preserve WAL integrity.
            if (wal_) {
                try {
                    wal_->logCommitted(txn.transaction_id, shard_id);
                } catch (const std::exception& e) {
                    spdlog::warn("[Percolator] WAL logCommitted failed for shard {}: {}",
                                 shard_id, e.what());
                }
            }
        } else {
            spdlog::warn("[Percolator] Secondary shard {} commit failed for txn {} "
                         "(will be cleaned up by background worker)",
                         shard_id, txn.transaction_id);
        }
    }

    spdlog::info("[Percolator] Transaction {} committed successfully", txn.transaction_id);
    return true;
}

/**
 * @brief Clean Stale Locks.
 * @param[in] stale_txn_ids Input parameter.
 * @param[in,out] coordinator Input/output parameter.
 * @return Return value.
 * @details Calls: getTransaction(), has_value(), std::chrono::system_clock::now(), spdlog::info(), count(), logAbort(), spdlog::warn(), what().
 */
size_t PercolatorCoordinator::cleanStaleLocks(
    const std::vector<std::string>& stale_txn_ids,
    CrossShardTransactionCoordinator& coordinator
) {
    size_t cleaned = 0;

    for (const auto& txn_id : stale_txn_ids) {
        auto txn_opt = coordinator.getTransaction(txn_id);
        if (!txn_opt.has_value()) {
            continue;
        }

        const auto& txn = *txn_opt;

        // Only abort Percolator transactions that are stuck in PREPARING or PREPARED.
        if (txn.protocol != TransactionProtocol::PERCOLATOR) {
            continue;
        }

        if (txn.state != TransactionState::PREPARING &&
            txn.state != TransactionState::PREPARED) {
            continue;
        }

        const auto age = std::chrono::system_clock::now() - txn.start_time;
        if (age < config_.stale_lock_threshold) {
            continue;
        }

        spdlog::info("[Percolator] Cleaning stale lock for txn {} (age {}s)",
                     txn_id,
                     std::chrono::duration_cast<std::chrono::seconds>(age).count());

        // Log the abort to WAL before issuing it.
        if (wal_) {
            try {
                wal_->logAbort(txn_id, "stale_lock_cleanup");
            } catch (const std::exception& e) {
                spdlog::warn("[Percolator] WAL logAbort failed for {}: {}", txn_id, e.what());
            }
        }

        if (coordinator.abort(txn_id)) {
            ++cleaned;
            spdlog::info("[Percolator] Stale lock cleaned for txn {}", txn_id);
        } else {
            spdlog::warn("[Percolator] Failed to clean stale lock for txn {}", txn_id);
        }
    }

    spdlog::info("[Percolator] cleanStaleLocks: cleaned {} / {} stale locks",
                 cleaned,stale_txn_ids.size());
    return cleaned;
}

/**
 * @brief 3PC Non-blocking support methods
 * @details Calls: spdlog::info(), load(), lk(), empty(), std::this_thread::sleep_for(), std::chrono::milliseconds(), std::move(), spdlog::debug().
 */
void CrossShardTransactionCoordinator::preCommitRetryThread() {
    spdlog::info("3PC PreCommit retry thread started");
    
    while (running_.load()) {
        // Check for deferred PreCommits to retry
        std::map<std::string, std::vector<std::string>> retries;
        
        {
            std::lock_guard<std::mutex> lk(deferred_mutex_);
            if (deferred_precommits_.empty()) {
                // Nothing to retry, sleep and continue
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
            }
            
            // Move all deferred PreCommits to local copy
            retries = std::move(deferred_precommits_);
        }
        
        // Process each transaction with failed PreCommits
        for (const auto& [txn_id, failed_shards] : retries) {
            if (!running_.load()) {
                break;
            }
            
            spdlog::debug("Attempting PreCommit retry for transaction {} ({} shards)",
                        txn_id,failed_shards.size());
            
            // Get the transaction
            auto txn_opt = getTransaction(txn_id);
            if (!txn_opt) {
                spdlog::warn("Transaction {} not found during PreCommit retry, skipping",
                           txn_id);
                continue;
            }
            
            auto& txn = *txn_opt;
            
            // Only retry if still in PREPARED or COMMITTING state
            if (txn.state != TransactionState::PREPARED && 
                txn.state != TransactionState::COMMITTING) {
                spdlog::debug("Transaction {} no longer in retryable state ({}), skipping",
                           txn_id, static_cast<int>(txn.state));
                continue;
            }
            
            // Snapshot the PreCommit callback under the lock
            PreCommitRpcFn precommit_cb;
            {
                std::lock_guard<std::mutex> lk(callbacks_mutex_);
                precommit_cb = precommit_callback_;
            }
            
            if (!precommit_cb) {
                spdlog::error("PreCommit retry: No callback configured, cannot retry");
                continue;
            }
            
            // Retry PreCommit for failed shards
            bool all_recovered = true;
            for (const auto& shard_id : failed_shards) {
                try {
                    bool success = precommit_cb(shard_id, txn_id);
                    if (!success) {
                        spdlog::warn("PreCommit retry failed for shard {} in txn {}",
                                   shard_id, txn_id);
                        all_recovered = false;
                    } else {
                        spdlog::info("PreCommit retry succeeded for shard {} in txn {}",
                                   shard_id, txn_id);
                        // Mark participant as precommitted
                        std::lock_guard<std::timed_mutex> txn_lk(transactions_mutex_);
                        auto txn_it = transactions_.find(txn_id);
                        if (txn_it != transactions_.end()) {
                            txn_it->second.participants[shard_id].precommitted = true;
                        }
                    }
                } catch (const std::exception& ex) {
                    spdlog::error("PreCommit retry threw for shard {} txn={}: {}",
                                shard_id, txn_id, ex.what());
                    all_recovered = false;
                } catch (...) {
                    spdlog::error("PreCommit retry threw unknown exception for shard {} txn={}",
                                shard_id, txn_id);
                    all_recovered = false;
                }
            }
            
            if (all_recovered) {
                // All shards recovered, transaction can proceed to DoCommit
                spdlog::info("All PreCommits recovered for transaction {}, "
                           "proceeding to DoCommit", txn_id);
                
                // Transition to COMMITTING state if not already
                {
                    std::lock_guard<std::timed_mutex> txn_lk(transactions_mutex_);
                    auto txn_it = transactions_.find(txn_id);
                    if (txn_it != transactions_.end() && 
                        txn_it->second.state == TransactionState::PREPARED) {
                        txn_it->second.state = TransactionState::COMMITTING;
                    }
                }
                
                // Trigger commit
                commit(txn_id);
            } else {
                // Some shards still failing, reschedule for later retry
                spdlog::warn("Partial PreCommit recovery for transaction {}, "
                           "rescheduling remaining shards", txn_id);
                
                std::vector<std::string> still_failed = {};

                for (const auto& shard_id : failed_shards) {
                    auto txn_snapshot = getTransaction(txn_id);
                    if (txn_snapshot) {
                        const auto& txn_state = *txn_snapshot;
                        const auto participant_it = txn_state.participants.find(shard_id);
                        if (participant_it != txn_state.participants.end() &&
                            !participant_it->second.precommitted) {
                            still_failed.push_back(shard_id);
                        }
                    }
                }
                
                if (!still_failed.empty()) {
                    std::lock_guard<std::mutex> def_lk(deferred_mutex_);
                    deferred_precommits_[txn_id] = still_failed;
                }
            }
        }
        
        // Small delay to prevent busy waiting
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    
    spdlog::info("3PC PreCommit retry thread stopped");
}

// ============================================================================
// Distributed SSI API
// ============================================================================

/**
 * @brief Register Shard Read Set.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] predicates Input parameter.
 */
void CrossShardTransactionCoordinator::registerShardReadSet(
    const std::string& transaction_id,
    const std::string& shard_id,
    const std::vector<CrossShardPredicateLock>& predicates)
{
    // Only track SERIALIZABLE transactions — early-exit for others to avoid
    // overhead on the common non-serializable path.
    {
        /**
         * @brief Lk.
         * @param[in] transactions_mutex_ Input parameter.
         * @param[in] defer_lock Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::timed_mutex> lk(transactions_mutex_, std::defer_lock);
        if (lk.try_lock_for(config_.lock_timeout)) {
            auto it = transactions_.find(transaction_id);
            if (it == transactions_.end() ||
                it->second.isolation_level != IsolationLevel::SERIALIZABLE) {
                return;
            }
        }
    }
    ssi_manager_.registerReadSet(transaction_id, shard_id, predicates);
}

/**
 * @brief Register Shard Write Set.
 * @param[in] transaction_id Identifier of the transaction.
 * @param[in] shard_id Identifier of the shard.
 * @param[in] keys Input parameter.
 */
void CrossShardTransactionCoordinator::registerShardWriteSet(
    const std::string& transaction_id,
    const std::string& shard_id,
    const std::vector<std::string>& keys)
{
    ssi_manager_.registerWriteSet(transaction_id, shard_id, keys);
}

std::vector<CrossShardSSIConflict>
CrossShardTransactionCoordinator::validateCrossShardSSI(
    const std::string& transaction_id) const
{
    return ssi_manager_.validateAtPrepare(transaction_id);
}

/**
 * @brief Set SSIConfig.
 * @param[in] config Input parameter.
 */
void CrossShardTransactionCoordinator::setSSIConfig(
    const CrossShardSSIManager::Config& config)
{
    ssi_manager_.setConfig(config);
}

CrossShardSSIManager::Config
CrossShardTransactionCoordinator::getSSIConfig() const
{
    return ssi_manager_.getConfig();
}

} // namespace sharding
} // namespace themisdb
