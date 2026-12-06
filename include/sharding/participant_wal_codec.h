/**
 * @file participant_wal_codec.h
 * @brief Canonical field decoding for 2PC participant WAL records.
 */

#pragma once

#include "sharding/wal_manager.h"
#include "transaction/two_phase_commit_wal_recovery.h"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace themis::sharding {

/**
 * @brief Recovery-compatible projection of one participant WAL record.
 *
 * This decoder validates only fields that participant recovery already reads.
 * It deliberately preserves historical optionality: legacy COMMIT timestamps
 * remain optional, terminal records may lack PREPARE context, and CHECKPOINT
 * remains payload-neutral. Cross-record ordering is validated separately by
 * evaluateParticipantWALTransition().
 */
struct DecodedParticipantWALEntry {
    bool ignored = false;
    std::string coordinator_shard_id;
    bool vote_committed = true;
    nlohmann::json operations = nlohmann::json::array();
    bool has_fencing_token = false;
    uint64_t fencing_epoch = 0;
    std::string fencing_issuer;
    std::string fencing_shard_id;
    int64_t fencing_issued_at_ms = 0;
    std::string shard_id;
    int64_t commit_timestamp = 0;
};

/** @brief Transaction phase material to the participant recovery contract. */
enum class ParticipantWALRecoveryPhase {
    PREPARED,
    COMMITTED,
    ABORTED
};

/** @brief Bounded state retained for one transaction by a participant consumer. */
struct ParticipantWALRecoveryState {
    ParticipantWALRecoveryPhase phase =
        ParticipantWALRecoveryPhase::PREPARED;
    std::string coordinator_shard_id;
    int64_t commit_timestamp = 0;
};

/**
 * @brief Atomic semantic transition computed without mutating existing state.
 *
 * `ignored` preserves recovery's historical duplicate-PREPARE/checkpoint
 * behavior. Otherwise `state` is the complete post-record state and `decoded`
 * contains the consumer fields from the same canonical decoding pass.
 */
struct ParticipantWALTransition {
    bool ignored = false;
    std::optional<ParticipantWALRecoveryState> state;
    DecodedParticipantWALEntry decoded;
};

/**
 * @brief Validate the PREPARE phase discriminator before duplicate suppression.
 * @param entry Record to inspect; non-PREPARE records are ignored.
 * @throws std::runtime_error when the payload is not an object, phase has an
 *         incompatible type, or the unsupported legacy in-band intent encoding
 *         is present.
 */
inline void validateParticipantPREPAREPhase(const WALEntry& entry) {
    if (entry.type != WALEntryType::PREPARE_TX) {
        return;
    }
    try {
        if (entry.data.value("phase", std::string{}) == "commit_intent") {
            throw std::runtime_error(
                "unsupported participant PREPARE_TX commit-intent encoding for " +
                entry.transaction_id);
        }
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "invalid participant PREPARE WAL field for " +
            entry.transaction_id + ": " + error.what());
    }
}

/**
 * @brief Validate and normalize fields consumed by participant recovery.
 * @param entry Record to decode; empty transaction IDs and checkpoints are ignored.
 * @return Decoded fields or an ignored marker; no cross-record checks are made.
 * @throws std::runtime_error for incompatible JSON fields, unsupported
 *         participant encodings or invalid commit timestamps.
 */
[[nodiscard]] inline DecodedParticipantWALEntry
decodeParticipantWALEntry(const WALEntry& entry) {
    try {
        DecodedParticipantWALEntry decoded;
        if (entry.transaction_id.empty() ||
            entry.type == WALEntryType::CHECKPOINT) {
            decoded.ignored = true;
            return decoded;
        }

        if (entry.type == WALEntryType::PREPARE_TX ||
            entry.type == WALEntryType::COMMIT_INTENT ||
            entry.type == WALEntryType::COMMIT_TX ||
            entry.type == WALEntryType::ABORT_TX) {
            if (!entry.data.is_object()) {
                throw std::runtime_error(
                    "participant WAL payload must be an object");
            }
        }

        if (entry.type == WALEntryType::PREPARE_TX) {
            validateParticipantPREPAREPhase(entry);
            decoded.coordinator_shard_id =
                entry.data.value("coordinator_shard", std::string{});
            decoded.vote_committed = entry.data.value("vote", true);
            decoded.operations =
                entry.data.value("operations", nlohmann::json::array());
            if (entry.data.contains("fencing_token") &&
                entry.data["fencing_token"].is_object()) {
                decoded.has_fencing_token = true;
                const auto& token_json = entry.data["fencing_token"];
                decoded.fencing_epoch =
                    token_json.value("epoch", uint64_t{0});
                decoded.fencing_issuer =
                    token_json.value("issuer", std::string{});
                decoded.fencing_shard_id =
                    token_json.value("shard_id", std::string{});
                decoded.fencing_issued_at_ms =
                    token_json.value("issued_at_ms", int64_t{0});
                if (decoded.coordinator_shard_id.empty()) {
                    decoded.coordinator_shard_id = decoded.fencing_issuer;
                }
            }
            return decoded;
        }

        if (entry.type == WALEntryType::COMMIT_INTENT) {
            try {
                decoded.commit_timestamp =
                    themis::transaction::detail::positive2PCCommitTimestamp(
                        entry.data.at("commit_timestamp"));
            } catch (const nlohmann::json::exception&) {
                throw std::runtime_error(
                    "invalid participant COMMIT intent WAL timestamp for " +
                    entry.transaction_id);
            } catch (const std::runtime_error&) {
                throw std::runtime_error(
                    "invalid participant COMMIT intent WAL timestamp for " +
                    entry.transaction_id);
            }
            decoded.coordinator_shard_id =
                entry.data.value("coordinator_shard", std::string{});
            decoded.shard_id = entry.data.value("shard_id", std::string{});
            return decoded;
        }

        if (entry.type == WALEntryType::COMMIT_TX) {
            decoded.coordinator_shard_id =
                entry.data.value("coordinator_shard", std::string{});
            if (entry.data.contains("commit_timestamp")) {
                try {
                    decoded.commit_timestamp =
                        themis::transaction::detail::positive2PCCommitTimestamp(
                            entry.data.at("commit_timestamp"));
                } catch (const std::runtime_error&) {
                    throw std::runtime_error(
                        "invalid participant COMMIT WAL timestamp for " +
                        entry.transaction_id);
                }
            }
            return decoded;
        }

        if (entry.type == WALEntryType::ABORT_TX) {
            decoded.coordinator_shard_id =
                entry.data.value("coordinator_shard", std::string{});
            return decoded;
        }

        throw std::runtime_error(
            "unsupported participant WAL recovery entry type " +
            std::to_string(static_cast<unsigned>(entry.type)));
    } catch (const nlohmann::json::exception& error) {
        throw std::runtime_error(
            "invalid participant WAL field for " +
            entry.transaction_id + ": " + error.what());
    }
}

/**
 * @brief Validate one record against the canonical participant recovery state.
 * @param entry Physical-order participant record to evaluate.
 * @param shard_id Registered local shard identity.
 * @param existing Transaction state before this record, or nullptr when absent.
 * @return A transition to publish only after the physical append succeeds.
 * @throws std::runtime_error for malformed fields or a conflicting transition.
 * @note This function is side-effect free. Shared-owner admission uses it
 *       before I/O and shared-owner replay uses it in physical order.
 */
[[nodiscard]] inline ParticipantWALTransition
evaluateParticipantWALTransition(
    const WALEntry& entry,
    const std::string& shard_id,
    const ParticipantWALRecoveryState* existing) {
    ParticipantWALTransition transition;
    if (entry.transaction_id.empty() ||
        entry.type == WALEntryType::CHECKPOINT) {
        transition.decoded = decodeParticipantWALEntry(entry);
        transition.ignored = true;
        return transition;
    }

    if (entry.type == WALEntryType::PREPARE_TX) {
        validateParticipantPREPAREPhase(entry);
        if (existing != nullptr) {
            // Preserve the consumer's historical duplicate-PREPARE contract:
            // only the phase discriminator is decoded once a transaction
            // exists; all redundant fields are intentionally ignored.
            transition.ignored = true;
            return transition;
        }
    }

    transition.decoded = decodeParticipantWALEntry(entry);
    ParticipantWALRecoveryState next;
    if (existing != nullptr) {
        next = *existing;
    }

    if (entry.type == WALEntryType::PREPARE_TX) {
        next.phase = transition.decoded.vote_committed
                         ? ParticipantWALRecoveryPhase::PREPARED
                         : ParticipantWALRecoveryPhase::ABORTED;
        next.coordinator_shard_id =
            transition.decoded.coordinator_shard_id;
        transition.state = std::move(next);
        return transition;
    }

    if (entry.type == WALEntryType::COMMIT_INTENT) {
        if (existing == nullptr) {
            throw std::runtime_error(
                "participant WAL COMMIT intent has no matching PREPARE for " +
                entry.transaction_id);
        }
        if (existing->phase != ParticipantWALRecoveryPhase::PREPARED) {
            throw std::runtime_error(
                "participant WAL COMMIT intent conflicts with state for " +
                entry.transaction_id);
        }
        if (transition.decoded.coordinator_shard_id.empty() ||
            transition.decoded.coordinator_shard_id !=
                existing->coordinator_shard_id ||
            transition.decoded.shard_id != shard_id ||
            (existing->commit_timestamp != 0 &&
             existing->commit_timestamp !=
                 transition.decoded.commit_timestamp)) {
            throw std::runtime_error(
                "participant WAL COMMIT intent conflicts for " +
                entry.transaction_id);
        }
        next.commit_timestamp = transition.decoded.commit_timestamp;
        transition.state = std::move(next);
        return transition;
    }

    if (entry.type != WALEntryType::COMMIT_TX &&
        entry.type != WALEntryType::ABORT_TX) {
        transition.ignored = true;
        return transition;
    }

    if (existing == nullptr) {
        next.coordinator_shard_id =
            transition.decoded.coordinator_shard_id;
    }
    if (!transition.decoded.coordinator_shard_id.empty() &&
        !next.coordinator_shard_id.empty() &&
        transition.decoded.coordinator_shard_id !=
            next.coordinator_shard_id) {
        throw std::runtime_error(
            "participant WAL terminal coordinator mismatch for " +
            entry.transaction_id);
    }

    if (entry.type == WALEntryType::COMMIT_TX) {
        if (existing != nullptr &&
            existing->phase == ParticipantWALRecoveryPhase::ABORTED) {
            throw std::runtime_error(
                "participant WAL contains COMMIT after ABORT for " +
                entry.transaction_id);
        }
        if (next.commit_timestamp != 0 &&
            (transition.decoded.commit_timestamp == 0 ||
             next.commit_timestamp !=
                 transition.decoded.commit_timestamp)) {
            throw std::runtime_error(
                "participant WAL COMMIT timestamp conflicts with prior intent for " +
                entry.transaction_id);
        }
        next.phase = ParticipantWALRecoveryPhase::COMMITTED;
        if (transition.decoded.commit_timestamp != 0) {
            next.commit_timestamp =
                transition.decoded.commit_timestamp;
        }
    } else {
        if (existing != nullptr &&
            existing->phase == ParticipantWALRecoveryPhase::COMMITTED) {
            throw std::runtime_error(
                "participant WAL contains ABORT after COMMIT for " +
                entry.transaction_id);
        }
        if (next.commit_timestamp != 0) {
            throw std::runtime_error(
                "participant WAL contains ABORT after COMMIT intent for " +
                entry.transaction_id);
        }
        next.phase = ParticipantWALRecoveryPhase::ABORTED;
    }

    transition.state = std::move(next);
    return transition;
}

} // namespace themis::sharding
