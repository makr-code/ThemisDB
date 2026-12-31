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

namespace themis::training {
enum class JobStatus;
}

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

/**
 * @brief Retention gate policy; the default retains tombstones indefinitely.
 * @note A finite duration must be positive and does not authorize physical deletion.
 */
struct ModelArtifactRetentionPolicy {
    std::optional<int64_t> minimum_retention_ms;
};

/**
 * @brief Identifies a serving alias within one tenant and model namespace.
 * @note Tenant identity must come from the authenticated host context, not a request field.
 */
struct ModelArtifactAliasIdentity {
    std::string tenant_id;
    std::string artifact_kind;
    std::string model_id;
    std::string alias;
};

/**
 * @brief Identifies a dataset revision supplied by a trusted internal caller.
 * @note ModelArtifactStore does not validate revision authority. No authoritative
 *       dataset-revision provider is currently wired, so this reference must not be
 *       represented as independently verified dataset lineage.
 */
struct InternalDatasetRevisionRef {
    std::string collection;
    std::string revision;
};

/** @brief Tenant-scoped identity of a durable training-run record. */
struct TrainingRunIdentity {
    std::string tenant_id;
    std::string run_id;
};

/** @brief Dataset reference and lifecycle state persisted for one training run. */
struct TrainingRunRecord {
    TrainingRunIdentity identity;
    InternalDatasetRevisionRef dataset;
    themis::training::JobStatus status{};
    int64_t created_at_unix_ms = 0;
    int64_t updated_at_unix_ms = 0;
    bool dataset_revision_verified = false;
    uint64_t dataset_snapshot_sequence = 0;
    uint64_t dataset_snapshot_record_count = 0;
    uint64_t dataset_snapshot_encoded_bytes = 0;
    std::string dataset_snapshot_sha256;
    std::optional<ModelArtifactIdentity> output_artifact;
    std::string output_artifact_sha256;
    std::string execution_error;
};

class ModelArtifactStore final {
public:
    enum class PutStatus {
        Stored,
        Unchanged,
        Conflict,
        InvalidInput,
        UnsupportedKind,
        IncompatiblePayload,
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

    /** @brief Retention-only assessment; it does not check aliases or serving leases. */
    enum class RetentionStatus {
        Elapsed,
        Retained,
        UnknownTombstoneTime,
        NotTombstoned,
        NotFound,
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

    /**
     * @brief Outcome of compare-and-swap alias promotion.
     * @note Conflict means the expected prior alias did not match; target errors never
     *       activate an older or unverified version.
     */
    enum class AliasPromoteStatus {
        Promoted,
        Unchanged,
        Conflict,
        TargetNotFound,
        TargetTombstoned,
        TargetIncompatible,
        TooLarge,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /**
     * @brief Outcome of resolving alias metadata and its exact artifact version.
     * @note Missing/tombstoned targets are explicit; no fallback is attempted.
     */
    enum class AliasReadStatus {
        Found,
        NotFound,
        TargetNotFound,
        TargetTombstoned,
        TargetIncompatible,
        TooLarge,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /** @brief Outcomes of conditional removal of an alias reference. */
    enum class AliasRemoveStatus {
        Removed,
        NotFound,
        Conflict,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /** @brief Outcome of acquiring or renewing a serving lease for an exact artifact version. */
    enum class ServingLeaseStatus {
        Acquired,
        Renewed,
        Expired,
        Released,
        NotFound,
        Tombstoned,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /** @brief Outcome of a fail-closed physical purge request. */
    enum class PurgeStatus {
        Purged,
        AlreadyPurged,
        NotFound,
        NotTombstoned,
        RetentionBlocked,
        AliasReferenced,
        ServingLeaseReferenced,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /** @brief Outcome of fail-closed startup reconciliation. */
    enum class ReconciliationStatus {
        Clean,
        Repaired,
        Corrupt,
        StorageError
    };

    /** @brief Durable lifecycle counts produced by one reconciliation pass. */
    struct ReconciliationResult {
        ReconciliationStatus status = ReconciliationStatus::StorageError;
        std::size_t artifacts_checked = 0;
        std::size_t aliases_checked = 0;
        std::size_t live_leases_checked = 0;
        std::size_t expired_leases_removed = 0;
        std::size_t oversized_artifacts = 0;
    };

    /** @brief Outcomes when creating an initially Queued training-run record. */
    enum class TrainingRunCreateStatus {
        Created,
        Conflict,
        InvalidInput,
        Corrupt,
        StorageError,
        Unchanged
    };

    /** @brief Outcomes when reading a tenant-scoped training-run record. */
    enum class TrainingRunReadStatus {
        Found,
        NotFound,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /** @brief Outcomes when listing tenant-scoped training-run records. */
    enum class TrainingRunListStatus {
        Ok,
        InvalidInput,
        Corrupt,
        StorageError
    };

    /** @brief Outcomes of a compare-and-swap training-run state transition. */
    enum class TrainingRunTransitionStatus {
        Updated,
        Conflict,
        InvalidTransition,
        NotFound,
        InvalidInput,
        Corrupt,
        StorageError
    };

    enum class DatasetSnapshotStatus {
        Captured,
        NotFound,
        TooLarge,
        InvalidInput,
        Corrupt,
        StorageError
    };

    struct DatasetSnapshot {
        uint64_t rocksdb_sequence = 0;
        uint64_t record_count = 0;
        uint64_t encoded_bytes = 0;
        std::string sha256;
        std::vector<uint8_t> encoded_records;
    };

    struct DatasetSnapshotResult {
        DatasetSnapshotStatus status = DatasetSnapshotStatus::StorageError;
        std::optional<DatasetSnapshot> snapshot;
    };

    enum class TrainingSnapshotReadStatus {
        Found,
        NotFound,
        InvalidInput,
        Corrupt,
        StorageError
    };

    struct TrainingSnapshotReadResult {
        TrainingSnapshotReadStatus status = TrainingSnapshotReadStatus::StorageError;
        std::optional<DatasetSnapshot> snapshot;
    };

    enum class TrainingRunFinalizeStatus {
        Updated,
        Conflict,
        InvalidTransition,
        NotFound,
        InvalidInput,
        ArtifactIncompatible,
        Corrupt,
        StorageError
    };

    struct ReadResult {
        ReadStatus status = ReadStatus::StorageError;
        std::optional<ModelArtifactRecord> artifact;
    };

    /**
     * @brief Carries verified artifact bytes returned by alias resolution.
     */
    struct AliasReadResult {
        AliasReadStatus status = AliasReadStatus::StorageError;
        std::optional<ModelArtifactRecord> artifact;
    };

    /** @brief Training-run lookup result with no partial record on failure. */
    struct TrainingRunReadResult {
        TrainingRunReadStatus status = TrainingRunReadStatus::StorageError;
        std::optional<TrainingRunRecord> run;
    };

    /** @brief Bounded tenant-scoped training-run page with no partial error results. */
    struct TrainingRunPage {
        TrainingRunListStatus status = TrainingRunListStatus::StorageError;
        std::vector<TrainingRunRecord> runs;
        std::string next_cursor;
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
     *         different payload at an existing identity, UnsupportedKind for a kind outside
     *         the approved AutoML/forecast contract, IncompatiblePayload for malformed or
     *         non-inference-ready snapshots, Corrupt for inconsistent stored metadata/payload,
     *         TooLarge when an artifact exceeds the limit, or an explicit validation/storage
     *         error.
     * @throws std::runtime_error if SHA-256 computation fails.
     * @note Replays with identical bytes are idempotent and do not rewrite the entity. A
     *       tombstoned identity cannot be recreated or overwritten. Payload format is not
     *       accepted before writing. Only trained AutoML and fitted forecast snapshots are
     *       admitted. Oversized existing payloads are not integrity-verified.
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
     * @note Payload bytes are retained. The first tombstone records its wall-clock
     *       time when available; retries do not reset it. This operation does not
     *       drain references or implement physical purge.
     */
    [[nodiscard]] TombstoneStatus tombstone(const ModelArtifactIdentity& identity);

    /**
     * @brief Assess only whether the tombstone retention interval has elapsed.
     * @param identity Tenant, artifact kind, model and immutable version identity.
     * @param policy Infinite retention by default; a finite duration must be positive.
     * @return Elapsed only for a dated tombstone after the configured duration;
     *         Retained for indefinite or unexpired retention, UnknownTombstoneTime
     *         when its time is absent or the local clock is unavailable or behind,
     *         or a distinct state, input, corruption or storage error.
     * @note This snapshot assessment is not permission to purge: aliases,
     *       in-flight references and clock trust are not established here.
     *       The caller must enforce authorization. Payload bytes are neither
     *       integrity-verified nor deleted by this assessment.
     */
    [[nodiscard]] RetentionStatus assessRetention(
        const ModelArtifactIdentity& identity,
        const ModelArtifactRetentionPolicy& policy = {}) const;

    /**
     * @brief Compare-and-swaps a tenant-scoped serving alias to one verified version.
     * @param identity Tenant, artifact kind, model and alias identity.
     * @param version Existing immutable version to activate; it must be active and
     *        within the configured payload bound.
     * @param expected_version Expected prior alias version, or nullopt to create an
     *        absent alias. It must match even when the requested target is already current.
     * @return Promoted or Unchanged on success; Conflict for a failed compare-and-swap;
     *         target compatibility, integrity, validation and storage failures remain distinct.
     * @throws std::runtime_error if SHA-256 computation fails while validating the target.
     * @note Alias metadata is a BaseEntity and the target must remain readable at the
     *       transaction snapshot. The target must deserialize as a trained AutoML or fitted
     *       forecast model for its kind. This does not load the in-memory serving cache.
     */
    [[nodiscard]] AliasPromoteStatus promoteAlias(
        const ModelArtifactAliasIdentity& identity,
        std::string_view version,
        std::optional<std::string> expected_version);

    /**
     * @brief Remove one alias only if it still points at the expected version.
     * @param identity Tenant, kind, model and non-empty alias identity.
     * @param expected_version Non-empty exact current version.
     * @return Removed, NotFound, Conflict for a changed target, or an explicit
     *         validation, corruption or storage error.
     * @note This is an atomic durable compare-and-delete, including for aliases
     *       whose target is tombstoned. It does not prove that other aliases or
     *       in-flight serving references have drained. Authorization is the host's
     *       responsibility.
     */
    [[nodiscard]] AliasRemoveStatus removeAlias(
        const ModelArtifactAliasIdentity& identity,
        std::string_view expected_version);

    /**
     * @brief Acquires or renews a bounded serving lease for an exact active artifact.
     * @param identity Tenant, artifact kind, model and version.
     * @param lease_id Non-empty opaque lease identifier supplied by the serving host.
     * @param ttl_ms Positive lease lifetime in milliseconds.
     * @return Acquired/Renewed while the target is active, or explicit not-found,
     *         tombstone, validation, corruption or storage status.
     * @note Leases are durable BaseEntities and expire at a stored wall-clock deadline.
     *       Expired leases are cleaned by purge/reconciliation; they do not block purge.
     */
    [[nodiscard]] ServingLeaseStatus acquireServingLease(
        const ModelArtifactIdentity& identity,
        std::string_view lease_id,
        int64_t ttl_ms);

    /**
     * @brief Releases an exact serving lease.
     * @param identity Tenant, artifact kind, model and version.
     * @param lease_id Existing opaque lease identifier.
     * @return Released, NotFound, or an explicit validation/corruption/storage status.
     */
    [[nodiscard]] ServingLeaseStatus releaseServingLease(
        const ModelArtifactIdentity& identity,
        std::string_view lease_id);

    /**
     * @brief Physically deletes a tombstoned artifact only after retention and all
     *        alias/serving-reference gates pass.
     * @param identity Tenant, artifact kind, model and version.
     * @param policy Positive finite or indefinite retention policy.
     * @return Purged on success or an explicit fail-closed status.
     * @note This operation is destructive and does not use an external blob provider.
     *       It is the production purge primitive for BaseEntity payloads stored locally
     *       in RocksDB. It must only be called by an authorized retention operator.
     *       Malformed alias or lease records block purge, even for another artifact,
     *       because their references cannot be determined safely.
     */
    [[nodiscard]] PurgeStatus purge(
        const ModelArtifactIdentity& identity,
        const ModelArtifactRetentionPolicy& policy = {});

    /**
     * @brief Reconciles the canonical BaseEntity lifecycle after process restart.
     * @return Clean when every owned record is valid, Repaired when expired serving
     *         leases were durably removed, or a distinct corruption/storage failure.
     * @note Artifact and alias records are never rewritten. Malformed, incompatible,
     *       dangling, cross-tenant or key/entity-mismatched records fail closed and
     *       are not silently repaired. Valid artifacts larger than the current runtime
     *       payload limit are integrity-checked but remain unreadable under that limit.
     *       A crash cannot leave a partial artifact because metadata and payload share
     *       one RocksDB transaction; this pass validates that invariant and removes only
     *       expired durable serving leases.
     */
    [[nodiscard]] ReconciliationResult reconcile();

    /**
     * @brief Resolves an alias to verified bytes from one consistent RocksDB snapshot.
     * @param identity Tenant, artifact kind, model and alias identity.
     * @param max_bytes Positive per-read ceiling; the effective limit is the lower of this
     *        value and the store's configured payload limit.
     * @return Found with the exact immutable version and verified bytes, or a status
     *         distinguishing missing aliases/targets, tombstones, size, corruption and
     *         compatibility and storage failures. No stale-version fallback is performed.
     * @throws std::runtime_error if SHA-256 computation fails.
     */
    [[nodiscard]] AliasReadResult getAlias(
        const ModelArtifactAliasIdentity& identity,
        uint64_t max_bytes) const;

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

    /**
     * @brief Creates a tenant-scoped training-run record in the Queued state.
     * @param identity Non-empty tenant and opaque run identifiers, each at most 1024 bytes.
     * @param dataset Internal dataset collection/revision reference from a trusted caller.
     * @return Created, Unchanged for the same tenant/run ID and exact dataset reference,
     *         Conflict for a different reference, or a validation, corruption, or storage error.
     * @note The run ID is the tenant-scoped idempotency key. A retry never resets a
     *       transitioned run. This stores metadata only; it does not schedule training,
     *       authorize the caller, or verify, retain, or make the revision readable.
     *       Concurrent attempts may return StorageError and require retry. The HTTP
     *       route supplies request authorization and stores references without
     *       establishing authoritative revision provenance.
     */
    [[nodiscard]] TrainingRunCreateStatus createTrainingRun(
        const TrainingRunIdentity& identity,
        const InternalDatasetRevisionRef& dataset);

    /**
     * @brief Captures an authoritative point-in-time collection fingerprint.
     * @param tenant_id Non-empty authenticated tenant identifier.
     * @param collection Non-empty collection name.
     * @return Captured snapshot bound to one RocksDB sequence, or an explicit
     *         absence, limit, corruption or storage outcome.
     * @note This scans only `tenant:<tenant>:entity:<collection>:` records in
     *       one RocksDB snapshot. It verifies serialized BaseEntity framing and
     *       bounds work to the same maximum configured for artifact payloads and
     *       records. The caller remains responsible for retention of the source
     *       revisions used by a future training executor.
     */
    [[nodiscard]] DatasetSnapshotResult captureDatasetSnapshot(
        std::string_view tenant_id,
        std::string_view collection) const;

    /**
     * @brief Creates a run bound to an already captured authoritative snapshot.
     * @param identity Non-empty tenant and run identifier.
     * @param dataset Internal collection/revision reference.
     * @param snapshot Snapshot captured for the same tenant and collection.
     * @return The same statuses as createTrainingRun().
     * @throws std::invalid_argument if the snapshot digest is malformed.
     * @note Snapshot capture does not authorize the collection or retain source
     *       MVCC versions. The caller must establish those deployment policies.
     */
    [[nodiscard]] TrainingRunCreateStatus createTrainingRun(
        const TrainingRunIdentity& identity,
        const InternalDatasetRevisionRef& dataset,
        const DatasetSnapshot& snapshot);

    /**
     * @brief Reads the restart-durable materialized snapshot of one verified run.
     * @param identity Tenant and run identity.
     * @return Found with exact captured records, or an explicit absence, validation,
     *         corruption or storage outcome.
     * @note Payload is bounded by the configured artifact payload limit and is
     *       integrity-checked against metadata. Missing materialized bytes fail closed.
     */
    [[nodiscard]] TrainingSnapshotReadResult getTrainingSnapshot(
        const TrainingRunIdentity& identity) const;

    /**
     * @brief Reads one run record from the requested tenant namespace.
     * @param identity Tenant and opaque run identifier.
     * @return Found with the record, or an explicit absence, validation, corruption, or
     *         storage status.
     */
    [[nodiscard]] TrainingRunReadResult getTrainingRun(
        const TrainingRunIdentity& identity) const;

    /**
     * @brief Lists one bounded page of runs for a tenant in encoded-key order.
     * @param tenant_id Non-empty opaque tenant identifier, at most 1024 bytes.
     * @param page_size Number of records requested; must be in [1, configured maximum].
     * @param after_cursor Opaque cursor from a prior page for this tenant, or empty to
     *        start at the first key. It is not an authorization token.
     * @return A complete page, or an explicit validation, corruption, or storage status
     *         with no partial records. next_cursor is empty when there is no next page.
     * @note Each page observes its own RocksDB snapshot; a multi-page traversal is not a
     *       point-in-time listing. Stored dataset revision references remain unverified.
     */
    [[nodiscard]] TrainingRunPage listTrainingRuns(
        std::string_view tenant_id,
        std::size_t page_size,
        std::string_view after_cursor = {}) const;

    /**
     * @brief Compare-and-swaps a run status through the permitted lifecycle.
     * @param identity Tenant and opaque run identifier.
     * @param expected_status Required current status; stale expectations return Conflict.
     * @param desired_status New status, permitted only for Queued->Running,
     *        Queued->Cancelled, or Running->Completed/Failed/Cancelled.
     * @return Updated, Conflict for a stale expected status, InvalidTransition for a
     *         disallowed edge, or an explicit absence, validation, corruption, or storage
     *         status. Terminal states cannot transition again. Authentication,
     *         authorization and audit correlation are supplied by the HTTP handler
     *         or other trusted caller; this store method does not enforce them.
     */
    [[nodiscard]] TrainingRunTransitionStatus transitionTrainingRun(
        const TrainingRunIdentity& identity,
        themis::training::JobStatus expected_status,
        themis::training::JobStatus desired_status);

    /**
     * @brief Atomically publishes one exact model artifact and completes its run.
     * @param identity Tenant-scoped run currently in `RUNNING`.
     * @param output_identity Exact immutable artifact identity in the same tenant.
     * @param serialized_model Trained and serializable model bytes for the output kind.
     * @return Updated, Conflict for stale run/artifact state, ArtifactIncompatible
     *         for malformed or untrained output, or an explicit validation,
     *         corruption or storage outcome.
     * @note Existing identical bytes are accepted for crash/restart retry. A
     *       different artifact payload or a tombstoned identity conflicts.
     */
    [[nodiscard]] TrainingRunFinalizeStatus completeTrainingRun(
        const TrainingRunIdentity& identity,
        const ModelArtifactIdentity& output_identity,
        std::string_view serialized_model);

    /**
     * @brief Atomically records a bounded executor failure and marks a run `FAILED`.
     * @param identity Tenant-scoped run currently in `RUNNING`.
     * @param error Sanitized operational error, non-empty and at most 4096 bytes.
     * @return Updated, or an explicit stale, validation, corruption or storage outcome.
     */
    [[nodiscard]] TrainingRunFinalizeStatus failTrainingRun(
        const TrainingRunIdentity& identity,
        std::string_view error);

private:
    [[nodiscard]] static bool validIdentifier(std::string_view value) noexcept;
    [[nodiscard]] static bool validIdentity(const ModelArtifactIdentity& identity) noexcept;
    [[nodiscard]] static bool validAliasIdentity(
        const ModelArtifactAliasIdentity& identity) noexcept;
    [[nodiscard]] static std::string tenantPrefix(std::string_view tenant_id);
    [[nodiscard]] static std::string artifactKey(const ModelArtifactIdentity& identity);
    [[nodiscard]] static std::string aliasKey(const ModelArtifactAliasIdentity& identity);
    [[nodiscard]] static std::string trainingRunKey(const TrainingRunIdentity& identity);

    std::shared_ptr<themis::RocksDBWrapper> storage_;
    uint64_t max_payload_bytes_;
    std::size_t max_page_size_;
};

} // namespace themisdb::analytics
