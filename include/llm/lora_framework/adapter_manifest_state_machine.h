/**
 * @file adapter_manifest_state_machine.h
 * @brief Durable deterministic Raft apply for published LoRA adapter manifests.
 */

#pragma once

#include "sharding/raft_consensus.h"
#include "sharding/static_federation_config.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace themis {
class RocksDBWrapper;
}

namespace themisdb::sharding {
struct LogEntry;
class RaftLog;
}

namespace themis::llm::lora {

/**
 * @brief Applies the manifest command stream into one durable shard projection.
 *
 * Every committed Raft index, including unrelated commands, advances this
 * consumer's cursor. A recognized but transition-invalid manifest is durably
 * recorded as a rejection and advances the cursor; malformed prefixed input,
 * gaps, identity mismatches and storage failures fail closed without advancing.
 * The projection and index/term/command digest share one synchronous-WAL
 * RocksDB transaction.
 *
 * The validated StaticFederationConfig is an immutable bootstrap input. Its
 * complete digest is pinned into genesis, every persisted projection, and
 * snapshots. Domain owner epochs are fixed at 1 for this bootstrap-only scope;
 * owner transfer and cross-group authority fencing are not implemented.
 */
class AdapterManifestStateMachine final {
public:
    using Json = nlohmann::json;

    static constexpr std::string_view kSnapshotExtensionName =
        "themisdb.lora.manifest-state.v1";
    static constexpr std::string_view kConsumerName =
        "adapter_manifest_state_machine";
    static constexpr std::size_t kMaxDedupEntries = 100000;
    static constexpr uint64_t kBootstrapOwnerEpoch = 1;

    /** @brief Dependencies pinned for this shard's lifetime. */
    struct Config {
        /** @brief Logical Raft group ID; must exist in @p federation. */
        std::string shard_id;
        /** @brief Open local RocksDB instance shared with this shard's appliers. */
        std::shared_ptr<themis::RocksDBWrapper> storage;
        /**
         * @brief Validated immutable federation bootstrap contract.
         * @note Every replica applying the group must use byte-equivalent
         *       canonical configuration. Changes require a new coordinated
         *       application snapshot; no in-place config migration is provided.
         */
        std::shared_ptr<const themis::sharding::StaticFederationConfig> federation;
    };

    /** @brief Apply result categories; recorded rejections are successful applies. */
    enum class Status {
        READY,
        APPLIED,
        RECORDED_REJECTION,
        ALREADY_APPLIED,
        REJECTED,
        STORAGE_ERROR
    };

    /** @brief Durable Raft position and digest of the command at that position. */
    struct Cursor {
        uint64_t index = 0;
        uint64_t term = 0;
        std::string command_sha256;
    };

    /** @brief Explicit apply/read result with a deterministic command outcome. */
    struct Result {
        Status status = Status::REJECTED;
        Cursor cursor;
        std::string outcome;
        std::string error;

        /** @brief True when apply is durable or the exact entry was already applied. */
        [[nodiscard]] bool successful() const noexcept {
            return status == Status::APPLIED ||
                   status == Status::READY ||
                   status == Status::RECORDED_REJECTION ||
                   status == Status::ALREADY_APPLIED;
        }
    };

    /** @brief Read-only projection together with the durable consumer cursor. */
    struct ProjectionResult {
        Status status = Status::REJECTED;
        Cursor cursor;
        Json projection;
        std::string error;
    };

    /**
     * @brief Construct a consumer for one shard's RocksDB and pinned bootstrap contract.
     * @param config Shard ID, open storage and validated immutable federation.
     * @throws std::invalid_argument if dependencies, shard identity or static
     *         voter configuration are invalid.
     * @note The state machine retains shared ownership of storage/configuration.
     */
    explicit AdapterManifestStateMachine(Config config);

    /**
     * @brief Return the logical Raft group owned by this manifest state machine.
     * @return Non-owning group ID view, valid for the lifetime of this object.
     * @note Callers must match this identity to the Raft group before wiring
     *       apply or snapshot callbacks.
     */
    [[nodiscard]] std::string_view shardId() const noexcept {
        return config_.shard_id;
    }

    /**
     * @brief Apply one already-committed Raft entry in contiguous index order.
     * @param entry Entry with nonzero index/term and complete command bytes.
     * @return APPLIED, RECORDED_REJECTION, or ALREADY_APPLIED when durable;
     *         REJECTED for malformed/foreign/gapped input; STORAGE_ERROR for
     *         database, serialization or digest failures.
     * @note Transition rejections are persisted with the cursor and never throw.
     */
    [[nodiscard]] Result applyCommittedEntry(
        const themisdb::sharding::LogEntry& entry);

    /**
     * @brief Replay every committed entry after this consumer's durable cursor.
     * @param raft_log Source log; only its committed prefix is considered.
     * @return Result for the final applied entry, or the first explicit failure.
     * @note Missing entries and cursors behind an installed/compacted boundary
     *       fail closed. When the cursor is beyond the snapshot anchor, its
     *       retained Raft entry must match the persisted term and command
     *       digest before replay continues. No Raft mutex is held while this
     *       consumer applies.
     */
    [[nodiscard]] Result applyCommittedEntries(
        const themisdb::sharding::RaftLog& raft_log);

    /**
     * @brief Read and validate this consumer's persisted projection.
     * @return READY with projection/cursor, or an explicit
     *         REJECTED/STORAGE_ERROR result. No config migration is attempted.
     */
    [[nodiscard]] ProjectionResult readProjection() const;

    /**
     * @brief Capture the complete projection at an exact Raft index/term.
     * @param snapshot_index Positive exact consumer cursor index.
     * @param snapshot_term Exact term stored at that cursor.
     * @return Checksummed extension bytes containing group/config identity,
     *         projection and exact boundary.
     * @throws std::invalid_argument for a zero boundary.
     * @throws std::runtime_error if consumer state is not exactly at the boundary
     *         or storage/serialization fails.
     */
    [[nodiscard]] std::vector<uint8_t> captureSnapshot(
        uint64_t snapshot_index, uint64_t snapshot_term) const;

    /**
     * @brief Validate and atomically replace this consumer projection from a snapshot.
     * @param snapshot Raft snapshot whose index/term must exactly match the extension.
     * @param extension_data Opaque bytes from kSnapshotExtensionName.
     * @throws std::invalid_argument for malformed schema, checksum, boundary,
     *         shard, config digest or state invariants.
     * @throws std::runtime_error for transaction/storage failures.
     * @note Reapplying the same valid extension is idempotent. The restore
     *       replaces only this consumer's projection and never touches 2PC state.
     */
    void restoreSnapshot(
        const themisdb::sharding::RaftSnapshot& snapshot,
        const std::vector<uint8_t>& extension_data);

    /**
     * @brief Build this state machine's named consumer for RaftShardManager registration.
     * @param state_machine Shared state machine retained by all apply/snapshot callbacks.
     * @return Consumer owning exactly AdapterManifestCommand::kPrefix and the
     *         named snapshot extension; manager registration rejects duplicate names.
     * @throws std::invalid_argument if @p state_machine is null.
     * @note The caller must add the exact command prefix to
     *       RaftShardManager::Config::delegated_command_prefixes.
     */
    [[nodiscard]] static themisdb::sharding::RaftConsensus::CommittedEntriesConsumer
    makeCommittedEntriesConsumer(
        std::shared_ptr<AdapterManifestStateMachine> state_machine);

    /**
     * @brief Compute the canonical identity of one static owner/consumer domain.
     * @param ownership Validated (tenant, domain, base digest) mapping.
     * @return Lowercase SHA-256 over length-prefixed identity, catalog, owner,
     *         sorted consumers and fixed bootstrap epoch 1.
     * @note Publishers must call this helper; hashing serialized JSON independently
     *       would create a second, incompatible domain-identity definition.
     */
    [[nodiscard]] static std::string computeDomainConfigDigest(
        const themis::sharding::StaticDomainOwnership& ownership);

    /**
     * @brief Compute the canonical initial voter/config identity for one Raft group.
     * @param shard_id Validated logical shard ID.
     * @param voters Non-empty voter IDs; ordering is normalized before hashing.
     * @return Lowercase SHA-256 over the canonical, length-prefixed group identity.
     * @note This identifies static bootstrap membership only; it is not proof of
     *       committed Raft membership or cross-partition owner uniqueness.
     */
    [[nodiscard]] static std::string computeGroupConfigDigest(
        std::string_view shard_id, const std::vector<std::string>& voters);

private:
    [[nodiscard]] std::string stateKey() const;
    [[nodiscard]] Json genesisProjection() const;
    [[nodiscard]] bool validateProjection(
        const Json& projection, std::string& error) const;

    Config config_;
    mutable std::mutex mutex_;
};

}  // namespace themis::llm::lora
