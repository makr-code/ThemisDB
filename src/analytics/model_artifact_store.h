/**
 * @file model_artifact_store.h
 * @brief Internal durable storage contract for immutable Analytics model artifacts.
 */
#pragma once

#include "storage/rocksdb_wrapper.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themisdb::analytics {

struct ModelArtifactIdentity {
    std::string tenant_id;
    std::string artifact_kind;
    std::string model_id;
    std::string version;
};

struct ModelArtifactRecord {
    ModelArtifactIdentity identity;
    std::vector<uint8_t> payload;
    std::string sha256;
};

struct ModelArtifactSummary {
    ModelArtifactIdentity identity;
    uint64_t payload_size = 0;
    std::string sha256;
    bool tombstoned = false;
};

class ModelArtifactStore final {
public:
    enum class PutStatus {
        Stored,
        Unchanged,
        Conflict,
        InvalidInput,
        Corrupt,
        StorageError,
        TooLarge
    };

    enum class ReadStatus {
        Found,
        NotFound,
        Tombstoned,
        TooLarge,
        InvalidInput,
        Corrupt,
        StorageError
    };

    enum class TombstoneStatus {
        Tombstoned,
        AlreadyTombstoned,
        NotFound,
        TooLarge,
        InvalidInput,
        Corrupt,
        StorageError
    };

    enum class ListStatus {
        Ok,
        InvalidInput,
        Corrupt,
        StorageError
    };

    struct ReadResult {
        ReadStatus status = ReadStatus::StorageError;
        std::optional<ModelArtifactRecord> artifact;
    };

    struct ListPage {
        ListStatus status = ListStatus::StorageError;
        std::vector<ModelArtifactSummary> artifacts;
        std::string next_cursor;
    };

    /**
     * @brief Creates a bounded artifact store over an already-open RocksDB instance.
     * @param storage Shared owner of an open RocksDB wrapper. It must remain open while
     *        the store is used; authenticated tenant identity must be resolved by its host.
     * @param max_payload_bytes Maximum payload size accepted and returned; must be in
     *        [1, INT64_MAX] so its size is representable in the canonical BaseEntity metadata.
     * @param max_page_size Maximum number of metadata records returned by one list call;
     *        must be positive.
     * @throws std::invalid_argument if storage is null/closed or a limit is outside its
     *         supported range.
     * @note Each artifact is one BaseEntity containing metadata and a binary payload field,
     *       stored as a serialized entity in its collection keyspace. The RocksDB transaction
     *       supplies the durable write boundary. This class provides tenant key separation,
     *       not caller authentication or authorization.
     */
    ModelArtifactStore(
        std::shared_ptr<themis::RocksDBWrapper> storage,
        uint64_t max_payload_bytes,
        std::size_t max_page_size);

    /**
     * @brief Stores a model payload once under its immutable tenant/kind/model/version identity.
     * @param identity Non-empty tenant, artifact-kind, model and version identifiers,
     *        each at most 1024 bytes.
     * @param payload Complete serialized payload; its byte size must not exceed the store limit.
     * @return Stored for new content, Unchanged for an identical retry, Conflict for a
     *         different payload at an existing identity, Corrupt for inconsistent stored
     *         metadata/payload, TooLarge when an existing active artifact exceeds the
     *         current store limit, or an explicit validation/storage error.
     * @throws std::runtime_error if SHA-256 computation fails.
     * @note Replays with identical bytes are idempotent and do not rewrite the entity. A
     *       tombstoned identity cannot be recreated or overwritten. Payload format is not
     *       deserialized or validated here; the storage layer can accept an empty byte sequence.
     *       Oversized existing payloads are not integrity-verified.
     */
    [[nodiscard]] PutStatus put(
        const ModelArtifactIdentity& identity,
        std::string_view payload);

    /**
     * @brief Reads one active artifact after checking its stored size and SHA-256.
     * @param identity Tenant, artifact kind, model and immutable version identity.
     * @param max_bytes Positive per-read ceiling; the effective limit is the lower of this
     *        value and the store's configured payload limit.
     * @return Found with verified bytes, or a status distinguishing absence, tombstone,
     *         excessive size, invalid input, corruption and storage failure.
     * @throws std::runtime_error if SHA-256 computation fails.
     */
    [[nodiscard]] ReadResult get(
        const ModelArtifactIdentity& identity,
        uint64_t max_bytes) const;

    /**
     * @brief Tombstones an immutable version so subsequent reads and writes cannot use it.
     * @param identity Tenant, artifact kind, model and immutable version identity.
     * @return Tombstoned on the first transition, AlreadyTombstoned on an idempotent retry,
     *         NotFound when no metadata exists, TooLarge when the stored payload exceeds
     *         the configured bound, or an explicit validation/storage error.
     * @throws std::runtime_error if SHA-256 computation fails while validating the entity.
     * @note Payload bytes are retained. This operation does not implement retention,
     *       reference draining, in-flight serving leases or physical purge.
     */
    [[nodiscard]] TombstoneStatus tombstone(const ModelArtifactIdentity& identity);

    /**
     * @brief Lists one bounded, tenant-scoped metadata page in key order.
     * @param tenant_id Non-empty opaque tenant identifier, at most 1024 bytes.
     * @param page_size Number of entries requested; must be in [1, configured maximum].
     * @param after_cursor Opaque cursor returned by a prior page for this tenant, or empty
     *        to start at the first key. It is not an authorization token.
     * @return A complete page with tombstoned entries identified explicitly, or an error
     *         status with no partial entries. next_cursor is empty when there is no next page.
     * @note Each page observes its own RocksDB snapshot; a multi-page traversal is not a
     *       single point-in-time listing. The scan reads each complete serialized entity but
     *       does not return or hash its payload field; use get() to verify bytes before decoding.
     */
    [[nodiscard]] ListPage listPage(
        std::string_view tenant_id,
        std::size_t page_size,
        std::string_view after_cursor = {}) const;

private:
    [[nodiscard]] static bool validIdentifier(std::string_view value) noexcept;
    [[nodiscard]] static bool validIdentity(const ModelArtifactIdentity& identity) noexcept;
    [[nodiscard]] static std::string tenantPrefix(std::string_view tenant_id);
    [[nodiscard]] static std::string artifactKey(const ModelArtifactIdentity& identity);

    std::shared_ptr<themis::RocksDBWrapper> storage_;
    uint64_t max_payload_bytes_;
    std::size_t max_page_size_;
};

} // namespace themisdb::analytics
