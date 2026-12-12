/**
 * @file raft_storage_ownership.h
 * @brief Pure versioned contract for one Raft member's storage ownership binding.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace themis::sharding {

/** Supported ownership-record encoding version. */
inline constexpr std::uint32_t kRaftStorageOwnershipVersion = 1;

namespace detail {
template <typename Tag>
class OwnershipIdentifier {
public:
    /**
     * @brief Construct a typed identity value.
     * @param value Canonical 1-128 byte ASCII identifier. Validation is applied
     *        when the record is encoded, decoded, or explicitly validated.
     */
    explicit OwnershipIdentifier(std::string value) : value_(std::move(value)) {}

    /** @brief Return the immutable identifier bytes. */
    [[nodiscard]] const std::string& value() const noexcept {
        return value_;
    }

    [[nodiscard]] bool operator==(const OwnershipIdentifier&) const = default;

private:
    std::string value_;
};

struct DataShardTag {};
struct RaftGroupTag {};
struct NodeTag {};
struct RaidGroupTag {};
struct DatabaseGenerationTag {};
struct LocalStorageInstanceTag {};
struct TrustPolicyIdentityTag {};
struct OwnershipAuthorizationTag {};
}  // namespace detail

/** Strong placement-namespace identity; distinct from Raft membership. */
using DataShardId = detail::OwnershipIdentifier<detail::DataShardTag>;
/** Strong identity of one durable Raft log/history. */
using RaftGroupId = detail::OwnershipIdentifier<detail::RaftGroupTag>;
/** Strong authenticated Raft member identity. */
using RaftStorageNodeId = detail::OwnershipIdentifier<detail::NodeTag>;
/** Strong placement-redundancy identity. */
using RaidGroupId = detail::OwnershipIdentifier<detail::RaidGroupTag>;
/** Stable logical database incarnation shared by a group. */
using DatabaseGeneration =
    detail::OwnershipIdentifier<detail::DatabaseGenerationTag>;
/** Identity of this member's physical database instance. */
using LocalStorageInstanceId =
    detail::OwnershipIdentifier<detail::LocalStorageInstanceTag>;
/** Identity of the independently provisioned trust policy. */
using TrustPolicyIdentity =
    detail::OwnershipIdentifier<detail::TrustPolicyIdentityTag>;
/** Identity of the independently issued genesis/configuration authorization. */
using OwnershipAuthorizationId =
    detail::OwnershipIdentifier<detail::OwnershipAuthorizationTag>;

/**
 * @brief Roles that form the complete v1 authoritative writable-root set.
 *
 * Exactly one root for every role is required. Paths must be canonical absolute
 * paths and mutually disjoint at the lexical boundary. This does not prove
 * filesystem, device, mount, host, or lease exclusivity.
 */
enum class RaftStorageRootRole : std::uint8_t {
    Database,
    DatabaseWal,
    SecondaryIndexes,
    RaftJournal,
    RaftSnapshots,
    RecoveryStaging,
};

/** One canonical path bound to one required storage role. */
struct RaftStorageRoot {
    RaftStorageRootRole role;
    std::string canonical_path;

    [[nodiscard]] bool operator==(const RaftStorageRoot&) const = default;
};

/** Versioned trust-policy binding; version zero is never valid. */
struct RaftStorageTrustPolicy {
    TrustPolicyIdentity identity;
    std::uint64_t version = 0;

    [[nodiscard]] bool operator==(const RaftStorageTrustPolicy&) const = default;
};

/** Authority for initial genesis of a previously nonexistent group. */
struct AuthorizedRaftGenesis {
    OwnershipAuthorizationId authorization_id;

    [[nodiscard]] bool operator==(const AuthorizedRaftGenesis&) const = default;
};

/** Authority for an already committed membership/configuration epoch. */
struct CommittedRaftConfigurationEpoch {
    OwnershipAuthorizationId authorization_id;
    std::uint64_t epoch = 0;

    [[nodiscard]] bool operator==(
        const CommittedRaftConfigurationEpoch&) const = default;
};

/** Exactly one authority form must be present in a record. */
using RaftStorageOwnershipAuthority =
    std::variant<AuthorizedRaftGenesis, CommittedRaftConfigurationEpoch>;

/**
 * @brief Pure binding for one local `(raft_group_id,node_id)` storage owner.
 *
 * The type intentionally keeps all identity namespaces distinct even when
 * their textual values are equal. A valid value binds placement, consensus,
 * local storage, the complete root inventory, trust policy, and one authority
 * epoch. It does not authenticate the source, reserve storage, inspect a
 * filesystem, establish recovery, or authorize any mutation.
 */
struct RaftStorageOwnershipRecord {
    std::uint32_t schema_version = kRaftStorageOwnershipVersion;
    DataShardId data_shard_id;
    RaftGroupId raft_group_id;
    RaftStorageNodeId node_id;
    RaidGroupId raid_group_id;
    DatabaseGeneration database_generation;
    LocalStorageInstanceId local_storage_instance;
    std::vector<RaftStorageRoot> roots;
    RaftStorageTrustPolicy trust_policy;
    RaftStorageOwnershipAuthority authority;

    [[nodiscard]] bool operator==(const RaftStorageOwnershipRecord&) const =
        default;
};

/**
 * @brief Validate one ownership binding without performing I/O.
 * @param record Record to validate. All identifiers, trust fields, authority
 *        fields, required roles, and canonical root paths are checked.
 * @throws std::invalid_argument if the version is unsupported or any field is
 *         missing, malformed, duplicate, aliased, or conflicting.
 * @note This function is pure and thread-safe. Validation is not authentication
 *       and does not prove cross-process/host storage exclusivity.
 */
void validateRaftStorageOwnershipRecord(
    const RaftStorageOwnershipRecord& record);

/**
 * @brief Validate a record and compare it to one exact expected binding.
 * @param record Candidate decoded or constructed record.
 * @param expected Independently provisioned expected record for the same local
 *        member. It is validated before comparison.
 * @throws std::invalid_argument if either record is invalid or any binding
 *         field differs, including group, member, generation, storage instance,
 *         roots, trust policy, or authority epoch.
 * @note No fallback to a partial match is performed.
 */
void validateRaftStorageOwnershipRecord(
    const RaftStorageOwnershipRecord& record,
    const RaftStorageOwnershipRecord& expected);

/**
 * @brief Encode a validated record as deterministic canonical compact JSON.
 * @param record Record to validate and encode.
 * @return UTF-8 canonical v1 JSON with fixed object-key and root-role order.
 * @throws std::invalid_argument under the same fail-closed conditions as
 *         `validateRaftStorageOwnershipRecord`.
 * @note The function performs no I/O and has no side effects.
 */
[[nodiscard]] std::string encodeCanonicalRaftStorageOwnership(
    const RaftStorageOwnershipRecord& record);

/**
 * @brief Strictly decode only a canonical ownership-record encoding.
 * @param encoded Canonical UTF-8 JSON produced by
 *        `encodeCanonicalRaftStorageOwnership`.
 * @return Fully validated typed ownership record.
 * @throws std::invalid_argument for malformed JSON, duplicate or unknown
 *         fields, unsupported versions, invalid values, noncanonical ordering/
 *         escapes/whitespace, aliases, or conflicting authority fields.
 * @note Decode performs no I/O and grants no authority. Unknown versions are
 *       rejected without legacy interpretation or fallback.
 */
[[nodiscard]] RaftStorageOwnershipRecord
decodeCanonicalRaftStorageOwnership(std::string_view encoded);

/**
 * @brief Compute the stable SHA-256 identity of a canonical encoding.
 * @param canonical Canonical bytes returned by
 *        `encodeCanonicalRaftStorageOwnership`.
 * @return Lowercase 64-character SHA-256 hex digest.
 * @throws std::invalid_argument if `canonical` is not an accepted canonical
 *         encoding.
 * @throws std::runtime_error if the platform SHA-256 provider fails.
 * @note A digest detects byte differences but is not an authentication or
 *       anti-rollback mechanism.
 */
[[nodiscard]] std::string raftStorageOwnershipDigest(
    std::string_view canonical);

/**
 * @brief Stable inspected identity of one ownership root.
 *
 * The identity is local process evidence only. `storage_device` and
 * `storage_object` are platform-native stable identifiers observed while the
 * root and its lock were held. They do not establish cross-host ownership.
 */
struct RaftStorageRootIdentity {
    RaftStorageRootRole role;
    std::string canonical_path;
    std::string filesystem;
    std::string storage_device;
    std::string storage_object;

    [[nodiscard]] bool operator==(const RaftStorageRootIdentity&) const =
        default;
};

/** Complete inspected identity presented to an external ownership authority. */
struct RaftStorageLocalFenceDescriptor {
    std::string ownership_record_digest;
    std::string local_fence_digest;
    std::vector<RaftStorageRootIdentity> roots;

    [[nodiscard]] bool operator==(const RaftStorageLocalFenceDescriptor&) const =
        default;
};

/**
 * @brief Time-bounded proof returned by an external ownership authority.
 *
 * The proof must bind the exact canonical ownership record and exact locally
 * inspected fence. It must be independently authenticated and enforce stale
 * owner fencing by the deployment-provided authority implementation.
 */
struct RaftStorageOwnershipFenceProof {
    std::string authority_identity;
    std::uint64_t authority_epoch = 0;
    std::string ownership_record_digest;
    std::string local_fence_digest;
    std::uint64_t issued_at_unix_ms = 0;
    std::uint64_t expires_at_unix_ms = 0;

    [[nodiscard]] bool operator==(const RaftStorageOwnershipFenceProof&) const =
        default;
};

/**
 * @brief RAII exclusive local OS fence for all six ownership roots.
 *
 * Acquisition rejects remote/unsupported filesystems, reparse/symlink aliases,
 * nested roots, duplicate storage objects, hard-linked lock files, and
 * inability to inspect a stable root/device identity. The held locks prevent
 * another cooperating local process using this contract from acquiring the
 * same roots. They are NOT cross-host authority and are NOT a replacement for
 * the external proof.
 */
class RaftStorageLocalFence {
public:
    RaftStorageLocalFence(const RaftStorageLocalFence&) = delete;
    RaftStorageLocalFence& operator=(const RaftStorageLocalFence&) = delete;
    RaftStorageLocalFence(RaftStorageLocalFence&&) noexcept;
    RaftStorageLocalFence& operator=(RaftStorageLocalFence&&) noexcept;
    ~RaftStorageLocalFence();

    /**
     * @brief Acquire and retain an exclusive local fence for one record.
     * @throws std::invalid_argument for an invalid binding or unsupported
     *         root/storage topology.
     * @throws std::runtime_error if inspection or any lock acquisition fails.
     */
    [[nodiscard]] static std::unique_ptr<RaftStorageLocalFence> acquire(
        const RaftStorageOwnershipRecord& record);

    [[nodiscard]] const RaftStorageLocalFenceDescriptor& descriptor()
        const noexcept;

    /** Re-inspect path/object identity and fail closed if the fence changed. */
    void validateCurrent() const;

private:
    struct Impl;
    explicit RaftStorageLocalFence(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Pure public external cross-process/host ownership-authority contract.
 *
 * A deployment must provide the authenticated implementation that can fence
 * stale hosts. The default manager has no implementation and therefore fails
 * closed whenever ownership integration is enabled. Implementations must
 * return only an exact, currently valid proof; exceptions are denial.
 */
class IRaftStorageOwnershipAuthority {
public:
    virtual ~IRaftStorageOwnershipAuthority() = default;

    [[nodiscard]] virtual RaftStorageOwnershipFenceProof authorizeFence(
        const RaftStorageOwnershipRecord& record,
        const RaftStorageLocalFenceDescriptor& local_fence) = 0;
};

/**
 * @brief Validate an external proof exactly against a held local fence.
 * @throws std::invalid_argument for missing, mismatched, malformed, stale, or
 *         not-yet-valid proof fields.
 * @throws std::runtime_error if the local fence changed.
 * @note This validates exact binding and time bounds, not cryptographic
 *       authenticity. Authenticating the proof is the authority implementation's
 *       responsibility.
 */
void validateRaftStorageOwnershipFenceProof(
    const RaftStorageLocalFence& local_fence,
    const RaftStorageOwnershipFenceProof& proof);

}  // namespace themis::sharding
