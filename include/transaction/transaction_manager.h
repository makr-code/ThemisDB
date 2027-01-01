/**
 * @file transaction_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <string_view>
#include <array>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <mutex>
#include <atomic>
#include <chrono>
#include <thread>
#include <condition_variable>
#include <deque>
#include <functional>
#include <type_traits>
#include <utility>
#include "storage/rocksdb_wrapper.h"
#include "storage/history_manager.h"
#include "cdc/outbox.h"
#include "transaction/lock_manager.h"
#include "transaction/isolation_level.h"
#include "transaction/crash_recovery_manager.h"
#include "transaction/deadlock_predictor.h"
#include "utils/expected.h"

namespace themis {

class BaseEntity;

class GraphIndexManager;
class SecondaryIndexManager;
class GraphIndexManager;
class VectorIndexManager;
class Saga;

namespace transaction { class SnapshotManager; }

class TransactionManager {
private:
    struct OwnerLifetime : std::enable_shared_from_this<OwnerLifetime> {
        std::mutex mutex;
        std::condition_variable idle;
        TransactionManager* manager{nullptr};
        size_t active_calls{0};
        bool accepting_calls{true};

        explicit OwnerLifetime(TransactionManager* owner) : manager(owner) {}

        class Call {
        public:
            explicit Call(std::shared_ptr<OwnerLifetime> state);
            ~Call();
            TransactionManager* get() const noexcept { return manager_; }

            Call(const Call&) = delete;
            Call& operator=(const Call&) = delete;
            Call(Call&&) = delete;
            Call& operator=(Call&&) = delete;

        private:
            std::shared_ptr<OwnerLifetime> state_;
            TransactionManager* manager_{nullptr};
        };

        Call acquireCall();
        void shutdown();
    };

    struct OutboxSequenceAllocator;

    std::shared_ptr<OwnerLifetime> owner_lifetime_;
    std::shared_ptr<OutboxSequenceAllocator> outbox_sequence_allocator_;

public:
    using TransactionId = uint64_t;

    /** @brief Final outcome for a transaction handle's terminal operation. */
    enum class FinalizationOutcome {
        NotAttempted,            ///< No terminal operation has run.
        Committed,                ///< The storage commit was confirmed.
        RolledBack,               ///< The storage rollback was confirmed.
        RolledBackCompensationPending, ///< Storage rollback is confirmed; SAGA steps remain retryable.
        CommitFailedRolledBack,   ///< Commit failed and rollback was confirmed.
        CleanupFailedOrUnknown,   ///< Commit decision or storage cleanup is unresolved.
        RecoveryRecordPending,    ///< RocksDB finalization succeeded; pre-write record failure is retryable.
        RecoveryRecordUnknown,    ///< RocksDB finalization succeeded; record publication may have written bytes.
        LostDecision              ///< Another terminal decision already won.
    };

    /**
     * @brief Outcome returned by a manager-owned rollback request.
     * @note `CommitOutcomeUnknown` confirms storage cleanup only; it does not
     * establish whether a preceding indeterminate commit persisted.
     */
    enum class RollbackOutcome {
        RolledBack,               ///< RocksDB confirmed rollback.
        RolledBackCompensationPending, ///< RocksDB rollback is confirmed; SAGA steps remain retryable.
        NotFound,                 ///< No active or completed session has this ID.
        AlreadyCompleted,         ///< The session has already been finalized.
        CompetingDecision,        ///< A concurrent terminal decision won.
        CleanupFailedOrUnknown,  ///< Storage cleanup remains unconfirmed.
        CommitOutcomeUnknown,     ///< Cleanup is confirmed; a prior commit decision remains unknown.
        RecoveryRecordPending,    ///< Cleanup succeeded; pre-write ABORT publication is retryable.
        RecoveryRecordUnknown     ///< Cleanup succeeded; ABORT publication may have written bytes.
    };
    
    struct Status {
        bool ok = true;
        std::string message;
        std::string conflict_id = {};
        std::string conflict_set_id;
        std::vector<std::string> affected_keys;
        /** @brief Storage-level outcome of the transaction's terminal operation. */
        FinalizationOutcome finalization_outcome = FinalizationOutcome::NotAttempted;
        /**
         * @brief OK.
         * @return Return value.
         * @details Implements OK without additional internal calls.
         */
        static Status OK() { return {}; }
        /**
         * @brief Error.
         * @param[in] msg Input parameter.
         * @return Return value.
         * @details Calls: std::move().
         */
        static Status Error(std::string msg) { return Status{false, std::move(msg), "", "", {}}; }
        /**
         * @brief Conflict.
         * @param[in] msg Input parameter.
         * @param[in] cid Input parameter.
         * @param[in] keys Input parameter.
         * @return Return value.
         * @details Calls: std::move().
         */
        static Status Conflict(std::string msg, std::string cid,
                               std::vector<std::string> keys) {
            Status s;
            s.ok              = false;
            s.message         = std::move(msg);
            s.conflict_id     = cid;
            s.conflict_set_id = std::move(cid);
            s.affected_keys   = std::move(keys);
            return s;
        }
    };

    /**
     * @brief Transaction Manager.
     * @param[in,out] db Input/output parameter.
     * @param[in,out] secIdx Input/output parameter.
     * @param[in,out] graphIdx Input/output parameter.
     * @param[in,out] vecIdx Input/output parameter.
     * @return Return value.
     */
    explicit TransactionManager(RocksDBWrapper& db,
                                SecondaryIndexManager& secIdx,
                                GraphIndexManager& graphIdx,
                                VectorIndexManager& vecIdx);
    /**
     * @brief Stops new manager calls and finalizes outstanding transactions.
     *
     * Active transactions are rolled back and, when crash recovery is enabled,
     * their abort records are published before the storage authority is
     * released. A rollback or recovery-publication failure is logged; retained
     * transaction handles are then detached from storage before destruction.
     */
    ~TransactionManager();

    class Transaction {
    public:
        /**
         * @brief Host-supplied identity carried by the transactional CDC envelope.
         * @note The transaction still derives collection, primary key, operation,
         *       version and document images from the committed mutation.
         */
        struct EntityCDCContext {
            std::string tenant_id;
            std::string principal_id;
            std::string batch_id;
            uint64_t batch_index{0};
            uint64_t batch_size{0};
        };

        /**
         * @brief Exact graph identity captured by a transactional mutation.
         * @note This is a notification handoff. The transaction result remains
         *       the authority establishing that publication may proceed.
         */
        struct GraphMutationOutcome {
            std::string edge_id;
            std::optional<std::string> previous_from;
            std::optional<std::string> previous_to;
            std::optional<std::string> previous_graph_id;
        };

        /**
         * @brief Constructs a direct or manager-owned transaction handle.
         * @param id Transaction identifier.
         * @param db RocksDB wrapper used for MVCC storage.
         * @param secIdx Secondary-index manager.
         * @param graphIdx Graph-index manager.
         * @param vecIdx Vector-index manager.
         * @param isolation Transaction isolation level.
         * @param lock_manager Optional lock manager.
         * @param tenant_id Optional tenant namespace component; empty selects
         *        the global namespace. Every non-empty component must satisfy
         *        the entity key namespace invariant (non-empty, no control
         *        characters or ':' separators, and at most 1024 bytes).
         * @throws std::invalid_argument if tenant_id is a reserved or invalid
         *         namespace component.
         * @throws std::runtime_error if the MVCC transaction cannot be created.
         */
        Transaction(TransactionId id,
                    RocksDBWrapper& db,
                    SecondaryIndexManager& secIdx,
                    GraphIndexManager& graphIdx,
                    VectorIndexManager& vecIdx,
                    IsolationLevel isolation,
                    LockManager* lock_manager = nullptr,
                    std::string_view tenant_id = {});
        ~Transaction();

        // Keine Kopie, aber Move
        Transaction(const Transaction&) = delete;
        Transaction& operator=(const Transaction&) = delete;

        /**
         * @brief Move a non-manager-owned transaction and all terminal state.
         * @param other Direct transaction to move from.
         * @throws std::runtime_error if the source is manager-owned.
         */
        Transaction(Transaction&& other);

        /**
         * @brief Replace this transaction with another compatible direct handle.
         * @param other Direct transaction to move from.
         * @return This transaction.
         * @throws std::runtime_error if either handle is manager-owned, storage or
         *         index owners differ, or this handle has unresolved commit/cleanup state.
         * @details Manager ownership and unresolved destination state are checked
         *          before mutation. An active destination may be rolled back before
         *          a storage or index owner mismatch is reported.
         */
        Transaction& operator=(Transaction&& other);
        
        // Transaction metadata
        TransactionId getId() const { return id_; }
        IsolationLevel getIsolationLevel() const { return isolation_; }
        std::chrono::system_clock::time_point getStartTime() const { return start_time_; }
        /**
         * @brief Get Duration Ms.
         * @return Return value.
         */
        uint64_t getDurationMs() const;
        bool isFinished() const { return finished_.load(std::memory_order_acquire); }

        const std::string& getTenantId() const { return tenant_id_; }


        /**
         * @brief Set Timeout.
         * @param[in] timeout Input parameter.
         * @details Calls: count(), store().
         */
        void setTimeout(std::chrono::milliseconds timeout) {
            // Clamp to 0: a negative duration is treated the same as "no timeout".
            auto ms = timeout.count();
            timeout_ms_.store(ms > 0 ? static_cast<uint64_t>(ms) : 0u,
                              std::memory_order_relaxed);
        }

        std::chrono::milliseconds getTimeout() const {
            return std::chrono::milliseconds(timeout_ms_.load(std::memory_order_relaxed));
        }

        bool isTimedOut() const {
            uint64_t tms = timeout_ms_.load(std::memory_order_relaxed);
            if (tms == 0) {
              return false;
            }
            return getDurationMs() >= tms;
        }

        // Relational
        /**
         * @brief Stores an entity and advances its shared OCC version atomically.
         * @param table Non-empty entity table name without ':'.
         * @param entity Entity to store; its primary key must be non-empty and
         *               must not contain ':'.
         * @param cdc_context Optional CDC identity and batch metadata; the default
         *        supplies no identity or batch.
         * @return OK after the entity, indexes, history and version marker are
         *         staged; an error if validation, storage, history or indexing
         *         fails. A malformed relational preimage detected before staging
         *         leaves earlier writes intact. A failure after staging aborts
         *         the transaction.
         * @note Under read-committed isolation, the index update rechecks the
         *       preimage; a later failure can abort the entire transaction.
         * @note A non-empty transaction tenant ID must not contain ':'.
         */
        Status putEntity(
            std::string_view table,
            const BaseEntity& entity,
            const EntityCDCContext& cdc_context = {{}, {}, {}, 0, 0});
        /**
         * @brief Deletes an entity and retains a monotonic OCC tombstone.
         * @param table Non-empty entity table name without ':'.
         * @param pk Non-empty entity primary key without ':'.
         * @param cdc_context Optional CDC identity and batch metadata; the default
         *        supplies no identity or batch.
         * @return OK after the entity, indexes, history and version marker are
         *         staged; an error if storage, history or indexing fails. A
         *         malformed relational preimage detected before staging leaves
         *         earlier writes intact. A failure after staging aborts the
         *         transaction.
         * @note Under read-committed isolation, the index update rechecks the
         *       preimage; a later failure can abort the entire transaction.
         * @note A non-empty transaction tenant ID must not contain ':'.
         */
        Status eraseEntity(
            std::string_view table,
            std::string_view pk,
            const EntityCDCContext& cdc_context = {{}, {}, {}, 0, 0});

        /**
         * @brief Stages one internal entity logical-WAL outbox record.
         * @param operation_type Exact `INSERT`, `UPDATE` or `DELETE` operation identity.
         * @param payload_json Versioned `entity-v1` JSON object containing the
         *        collection, primary key and, for INSERT/UPDATE, the post-encryption
         *        entity representation. The canonical unsigned OCC version for
         *        the matching staged entity is injected into
         *        `entity_version`; caller-supplied versions are not authoritative.
         *        New entity producers should include
         *        `batch_id`, zero-based `batch_index` and `batch_size` for the
         *        complete primary transaction; partial identity is rejected.
         * @param[out] operation_id Monotonic operation ID allocated inside this
         *        transaction; unchanged on failure.
         * @return OK only when both the internal sequence and pending outbox
         *         record are staged with the current transaction.
         * @note The reserved outbox namespace is commit-order monotonic because
         *       sequence locking is retained until this RocksDB transaction ends.
         *       Invalid input, inconsistent batch identity or sequence
         *       corruption returns an error; the
         *       caller must roll back if any earlier entity writes are staged.
         */
        [[nodiscard]] Status stageEntityWALOutbox(
            std::string_view operation_type,
            std::string_view payload_json,
            TransactionId& operation_id);

        /**
         * @brief Reads an entity as JSON from this transaction.
         * @param[in] table Non-empty table name without ':'.
         * @param[in] pk Non-empty primary key without ':'.
         * @return Engaged JSON for Found, successful empty optional for a
         *         confirmed missing entity, or the same typed error as
         *         readEntityJsonChecked(table, pk) for invalid input, inactive
         *         transaction, backend read failure, or malformed entity data.
         * @note Callers must not map the outer error to 404 or empty success.
         * @note This overload applies the checked read contract without an
         *       additional response-size admission limit.
         * @note A non-empty transaction tenant ID must not contain ':'.
         */
        [[nodiscard]] Result<std::optional<std::string>> readEntityJson(
            std::string_view table, std::string_view pk);

        /**
         * @brief Read an entity while distinguishing absence from failure.
         * @param table Non-empty logical table name without ':'.
         * @param pk Non-empty primary key without ':'.
         * @return JSON when found, an empty optional only when absent, or an
         *         error for invalid components, an inactive transaction,
         *         storage failure, or malformed entity content.
         * @throws std::bad_alloc if allocation fails.
         * @note The transaction's tenant namespace is applied to the table.
         *       The operation is serialized with transaction finalization.
         *       This API performs no caller authorization or output size
         *       admission; callers must enforce those separately.
         */
        [[nodiscard]] Result<std::optional<std::string>> readEntityJsonChecked(
            std::string_view table, std::string_view pk);

        /**
         * @brief Read an entity with a hard storage-value materialization bound.
         * @param table Non-empty logical table name without ':'.
         * @param pk Non-empty primary key without ':'.
         * @param max_entity_bytes Maximum stored entity bytes and returned JSON
         *        bytes admitted. Zero is invalid.
         * @return JSON when found, an empty optional only when absent, or an
         *         error for invalid components, inactive transaction, storage
         *         failure, oversized content or malformed entity data.
         * @throws std::bad_alloc if allocation of an admitted value fails.
         * @note Oversized storage values are rejected before their bytes are
         *       copied. The tenant namespace is applied before the lookup.
         */
        [[nodiscard]] Result<std::optional<std::string>> readEntityJsonChecked(
            std::string_view table, std::string_view pk,
            std::size_t max_entity_bytes);

        /**
         * @brief Scan the transaction-visible key/value view below one prefix.
         * @param prefix Non-empty storage prefix. The caller must use a
         *        namespace already admitted by the transaction's ownership.
         * @param callback Receives each transaction-visible key/value pair;
         *        return false to stop normally.
         * @return Success, or an inactive transaction/storage iterator error.
         * @throws Exceptions from @p callback and allocation failures propagate.
         * @note For SERIALIZABLE transactions this operation acquires a
         *       predicate range for the complete prefix and fails closed when
         *       predicate tracking capacity is exhausted.
         */
        [[nodiscard]] Result<void> scanPrefix(
            std::string_view prefix,
            std::function<bool(
                std::string_view key,
                std::string_view value)> callback);

        // Graph
        /**
         * @brief Stage one graph edge and its outgoing/incoming adjacency.
         * @param edgeEntity Edge with a canonical id and endpoints.
         * @return OK only after graph/index/CDC staging.
         * @note In canonical-WAL mode the caller must additionally stage exact
         *       `graph-v1` outbox coverage before commit.
         */
        Status addEdge(const BaseEntity& edgeEntity);
        /**
         * @brief Stage one graph edge and return its fenced predecessor.
         * @param edgeEntity Edge with a canonical id and endpoints.
         * @param[out] outcome Exact pre-write identity read while the graph
         *        transaction capability is held.
         * @return OK only after graph/index/CDC staging.
         * @note Callers may publish change-set notifications after transaction
         *       commit; `committedChange` does not imply commit by itself.
         */
        Status addEdge(
            const BaseEntity& edgeEntity,
            GraphMutationOutcome& outcome);
        /**
         * @brief Stage one graph node in the manager-owned graph transaction.
         * @param node Node whose primary key is the canonical vertex identity.
         * @return OK only when node data and CDC state are staged.
         * @note In canonical-WAL mode the caller must additionally stage exact
         *       `graph-v1` outbox coverage before commit.
         */
        Status putNode(const BaseEntity& node);
        /**
         * @brief Stage one graph edge deletion and its adjacency cleanup.
         * @param edgeId Edge identifier; must satisfy the selected graph mode.
         * @return OK after graph/index/CDC staging, including idempotent absence.
         */
        Status deleteEdge(std::string_view edgeId);
        /**
         * @brief Stage graph edge deletion and return its exact predecessor.
         * @param edgeId Canonical edge identifier.
         * @param[out] outcome Prior endpoints/graph identity; absent deletes
         *        report no committed change.
         * @return OK after graph/index/CDC staging, including idempotent absence.
         */
        Status deleteEdge(
            std::string_view edgeId,
            GraphMutationOutcome& outcome);
        /**
         * @brief Stage deletion of one orphan graph node.
         * @param vertexId Canonical node identifier.
         * @return OK only if the node has no incident indexed edges.
         */
        Status deleteNode(std::string_view vertexId);

        /**
         * @brief Stage exact `graph-v1` logical-WAL coverage.
         * @param operation_type Exact `INSERT`, `UPDATE` or `DELETE`.
         * @param payload_json Exact graph-v1 object identity and, for PUT,
         *        canonical post-storage entity object.
         * @param[out] operation_id Monotonic outbox operation identity.
         * @return OK only when one exact staged graph mutation is covered by
         *         the transaction-owned outbox record.
         * @note Batch metadata, when present, must contain a complete
         *       `batch_id/batch_index/batch_size` tuple.
         */
        [[nodiscard]] Status stageGraphWALOutbox(
            std::string_view operation_type,
            std::string_view payload_json,
            TransactionId& operation_id);
        
        // Vector
        /// @brief Stages a transactional vector add for commit-time publication.
        /// @param entity Entity to add.
        /// @param vectorField Vector field name.
        /// @return OK only after record and scoped metadata are staged.
        Status addVector(const BaseEntity& entity, std::string_view vectorField = "embedding");
        /// @brief Stages a transactional vector update.
        /// @param entity Entity to update.
        /// @param vectorField Vector field name.
        Status updateVector(const BaseEntity& entity, std::string_view vectorField = "embedding");
        /**
         * @brief Stages a transactional vector removal.
         * @param[in] pk Primary key to remove.
         * @return OK only after delete and scoped metadata are staged.
         */
        Status removeVector(std::string_view pk);

        // Abschluss
        /**
         * @brief Commit.
         * @return The terminal result after validating staged writes. A
         *         transaction with no staged writes commits logically and
         *         releases its RocksDB snapshot without a WAL commit. A stale
         *         or malformed DDL fence rolls back write transactions and is
         *         reported as an error. Commit is rejected without claiming a
         *         terminal decision while a failed savepoint storage operation
         *         remains retryable.
         */
        Status commit();
#ifdef THEMIS_TEST_BUILD
        /**
         * @brief Deterministic one-shot storage-boundary fault for focused tests.
         * @note Declared only in test-enabled builds. Production builds expose no
         *       fault-control surface.
         */
        enum class TestStorageFault {
            Prepare,
            Commit,
            Rollback,
            SavepointPop,
            SavepointRollback
        };
        void failNextTestStorageOperation(TestStorageFault fault);
        [[nodiscard]] size_t pendingTestStorageFaults() const;
#endif
        /**
         * @brief Commit while holding the lease returned by an authorization callback.
         * @param acquire Callable returning an optional, move-constructible RAII lease.
         * @return The terminal outcome; rejection or an exception triggers rollback,
         *         which is reported as such only when storage confirms it.
         * @note Runs under the operation mutex. The callback and lease destructor must
         *       not reenter this transaction or manager, and their locks must follow
         *       the application's global lock order. No timeout is imposed on acquisition.
         *       Managed handles use manager recovery publication and accounting.
         *       An already-confirmed commit returns an error with outcome Committed:
         *       this call did not acquire a lease, even if an earlier call did.
         */
        template <typename Acquire>
        [[nodiscard]] Status commitWithFence(Acquire&& acquire) {
            if (owner_lifetime_) {
                auto owner_call = owner_lifetime_->acquireCall();
                if (auto* owner = owner_call.get()) {
                    return owner->commitTransactionWithFence(id_, acquire);
                }
                auto status = Status::Error(
                    "commit: owning TransactionManager is no longer active");
                status.finalization_outcome = FinalizationOutcome::LostDecision;
                return status;
            }
            return commitWithFenceOwned(acquire);
        }
        /**
         * @brief Roll back this transaction.
         * @note The compatibility API discards the outcome. Use
         *       rollbackOutcome() when cleanup confirmation matters.
         *       Transaction rollback is allowed while savepoint retry state is
         *       unresolved; confirmed storage cleanup discards that local state.
         */
        void rollback();
        /**
         * @brief Roll back and return the storage cleanup outcome.
         * @return RolledBack only when RocksDB confirms rollback; otherwise
         *         the result distinguishes a competing decision or unknown
         *         cleanup state.
         */
        [[nodiscard]] RollbackOutcome rollbackOutcome();


        /**
         * @brief Reads an entity's shared OCC version from this transaction snapshot.
         * @param table Non-empty entity table name without ':'.
         * @param pk Non-empty entity primary key without ':'.
         * @return A successful optional containing the live/tombstone version
         *         (zero for confirmed absence), or a successful empty optional
         *         for an existing unversioned entity. Read, decode, lifecycle,
         *         and invalid-input failures are outer typed errors.
         */
        [[nodiscard]] Result<std::optional<uint64_t>> getEntityVersion(
            std::string_view table, std::string_view pk);

        /**
         * @brief Stores an entity only when its shared live/tombstone version matches.
         * @param table Non-empty entity table name without ':'.
         * @param entity Entity to store; its primary key must be non-empty and
         *               must not contain ':'.
         * @param expected_version Version previously observed in this transaction.
         * @return OK after atomically advancing the version; an error for stale
         *         invalid key components, tenant IDs containing ':', stale
         *         versions, unversioned legacy entities, malformed markers,
         *         overflow, or storage/index failures. A failure after staging
         *         aborts the transaction.
         */
        [[nodiscard]] Status optimisticPut(std::string_view table,
                                           const BaseEntity& entity,
                                           uint64_t expected_version);

        /**
         * @brief Deletes an entity only when its shared version matches.
         * @param table Non-empty entity table name without ':'.
         * @param pk Non-empty entity primary key without ':'.
         * @param expected_version Version previously observed in this transaction.
         * @return OK after storing a higher tombstone version; an error for
         *         invalid key components, tenant IDs containing ':', stale
         *         versions, missing/unversioned entities, malformed
         *         markers, overflow, or storage/index failures. A failure after
         *         staging aborts the transaction.
         */
        [[nodiscard]] Status optimisticErase(std::string_view table,
                                             std::string_view pk,
                                             uint64_t expected_version);


        /**
         * @brief Track a SERIALIZABLE predicate-read range.
         * @param start_key Inclusive lower bound of the read range.
         * @param end_key Inclusive upper bound of the read range.
         * @return OK when a LockManager is available and the range is tracked or
         *         predicate locking is disabled; an error when no LockManager is
         *         available or enabled predicate locking cannot store the range
         *         because capacity is exhausted.
         */
        Status trackPredicateRead(const std::string& start_key,
                                  const std::string& end_key);

        /**
         * @brief Check Serializable Write Conflict.
         * @param[in] key Input parameter.
         * @return Return value.
         */
        std::string checkSerializableWriteConflict(const std::string& key) const;


        /**
         * @brief Push an anonymous savepoint onto the transaction's ordered stack.
         * @return OK when the active storage savepoint and its bookkeeping entry are
         *         created; an error if the transaction is inactive or finished.
         */
        Status setSavePoint();

        /**
         * @brief Roll back to and remove the newest named or anonymous savepoint.
         * @return OK after storage and transaction bookkeeping are restored; an
         *         error if no savepoint exists or storage rollback fails. A
         *         storage failure retains the exact operation for retry and
         *         rejects unrelated savepoint mutations.
         * @note SAGA compensations are transaction-scoped and are not executed or
         *       discarded by a local savepoint rollback.
         */
        Status rollbackToSavePoint();

        /**
         * @brief Remove the newest named or anonymous savepoint without rollback.
         * @return OK when storage and bookkeeping stacks are updated; an error if
         *         no savepoint exists or storage release fails. A failed
         *         release is retryable with the same operation.
         */
        Status popSavePoint();


        /**
         * @brief Push a named savepoint onto the transaction's ordered stack.
         * @param name Non-empty, unique name among currently active named savepoints.
         * @return OK when created; an error for an empty/duplicate name or inactive
         *         transaction.
         */
        Status createSavepoint(std::string_view name);

        /**
         * @brief Roll back to and remove a named savepoint and every newer savepoint.
         * @param name Name of an active named savepoint.
         * @return OK after storage and bookkeeping are restored; an error if the
         *         name is unknown or storage rollback fails. Partially removed
         *         newer savepoints remain synchronized, and the same named
         *         operation retries the remaining rollback.
         * @note SAGA compensations remain registered for transaction-level rollback;
         *       a RocksDB savepoint does not reverse external effects.
         */
        Status rollbackToSavepoint(std::string_view name);

        /**
         * @brief Release a named savepoint and all newer savepoints, preserving writes.
         * @param name Name of an active named savepoint.
         * @return OK only after each corresponding storage savepoint is released;
         *         an error if the name is unknown or any storage release fails.
         *         A failed release retains the named retry state.
         */
        Status releaseSavepoint(std::string_view name);

        /**
         * @brief Get Savepoints.
         * @return Return value.
         */
        std::vector<std::string> getSavepoints() const;

        /**
         * @brief Has Savepoint.
         * @param[in] name Input parameter.
         * @return True when the operation succeeds.
         */
        bool hasSavepoint(std::string_view name) const;
        

        /**
         * @brief Stores entities through the same versioned path as putEntity.
         * @param table Non-empty entity table name without ':' for a non-empty batch.
         * @param entities Entities with non-empty primary keys without ':'.
         * @return OK when all entities are staged; an error on the first failure.
         *         A partially staged batch is rolled back with its transaction.
         * @note A non-empty transaction tenant ID must not contain ':'.
         */
        Status bulkPutEntities(std::string_view table,
                               const std::vector<BaseEntity>& entities);

        /**
         * @brief Deletes entities through the same tombstone path as eraseEntity.
         * @param table Non-empty entity table name without ':' for a non-empty batch.
         * @param pks Non-empty entity primary keys without ':'.
         * @return OK when all deletions are staged; an error on the first failure.
         *         A partially staged batch is rolled back with its transaction.
         * @note A non-empty transaction tenant ID must not contain ':'.
         */
        Status bulkEraseEntities(std::string_view table,
                                 const std::vector<std::string>& pks);

        // ── Read-Only Transaction Optimization ───────────────────────────────

        Status setReadOnly(bool read_only = true);

        bool isReadOnly() const;

        bool hasWrites() const;

        // SAGA support
        /**
         * @brief Access the transaction's mutable SAGA state.
         * @return Reference to the transaction's SAGA state.
         * @note The returned reference is not protected by the transaction
         *       operation mutex; callers must not access it concurrently with
         *       transaction operations or finalization.
         */
        Saga& getSaga() { return *saga_; }
        const Saga& getSaga() const { return *saga_; }

        // ── Transaction Explain ───────────────────────────────────────────────

        struct ExplainLockEntry {
            std::string key;       ///< Storage key that is locked
            std::string lock_type; ///< "SHARED", "EXCLUSIVE", "INTENT_SHARED", or "INTENT_EXCLUSIVE"
        };

        struct ExplainWriteEntry {
            std::string key;       ///< Storage key written or deleted
            std::string operation; ///< "put" or "delete"
        };

        struct ExplainResult {
            TransactionId txn_id{0};
            std::string   isolation_level;  ///< Human-readable isolation level name
            uint64_t      duration_ms{0};
            bool          is_finished{false};
            std::vector<ExplainLockEntry>  locks_held; ///< Locks currently held by this transaction
            std::vector<ExplainWriteEntry> write_set;  ///< Keys written/deleted (MVCC chain entries)
        };

        /**
         * @brief Explain.
         * @return Return value.
         */
        ExplainResult explain() const;

    private:
        friend class TransactionManager;

        enum class TerminalDecision : uint8_t {
            None,
            Commit,
            Rollback
        };
        enum class RecordPublicationState : uint8_t {
            NotRequired,
            AwaitingAttempt,
            Retryable,
            Ambiguous,
            Published
        };
        enum class SavepointRetryOperation : uint8_t {
            None,
            PopTop,
            RollbackTop,
            RollbackNamed,
            ReleaseNamed
        };
        struct SavepointRetryState {
            SavepointRetryOperation operation{SavepointRetryOperation::None};
            std::string name;
        };

        struct SavepointEntityState {
            std::optional<std::vector<uint8_t>> base_value;
            std::optional<std::vector<uint8_t>> our_value;
        };
        struct EntityWALMutation {
            std::string operation_type;
            std::string collection;
            std::string primary_key;
            uint64_t entity_version{0};
            std::optional<std::string> entity_json;
            bool covered{false};
        };
        struct GraphWALMutation {
            std::string operation_type;
            std::string object_type;
            std::string object_id;
            std::string graph_id;
            std::optional<std::string> entity_json;
            bool covered{false};
        };
        struct SavepointEntry {
            std::string name = {}; ///< Empty for an anonymous savepoint.
            size_t write_set_size{0};
            size_t pending_outbox_size{0};
            size_t entity_mutation_count{0};
            size_t entity_wal_outbox_count{0};
            std::vector<EntityWALMutation> entity_wal_mutations;
            size_t graph_mutation_count{0};
            size_t graph_wal_outbox_count{0};
            std::vector<GraphWALMutation> graph_wal_mutations;
            std::unordered_map<std::string, SavepointEntityState> entity_values;
        };

        Transaction(TransactionId id,
                    RocksDBWrapper& db,
                    SecondaryIndexManager& secIdx,
                    GraphIndexManager& graphIdx,
                    VectorIndexManager& vecIdx,
                    IsolationLevel isolation,
                    LockManager* lock_manager,
                    std::string_view tenant_id,
                    std::shared_ptr<OwnerLifetime> owner_lifetime,
                    std::shared_ptr<OutboxSequenceAllocator>
                        outbox_sequence_allocator,
                    bool entity_wal_outbox_required,
                    bool cdc_outbox_enabled);
        /**
         * @brief Track Write.
         * @param[in] key Input parameter.
         * @param[in] operation Input parameter.
         */
        void trackWrite(std::string key, std::string operation);
        void captureSavepointEntityState(const std::string& key);
        bool restoreSavepointBookkeeping(SavepointEntry& savepoint);
        /**
         * @brief Stages a versioned entity put and its transaction-owned side effects.
         * @param table Entity table/collection; must satisfy the entity key
         *        namespace invariant and must not use a reserved tenant alias.
         * @param entity Entity whose primary key must satisfy the entity key
         *        namespace invariant.
         * @param new_version Monotonic OCC version assigned to the staged put.
         * @return OK when staged; an error for invalid key components or storage,
         *         history, index, or CDC write failures.
         */
        Status stageEntityPut(std::string_view table, const BaseEntity& entity,
                              uint64_t new_version,
                              const EntityCDCContext& cdc_context,
                              const std::optional<std::vector<uint8_t>>*
                                  preimage = nullptr);
        /**
         * @brief Stages an entity delete and preserves its version tombstone.
         * @param table Entity table/collection; must satisfy the entity key
         *        namespace invariant and must not use a reserved tenant alias.
         * @param pk Primary key; must satisfy the entity key namespace invariant.
         * @param new_version Monotonic OCC version assigned to the staged erase.
         * @return OK when staged; an error for invalid key components or storage,
         *         history, index, or CDC write failures.
         */
        Status stageEntityErase(std::string_view table, std::string_view pk,
                                uint64_t new_version,
                                const EntityCDCContext& cdc_context);
        TransactionId id_;
        std::shared_ptr<OwnerLifetime> owner_lifetime_;
        RocksDBWrapper& db_;
        SecondaryIndexManager& secIdx_;
        GraphIndexManager& graphIdx_;
        VectorIndexManager& vecIdx_;
        IsolationLevel isolation_;
        std::chrono::system_clock::time_point start_time_;
        std::unique_ptr<class RocksDBWrapper::TransactionWrapper> mvcc_txn_; // MVCC Transaction
        std::unique_ptr<Saga> saga_; // SAGA pattern for compensating actions
        std::atomic<bool> finished_{false};  // Race condition fix: atomic to prevent double commit/rollback
        std::atomic<uint64_t> timeout_ms_{0}; ///< 0 = no timeout
        std::atomic<uint64_t> finished_duration_ms_{0}; ///< wall-clock duration captured at commit/rollback time
        mutable std::recursive_mutex operation_mutex_; ///< serializes operations with terminal finalization
        bool rollback_cleanup_pending_{false}; ///< rollback/cleanup remains retryable after a terminal decision or failed commit
        bool commit_outcome_unknown_{false}; ///< commit result is indeterminate; cleanup cannot decide it
        TerminalDecision terminal_decision_{TerminalDecision::None}; ///< immutable winner
        FinalizationOutcome confirmed_storage_outcome_{FinalizationOutcome::NotAttempted};
        RecordPublicationState record_publication_state_{RecordPublicationState::NotRequired};
        bool entity_wal_outbox_required_{false};
        bool cdc_outbox_enabled_{true};
        size_t entity_mutation_count_{0};
        size_t entity_wal_outbox_count_{0};
        std::vector<EntityWALMutation> entity_wal_mutations_;
        size_t graph_mutation_count_{0};
        size_t graph_wal_outbox_count_{0};
        std::vector<GraphWALMutation> graph_wal_mutations_;

        LockManager* lock_manager_{nullptr};

        HistoryManager*  history_mgr_{nullptr};
        ConflictManager* conflict_mgr_{nullptr};

        std::unordered_map<std::string, std::vector<uint8_t>> base_values_;

        std::unordered_map<std::string, std::vector<uint8_t>> our_values_;

        /**
         * @brief Capture Duration.
         * @note Exception safety: noexcept.
         */
        void captureDuration() noexcept;
        void assertMovable() const;
        Status commitOwned();
        RollbackOutcome rollbackOwned();
        bool beginSavepointRetryOperation(
            SavepointRetryOperation operation, std::string_view name = {});
        void clearSavepointRetryOperation();
        void reportFenceAcquisitionFailure() const noexcept;
        void reportFenceRollbackFailure() const noexcept;
        template <typename Acquire>
        Status commitWithFenceOwned(Acquire& acquire) {
            std::lock_guard<std::recursive_mutex> lock(operation_mutex_);
            // A decided transaction needs only the existing finalization/recovery
            // path; revocation cannot undo a confirmed commit.
            if (finished_.load(std::memory_order_acquire)) {
                auto status = commitOwned();
                if (status.finalization_outcome == FinalizationOutcome::Committed) {
                    status.ok = false;
                    status.message =
                        "commit: storage already committed; this call did not acquire an authorization fence";
                }
                return status;
            }
            using Lease = std::decay_t<std::invoke_result_t<Acquire&>>;
            bool acquisition_failed = false;
            auto lease = [&]() -> Lease {
                try {
                    return acquire();
                } catch (...) {
                    acquisition_failed = true;
                    reportFenceAcquisitionFailure();
                    return {};
                }
            }();
            if (lease) {
                return commitOwned();
            }
            auto outcome = RollbackOutcome::CleanupFailedOrUnknown;
            try {
                outcome = rollbackOwned();
            } catch (...) {
                reportFenceRollbackFailure();
            }
            auto status = Status::Error(acquisition_failed
                ? (outcome == RollbackOutcome::RolledBack
                    ? "commit: authorization fence acquisition failed with an exception; rollback confirmed"
                    : "commit: authorization fence acquisition failed with an exception; rollback cleanup unconfirmed")
                : (outcome == RollbackOutcome::RolledBack
                    ? "commit: authorization revalidation failed; rollback confirmed"
                    : "commit: authorization revalidation failed; rollback cleanup unconfirmed"));
            status.finalization_outcome = outcome == RollbackOutcome::RolledBack
                ? FinalizationOutcome::RolledBack
                : FinalizationOutcome::CleanupFailedOrUnknown;
            return status;
        }

        std::vector<SavepointEntry> savepoints_; ///< named and anonymous savepoints in stack order
        SavepointRetryState savepoint_retry_;
#ifdef THEMIS_TEST_BUILD
        std::array<size_t,
            static_cast<size_t>(TestStorageFault::SavepointRollback) + 1>
            pending_test_storage_faults_{};
        bool consumeTestStorageFault(TestStorageFault fault);
#endif

        std::vector<ExplainWriteEntry> write_set_; ///< write-set accumulated for explain()
        /** Transactional CDC records; sequence reservation and staging occur
         *  only during commit finalization. */
        std::vector<cdc::OutboxRecord> pending_outbox_records_;
        std::shared_ptr<OutboxSequenceAllocator> outbox_sequence_allocator_;

        bool read_only_{false};

        std::string tenant_id_;
        uint64_t ddl_generation_snapshot_{0};
        bool ddl_fence_checked_{false};
        std::string makeNamespacedTable(std::string_view table) const {
            if (tenant_id_.empty()) {
              return std::string(table);
            }
            return "tenant:" + tenant_id_ + ":" + std::string(table);
        }

        std::string makeNamespacedKey(std::string_view key) const {
            if (tenant_id_.empty()) {
              return std::string(key);
            }
            return "tenant:" + tenant_id_ + ":" + std::string(key);
        }

        friend class TransactionManager;  ///< allow TransactionManager to set history_mgr_/conflict_mgr_
    };

    // Session-based transaction management
    TransactionId beginTransaction(IsolationLevel isolation = IsolationLevel::ReadCommitted);

    /**
     * @brief Begins a tenant-scoped managed transaction.
     * @param tenant_id Tenant namespace component. Empty selects the global
     *        namespace; non-empty values must contain no ':' or control
     *        characters and must be at most 1024 bytes.
     * @param isolation MVCC isolation level.
     * @return A valid managed transaction ID, or 0 when tenant_id is invalid.
     * @throws std::runtime_error if recovery publication fails for a valid
     *         tenant transaction.
     */
    TransactionId beginTransaction(std::string_view tenant_id,
                                   IsolationLevel isolation = IsolationLevel::ReadCommitted);

    /**
     * @brief Get Transaction.
     * @param[in] id Input parameter.
     * @return Return value.
     */
    std::shared_ptr<Transaction> getTransaction(TransactionId id);

    enum class SessionState {
        Unknown,
        Active,
        Completed,
    };

    /**
     * @brief Classify a manager-owned session without exposing its handle.
     * @return Active for a registered live handle, Completed for a retained
     *         terminal handle, or Unknown when the manager never owned the ID.
     */
    [[nodiscard]] SessionState getSessionState(TransactionId id) const;

    /**
     * @brief Require exact canonical logical-WAL coverage for entity and graph mutations.
     * @param required True for a host with canonical replication enabled.
     * @throws std::runtime_error when active sessions already exist, because
     *         changing the decision contract after transaction creation would
     *         permit mixed semantics in one manager lifetime.
     * @note This is a startup composition fence. When enabled, commits roll back
     *       unless every successful entity and graph PUT/DELETE has one
     *       corresponding versioned outbox record. Vector, geo and other
     *       unsupported domain representations remain fail-closed.
     */
    void setEntityWALOutboxRequired(bool required);
    /**
     * @brief Enable transaction-owned CDC outbox staging for future sessions.
     * @param enabled True when the host owns a CDC relay. False rejects
     *        entity and supported graph mutations before staging because
     *        mutation success cannot be represented by canonical CDC intent.
     * @throws std::runtime_error while any managed transaction is active.
     */
    void setCDCOutboxEnabled(bool enabled);
    /**
     * @brief Finalize a managed transaction.
     * @param id Active transaction identifier.
     * @return Terminal commit/rollback outcome. Empty-write transactions use
     *         snapshot cleanup without writing to the WAL.
     */
    Status commitTransaction(TransactionId id);
    /**
     * @brief Commit a managed transaction with an optional RAII authorization lease.
     * @param id Managed transaction ID.
     * @param acquire Callable returning an optional, move-constructible lease.
     * @return Storage and recovery outcome; rejection rolls back only if confirmed.
     * @note Acquisition and storage finalization are serialized by the transaction
     *       operation mutex; the lease lives through storage finalization. A decided
     *       retry does not acquire a lease or repeat storage finalization. An
     *       already-confirmed commit returns an error with outcome Committed:
     *       no lease was acquired for this call, regardless of the winning path.
     *       Recovery publication and accounting still run. After
     *       rejected rollback with pending recovery publication retry rollback, not
     *       commit. The callback and lease destructor must not reenter this manager
     *       or transaction; caller locks must respect the global lock order.
     *       Acquisition exceptions reject the commit; no acquisition timeout is set.
     */
    template <typename Acquire>
    [[nodiscard]] Status commitTransactionWithFence(TransactionId id, Acquire&& acquire) {
        return commitTransactionImpl(id, [&acquire](Transaction& txn) {
            return txn.commitWithFenceOwned(acquire);
        });
    }
    /**
     * @brief Rollback Transaction.
     * @param[in] id Input parameter.
     * @return True when the operation succeeds.
     */
    bool rollbackTransaction(TransactionId id);

    /**
     * @brief Rolls back a managed transaction and returns the exact outcome.
     * @return RolledBack only after RocksDB confirms rollback. Unknown IDs,
     *         completed transactions, competing decisions and cleanup errors
     *         are distinct outcomes.
     */
    [[nodiscard]] RollbackOutcome rollbackTransactionOutcome(TransactionId id);

    /**
     * @brief Explain Transaction.
     * @param[in] id Input parameter.
     * @return Return value.
     */
    std::optional<Transaction::ExplainResult> explainTransaction(TransactionId id) const;

    // ── Per-tenant transaction namespace ─────────────────────────────────────

    struct TenantTransactionStats {
        std::string tenant_id;
        uint64_t total_begun{0};
        uint64_t total_committed{0};
        uint64_t total_aborted{0};
        uint64_t active_count{0};
    };

    /**
     * @brief Get Tenant Transaction Stats.
     * @param[in] tenant_id Identifier of the tenant.
     * @return Return value.
     */
    TenantTransactionStats getTenantTransactionStats(std::string_view tenant_id) const;

    /**
     * @brief Get All Tenant Transaction Stats.
     * @return Return value.
     */
    std::vector<TenantTransactionStats> getAllTenantTransactionStats() const;

    /**
     * @brief Get Active Tenant Transaction Count.
     * @param[in] tenant_id Identifier of the tenant.
     * @return Return value.
     */
    size_t getActiveTenantTransactionCount(std::string_view tenant_id) const;

    /**
     * @brief List Tenant Transaction Ids.
     * @param[in] tenant_id Identifier of the tenant.
     * @return Return value.
     */
    std::vector<TransactionId> listTenantTransactionIds(std::string_view tenant_id) const;

    /**
     * @brief Abort Tenant Transactions.
     * @param[in] tenant_id Identifier of the tenant.
     * @return Return value.
     */
    size_t abortTenantTransactions(std::string_view tenant_id);
    
    /**
     * @brief Begin an unregistered direct transaction.
     * @deprecated Prefer beginTransaction() for manager-owned, published,
     *             and crash-recovery-aware transaction lifecycle.
     * @details Direct handles are not included in managed-session counters,
     *          recovery publication, or completed-session registry.
     */
    Transaction begin(IsolationLevel isolation = IsolationLevel::ReadCommitted);


    /**
     * @brief Set Default Transaction Timeout.
     * @param[in] timeout Input parameter.
     */
    void setDefaultTransactionTimeout(std::chrono::milliseconds timeout);

    /**
     * @brief Get Default Transaction Timeout.
     * @return Return value.
     */
    std::chrono::milliseconds getDefaultTransactionTimeout() const;

    uint64_t getTimeoutCount() const {
        return total_timed_out_.load(std::memory_order_relaxed);
    }
    
    // Statistics
    struct Stats {
        uint64_t total_begun = 0;
        uint64_t total_committed;
        uint64_t total_aborted;
        uint64_t total_timed_out;  ///< Transactions rolled back due to timeout
        uint64_t active_count;
        uint64_t avg_duration_ms;
        uint64_t max_duration_ms;
    };
    
    /**
     * @brief Get Stats.
     * @return Return value.
     */
    Stats getStats() const;
    
    /**
     * @brief Get Stats Lock Free.
     * @return Return value.
     */
    Stats getStatsLockFree() const;
    
    // Cleanup old completed transactions (after 1 hour by default)
    void cleanupOldTransactions(std::chrono::seconds max_age = std::chrono::hours(1));


    /**
     * @brief Set Transaction Timeout.
     * @param[in] timeout_ms Input parameter.
     */
    void setTransactionTimeout(std::chrono::milliseconds timeout_ms);

    /**
     * @brief Get Transaction Timeout.
     * @return Return value.
     */
    std::chrono::milliseconds getTransactionTimeout() const;

    /**
     * @brief Get Timed Out Count.
     * @return Return value.
     */
    uint64_t getTimedOutCount() const;

    /**
     * @brief Abort Timed Out Transactions.
     * @return Return value.
     */
    size_t abortTimedOutTransactions();
    
    // Deadlock detection

    enum class DeadlockVictimPolicy {
        YOUNGEST,  ///< Abort the transaction with the highest (newest) ID (default)
        OLDEST,    ///< Abort the transaction with the lowest (oldest) ID
        LEAST_EXPENSIVE, ///< Abort the transaction that holds the fewest locks
    };

    struct DeadlockInfo {
        std::vector<TransactionId> cycle;  // Transaction IDs involved in deadlock
        std::chrono::system_clock::time_point detected_at;
        TransactionId victim_id;  // Transaction chosen to abort
        DeadlockVictimPolicy policy_used{DeadlockVictimPolicy::YOUNGEST};
    };

    struct DeadlockMetrics {
        uint64_t total_detected{0};     ///< Total deadlock cycles detected
        uint64_t total_resolved{0};     ///< Successfully resolved (victim aborted)
        double   avg_cycle_length{0.0}; ///< Average number of transactions per cycle
        uint64_t max_cycle_length{0};   ///< Largest cycle seen
        DeadlockVictimPolicy active_policy{DeadlockVictimPolicy::YOUNGEST};
    };

    /**
     * @brief Set Deadlock Detection.
     * @param[in] enabled Input parameter.
     */
    void setDeadlockDetection(bool enabled);
    
    /**
     * @brief Set Deadlock Timeout.
     * @param[in] timeout_ms Input parameter.
     */
    void setDeadlockTimeout(std::chrono::milliseconds timeout_ms);

    /**
     * @brief Set Deadlock Victim Policy.
     * @param[in] policy Input parameter.
     */
    void setDeadlockVictimPolicy(DeadlockVictimPolicy policy);

    /**
     * @brief Get Deadlock Victim Policy.
     * @return Return value.
     */
    DeadlockVictimPolicy getDeadlockVictimPolicy() const;

    std::vector<DeadlockInfo> getDeadlocks(std::chrono::seconds max_age = std::chrono::hours(24)) const;
    
    uint64_t getDeadlockCount() const { return total_deadlocks_.load(std::memory_order_relaxed); }

    /**
     * @brief Get Deadlock Metrics.
     * @return Return value.
     */
    DeadlockMetrics getDeadlockMetrics() const;


    /**
     * @brief Set Deadlock Predictor.
     * @param[in,out] predictor Input/output parameter.
     */
    void setDeadlockPredictor(DeadlockPredictor* predictor);

    /**
     * @brief Get Deadlock Predictor.
     * @return Pointer to the result.
     */
    DeadlockPredictor* getDeadlockPredictor() const;

    /**
     * @brief Predict Deadlock Probability.
     * @param[in] proposed_locks Input parameter.
     * @return Return value.
     */
    double predictDeadlockProbability(
        const std::vector<std::string>& proposed_locks) const;

    /**
     * @brief Recommend Lock Order.
     * @param[in] keys Input parameter.
     * @return Return value.
     */
    std::vector<std::string> recommendLockOrder(
        const std::vector<std::string>& keys) const;

    /**
     * @brief Recommend Timeout.
     * @param[in] keys Input parameter.
     * @return Return value.
     */
    std::chrono::milliseconds recommendTimeout(
        const std::vector<std::string>& keys) const;

    /**
     * @brief Get Lock Manager.
     * @return Return value.
     * @details Implements getLockManager without additional internal calls.
     */
    LockManager& getLockManager() { return lock_manager_; }
    const LockManager& getLockManager() const { return lock_manager_; }

    // ── Phase 8: Durability & Crash-Recovery ─────────────────────────────────

    void enableCrashRecovery(const std::string& wal_path,
                              bool sync_on_write = true);

    /**
     * @brief Query local helper-WAL recovery state.
     * @return False when crash recovery is disabled, the WAL is absent, or the
     *         WAL is valid and has no in-flight work. True for in-flight work
     *         or an existing WAL that cannot be completely read and validated.
     * @note The boolean combines replay-required and blocked/attention-required
     *       states; crashRecover() supplies the diagnostic on recovery failure.
     */
    [[nodiscard]] bool needsCrashRecovery() const;

    /**
     * @brief Crash Recover.
     * @return Return value.
     */
    transaction::CrashRecoveryManager::RecoveryResult crashRecover();

    /**
     * @brief Get Crash Recovery Manager.
     * @return Pointer to the result.
     * @details Calls: get().
     */
    transaction::CrashRecoveryManager* getCrashRecoveryManager() {
        return crash_recovery_mgr_.get();
    }
    const transaction::CrashRecoveryManager* getCrashRecoveryManager() const {
        return crash_recovery_mgr_.get();
    }


    /**
     * @brief Set History Manager.
     * @param[in,out] mgr Input/output parameter.
     * @details Implements setHistoryManager without additional internal calls.
     */
    void setHistoryManager(HistoryManager* mgr) { history_mgr_ = mgr; }

    /**
     * @brief Set Conflict Manager.
     * @param[in,out] mgr Input/output parameter.
     * @details Implements setConflictManager without additional internal calls.
     */
    void setConflictManager(ConflictManager* mgr) { conflict_mgr_ = mgr; }

    // ── Time-travel queries ───────────────────────────────────────────────────

    struct TimeTravelRecord {
        std::string base_key;          ///< Live storage key (e.g. "entity:users:u1")
        HLCTimestamp timestamp;        ///< HLC timestamp of this version
        std::string op;                ///< "put" (value present) or "del" (tombstone)
        std::vector<uint8_t> value;    ///< Serialized entity bytes; empty for "del"
        uint64_t txn_id{0};           ///< Transaction that produced this version
    };

    /**
     * @brief Set Snapshot Manager.
     * @param[in,out] mgr Input/output parameter.
     * @details Implements setSnapshotManager without additional internal calls.
     */
    void setSnapshotManager(transaction::SnapshotManager* mgr) {
        snapshot_mgr_ = mgr;
    }

    /**
     * @brief Read Entity At Timestamp.
     * @param[in] table Input parameter.
     * @param[in] pk Input parameter.
     * @param[in] ts Input parameter.
     * @return Return value.
     */
    [[nodiscard]] Result<std::optional<TimeTravelRecord>> readEntityAtTimestamp(
        std::string_view table,
        std::string_view pk,
        HLCTimestamp ts) const;

    /**
     * @brief Read Entity At Unix Ms.
     * @param[in] table Input parameter.
     * @param[in] pk Input parameter.
     * @param[in] unix_ms Input parameter.
     * @return Return value.
     */
    [[nodiscard]] Result<std::optional<TimeTravelRecord>> readEntityAtUnixMs(
        std::string_view table,
        std::string_view pk,
        int64_t unix_ms) const;

    /**
     * @brief Read Entity At Snapshot.
     * @param[in] table Input parameter.
     * @param[in] pk Input parameter.
     * @param[in] tag_name Name of the tag.
     * @return Return value.
     */
    [[nodiscard]] Result<std::optional<TimeTravelRecord>> readEntityAtSnapshot(
        std::string_view table,
        std::string_view pk,
        const std::string& tag_name) const;

    /**
     * @brief List Entity Versions.
     * @param[in] table Input parameter.
     * @param[in] pk Input parameter.
     * @return Return value.
     */
    [[nodiscard]] Result<std::vector<TimeTravelRecord>> listEntityVersions(
        std::string_view table,
        std::string_view pk) const;

    // ── Serializable Snapshot Isolation (SSI) configuration ──────────────────

    struct SSIConfig {
        bool enable_predicate_locking = true;

        size_t max_predicate_locks = 10000;

        std::chrono::milliseconds conflict_detection_interval{100};
    };

    /**
     * @brief Set SSIConfig.
     * @param[in] config Input parameter.
     */
    void setSSIConfig(const SSIConfig& config);

    /**
     * @brief Get SSIConfig.
     * @return Return value.
     */
    SSIConfig getSSIConfig() const;

    struct SerializationConflict {
        TransactionId other_txn_id{0};

        std::string key = {};

        std::string conflict_type;

        std::string message;
    };

    /**
     * @brief Detect Conflicts.
     * @param[in] txn_id Identifier of the txn.
     * @return Return value.
     */
    std::vector<SerializationConflict> detectConflicts(TransactionId txn_id) const;

private:
    RocksDBWrapper& db_;
    SecondaryIndexManager& secIdx_;
    GraphIndexManager& graphIdx_;
    VectorIndexManager& vecIdx_;

    // Shared lock manager (Phase 1: Lock Management)
    LockManager lock_manager_;

    // Phase 8: WAL-based crash recovery
    std::unique_ptr<transaction::CrashRecoveryManager> crash_recovery_mgr_;

    // Session management
    Status commitTransactionImpl(
        TransactionId id, const std::function<Status(Transaction&)>& finalize);
    mutable std::mutex sessions_mutex_;
    std::unordered_map<TransactionId, std::shared_ptr<Transaction>> active_transactions_;
    std::unordered_map<TransactionId, std::shared_ptr<Transaction>> completed_transactions_;
    std::atomic<bool> entity_wal_outbox_required_{false};
    std::atomic<bool> cdc_outbox_enabled_{true};
    
    // Transaction ID generator
    std::atomic<uint64_t> next_transaction_id_{1};
    
    // Statistics
    std::atomic<uint64_t> total_begun_{0};
    std::atomic<uint64_t> total_committed_{0};
    std::atomic<uint64_t> total_aborted_{0};
    std::atomic<uint64_t> total_timed_out_{0};     ///< Incremented by abortTimedOutTransactions()
    
    // SOLUTION 2B: Sequence lock for consistent lock-free statistics reads
    mutable std::atomic<uint64_t> stats_sequence_{0};
    
    /**
     * @brief Generate Transaction Id.
     * @return Return value.
     */
    TransactionId generateTransactionId();
    /**
     * @brief Move To Completed.
     * @param[in] id Input parameter.
     */
    void moveToCompleted(TransactionId id);
    void moveToCompletedLocked(TransactionId id);
    
    // Helper to update statistics with sequence lock protocol
    void updateStatsWithSeqLock(std::function<void()> update);

    // Per-tenant statistics: protected by sessions_mutex_
    struct TenantStatsEntry {
        uint64_t total_begun{0};
        uint64_t total_committed{0};
        uint64_t total_aborted{0};
    };
    std::unordered_map<std::string, TenantStatsEntry> tenant_stats_;  ///< keyed by tenant_id

    /**
     * @brief Count Active Tenant Transactions Locked.
     * @param[in] tenant_id Identifier of the tenant.
     * @return Return value.
     */
    size_t countActiveTenantTransactionsLocked(std::string_view tenant_id) const;

    // Transaction timeout
    std::atomic<uint64_t> default_transaction_timeout_ms_{0}; ///< 0 = no default timeout
    /**
     * @brief Timeout Expired Transactions.
     */
    void timeoutExpiredTransactions(); ///< roll back active transactions that exceeded their timeout
    /**
     * @brief Apply Default Timeout.
     * @param[in,out] txn Input/output parameter.
     */
    void applyDefaultTimeout(Transaction& txn) const; ///< apply default timeout if configured
    
    // Deadlock detection state
    std::atomic<bool> deadlock_detection_enabled_{false};
    std::atomic<uint64_t> deadlock_timeout_ms_{1000};

    // Transaction timeout (0 = disabled)
    std::atomic<uint64_t> transaction_timeout_ms_{0};
    std::atomic<uint64_t> total_deadlocks_{0};

    // Victim selection policy (stored as underlying int for atomic access)
    std::atomic<int> victim_policy_{static_cast<int>(DeadlockVictimPolicy::YOUNGEST)};

    // Cumulative deadlock metrics
    std::atomic<uint64_t> deadlock_total_cycle_len_{0};  // sum of all cycle lengths
    std::atomic<uint64_t> deadlock_max_cycle_len_{0};    // largest cycle seen
    
    // Lock tracking for deadlock detection
    struct LockInfo {
        TransactionId holder;
        std::chrono::system_clock::time_point acquired_at;
    };
    
    mutable std::mutex lock_tracking_mutex_;
    std::unordered_map<std::string, LockInfo> held_locks_;  // key -> transaction holding it
    std::unordered_map<TransactionId, std::unordered_set<std::string>> waiting_for_;  // txn -> keys it's waiting for
    std::deque<DeadlockInfo> recent_deadlocks_;  // Use deque for efficient removal from front
    
    // Deadlock detection thread
    std::unique_ptr<std::thread> deadlock_detector_thread_;
    std::atomic<bool> deadlock_detector_running_{false};
    mutable std::mutex deadlock_detector_mutex_;  // Separate mutex for condition variable
    std::condition_variable deadlock_detector_cv_;
    
    /**
     * @brief Deadlock Detector Loop.
     */
    void deadlockDetectorLoop();
    /**
     * @brief Detect Deadlock Cycle.
     * @param[in,out] cycle Input/output parameter.
     * @return True when the operation succeeds.
     */
    bool detectDeadlockCycle(std::vector<TransactionId>& cycle);
    /**
     * @brief Resolve Deadlock.
     * @param[in] cycle Input parameter.
     */
    void resolveDeadlock(const std::vector<TransactionId>& cycle);
    
    /**
     * @brief Track Lock Acquired.
     * @param[in] txn_id Identifier of the txn.
     * @param[in] key Input parameter.
     */
    void trackLockAcquired(TransactionId txn_id, const std::string& key);
    /**
     * @brief Track Lock Released.
     * @param[in] txn_id Identifier of the txn.
     * @param[in] key Input parameter.
     */
    void trackLockReleased(TransactionId txn_id, const std::string& key);
    /**
     * @brief Track Lock Waiting.
     * @param[in] txn_id Identifier of the txn.
     * @param[in] key Input parameter.
     */
    void trackLockWaiting(TransactionId txn_id, const std::string& key);
    /**
     * @brief Clear Waiting.
     * @param[in] txn_id Identifier of the txn.
     */
    void clearWaiting(TransactionId txn_id);

    HistoryManager*  history_mgr_{nullptr};
    ConflictManager* conflict_mgr_{nullptr};
    transaction::SnapshotManager* snapshot_mgr_{nullptr};
    std::atomic<DeadlockPredictor*> deadlock_predictor_{nullptr};

    // SSI configuration – protected by ssi_config_mutex_
    mutable std::mutex ssi_config_mutex_;
    SSIConfig ssi_config_;
};

} // namespace themis
