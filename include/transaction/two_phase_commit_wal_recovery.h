/**
 * @file two_phase_commit_wal_recovery.h
 * @brief WAL recovery logic for the two-phase commit protocol.
 *
 * Declares the WAL reader and recovery state machine that resurrect
 * in-doubt 2PC transactions after a coordinator restart.
 */

// Copyright 2025 ThemisDB
// Licensed under MIT License
//
// Shared WAL reconstruction logic for 2PC recovery.
//
// TwoPhaseCommitCoordinator and GlobalTransactionManager both persist their
// transaction state to WAL using the normalized JSON schema:
//
//   BEGIN_TX   → { "transaction_id": "…", "coordinator_id": "…",
//                  "shards"|"regions": […] }
//   COMMIT_TX  → { "phase": "decision", "decision": "commit" }   (durable decision)
//   ABORT_TX   → { "phase": "decision", "decision": "abort" }    (durable decision)
//   COMMIT_TX  → { "phase": "complete" }                         (Phase 2 done)
//   ABORT_TX   → { "phase": "complete" }                         (Phase 2 done)
//
// TwoPhaseCommitWALRecovery::reconstruct() reads these entries and produces a
// map of transaction_id → RecoveredTwoPhaseCommitTransaction so that the
// caller only needs to iterate the result and re-drive non-completed transactions.

#pragma once

#include "sharding/wal_manager.h"
#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace themis::transaction {

namespace detail {
// Persisted 2PC timestamps are positive signed nanoseconds. Check unsigned
// JSON values before conversion: nlohmann accepts unsigned as integer too.
inline int64_t positive2PCCommitTimestamp(const nlohmann::json& value) {
    if (value.is_number_unsigned()) {
        const auto timestamp = value.get<uint64_t>();
        if (timestamp == 0 ||
            timestamp > static_cast<uint64_t>((std::numeric_limits<int64_t>::max)())) {
            throw std::runtime_error("invalid 2PC commit timestamp");
        }
        return static_cast<int64_t>(timestamp);
    }
    if (!value.is_number_integer()) {
        throw std::runtime_error("invalid 2PC commit timestamp");
    }
    const auto timestamp = value.get<int64_t>();
    if (timestamp <= 0) {
        throw std::runtime_error("invalid 2PC commit timestamp");
    }
    return timestamp;
}
} // namespace detail

// ─────────────────────────────────────────────────────────────────────────────
// Canonical WAL replay result for one 2PC transaction
// ─────────────────────────────────────────────────────────────────────────────

struct RecoveredTwoPhaseCommitTransaction {
    std::string              transaction_id;       ///< Transaction identifier.
    bool                     completed    = false; ///< True when a "complete" entry was seen.
    bool                     has_decision = false; ///< True when a durable COMMIT/ABORT decision was recorded.
    bool                     decision_commit = false; ///< Valid when has_decision is true.
    bool                     participants_invalid = false; ///< Durable participant identity metadata is malformed.

    std::vector<std::string> participants;
    std::map<std::string, std::string> participant_endpoints;

    std::string coordinator_id;

    std::optional<int64_t>   commit_timestamp_ns;
};

// ─────────────────────────────────────────────────────────────────────────────
// TwoPhaseCommitWALRecovery
// ─────────────────────────────────────────────────────────────────────────────

class TwoPhaseCommitWALRecovery {
public:
    using RecoveredTransactions =
        std::map<std::string, RecoveredTwoPhaseCommitTransaction>;

    /**
     * @brief Apply one ordered WAL entry to the in-progress recovery state.
     * @param result Transaction states accumulated from earlier entries.
     * @param entry The next WAL entry in physical sequence order.
     * @note Callers may stream records through this method to keep recovery
     *       memory proportional to transaction state rather than WAL history.
     *       A present non-null decision timestamp must be an integer in
     *       [1, INT64_MAX]; malformed values throw instead of being converted.
     */
    static void applyEntry(
        RecoveredTransactions& result,
        const themis::sharding::WALEntry& entry
    ) {
        if (entry.type == themis::sharding::WALEntryType::CHECKPOINT) {
            return;
        }
        if (entry.type != themis::sharding::WALEntryType::BEGIN_TX &&
            entry.type != themis::sharding::WALEntryType::PREPARE_TX &&
            entry.type != themis::sharding::WALEntryType::COMMIT_TX &&
            entry.type != themis::sharding::WALEntryType::ABORT_TX) {
            throw std::runtime_error(
                "unsupported 2PC WAL recovery entry type " +
                std::to_string(static_cast<unsigned>(entry.type)));
        }
        const std::string& txn_id = entry.transaction_id;
        if (txn_id.empty()) {
            return;
        }

        switch (entry.type) {
        case themis::sharding::WALEntryType::BEGIN_TX: {
                auto& rec = result[txn_id];
                rec.transaction_id = txn_id;
                applyBegin(rec, entry.data);
                break;
            }

        case themis::sharding::WALEntryType::PREPARE_TX: {
                auto& rec = result[txn_id];
                rec.transaction_id = txn_id;
                mergeParticipants(rec, entry.data, "participants");
                rec.has_decision = false;
                rec.completed = false;
                break;
            }

        case themis::sharding::WALEntryType::COMMIT_TX: {
                auto& rec = result[txn_id];
                rec.transaction_id = txn_id;
                applyDecisionOrComplete(rec, entry.data, true);
                break;
            }

        case themis::sharding::WALEntryType::ABORT_TX: {
                auto& rec = result[txn_id];
                rec.transaction_id = txn_id;
                applyDecisionOrComplete(rec, entry.data, false);
                break;
            }

        default:
            break;
        }
    }

    /**
     * @brief Rebuild per-transaction 2PC state from validated, ordered WAL entries.
     * @param entries WAL entries in physical sequence order; callers must reject
     *        corruption before invoking recovery.
     * @return Recovered transaction states; an empty input produces an empty map.
     * @note Malformed non-null decision timestamps throw. Entries without a
     *       transaction ID are ignored only after the entry type is accepted.
     *       CHECKPOINT records are an explicit no-op. Other foreign entry types
     *       are rejected instead of creating default state.
     */
    [[nodiscard]] static std::map<std::string, RecoveredTwoPhaseCommitTransaction>
    reconstruct(const std::vector<themis::sharding::WALEntry>& entries) {
        RecoveredTransactions result;
        for (const auto& entry : entries) {
            applyEntry(result, entry);
        }

        return result;
    }

private:
    /**
     * @brief Apply Begin.
     * @param[in,out] rec Input/output parameter.
     * @param[in] data Input parameter.
     * @details Calls: contains(), is_string(), mergeParticipants().
     */
    static void applyBegin(
        RecoveredTwoPhaseCommitTransaction& rec,
        const nlohmann::json&               data
    ) {
        if (data.contains("coordinator_id") && data["coordinator_id"].is_string()) {
            rec.coordinator_id = data["coordinator_id"].get<std::string>();
        }

        // Accept both "shards" (TwoPhaseCommitCoordinator) and
        // "regions" (GlobalTransactionManager) as participant lists.
        mergeParticipants(rec, data, "shards");
        mergeParticipants(rec, data, "regions");
        mergeParticipants(rec, data, "participants");

        if (data.contains("participant_endpoints")) {
            const auto& endpoints = data["participant_endpoints"];
            if (!endpoints.is_object()) {
                rec.participants_invalid = true;
                return;
            }
            for (auto it = endpoints.begin(); it != endpoints.end(); ++it) {
                if (it.key().empty() || !it.value().is_string() ||
                    it.value().get<std::string>().empty()) {
                    rec.participants_invalid = true;
                    continue;
                }
                if (std::find(rec.participants.begin(), rec.participants.end(),
                              it.key()) == rec.participants.end()) {
                    rec.participants_invalid = true;
                    continue;
                }
                rec.participant_endpoints[it.key()] = it.value().get<std::string>();
            }
        }
    }

    /**
     * @brief Apply Decision Or Complete.
     * @param[in,out] rec Input/output parameter.
     * @param[in] data Input parameter.
     * @param[in] is_commit Input parameter.
     * @details Present, non-null decision timestamps must be positive int64 values.
     */
    static void applyDecisionOrComplete(
        RecoveredTwoPhaseCommitTransaction& rec,
        const nlohmann::json&               data,
        bool                                is_commit
    ) {
        mergeParticipants(rec, data, "participants");

        // A "phase": "complete" entry supersedes decision entries.
        if (data.contains("phase") && data["phase"].is_string() &&
            data["phase"].get<std::string>() == "complete") {
            rec.completed = true;
            return;
        }

        // Durable decision (TwoPhaseCommitCoordinator writes "phase":"decision";
        // GlobalTransactionManager writes the COMMIT_TX/ABORT_TX entry without
        // a "complete" field as the decision itself).
        rec.has_decision    = true;
        rec.decision_commit = is_commit;

        // Capture optional commit timestamp (GlobalTransactionManager TrueTime).
        if (is_commit) {
            if (data.contains("commit_timestamp_ns") &&
                !data["commit_timestamp_ns"].is_null()) {
                rec.commit_timestamp_ns = detail::positive2PCCommitTimestamp(
                    data["commit_timestamp_ns"]);
            } else if (data.contains("commit_time") &&
                       !data["commit_time"].is_null()) {
                rec.commit_timestamp_ns = detail::positive2PCCommitTimestamp(
                    data["commit_time"]);
            }
        }
    }

    /**
     * @brief Merge Participants.
     * @param[in,out] rec Input/output parameter.
     * @param[in] data Input parameter.
     * @param[in] field_name Name of the field.
     * @details Calls: contains(), is_array(), is_string(), push_back(), is_object().
     */
    static void mergeParticipants(
        RecoveredTwoPhaseCommitTransaction& rec,
        const nlohmann::json&               data,
        const char*                         field_name
    ) {
        if (!data.contains(field_name)) {
            return;
        }

        const auto& arr = data[field_name];
        if (!arr.is_array()) {
            rec.participants_invalid = true;
            return;
        }

        for (const auto& item : arr) {
            std::string participant_id;
            if (item.is_string()) {
                participant_id = item.get<std::string>();
            } else if (item.is_object() && item.contains("node_id") &&
                       item["node_id"].is_string()) {
                // Accept structured participant objects from DTM-style BEGIN entries.
                participant_id = item["node_id"].get<std::string>();
            } else if (item.is_object() && item.contains("shard_id") &&
                       item["shard_id"].is_string()) {
                // DistributedTransactionCoordinator persists shard IDs in its
                // BEGIN/PREPARE/decision records.
                participant_id = item["shard_id"].get<std::string>();
            } else {
                rec.participants_invalid = true;
                continue;
            }
            if (participant_id.empty()) {
                rec.participants_invalid = true;
                continue;
            }
            if (std::find(rec.participants.begin(), rec.participants.end(), participant_id) ==
                rec.participants.end()) {
                rec.participants.push_back(std::move(participant_id));
            }
        }
    }
};

} // namespace themis::transaction
