/**
 * @file cdc_materialized_view.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB CDC-based Materialized View Maintenance
 *
 * Bridges CDC change events (Changefeed::ChangeEvent) to the analytics
 * incremental view maintenance engine (IncrementalViewManager), enabling
 * materialized views to be kept up-to-date automatically as CDC events
 * arrive.
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "cdc/changefeed.h"
#include "analytics/incremental_view.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themis {

class RocksDBWrapper;

namespace cdc {

/// Result classification returned by CDC incremental-view replay.
enum class CDCApplyStatus {
    APPLIED,                         ///< All submitted data changes were applied.
    TRANSACTION_MARKER_APPLIED,      ///< Marker consumed a sequence but no row changed.
    INVALID_SEQUENCE,                ///< Sequence zero cannot be replayed.
    DUPLICATE_EVENT,                 ///< The exact last sequence was delivered again.
    OUT_OF_ORDER_EVENT,              ///< A gap or stale sequence was delivered.
    INVALID_EVENT_TYPE,              ///< Event type is not a supported Changefeed value.
    INVALID_TRANSACTION_MARKER,      ///< A marker unexpectedly contains row images.
    INVALID_METADATA,                ///< Metadata is not an object or has invalid identity.
    TENANT_MISMATCH,                 ///< Event tenant differs from this maintainer's scope.
    MISSING_OUTBOX_OPERATION,        ///< Outbox event does not identify insert/update/delete.
    INVALID_COLLECTION,              ///< Collection/key identity is absent or inconsistent.
    REDACTED_EVENT,                  ///< GDPR-redacted event cannot update an aggregate.
    MISSING_BEFORE_IMAGE,            ///< DELETE/UPDATE has no usable before image.
    MISSING_AFTER_IMAGE,             ///< PUT has neither an after snapshot nor a value.
    INVALID_BEFORE_IMAGE,            ///< Before image is malformed, empty or not an object.
    INVALID_AFTER_IMAGE,             ///< After image is malformed, empty or not an object.
    INCONSISTENT_IMAGES,             ///< after_snapshot and value disagree.
    SNAPSHOT_ERROR,                  ///< Internal aggregate state cannot be snapshotted.
    PERSISTENCE_FAILED,              ///< Durable state commit was rejected.
    DURABILITY_UNCONFIRMED,          ///< Commit outcome is unknown; recovery is required.
    RECOVERY_REQUIRED                ///< An uncertain commit poisoned this instance.
};

/**
 * @brief Typed outcome of one event or an atomic event batch.
 *
 * @note On success, `checkpoint_sequence` is durably committed with the exact
 *       materialized-view snapshot. `DURABILITY_UNCONFIRMED` is intentionally
 *       not a durability acknowledgement and requires process recovery.
 * @note Validation, snapshot, and confirmed-persistence failures leave both
 *       the in-memory view and checkpoint unchanged.
 */
struct CDCApplyResult {
    CDCApplyStatus status{CDCApplyStatus::APPLIED};
    uint64_t sequence{0};
    uint64_t checkpoint_sequence{0};
    size_t event_index{0};
    size_t events_applied{0};
    size_t transaction_markers_applied{0};
    std::string message;

    /// @brief True only when the complete submission was accepted.
    [[nodiscard]] bool succeeded() const noexcept {
        return status == CDCApplyStatus::APPLIED ||
               status == CDCApplyStatus::TRANSACTION_MARKER_APPLIED;
    }
};

/**
 * @brief Durable recovery identity and tenant scope for a view maintainer.
 */
struct CDCMaterializedViewOptions {
    /// Nonempty logical state identity. Distinct maintainers in one RocksDB
    /// database must use distinct identifiers.
    std::string state_store_id;
    /// Expected tenant. Empty permits events without tenant metadata; when
    /// present, `tenant` or `tenant_id` metadata must exactly match.
    std::string tenant_id;
};

/// Materialized-view state plus its exact accepted CDC position.
struct CDCMaterializedViewState {
    /// Exact Changefeed sequence represented by @ref view_snapshot.
    uint64_t checkpoint_sequence{0};
    /// Versioned aggregate snapshot from IncrementalViewManager::snapshotState().
    std::string view_snapshot;
};

/// @brief Classification for durable recovery-unit reads.
enum class CDCMaterializedViewStateLoadStatus {
    LOADED,
    NOT_FOUND,
    IO_ERROR,
    CORRUPT
};

/// @brief Checked result from loading a durable materialized-view state.
struct CDCMaterializedViewStateLoadResult {
    CDCMaterializedViewStateLoadStatus status{
        CDCMaterializedViewStateLoadStatus::NOT_FOUND};
    CDCMaterializedViewState state;
    std::string message;

    [[nodiscard]] bool found() const noexcept {
        return status == CDCMaterializedViewStateLoadStatus::LOADED;
    }
};

/// @brief Classification for durable recovery-unit commits.
enum class CDCMaterializedViewStateCommitStatus {
    COMMITTED,
    INVALID_STATE,
    STORAGE_ERROR,
    DURABILITY_UNCONFIRMED
};

/// @brief Checked result from committing one durable recovery unit.
struct CDCMaterializedViewStateCommitResult {
    CDCMaterializedViewStateCommitStatus status{
        CDCMaterializedViewStateCommitStatus::STORAGE_ERROR};
    std::string message;

    [[nodiscard]] bool succeeded() const noexcept {
        return status ==
               CDCMaterializedViewStateCommitStatus::COMMITTED;
    }
};

/**
 * @brief RocksDB-backed store for one materialized-view recovery unit.
 *
 * The store writes the view snapshot, tenant identity, state identity, and exact
 * accepted CDC checkpoint as one checksummed value in one synchronous RocksDB
 * transaction. The database wrapper must outlive this store.
 */
class CDCMaterializedViewStateStore {
public:
    /**
     * @brief Construct a store bound to the owning database.
     * @param database Borrowed database owner; it must outlive this store.
     * @param state_id Stable nonempty logical recovery identity.
     * @param tenant_id Exact tenant scope, or empty for an unscoped maintainer.
     */
    CDCMaterializedViewStateStore(
        RocksDBWrapper& database,
        std::string state_id,
        std::string tenant_id);
    CDCMaterializedViewStateStore(
        const CDCMaterializedViewStateStore&) = delete;
    CDCMaterializedViewStateStore& operator=(
        const CDCMaterializedViewStateStore&) = delete;

    /// @brief Load and integrity-check the recovery unit without mutating it.
    [[nodiscard]] CDCMaterializedViewStateLoadResult load() const;

    /**
     * @brief Atomically and synchronously persist state and checkpoint.
     * @return Explicit confirmed, rejected, or uncertain outcome.
     */
    [[nodiscard]] CDCMaterializedViewStateCommitResult commit(
        const CDCMaterializedViewState& state) const;

private:
    RocksDBWrapper* database_;
    std::string state_id_;
    std::string tenant_id_;
    std::string storage_key_;
};

/**
 * @brief Applies strictly ordered Changefeed events to incremental views.
 *
 * A data event must identify `collection:primary-key` or carry an explicit
 * collection in `metadata.table`/`metadata.collection` (the latter supports
 * the existing outbox shape). PUT requires a nonempty JSON-object after image.
 * UPDATE and DELETE require a nonempty JSON-object before image. Outbox events
 * must include producer metadata `cdc_operation` because a value-only PUT cannot
 * otherwise distinguish INSERT from UPDATE.
 *
 * @note One instance represents one trusted tenant/view checkpoint scope.
 *       Configure @ref CDCMaterializedViewOptions::tenant_id when the feed is
 *       tenant-labelled. Construction restores the last durable recovery unit.
 */
class CDCMaterializedViewMaintainer {
public:
    /**
     * @brief Construct and recover one durable ordered replay scope.
     * @param database Owning RocksDB wrapper; must outlive this maintainer.
     * @param options Stable state identity and optional tenant scope.
     * @throws std::invalid_argument for invalid options.
     * @throws std::runtime_error for I/O failure or corrupt durable state.
     * @note No in-memory-only construction path exists.
     */
    explicit CDCMaterializedViewMaintainer(
        RocksDBWrapper& database,
        CDCMaterializedViewOptions options);
    ~CDCMaterializedViewMaintainer();

    CDCMaterializedViewMaintainer(const CDCMaterializedViewMaintainer&)            = delete;
    CDCMaterializedViewMaintainer& operator=(const CDCMaterializedViewMaintainer&) = delete;

    /**
     * @brief ---- view lifecycle ----
     * @param[in] def Input parameter.
     * @return True when the operation succeeds.
     */

    bool createView(const themisdb::analytics::ViewDefinition& def);

    /**
     * @brief Drop View.
     * @param[in] name Input parameter.
     * @return True when the operation succeeds.
     */
    bool dropView(const std::string& name);

    /**
     * @brief Has View.
     * @param[in] name Input parameter.
     * @return True when the operation succeeds.
     */
    bool hasView(const std::string& name) const;

    /**
     * @brief List Views.
     * @return Return value.
     */
    std::vector<std::string> listViews() const;

    std::shared_ptr<themisdb::analytics::IncrementalView>
    getView(const std::string& name) const;

    /**
     * @brief Validate and apply one strictly next CDC event.
     * @param event Persisted Changefeed event with a sequence greater than zero.
     * @return Explicit accepted/failure classification and checkpoint.
     * @note Failure is non-mutating. Transaction markers consume one sequence
     *       but do not mutate any view.
     */
    [[nodiscard]] CDCApplyResult applyEvent(
        const Changefeed::ChangeEvent& event);

    /**
     * @brief Validate and atomically apply a strictly contiguous event batch.
     * @param events Events ordered by Changefeed sequence.
     * @return Batch outcome. If any event is invalid, no event is applied and
     *         `event_index` identifies the first rejected event.
     */
    [[nodiscard]] CDCApplyResult applyEvents(
        const std::vector<Changefeed::ChangeEvent>& events);

    // ---- query ----

    themisdb::analytics::ViewQueryResult query(
        const std::string& view_name,
        const std::vector<themisdb::analytics::ViewFilter>& filters = {},
        int64_t limit  = 0,
        int64_t offset = 0
    ) const;

    [[nodiscard]] uint64_t totalEventsProcessed() const;

    /// @return The exact checkpoint represented by the published view state.
    [[nodiscard]] uint64_t lastAppliedSequence() const;

    /// @return True after an unconfirmed commit; the instance must be discarded
    ///         and recovered by constructing a new maintainer.
    [[nodiscard]] bool recoveryRequired() const noexcept {
        return recovery_required_.load();
    }

private:
    CDCMaterializedViewStateStore state_store_;
    themisdb::analytics::IncrementalViewManager view_manager_;
    std::atomic<uint64_t> total_events_processed_{0};
    std::atomic<uint64_t> last_applied_sequence_{0};
    std::atomic<bool> recovery_required_{false};
    mutable std::mutex apply_mutex_;
    std::string tenant_id_;

    struct ValidatedEvent {
        CDCApplyStatus status{CDCApplyStatus::APPLIED};
        std::optional<themisdb::analytics::ChangeRecord> record;
        std::string message;
    };

    ValidatedEvent toChangeRecord(
        const Changefeed::ChangeEvent& event) const;

    static std::optional<std::string> extractCollection(
        const Changefeed::ChangeEvent& event,
        std::string& error);

    static bool parseJsonRow(
        const std::string& json_str,
        themisdb::analytics::ChangeRecord::Row& row,
        std::string& error);

    static bool isTransactionMarker(
        Changefeed::ChangeEventType type) noexcept;

    [[nodiscard]] CDCApplyResult persistCandidate(
        const themisdb::analytics::IncrementalViewManager& candidate,
        uint64_t checkpoint_sequence,
        CDCApplyStatus success_status,
        size_t events_applied,
        size_t transaction_markers_applied);
};

} // namespace cdc
} // namespace themis
