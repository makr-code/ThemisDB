/**
 * @file shard_artifact_fragment_store.h
 * @brief Durable, principal-scoped storage for immutable tensor artifact fragments.
 */
#pragma once

#include "sharding/shard_rpc_client.h"
#include "storage/rocksdb_wrapper.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themis::sharding {

/**
 * @brief Persists immutable fragments addressed by authenticated principal, shard, and artifact.
 *
 * The key is versioned and independent of TensorNetworkStorageEngine field keys:
 * `(principal_id, shard_id, artifact_id)` maps to a dedicated RocksDB keyspace.
 * The principal is supplied by the host from its authorization policy; the RPC
 * server derives it from an explicit verified-mTLS identity binding.
 */
class ShardArtifactFragmentStore final {
public:
    /// @brief Default maximum payload size (64 MiB).
    static constexpr uint64_t kDefaultMaxFragmentBytes = 64ULL * 1024ULL * 1024ULL;

    /**
     * @brief Outcome of an immutable fragment write.
     */
    enum class PutResult {
        Stored,       ///< New payload and metadata were committed atomically.
        Unchanged,    ///< Identical content was synchronously committed again.
        Conflict,     ///< The key already names different immutable content.
        InvalidInput, ///< An identifier or payload violates configured bounds.
        StorageError  ///< Storage failure; a failed commit may have an indeterminate outcome.
    };

    /**
     * @brief One immutable fragment in an atomic publication batch.
     * @note Every entry uses the same principal and shard and has the existing
     *       immutable-artifact semantics of put().
     */
    struct ImmutableFragmentWrite {
        std::string artifact_id;
        std::vector<uint8_t> payload;
    };

    /**
     * @brief One auxiliary RocksDB record in an atomic publication batch.
     * @note Auxiliary records are immutable: an existing byte-different value
     *       rejects the complete batch. `CreateIfAbsent` metadata can only be
     *       created in the same batch as a new fragment, preventing a replay of
     *       old content from refreshing its publication timestamp.
     */
    struct ImmutableExtraRecord {
        std::string key;
        std::vector<uint8_t> value;
        enum class WriteMode {
            RequireIdentical,
            CreateIfAbsentWithNewFragment
        } write_mode = WriteMode::RequireIdentical;
    };

    /**
     * @brief Creates a fragment store over an already-open RocksDB instance.
     * @param storage Shared owner of an already-open database. The store retains ownership;
     *        callers must not close the database while the store is in use.
     * @param max_fragment_bytes Maximum payload accepted and returned; in [1, 1 GiB].
     * @throws std::invalid_argument if the database is null/closed or the limit is invalid.
     * @note Concurrent calls are supported through independent RocksDB transactions.
     */
    explicit ShardArtifactFragmentStore(
        std::shared_ptr<RocksDBWrapper> storage,
        uint64_t max_fragment_bytes = kDefaultMaxFragmentBytes);

    /**
     * @brief Stores a fragment once under its authorization and manifest identity.
     * @param principal_id Non-empty storage authorization principal; at most 1024 bytes.
     * @param shard_id Exact shard placement identity; at most 1024 bytes.
     * @param artifact_id Opaque manifest artifact ID; at most 1024 bytes.
     * @param payload Complete fragment bytes, no larger than the configured maximum.
     *        Empty fragments are valid and use the SHA-256 digest of empty input.
     * @return Stored or Unchanged on success; Conflict, InvalidInput, or
     *         StorageError otherwise. A commit-time StorageError may have an
     *         indeterminate outcome; reopen and read the artifact before retrying.
     * @throws std::runtime_error if SHA-256 computation fails.
     * @note Metadata and payload use one synchronous WAL transaction, independent of
     *       database default write options. Identical replays are committed again to
     *       establish durability; different bytes never overwrite an existing fragment.
     */
    [[nodiscard]] PutResult put(
        std::string_view principal_id,
        std::string_view shard_id,
        std::string_view artifact_id,
        const std::vector<uint8_t>& payload);

    /**
     * @brief Atomically stores payload/metadata plus caller-owned publication records.
     * @param principal_id Authorization principal shared by every fragment.
     * @param shard_id Exact local shard placement shared by every fragment.
     * @param fragments Complete immutable fragment writes in the publication.
     * @param extra_records Additional immutable records committed in the same transaction.
     * @return Stored or Unchanged when commit succeeds. Conflict rejects
     *         mismatched immutable state; InvalidInput and StorageError identify
     *         validation or storage failures. After a commit-time StorageError,
     *         the caller must reconcile by reading the immutable artifact IDs
     *         after storage recovery before deciding whether to retry.
     * @throws std::runtime_error if SHA-256 computation fails.
     * @note The complete batch uses one synchronous WAL transaction, so readers
     *       never observe a partial batch. A failed commit can have an
     *       indeterminate outcome: the complete batch may be visible after
     *       recovery, or none of it may be visible. Retrying with the same
     *       immutable IDs is safe. Revoked artifacts cannot be recreated through
     *       this API.
     */
    [[nodiscard]] PutResult putBatch(
        std::string_view principal_id,
        std::string_view shard_id,
        const std::vector<ImmutableFragmentWrite>& fragments,
        const std::vector<ImmutableExtraRecord>& extra_records = {});

    /**
     * @brief Atomically revokes one or more artifact publications.
     * @param principal_id Authorization principal that owns the artifacts.
     * @param shard_id Exact local shard placement.
     * @param artifact_ids Complete artifact IDs to revoke, including remote
     *        manifest-fragment IDs when those are separately addressable.
     * @return Stored or Unchanged on success; InvalidInput or StorageError on failure.
     * @note Revocation is durable and prevents subsequent publication recreation.
     *       It does not erase acknowledged bytes; read() stops serving revoked
     *       artifacts immediately after the transaction commits.
     */
    [[nodiscard]] PutResult revokeBatch(
        std::string_view principal_id,
        std::string_view shard_id,
        const std::vector<std::string>& artifact_ids);

    /**
     * @brief Enumerate a bounded page of fresh, non-revoked tensor artifacts.
     * @param principal_id Authenticated storage principal resolved from mTLS identity.
     * @param tenant_id Tenant bound to that principal by host authorization policy.
     * @param shard_id Exact local shard identity.
     * @param now_unix_ms Current wall-clock time in Unix milliseconds.
     * @param max_age_ms Consumer freshness window, in [1, 365 days].
     * @param page_size Catalog records to scan, in [1, 100]; stale/revoked records count.
     * @param after_artifact_id Exclusive cursor from the previous page; empty starts enumeration.
     * @return Ordered active entries and a continuation cursor, empty cursor at end.
     * @throws std::invalid_argument for invalid identities, time, age, page size, or cursor.
     * @throws std::runtime_error for database, catalog corruption, or invalid revocation state.
     * @note Catalog membership is scoped to the principal, tenant and shard. Old publications
     *       without a catalog timestamp are not discoverable; freshness is consumer policy.
     */
    [[nodiscard]] TensorArtifactCatalogPage listTensorArtifacts(
        std::string_view principal_id,
        std::string_view tenant_id,
        std::string_view shard_id,
        uint64_t now_unix_ms,
        uint64_t max_age_ms,
        uint32_t page_size,
        std::string_view after_artifact_id) const;

    /**
     * @brief Check the durable revocation marker without loading fragment bytes.
     * @param principal_id Storage principal that owns the artifact.
     * @param shard_id Exact shard placement identity.
     * @param artifact_id Opaque artifact identifier.
     * @return True only when a valid durable revocation marker exists.
     * @throws std::invalid_argument for invalid identifiers.
     * @throws std::runtime_error for storage failures or corrupt revocation state.
     */
    [[nodiscard]] bool isRevoked(
        std::string_view principal_id,
        std::string_view shard_id,
        std::string_view artifact_id) const;

    /**
     * @brief Reads and verifies one complete fragment before returning it to the RPC server.
     * @param principal_id Authorization principal resolved from the verified client identity.
     * @param shard_id Exact shard placement identity.
     * @param artifact_id Opaque manifest artifact ID.
     * @param max_bytes Per-request ceiling; must be positive and no greater than the store limit.
     * @return Complete payload with its lowercase SHA-256, or empty if absent, unauthorized,
     *         revoked, or larger than the request ceiling.
     * @throws std::invalid_argument for invalid identifiers or byte limits.
     * @throws std::runtime_error for an unavailable database or corrupt/inconsistent stored data.
     * @note The size metadata is checked before the payload key is read. Returned bytes are
     *       hashed again; manifest verification remains the fetcher's responsibility.
     */
    [[nodiscard]] std::optional<TensorFragmentPayload> read(
        std::string_view principal_id,
        std::string_view shard_id,
        std::string_view artifact_id,
        uint64_t max_bytes) const;

private:
    [[nodiscard]] static bool validIdentifier(std::string_view value) noexcept;
    [[nodiscard]] static std::string keyPrefix(
        std::string_view principal_id,
        std::string_view shard_id,
        std::string_view artifact_id);

    std::shared_ptr<RocksDBWrapper> storage_;
    uint64_t max_fragment_bytes_;
};

} // namespace themis::sharding
