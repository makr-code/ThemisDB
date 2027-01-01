/**
 * @file changefeed.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <vector>
#include <optional>
#include <memory>
#include <cstdint>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <set>
#include <functional>
#include <unordered_map>
#include <nlohmann/json.hpp>

// Forward declarations for RocksDB types
namespace rocksdb {
    class TransactionDB;
    class ColumnFamilyHandle;
    class MergeOperator;
    class Transaction;
}

namespace themis {

class PITRManager;

namespace cdc {
class OutboxRelay;
}

class Changefeed {
public:
    enum class ChangeEventType {
        EVENT_PUT,
        EVENT_DELETE,
        EVENT_TRANSACTION_COMMIT,
        EVENT_TRANSACTION_ROLLBACK
    };

    struct ChangeEvent {
        uint64_t sequence = 0;            // Monotonic sequence number (0 = not persisted yet)
        ChangeEventType type = ChangeEventType::EVENT_PUT; // Event type
        std::string key;                  // Affected key
        std::optional<std::string> value; // Value (nullopt for DELETE)
        int64_t timestamp_ms = 0;         // Event timestamp
        nlohmann::json metadata;          // Additional metadata (tx_id, user, etc.)

        // Before/after document snapshots for change event enrichment.
        // before_snapshot: document state prior to this change (nullopt for INSERT).
        // after_snapshot:  document state after this change  (nullopt for DELETE).
        std::optional<std::string> before_snapshot;
        std::optional<std::string> after_snapshot;

        // Set to true when the value has been GDPR-redacted; preserves
        // sequence, type, key, and timestamp_ms for audit-trail integrity.
        bool redacted = false;

        // Serialization
        /**
         * @brief To Json.
         * @return Return value.
         */
        nlohmann::json toJson() const;
        /**
         * @brief Decode one persisted ChangeEvent.
         * @param j Versionless event JSON produced by toJson().
         * @return A fully validated persisted event.
         * @throws nlohmann::json::exception for malformed field types.
         * @throws std::invalid_argument for zero sequence, empty key, or an
         *         unknown event type.
         */
        static ChangeEvent fromJson(const nlohmann::json& j);
    };

    struct ListOptions {
        uint64_t from_sequence = 0;       // Start after this sequence (exclusive)
        uint64_t to_sequence = 0;         // Stop at this sequence (inclusive, 0 = no upper bound)
        size_t limit = 100;               // Max events to return (std::numeric_limits<size_t>::max() = no limit)
        uint32_t long_poll_ms = 0;        // Long-poll timeout (0 = immediate)
        std::optional<std::string> key_prefix; // Filter by key prefix
        std::optional<ChangeEventType> event_type;   // Filter by single event type (legacy; use event_types for multi-type)
        std::set<ChangeEventType> event_types; // Filter by one or more operation types (INSERT/UPDATE=PUT, DELETE); empty = no filter
    };
    
    struct RetentionPolicy {
        static constexpr size_t DEFAULT_MAX_SIZE_BYTES = 100ULL * 1024 * 1024 * 1024;  // 100GB
        
        bool enabled = false;                           // Enable automatic retention cleanup
        std::chrono::hours max_age_hours{168};          // Max age (default: 7 days)
        uint64_t max_event_count = 1000000;             // Max events (default: 1M)
        size_t max_size_bytes = DEFAULT_MAX_SIZE_BYTES; // Max size (default: 100GB)
        std::chrono::minutes cleanup_interval{60};      // Cleanup interval (default: 1 hour)
        bool compact_on_cleanup = false;                // Run key-based compaction after each cleanup cycle

        /**
         * @brief Defaults.
         * @return Return value.
         * @details Implements defaults without additional internal calls.
         */
        static RetentionPolicy defaults() { return {}; }
    };
    
    struct Watermarks {
        uint64_t low_watermark = 0;          // Oldest event sequence
        uint64_t high_watermark = 0;         // Newest event sequence
        int64_t oldest_timestamp_ms = 0;     // Timestamp of oldest event
        int64_t newest_timestamp_ms = 0;     // Timestamp of newest event
    };

    struct Stats {
        uint64_t total_events = 0;
        uint64_t latest_sequence = 0;
        size_t total_size_bytes = 0;
        uint64_t sequence_recovery_errors = 0; ///< Sequence-counter errors observed during startup recovery.
        Watermarks watermarks;  // Watermark information
    };

#ifdef THEMIS_TEST_BUILD
    /// Test-only controls for deterministic list-iterator failure coverage.
    /// Not present in production builds.
    struct TestHooks {
        static void failListIteratorStatusAfter(size_t matched_events);
        static void clearListIteratorStatusFailure() noexcept;
    };
#endif

    /**
     * @brief Make Sequence Merge Operator.
     * @return Return value.
     */
    static std::shared_ptr<rocksdb::MergeOperator> makeSequenceMergeOperator();

    /**
     * @brief Open a strictly recoverable Changefeed view.
     * @param db Borrowed RocksDB database; must outlive this object.
     * @param cf Optional borrowed column family; `nullptr` selects default.
     * @param retention Retention worker policy copied for this feed.
     * @throws std::invalid_argument when @p db is null.
     * @throws std::runtime_error when the sequence counter is corrupt,
     *         unreadable, or missing while persisted events exist.
     * @note Startup never reconstructs a counter from event maxima. Sequence
     *       publication and event storage must remain one durable recovery unit.
     */
    explicit Changefeed(rocksdb::TransactionDB* db,
                        rocksdb::ColumnFamilyHandle* cf = nullptr,
                        RetentionPolicy retention = RetentionPolicy::defaults());

    ~Changefeed() noexcept;

    /**
     * @brief Atomically append an event to the changefeed.
     * @param event Event to append; any supplied sequence is replaced with the
     *        next monotonically allocated sequence.
     * @return The committed event, including its allocated sequence and
     *         defaulted timestamp.
     * @throws error::eventRecordFailed if sequence allocation, staging, or the
     *         RocksDB commit fails.
     * @note Sequence allocation and event persistence are serialized and atomic.
     */
    ChangeEvent recordEvent(ChangeEvent event);

    /**
     * @brief List Events.
     * @return Return value.
     */
    std::vector<ChangeEvent> listEvents() const;
    /**
     * @brief List Events.
     * @param[in] options Input parameter.
     * @return Return value.
     * @throws std::runtime_error if the RocksDB iterator cannot complete the
     *         scan or a stored event is malformed. No partial result is returned.
     */
    std::vector<ChangeEvent> listEvents(const ListOptions& options) const;

    /**
     * @brief Load a durable consumer checkpoint from the changefeed database.
     * @param checkpoint_id Non-empty bounded logical consumer identifier.
     * @return The checkpoint when present; `std::nullopt` when absent.
     * @throws std::runtime_error for I/O failure, invalid identifiers, or
     *         malformed persisted checkpoint values.
     */
    [[nodiscard]] std::optional<uint64_t> loadConsumerCheckpoint(
        const std::string& checkpoint_id) const;

    /**
     * @brief Durably persist a consumer checkpoint.
     * @param checkpoint_id Non-empty bounded logical consumer identifier.
     * @param sequence Last sequence whose downstream delivery completed.
     * @return True only when the synchronous RocksDB write succeeded.
     * @throws std::invalid_argument for an invalid checkpoint identifier.
     */
    [[nodiscard]] bool storeConsumerCheckpoint(
        const std::string& checkpoint_id, uint64_t sequence);

    /**
     * @brief Read the exact durable published sequence.
     * @return Highest sequence committed with its event.
     * @throws std::runtime_error for corrupt, unreadable, or missing
     *         counter state while events exist.
     * @note Reads RocksDB so overlapping Changefeed writer instances cannot
     *       expose a stale process-local watermark.
     */
    uint64_t getLatestSequence() const;

    /**
     * @brief Get Stats.
     * @return Return value.
     */
    Stats getStats() const;
    
    /**
     * @brief Get Watermarks.
     * @return Return value.
     */
    Watermarks getWatermarks() const;

    /**
     * @brief Atomically remove all events and reset the sequence.
     * @throws CDCException when scan, staging, locking, or commit fails.
     * @note Event deletions and counter reset become visible as one RocksDB
     *       transaction, serialized with appenders.
     */
    void clear();

    /**
     * @brief Delete Old Events.
     * @param[in] before_sequence Input parameter.
     * @return Return value.
     */
    size_t deleteOldEvents(uint64_t before_sequence);

    /**
     * @brief Delete Old Events By Sequence.
     * @param[in] before_sequence Input parameter.
     * @return Return value.
     * @details Calls: deleteOldEvents().
     */
    size_t deleteOldEventsBySequence(uint64_t before_sequence) {
        return deleteOldEvents(before_sequence);
    }
    
    /**
     * @brief Delete Old Events By Timestamp.
     * @param[in] before_timestamp_ms Input parameter.
     * @return Return value.
     */
    size_t deleteOldEventsByTimestamp(int64_t before_timestamp_ms);

    /**
     * @brief Get Event.
     * @param[in] sequence Input parameter.
     * @return Return value.
     */
    ChangeEvent getEvent(uint64_t sequence) const;

    struct CompactionResult {
        size_t events_scanned = 0;   ///< Total events examined
        size_t events_deleted = 0;   ///< Superseded events removed
        size_t keys_compacted = 0;   ///< Distinct keys that had older entries removed
        size_t events_retained = 0;  ///< Events kept (latest per key + tombstones)
    };

    struct RedactionResult {
        size_t events_scanned = 0;   ///< Total events examined
        size_t events_redacted = 0;  ///< Events whose value field was scrubbed
        std::vector<std::string> affected_keys;
    };

    /**
     * @brief Compact By Key.
     * @return Return value.
     */
    CompactionResult compactByKey();

    /**
     * @brief Redact By Key Prefix.
     * @param[in] key_prefix Input parameter.
     * @return Return value.
     */
    RedactionResult redactByKeyPrefix(const std::string& key_prefix);

    /**
     * @brief Apply Retention Policy.
     * @return Return value.
     */
    size_t applyRetentionPolicy();
    
    /**
     * @brief Update Retention Policy.
     * @param[in] policy Input parameter.
     */
    void updateRetentionPolicy(const RetentionPolicy& policy);

    /**
     * @brief Get Retention Policy.
     * @return Return value.
     */
    RetentionPolicy getRetentionPolicy() const;
    
    /**
     * @brief Start Retention Cleanup.
     */
    void startRetentionCleanup();
    
    /**
     * @brief Stop Retention Cleanup.
     */
    void stopRetentionCleanup();

    /**
     * @brief Is Retention Cleanup Running.
     * @return True when the operation succeeds.
     * @note Exception safety: noexcept.
     */
    bool isRetentionCleanupRunning() const noexcept;

    // -----------------------------------------------------------------------
    // Push-based subscription API
    // -----------------------------------------------------------------------

    struct SubscriptionFilter {
        std::string key_prefix;
        std::set<ChangeEventType> event_types;

        /**
         * @brief Matches.
         * @param[in] ev Input parameter.
         * @return True when the operation succeeds.
         * @note Exception safety: noexcept.
         */
        bool matches(const ChangeEvent& ev) const noexcept;
    };

    class SubscriptionHandle {
    public:
        SubscriptionHandle() = default;
        ~SubscriptionHandle() noexcept { cancel(); }

        SubscriptionHandle(const SubscriptionHandle&) = delete;
        SubscriptionHandle& operator=(const SubscriptionHandle&) = delete;

        SubscriptionHandle(SubscriptionHandle&& other) noexcept
            : feed_(other.feed_), id_(other.id_)
        {
            other.feed_ = nullptr;
            other.id_   = 0;
        }
        SubscriptionHandle& operator=(SubscriptionHandle&& other) noexcept {
            if (this != &other) {
                cancel();
                feed_ = other.feed_;
                id_   = other.id_;
                other.feed_ = nullptr;
                other.id_   = 0;
            }
            return *this;
        }

        /**
         * @brief Cancel.
         * @note Exception safety: noexcept.
         */
        void cancel() noexcept;

        bool active() const noexcept { return feed_ != nullptr; }

        uint64_t id() const noexcept { return id_; }

    private:
        friend class Changefeed;
        SubscriptionHandle(Changefeed* feed, uint64_t id) noexcept
            : feed_(feed), id_(id) {}

        Changefeed* feed_ = nullptr;
        uint64_t    id_   = 0;
    };

    using SubscriptionCallback = std::function<void(const ChangeEvent&)>;

    /**
     * @brief Subscribe.
     * @param[in] filter Input parameter.
     * @param[in] callback Input parameter.
     * @return Return value.
     */
    SubscriptionHandle subscribe(SubscriptionFilter filter,
                                 SubscriptionCallback callback);

    /**
     * @brief Unsubscribe.
     * @param[in] subscription_id Identifier of the subscription.
     * @note Exception safety: noexcept.
     */
    void unsubscribe(uint64_t subscription_id) noexcept;

private:
    class ReplayGuard {
    public:
        ReplayGuard(ReplayGuard&&) noexcept = default;
        ReplayGuard& operator=(ReplayGuard&&) noexcept = delete;
        ReplayGuard(const ReplayGuard&) = delete;
        ReplayGuard& operator=(const ReplayGuard&) = delete;

    private:
        explicit ReplayGuard(Changefeed& feed)
            : lock_(feed.sequence_persist_mutex_) {}

        std::unique_lock<std::mutex> lock_;
        friend class Changefeed;
    };

    [[nodiscard]] ReplayGuard acquireReplayGuard() {
        return ReplayGuard(*this);
    }

    friend class cdc::OutboxRelay;
    friend class ChangefeedBuffer;
    friend class themis::PITRManager;

    rocksdb::TransactionDB* db_;
    rocksdb::ColumnFamilyHandle* cf_;
    RetentionPolicy retention_policy_;

    static constexpr const char* KEY_PREFIX = "changefeed:";
    static constexpr const char* COMPACTED_KEY_PREFIX =
        "changefeed_compacted:";
    static constexpr const char* SEQUENCE_KEY = "changefeed_sequence";
    static constexpr const char* CHECKPOINT_KEY_PREFIX =
        "changefeed_consumer_checkpoint:";

    /**
     * @brief Make Key.
     * @param[in] sequence Input parameter.
     * @return Return value.
     */
    std::string makeKey(uint64_t sequence) const;
    std::string makeCompactedKey(uint64_t sequence) const;
    using AtomicEventWriter =
        std::function<bool(rocksdb::Transaction&, const ChangeEvent&)>;

    /**
     * @brief Atomically append an event with additional transaction-local writes.
     * @param event Event to append.
     * @param stage_additional Transaction callback invoked after the sequence
     *        counter and event are staged and before the synchronous commit.
     * @param synchronous_request Whether the transaction commit must wait for a
     *        synchronous WAL write.
     * @return The committed event.
     * @throws error::eventRecordFailed if staging or commit fails.
     * @note Returning false from @p stage_additional rolls back the complete
     *       transaction, including the event and sequence reservation.
     */
    ChangeEvent recordEventAtomically(
        ChangeEvent event,
        const AtomicEventWriter& stage_additional,
        bool synchronous_request);

    /**
     * @brief Load and validate the durable sequence counter.
     * @return The exact last committed sequence.
     * @throws std::runtime_error for corrupt/unreadable state or a missing
     *         counter while persisted Changefeed events exist.
     * @note Binary and legacy decimal encodings are accepted; no event scan
     *       is used to synthesize a missing or invalid counter.
     */
    uint64_t loadInitialSequence() const;

    mutable std::atomic<uint64_t> sequence_recovery_errors_{0};
    
    /**
     * @brief Helper to wait for new events (for long-poll)
     * @param[in] from_sequence Input parameter.
     * @param[in] timeout_ms Input parameter.
     * @return True when the operation succeeds.
     */
    bool waitForEvents(uint64_t from_sequence, uint32_t timeout_ms) const;
    
    // Highest successfully committed sequence visible in this process.
    std::atomic<uint64_t> sequence_counter_{0};

    // Highest sequence known to be durably persisted.
    std::atomic<uint64_t> persisted_sequence_{0};

    // Serializes normal and transactional Changefeed appends, including the
    // sequence counter write, so an allocation is never observed by another
    // appender before its atomic transaction commits.
    mutable std::mutex sequence_persist_mutex_;
    
    // Retention cleanup thread
    std::atomic<bool> retention_thread_running_{false};
    std::thread retention_thread_;
    std::condition_variable retention_cv_;
    mutable std::mutex retention_mutex_;  // also protects retention_policy_ reads
    
    /**
     * @brief Retention Cleanup Thread.
     */
    void retentionCleanupThread();

    // Push-based subscriptions
    struct SubscriptionEntry {
        SubscriptionFilter   filter;
        SubscriptionCallback callback;
    };
    std::unordered_map<uint64_t, SubscriptionEntry> subscriptions_;
    mutable std::mutex subscriptions_mutex_;
    std::atomic<uint64_t> next_subscription_id_{1};
    std::atomic<size_t> subscription_count_{0};

    /**
     * @brief Notify Subscribers.
     * @param[in] event Input parameter.
     */
    void notifySubscribers(const ChangeEvent& event);
};

} // namespace themis
