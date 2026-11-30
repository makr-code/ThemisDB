/**
 * @file recoverable_two_phase_coordinator.h
 * @brief Two-phase commit coordinator with WAL-based crash recovery.
 *
 * Extends the base 2PC coordinator with a durable write-ahead log
 * so that in-doubt transactions survive coordinator crashes.
 */

// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Unified 2PC Recovery Interface — shared contract for all 2PC coordinators.
//
// Multiple independent coordinator implementations exist in ThemisDB:
//   1. TwoPhaseCommitCoordinator      (sharding/two_phase_commit_coordinator.h)
//   2. CrossShardTransactionCoordinator (sharding/cross_shard_transaction.h)
//   3. DistributedTransactionCoordinator (sharding/distributed_transaction.h)
//   4. GlobalTransactionManager       (transaction/global_transaction_manager.h)
//   5. DistributedTransactionManager  (transaction/distributed_transaction_manager.h)
//
// This header provides:
//   - IRecoverableTwoPhaseCoordinator — extended interface that every coordinator
//     exposes coordinator-local recovery state to a global reporting pass.
//   - GlobalTwoPhaseCommitRecoveryManager — header-only orchestrator that drives
//     one recovery pass across all registered coordinators and returns a
//     unified report.

#pragma once

#include "transaction/in_doubt_recovery_coordinator.h"
#include <cstddef>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace themis::transaction {

// ─────────────────────────────────────────────────────────────────────────────
// Canonical normalized recovery state
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Canonical recovery state used across heterogeneous 2PC coordinators.
 *
 * Each coordinator implementation keeps its own internal state machine.
 * This enum provides a normalized view for global recovery, diagnostics,
 * and interoperability.
 */
enum class RecoverableTwoPhaseState {
    ACTIVE,      ///< Pre-PREPARE transaction; blocks readiness until recovery resolves it.
    PREPARING,   ///< Phase 1 is collecting votes; blocks readiness until recovery resolves it.
    PREPARED,    ///< Participants prepared without a durable final decision; recovery must resolve it.
    COMMITTING,  ///< Durable COMMIT decision exists; Phase 2 remains incomplete.
    ABORTING,    ///< Durable ABORT decision exists; Phase 2 remains incomplete.
    COMPLETED,   ///< Final decision was fully replayed/completed; does not block readiness.
    FAILED,      ///< Recovery cannot progress automatically; blocks readiness.
    UNKNOWN      ///< Coordinator cannot classify the transaction; blocks readiness.
};

// ─────────────────────────────────────────────────────────────────────────────
// Per-transaction recovery snapshot
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Normalized per-transaction snapshot exposed by recoverable coordinators.
 *
 * Coordinators fill this struct from their internal state so that the global
 * recovery manager can compute aggregated in-doubt counts without needing
 * to know coordinator-specific types.
 */
struct RecoverableTwoPhaseTransaction {
    std::string              transaction_id;                    ///< Coordinator-local transaction identifier.
    RecoverableTwoPhaseState state = RecoverableTwoPhaseState::UNKNOWN; ///< Canonical recovery state.
    bool                     decision_recorded = false;         ///< True when a durable COMMIT/ABORT decision exists.
    bool                     decision_commit   = false;         ///< Valid when decision_recorded is true.
};

// ─────────────────────────────────────────────────────────────────────────────
// IRecoverableTwoPhaseCoordinator
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Extended recovery interface for globally orchestrated 2PC recovery.
 *
 * Coordinators implementing this contract can participate in a single
 * recovery pass that reports normalized pre/post in-doubt counts while still
 * using their native WAL or snapshot backend internally.
 *
 * The following implementations currently expose this interface:
 * - TwoPhaseCommitCoordinator
 * - CrossShardTransactionCoordinator
 * - DistributedTransactionCoordinator
 * - GlobalTransactionManager
 * - DistributedTransactionManager
 *
 * This shared reporting interface does not select a canonical runtime
 * coordinator, unify their WAL formats, or provide a system readiness gate.
 */
class IRecoverableTwoPhaseCoordinator : public IInDoubtRecoveryCoordinator {
public:
    ~IRecoverableTwoPhaseCoordinator() override = default;

    /**
     * @brief Return a stable coordinator identifier for recovery reports.
     * @return Human-readable coordinator type name (e.g. "TwoPhaseCommitCoordinator").
     */
    [[nodiscard]] virtual std::string recoveryCoordinatorName() const = 0;

    /**
     * @brief Return the durable backend used by this coordinator.
     * @return Backend name such as "WAL", "WAL/snapshot", or "disabled".
     */
    [[nodiscard]] virtual std::string recoveryBackendName() const = 0;

    /**
     * @brief Return the currently known recoverable/non-final transactions.
     *
     * The returned snapshot reflects the coordinator's view at the time of
     * the call. Non-final means any state except COMPLETED. ACTIVE and PREPARING
     * are included because participants may have work to resolve even when no
     * final decision is durable; callers must not treat them as safe to ignore.
     *
     * @return Canonical recovery snapshot for global orchestration.
     */
    [[nodiscard]] virtual std::vector<RecoverableTwoPhaseTransaction>
    getRecoverableTransactions() const = 0;
};

// ─────────────────────────────────────────────────────────────────────────────
// Recovery report types
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Per-coordinator result of a global recovery pass.
 */
struct RecoverableTwoPhaseCoordinatorReport {
    std::string coordinator_name;  ///< Value from recoveryCoordinatorName().
    std::string backend_name;      ///< Value from recoveryBackendName().
    size_t      in_doubt_before = 0; ///< Observed non-final count before recovery; valid when in_doubt_before_known.
    size_t      resolved        = 0; ///< Successfully re-driven count; valid when resolved_known.
    size_t      in_doubt_after  = 0; ///< Observed non-final count after recovery; valid when in_doubt_after_known.
    bool        in_doubt_before_known = false; ///< The before snapshot was obtained successfully.
    bool        resolved_known = false; ///< Recovery returned a count successfully.
    bool        in_doubt_after_known = false; ///< The after snapshot was obtained successfully.
    bool        recovery_failed = false; ///< A coordinator reporting or recovery call threw.
    std::string recovery_error; ///< Diagnostic for the first failed call.
};

/**
 * @brief Aggregate report for a global 2PC recovery pass.
 */
struct GlobalTwoPhaseCommitRecoveryReport {
    size_t coordinator_count = 0; ///< Number of coordinators visited.
    size_t in_doubt_before   = 0; ///< Sum of observed before counts; complete only when in_doubt_before_known.
    size_t resolved          = 0; ///< Sum of returned resolved counts; complete only when resolved_known.
    size_t in_doubt_after    = 0; ///< Sum of observed after counts; complete only when in_doubt_after_known.
    bool in_doubt_before_known = true; ///< Every supplied coordinator yielded a before count.
    bool resolved_known = true; ///< Every supplied coordinator returned a resolved count.
    bool in_doubt_after_known = true; ///< Every supplied coordinator yielded an after count.

    /// Per-coordinator breakdown.
    std::vector<RecoverableTwoPhaseCoordinatorReport> coordinators;

    /// False if a coordinator is missing, a call failed, or a non-COMPLETED transaction remains.
    bool ready_for_service = false;
    bool recovery_failed = false; ///< True if any coordinator recovery failed closed.

    /**
    * @brief Whether startup must remain blocked after the recovery pass.
    * @return True if a coordinator is missing, a call failed, or any non-COMPLETED transaction remains,
    *         including ACTIVE, PREPARING, FAILED, and UNKNOWN states.
    */
    [[nodiscard]] bool startupBlocked() const noexcept {
        return !ready_for_service;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// GlobalTwoPhaseCommitRecoveryManager
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Run one normalized recovery pass across multiple 2PC coordinators.
 *
 * This is a stateless header-only orchestrator. Call recoverAll() once after
 * coordinator restart to drive every registered coordinator through its
 * recovery sequence and obtain a unified report. Callers must withhold service
 * readiness unless ready_for_service is true. Every state except COMPLETED
 * blocks readiness if it remains after the pass, including ACTIVE and
 * PREPARING states without a durable final decision. Each coordinator owns
 * participant communication and timeout policy; this class does not establish
 * cross-coordinator WAL compatibility or multi-process recovery guarantees.
 *
 * Example:
 * @code
 *   std::vector<IRecoverableTwoPhaseCoordinator*> coordinators = {
 *       &twoPhaseCoord, &globalTxnMgr, &distributedTxnMgr
 *   };
 *   auto report = GlobalTwoPhaseCommitRecoveryManager::recoverAll(coordinators);
 *   assert(report.ready_for_service);
 * @endcode
 */
class GlobalTwoPhaseCommitRecoveryManager {
public:
    /**
     * @brief Recover all supplied coordinators and return a unified report.
     *
     * Iterates @p coordinators in order, calls recoverInDoubtTransactions()
     * on each, and accumulates before/after counts and per-coordinator details.
     * Every state except COMPLETED counts as in-doubt; ACTIVE and PREPARING
     * transactions therefore continue to block readiness until resolved.
     * Null pointers are skipped and keep the result not ready. An exception in
     * a coordinator's name, backend, snapshot, or recovery call is recorded
     * and blocks readiness; the pass continues with the remaining coordinators.
     * Unknown counts are marked by their corresponding *_known flags. Aggregate
     * numbers are sums of observed values, not complete totals when a flag is false.
     *
     * @param coordinators Borrowed coordinators, kept alive by the caller for
     *                     the duration of this synchronous call; null is allowed.
     * @return             Aggregated counts and per-coordinator results.
     *                      ready_for_service is false when a supplied coordinator
     *                      is null, a coordinator call fails, or any non-COMPLETED
     *                      transaction remains.
     *                     Use startupBlocked() to test readiness.
     * @throws std::bad_alloc If the report or its diagnostics cannot be allocated.
     * @note Callers must serialize this pass with each coordinator's lifecycle
     *       and obey its concurrency and timeout requirements. This reporting
     *       helper does not itself gate service or cancel coordinator operations.
     */
    [[nodiscard]] static GlobalTwoPhaseCommitRecoveryReport recoverAll(
        const std::vector<IRecoverableTwoPhaseCoordinator*>& coordinators
    ) {
        GlobalTwoPhaseCommitRecoveryReport report;
        report.coordinator_count = coordinators.size();
        report.coordinators.reserve(coordinators.size());
        bool all_coordinators_present = true;

        for (auto* coordinator : coordinators) {
            if (!coordinator) {
                all_coordinators_present = false;
                report.in_doubt_before_known = false;
                report.resolved_known = false;
                report.in_doubt_after_known = false;
                continue;
            }
            RecoverableTwoPhaseCoordinatorReport coordinator_report;
            try {
                coordinator_report.coordinator_name = coordinator->recoveryCoordinatorName();
                coordinator_report.backend_name = coordinator->recoveryBackendName();
                coordinator_report.in_doubt_before =
                    coordinator->getRecoverableTransactions().size();
                coordinator_report.in_doubt_before_known = true;
                coordinator_report.resolved =
                    coordinator->recoverInDoubtTransactions();
                coordinator_report.resolved_known = true;
                coordinator_report.in_doubt_after =
                    coordinator->getRecoverableTransactions().size();
                coordinator_report.in_doubt_after_known = true;
            } catch (const std::exception& error) {
                coordinator_report.recovery_failed = true;
                coordinator_report.recovery_error = error.what();
                report.recovery_failed = true;
            } catch (...) {
                coordinator_report.recovery_failed = true;
                coordinator_report.recovery_error = "unknown coordinator exception";
                report.recovery_failed = true;
            }

            report.in_doubt_before_known &= coordinator_report.in_doubt_before_known;
            report.resolved_known &= coordinator_report.resolved_known;
            report.in_doubt_after_known &= coordinator_report.in_doubt_after_known;
            report.in_doubt_before += coordinator_report.in_doubt_before;
            report.resolved        += coordinator_report.resolved;
            report.in_doubt_after  += coordinator_report.in_doubt_after;
            report.coordinators.push_back(std::move(coordinator_report));
        }

        report.ready_for_service =
            all_coordinators_present && !report.recovery_failed &&
            report.in_doubt_after == 0;
        return report;
    }
};

} // namespace themis::transaction
