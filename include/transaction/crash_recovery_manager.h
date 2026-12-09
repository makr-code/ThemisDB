/**
 * @file crash_recovery_manager.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.45
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <mutex>
#include <atomic>
#include <chrono>
#include <functional>
#include <cstdint>
#include "transaction/isolation_level.h"

namespace themis {

// Forward declaration
class RocksDBWrapper;

namespace transaction {

class CrashRecoveryManager {
public:
    // ── Types ────────────────────────────────────────────────────────────────

    enum class EntryType : uint8_t {
        BEGIN      = 0,  ///< Transaction start
        OPERATION  = 1,  ///< Single write within a transaction (undo/redo log)
        COMMIT     = 2,  ///< Transaction committed successfully
        ABORT      = 3,  ///< Transaction rolled back / aborted
        CHECKPOINT = 4,  ///< Recovery checkpoint – entries before this are safe to prune
    };

    struct OperationEntry {
        std::string op;           ///< "put" | "del"
        std::string key;          ///< Key affected
        std::string old_value;    ///< Value before the op (empty if key did not exist)
        std::string new_value;    ///< Value after the op  (empty for "del")
        bool        had_old{false};///< true → old_value is valid (key existed before op)
    };

    struct LogEntry {
        int64_t        timestamp_ms{0};
        uint64_t       txn_id{0};
        EntryType      type{EntryType::BEGIN};
        IsolationLevel isolation{IsolationLevel::READ_COMMITTED}; // BEGIN only
        OperationEntry operation;  // OPERATION only
    };

    // ── Result types ─────────────────────────────────────────────────────────

    struct RecoveryResult {
        bool   success{false};
        size_t in_flight_found{0};       ///< In-flight txns detected in WAL
        size_t rolled_back{0};           ///< Transactions successfully rolled back
        size_t operations_undone{0};     ///< Individual operations undone
        std::vector<uint64_t> rolled_back_ids; ///< IDs of recovered transactions
        std::string message;

        bool hadWorkToDo() const { return in_flight_found > 0; }
    };

    /**
     * @brief Result of publishing one recovery record.
     *
     * A retry is safe only for `RetryableFailure`: that result proves that the
     * file could not be opened and therefore no bytes were attempted. Any
     * failure after the write attempt began is `UncertainFailure` and must not
     * be blindly re-appended.
     */
    enum class PublicationResult : uint8_t {
        Published,        ///< Record write, flush, close and optional sync succeeded.
        RetryableFailure, ///< The file open failed before any bytes were written.
        UncertainFailure  ///< Write/flush/close/sync may have persisted bytes.
    };

    struct RecoveryMetrics {
        uint64_t total_begins_logged{0};
        uint64_t total_operations_logged{0};
        uint64_t total_commits_logged{0};
        uint64_t total_aborts_logged{0};
        uint64_t wal_prune_count{0};

        // Last recovery run
        bool     last_recovery_ran{false};
        size_t   last_in_flight_found{0};
        size_t   last_rolled_back{0};
        size_t   last_operations_undone{0};
    };

    // ── Constructor / destructor ──────────────────────────────────────────────

    explicit CrashRecoveryManager(const std::string& wal_path,
                                   bool sync_on_write = true);
    ~CrashRecoveryManager();

    CrashRecoveryManager(const CrashRecoveryManager&) = delete;
    CrashRecoveryManager& operator=(const CrashRecoveryManager&) = delete;


    /**
     * @brief Append a BEGIN record for a supported transaction isolation level.
     * @param[in] txn_id Transaction identifier.
     * @param[in] isolation One of READ_UNCOMMITTED, READ_COMMITTED,
     *            REPEATABLE_READ, or SERIALIZABLE.
     * @return True only when the record was published; false for an unsupported
     *         isolation value, a duplicate active BEGIN, a terminal transaction
     *         identifier, or a publication failure. Invalid input is not
     *         appended to the WAL.
     */
    bool logBegin(uint64_t txn_id, IsolationLevel isolation);

    /**
     * @brief Append an undo record for a supported key operation.
     * @param[in] txn_id Transaction identifier.
     * @param[in] op Operation name; must be "put" or "del".
     * @param[in] key Key affected by the operation.
     * @param[in] old_value Previous value, or empty when the key did not exist.
     * @param[in] new_value Value written by the operation, if any.
     * @return True only when the record was published; false for an unsupported
     *         operation, an unknown or terminal transaction, or a publication
     *         failure. Invalid input is not appended.
     */
    bool logOperation(uint64_t txn_id,
                      const std::string& op,
                      const std::string& key,
                      const std::optional<std::string>& old_value,
                      const std::optional<std::string>& new_value);

    /**
     * @brief Log Commit.
     * @param[in] txn_id Identifier of the txn.
     */
    /// @return true only when the COMMIT record was written and synchronized.
    [[nodiscard]] bool logCommit(uint64_t txn_id);

    /**
     * @brief Publish a COMMIT record and classify publication ambiguity.
     * @param txn_id Transaction identifier.
     * @return `Published` only after confirmed output and optional sync;
     *         `RetryableFailure` only for failure before the first byte;
     *         `UncertainFailure` after any write, flush, close or sync failure.
     * @note Serialized by this manager. Successful terminal records are
     *       idempotent within this manager's lifetime. No durability claim is
     *       made for an uncertain result.
     */
    [[nodiscard]] PublicationResult logCommitResult(uint64_t txn_id);

    /**
     * @brief Log Abort.
     * @param[in] txn_id Identifier of the txn.
     */
    /// @return true only when the ABORT record was written and synchronized.
    [[nodiscard]] bool logAbort(uint64_t txn_id);

    /**
     * @brief Publish an ABORT record and classify publication ambiguity.
     * @param txn_id Transaction identifier.
     * @return See `logCommitResult()`.
     * @note Serialized by this manager. A retry is safe only for
     *       `RetryableFailure`; callers must retain `UncertainFailure`.
     */
    [[nodiscard]] PublicationResult logAbortResult(uint64_t txn_id);


    /**
     * @brief Determine whether the helper WAL needs recovery or operator attention.
     * @return False only when the WAL is absent or is fully readable, valid, and
     *         has no in-flight transaction. True for either in-flight work or
     *         an existing WAL that cannot be completely validated.
     * @note True deliberately combines "replay required" and "blocked by WAL
     *       integrity/read status" because this boolean API cannot expose a
     *       richer status. Call recover() for a diagnostic failure result.
     */
    [[nodiscard]] bool needsRecovery() const;

    /**
     * @brief Replay the latest unfinished helper-WAL incarnation into the database.
     * @param db Database whose uncommitted helper-WAL changes are undone.
     * @return Recovery counts and success state. A failed undo or terminal-record
     *         publication is reported as unsuccessful.
     * @note Reused transaction identifiers are interpreted chronologically:
     *       a new BEGIN resets operations from an earlier incarnation, while a
     *       terminal record closes the incarnation seen before it.
     * @note This is recovery of the manually logged helper-WAL contract. It does
     *       not establish transaction-manager operation logging or RocksDB WAL
     *       ownership.
     */
    RecoveryResult recover(RocksDBWrapper& db);

    /**
     * @brief Get In Flight Transaction Ids.
     * @return Return value.
     */
    std::vector<uint64_t> getInFlightTransactionIds() const;


    /**
     * @brief Rewrite the helper WAL without completed transaction records.
     * @return Number of records removed, or zero if no prune was performed.
     * @note A missing, unreadable, or malformed WAL is not rewritten. Output is
     *       first completed in a sibling temporary file; the original WAL is
     *       replaced only after a successful flush, close and platform rename.
     * @note Records belonging only to completed incarnations are removed; when
     *       an identifier is reused, only records after the latest in-flight
     *       BEGIN are retained for that identifier.
     */
    [[nodiscard]] size_t pruneLog();

    /**
     * @brief Get Metrics.
     * @return Return value.
     */
    RecoveryMetrics getMetrics() const;


    /**
     * @brief Read All Entries.
     * @return Return value.
     */
    std::vector<LogEntry> readAllEntries() const;

    /**
     * @brief Pending Transaction Count.
     * @return Return value.
     */
    size_t pendingTransactionCount() const;

private:
    std::string wal_path_;
    bool        sync_on_write_;

    mutable std::mutex mutex_;

    // In-memory tracking of active (not yet committed/aborted) transactions.
    // txn_id → ordered list of logged operation entries.
    std::unordered_map<uint64_t, std::vector<OperationEntry>> pending_ops_;
    std::unordered_set<uint64_t> committed_ids_;
    std::unordered_set<uint64_t> aborted_ids_;

    // Metrics
    std::atomic<uint64_t> metric_begins_{0};
    std::atomic<uint64_t> metric_ops_{0};
    std::atomic<uint64_t> metric_commits_{0};
    std::atomic<uint64_t> metric_aborts_{0};
    std::atomic<uint64_t> metric_prunes_{0};

    // Cache of in-flight ids after last scan (mutable for const methods)
    mutable std::vector<uint64_t> last_in_flight_ids_;

    /**
     * @brief Append Line.
     * @param[in] json_line Input parameter.
     */
    [[nodiscard]] PublicationResult appendLine(const std::string& json_line);

    struct WalScanResult {
        bool readable_and_valid{false};
        bool absent{false};
        std::string diagnostic;
        std::vector<std::string> lines;
        std::vector<LogEntry> entries;
        std::unordered_set<uint64_t> in_flight;
    };

    /**
     * @brief Read and validate the complete helper WAL.
     * @return Structured in-memory view used by recovery and pruning.
     * @note Missing files are the only clean open-failure case.
     */
    [[nodiscard]] WalScanResult scanWal() const;

    /**
     * @brief Serialize.
     * @param[in] e Input parameter.
     * @return Return value.
     */
    static std::string serialize(const LogEntry& e);

    /**
     * @brief Deserialize.
     * @param[in] line Input parameter.
     * @return Return value.
     */
    static std::optional<LogEntry> deserialize(const std::string& line);

    /**
     * @brief Base64 Encode.
     * @param[in] s Input parameter.
     * @return Return value.
     */
    static std::string base64Encode(const std::string& s);

    /**
     * @brief Base64 Decode.
     * @param[in] s Input parameter.
     * @return Return value.
     */
    [[nodiscard]] static std::optional<std::string> base64Decode(
        const std::string& s);

    /**
     * @brief Now Ms.
     * @return Return value.
     */
    static int64_t nowMs();
};

} // namespace transaction
} // namespace themis

