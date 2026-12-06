/**
 * @file two_phase_commit_coordinator_wal_codec.h
 * @brief Shared validation rules for canonical 2PC coordinator WAL records.
 */

#pragma once

#include "sharding/wal_manager.h"
#include "transaction/two_phase_commit_wal_recovery.h"

#include <stdexcept>
#include <string>

namespace themis::sharding::detail {

/**
 * @brief Validate one coordinator record against previously ordered history.
 * @throws std::runtime_error for malformed metadata or immutable-decision
 *         contradictions.
 */
inline void validateTwoPhaseCommitCoordinatorWALEntry(
    const themis::transaction::TwoPhaseCommitWALRecovery::RecoveredTransactions&
        history,
    const WALEntry& entry) {
    if (entry.type == WALEntryType::CHECKPOINT) {
        return;
    }
    if (entry.transaction_id.empty() || !entry.data.is_object()) {
        throw std::runtime_error(
            "invalid canonical coordinator WAL transaction metadata");
    }
    const auto previous = history.find(entry.transaction_id);
    const bool has_decision =
        previous != history.end() && previous->second.has_decision;
    const bool terminal = entry.type == WALEntryType::COMMIT_TX ||
                          entry.type == WALEntryType::ABORT_TX;
    const bool commit = entry.type == WALEntryType::COMMIT_TX;
    if (has_decision &&
        ((terminal && previous->second.decision_commit != commit) ||
         entry.type == WALEntryType::PREPARE_TX ||
         entry.type == WALEntryType::BEGIN_TX)) {
        throw std::runtime_error(
            "canonical coordinator WAL contradicts an immutable decision");
    }
    if (terminal && entry.data.contains("phase")) {
        const auto& phase = entry.data.at("phase");
        if (!phase.is_string() || (phase != "decision" && phase != "complete")) {
            throw std::runtime_error(
                "invalid canonical coordinator WAL phase");
        }
        if (phase == "complete" && !has_decision) {
            throw std::runtime_error(
                "canonical coordinator completion has no durable decision");
        }
    }
    if (terminal && entry.data.contains("decision") &&
        entry.data.at("decision") != (commit ? "commit" : "abort")) {
        throw std::runtime_error(
            "canonical coordinator WAL decision does not match record type");
    }
    if (terminal && entry.data.contains("commit_timestamp_ns")) {
        if (!commit) {
            throw std::runtime_error(
                "invalid or contradictory canonical commit timestamp");
        }
        const auto timestamp =
            themis::transaction::detail::positive2PCCommitTimestamp(
                entry.data.at("commit_timestamp_ns"));
        if (has_decision && previous->second.commit_timestamp_ns &&
            *previous->second.commit_timestamp_ns != timestamp) {
            throw std::runtime_error(
                "invalid or contradictory canonical commit timestamp");
        }
    } else if (commit && entry.data.contains("commit_time") &&
               !entry.data.at("commit_time").is_null() &&
               (!entry.data.contains("phase") ||
                entry.data.at("phase") != "complete")) {
        const auto timestamp =
            themis::transaction::detail::positive2PCCommitTimestamp(
                entry.data.at("commit_time"));
        if (has_decision && previous->second.commit_timestamp_ns &&
            *previous->second.commit_timestamp_ns != timestamp) {
            throw std::runtime_error(
                "invalid or contradictory canonical commit timestamp");
        }
    }
}

/**
 * @brief Enforce the coordinator identity additionally bound by shared mode.
 */
inline void validateTwoPhaseCommitCoordinatorSharedWALEntry(
    const themis::transaction::TwoPhaseCommitWALRecovery::RecoveredTransactions&
        history,
    const WALEntry& entry,
    const std::string& coordinator_id) {
    validateTwoPhaseCommitCoordinatorWALEntry(history, entry);
    if (entry.type == WALEntryType::CHECKPOINT) {
        return;
    }
    if (!entry.data.contains("coordinator_id") ||
        !entry.data.at("coordinator_id").is_string() ||
        entry.data.at("coordinator_id").get<std::string>() != coordinator_id) {
        throw std::runtime_error(
            "shared coordinator WAL payload identity conflicts with stream binding");
    }
}

} // namespace themis::sharding::detail
