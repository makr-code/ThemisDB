/**
 * @file raft_membership.h
 * @brief Committed Raft membership protocol v1 contracts and state machine.
 */

#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "sharding/raft_storage_ownership.h"

namespace themisdb::sharding {
class RaftLog;
struct LogEntry;
}

namespace themis::sharding {

inline constexpr std::uint32_t kRaftMembershipProtocolVersion = 1;
inline constexpr std::string_view kRaftMembershipCommandPrefix =
    "themisdb.raft.membership.v1\n";
inline constexpr std::string_view kRaftMembershipSnapshotExtension =
    "themisdb.raft.membership.v1";

enum class RaftMembershipTransition {
    Stable,
    EnterJoint,
    FinalizeJoint,
};

enum class RaftMemberRole {
    Voter,
    Learner,
    Removed,
};

/**
 * @brief Canonical identity descriptor for one active Raft voter or learner.
 * @note The identity-binding digest must identify the exact accepted admission
 *       artifact. This struct does not authenticate certificates.
 */
struct RaftMembershipMember {
    RaftStorageNodeId node_id;
    std::string endpoint;
    std::string certificate_property = "x509_subject_alternative_name";
    std::string certificate_dns_san;
    std::string identity_binding_digest;

    [[nodiscard]] bool operator==(const RaftMembershipMember&) const = default;
};

/** @brief Permanent non-reuse tombstone for one retired Raft node identity. */
struct RaftMembershipRetiredNode {
    RaftStorageNodeId node_id;
    std::string identity_binding_digest;
    std::uint64_t retired_epoch = 0;

    [[nodiscard]] bool operator==(const RaftMembershipRetiredNode&) const =
        default;
};

/**
 * @brief Canonical durable membership configuration command.
 *
 * The record is authority only after its exact Raft entry is committed and
 * applied. `encodeCanonicalRaftMembershipRecord()` is the only accepted wire
 * representation.
 */
struct RaftMembershipRecord {
    std::uint32_t schema_version = kRaftMembershipProtocolVersion;
    RaftGroupId raft_group_id;
    DatabaseGeneration database_generation;
    std::uint64_t epoch = 0;
    std::uint64_t previous_epoch = 0;
    std::string previous_config_digest;
    std::string change_id;
    RaftMembershipTransition transition = RaftMembershipTransition::Stable;
    RaftStorageTrustPolicy trust_policy;
    std::vector<RaftMembershipMember> members;
    std::set<std::string> c_old_voters;
    std::set<std::string> c_new_voters;
    std::set<std::string> learners;
    std::vector<RaftMembershipRetiredNode> retired_nodes;

    [[nodiscard]] bool operator==(const RaftMembershipRecord&) const = default;
};

/**
 * @brief Exact committed-configuration envelope carried by Raft mutation RPCs.
 * @note In protocol mode every field must match the locally applied committed
 *       state before term, vote, leader, journal, or application mutation.
 */
struct RaftConfigurationFence {
    std::uint32_t protocol_version = kRaftMembershipProtocolVersion;
    std::string raft_group_id;
    std::string database_generation;
    std::uint64_t committed_epoch = 0;
    std::string configuration_sha256;
    std::uint64_t committed_config_index = 0;
    std::uint64_t committed_config_term = 0;
    std::uint64_t trust_policy_version = 0;
    std::uint64_t revocation_generation = 0;

    [[nodiscard]] bool operator==(const RaftConfigurationFence&) const =
        default;
};

/** @brief Provisioned opt-in binding required to enable the membership protocol. */
struct RaftMembershipProtocolConfig {
    RaftGroupId raft_group_id;
    DatabaseGeneration database_generation;
    RaftStorageTrustPolicy trust_policy;
    std::uint64_t revocation_generation = 0;
    RaftMembershipRecord initial_configuration;

    [[nodiscard]] bool operator==(
        const RaftMembershipProtocolConfig&) const = default;
};

/** @brief Immutable durable apply cursor and canonical committed configuration. */
struct RaftMembershipAppliedState {
    RaftMembershipRecord configuration;
    std::uint64_t applied_index = 0;
    std::uint64_t applied_term = 0;
    std::string configuration_sha256;
    std::set<std::string> retained_change_ids;
};

/**
 * @brief Strict canonical record codec.
 * @param record Record to validate and encode.
 * @return Compact UTF-8 JSON in the one accepted field order.
 * @throws std::invalid_argument for unsupported versions, malformed identity,
 *         duplicate/overlapping roles, invalid digest fields or unsafe sets.
 * @note This pure function neither authenticates nor commits the record.
 */
[[nodiscard]] std::string encodeCanonicalRaftMembershipRecord(
    const RaftMembershipRecord& record);

/**
 * @brief Decode only the exact canonical compact JSON representation.
 * @param encoded Exact bytes from `encodeCanonicalRaftMembershipRecord`.
 * @return Structurally validated record.
 * @throws std::invalid_argument for malformed, duplicate, unknown, float,
 *         trailing, noncanonical, or unsupported input.
 */
[[nodiscard]] RaftMembershipRecord decodeCanonicalRaftMembershipRecord(
    std::string_view encoded);

/** @brief SHA-256 digest of the exact canonical configuration bytes. */
[[nodiscard]] std::string raftMembershipRecordDigest(
    const RaftMembershipRecord& record);

/**
 * @brief Encode the full reserved command, including the v1 prefix and newline.
 * @throws std::invalid_argument if the record is invalid.
 */
[[nodiscard]] std::string encodeRaftMembershipCommand(
    const RaftMembershipRecord& record);

/**
 * @brief Decode one full reserved command without a trailing-byte fallback.
 * @throws std::invalid_argument for a wrong prefix or invalid canonical payload.
 */
[[nodiscard]] RaftMembershipRecord decodeRaftMembershipCommand(
    std::string_view command);

/**
 * @brief Thread-safe committed membership state and exact dual-majority logic.
 *
 * Construction installs the provisioned genesis record only in an otherwise
 * absent protocol journal. Committed log entries are the sole transition
 * authority. Invalid replay or persistence leaves the owner unavailable.
 */
class RaftMembershipStateMachine final {
public:
    /** @brief Construct from an independently provisioned exact protocol binding. */
    explicit RaftMembershipStateMachine(
        const RaftMembershipProtocolConfig& config);

    /** @brief Current local node role. Removed means not active in this config. */
    [[nodiscard]] RaftMemberRole roleOf(std::string_view node_id) const;
    /** @brief True only for a voter on at least one active joint side. */
    [[nodiscard]] bool isVoter(std::string_view node_id) const;
    /** @brief True for a voter or learner receiving committed replication. */
    [[nodiscard]] bool isReplicationMember(std::string_view node_id) const;
    /** @brief Sorted active voter IDs for stable or joint state. */
    [[nodiscard]] std::set<std::string> voters() const;
    /** @brief Sorted voters plus learners eligible for replication. */
    [[nodiscard]] std::set<std::string> replicationMembers() const;
    /** @brief Exact stable majority or majority of both `C_old` and `C_new`. */
    [[nodiscard]] bool hasQuorum(
        const std::set<std::string>& acknowledgements) const;
    /** @brief Return the current exact fence. */
    [[nodiscard]] RaftConfigurationFence configurationFence() const;
    /** @brief Immutable copy of the current durable apply state. */
    [[nodiscard]] RaftMembershipAppliedState appliedState() const;
    /** @brief True while an `enter_joint` transition remains active. */
    [[nodiscard]] bool isJoint() const;

    /**
     * @brief Validate an exact protocol fence before any Raft mutation.
     * @throws std::invalid_argument for stale, future, conflicting, malformed,
     *         group, generation, trust or revocation mismatches.
     */
    void requireFence(const RaftConfigurationFence& fence) const;

    /**
     * @brief Apply one newly committed reserved command through the durable cursor.
     * @param log Durable journal receiving the exact state/cursor update.
     * @param entry Committed entry at one index after the apply cursor.
     * @return False only when the command is not a membership command.
     * @throws std::invalid_argument for an invalid transition or conflicting replay.
     * @throws std::runtime_error for durability or retained-history failure.
     */
    [[nodiscard]] bool applyCommittedEntry(
        themisdb::sharding::RaftLog& log,
        const themisdb::sharding::LogEntry& entry);

    /**
     * @brief Apply every unprocessed committed membership command in order.
     * @param log Durable Raft log, whose commit index is already persistent.
     * @throws std::invalid_argument or std::runtime_error on any replay failure.
     */
    void applyCommittedEntries(themisdb::sharding::RaftLog& log);

    /**
     * @brief Restore exact committed membership from journal metadata.
     * @param durable_state Exact canonical bytes and cursor loaded by `RaftLog`.
     * @throws std::runtime_error if the binding, cursor, or configuration conflicts.
     */
    void restoreDurableState(
        std::string_view canonical_configuration,
        std::uint64_t applied_index,
        std::uint64_t applied_term);

    /**
     * @brief Capture the strict required snapshot extension.
     * @param committed_index Committed Raft snapshot boundary.
     * @param committed_term Exact term at that boundary.
     * @return Canonical opaque extension bytes.
     * @throws std::runtime_error if membership is ahead of the boundary.
     */
    [[nodiscard]] std::vector<std::uint8_t> captureSnapshotExtension(
        std::uint64_t committed_index,
        std::uint64_t committed_term) const;

    /**
     * @brief Strictly restore and validate the required snapshot extension.
     * @throws std::invalid_argument for malformed/noncanonical/mismatched data.
     * @throws std::runtime_error for exact-state or boundary conflict.
     * @note No static-state adoption is permitted when the extension is absent.
     */
    void restoreSnapshotExtension(
        const std::vector<std::uint8_t>& extension,
        std::uint64_t committed_index,
        std::uint64_t committed_term);

    /** @brief Build the next stable learner-add record without appending it. */
    [[nodiscard]] RaftMembershipRecord makeAddLearnerRecord(
        const RaftMembershipMember& learner) const;
    /** @brief Build an enter-joint record promoting one committed learner. */
    [[nodiscard]] RaftMembershipRecord makePromoteLearnerRecord(
        std::string_view node_id) const;
    /** @brief Build an enter-joint record removing one current voter. */
    [[nodiscard]] RaftMembershipRecord makeRemoveVoterRecord(
        std::string_view node_id) const;
    /** @brief Build the matching finalize-joint record. */
    [[nodiscard]] RaftMembershipRecord makeFinalizeJointRecord() const;

private:
    RaftMembershipProtocolConfig protocol_;
    mutable std::mutex mutex_;
    RaftMembershipAppliedState state_;

    [[nodiscard]] RaftMembershipRecord makeTransitionRecord(
        RaftMembershipTransition transition,
        const std::set<std::string>& c_new_voters,
        const std::set<std::string>& learners,
        std::vector<RaftMembershipMember> members,
        std::vector<RaftMembershipRetiredNode> retired_nodes,
        std::string_view change_label) const;
    [[nodiscard]] RaftMembershipAppliedState planApplication(
        const RaftMembershipRecord& record,
        std::uint64_t index,
        std::uint64_t term) const;
};

}  // namespace themis::sharding
