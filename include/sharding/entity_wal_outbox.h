/**
 * @file entity_wal_outbox.h
 * @brief Durable relay from primary RocksDB entity/graph transactions to the logical WAL.
 */

#pragma once

#include "sharding/wal_manager.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace themis {
class RocksDBWrapper;
}

namespace themis::sharding {

/** @brief Bounded resource policy for one outbox relay scan. */
struct EntityWALOutboxRelayConfig {
    /** @brief Maximum pending records materialized by one scan. */
    size_t max_scan_records = 10'000;
    /** @brief Maximum serialized pending bytes materialized by one scan. */
    size_t max_scan_bytes = 64ULL * 1024 * 1024;
    /** @brief Maximum idle interval between background relay scans. */
    uint64_t poll_interval_ms = 1'000;
    /** @brief Initial delay after a failed background publication. */
    uint64_t retry_backoff_initial_ms = 100;
    /** @brief Upper bound for exponential background retry delays. */
    uint64_t retry_backoff_max_ms = 30'000;
};

/** @brief Result of one ordered outbox relay invocation. */
struct EntityWALOutboxPublishResult {
    /** @brief Number of records newly moved from pending to published. */
    size_t records_published = 0;
    /**
     * @brief WAL LSNs moved to published state by this invocation.
     * @note Entries may reuse an LSN recovered after an append/mark crash.
     *       `publishPending()` intentionally leaves this bounded detail empty;
     *       `publishThrough()` returns at most the configured scan bound.
     */
    std::vector<LSN> published_lsns;
    /** @brief Exact tail of the highest requested/processed operation. */
    std::optional<LSN> tail_lsn;
};

/**
 * @brief Relays canonical entity and bounded graph-v1 mutations committed in
 *        RocksDB into the single logical MVCC WAL owned by `WALManager`.
 *
 * Graph records share the same monotonic operation sequence so one external
 * WAL stream preserves their primary operation order. The relay is process-local
 * and serialized. Publication is at-least-once at
 * the method level, but the external append uses a stable operation identity,
 * so a crash between append and RocksDB state transition reuses the original
 * WAL LSN on restart. Pending records are never inferred from entity state.
 *
 * The optional owned worker periodically retries asynchronous publication.
 * Synchronous `publishThrough()` calls and worker scans share one publication
 * mutex, preserving operation order and the exact local publication barrier.
 * Publication failures remain errors: the worker logs them and retries rather
 * than returning success-shaped state.
 *
 * The pending/published RocksDB keys are publication intent/state, not another
 * WAL and are never a second transport or replay authority. RocksDB's native
 * transaction WAL is its physical durability mechanism; `WALManager` is the
 * single application-level logical WAL for canonical primary mutations.
 * Incoming replica apply writes only the exact RocksDB data/index/marker/cursor
 * transaction and must never append received entries to this or another logical
 * WAL.
 *
 * @note Callers must keep `storage` and `wal_manager` alive through `stop()`.
 * @throws std::invalid_argument when either dependency is absent.
 */
class EntityWALOutboxRelay {
public:
    EntityWALOutboxRelay(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<WALManager> wal_manager,
        EntityWALOutboxRelayConfig config = {});
    ~EntityWALOutboxRelay();

    EntityWALOutboxRelay(const EntityWALOutboxRelay&) = delete;
    EntityWALOutboxRelay& operator=(const EntityWALOutboxRelay&) = delete;

    /**
     * @brief Start the owned retry worker once.
     * @note Repeated calls are idempotent. The first scan is immediate.
     */
    void start();

    /**
     * @brief Stop the owned worker and wait for its publication attempt to end.
     * @note Safe to call repeatedly. No relay I/O continues after return.
     */
    void stop();

    /**
     * @brief Wake the worker for a newly committed pending record.
     * @note Notifications do not bypass an active failure backoff.
     */
    void notify();

    /**
     * @brief Drain all currently committed pending records in operation order.
     * @return Publication count and final processed tail. Per-record LSN
     *         details are omitted to keep startup memory bounded.
     * @throws std::runtime_error for corrupt records, exhausted bounds,
     *         external WAL failure or an unconfirmed RocksDB state transition.
     * @note Each scan is bounded by the configured record/byte limits; the
     *       method repeats scans until no pending record remains.
     */
    [[nodiscard]] EntityWALOutboxPublishResult publishPending();

    /**
     * @brief Publish all records through one exact committed operation ID.
     * @param operation_id Operation ID returned by the staging transaction.
     * @param capacity_reservation Optional shared-WAL lease already bound to
     *        every operation owned by this synchronous request. Older unrelated
     *        pending records never consume this lease.
     * @return Exact tail LSN assigned to the requested operation. Per-record
     *         LSN details are intentionally omitted to keep an arbitrarily
     *         deep ordered catch-up bounded in memory.
     * @throws std::invalid_argument for operation ID zero.
     * @throws std::invalid_argument for an active lease without operation-ID
     *         bindings.
     * @throws std::runtime_error if the target is absent, pending state is
     *         corrupt, external append fails, or published state cannot be
     *         confirmed.
     * @note A caller may wait on `tail_lsn` only after this method returns.
     *       Replication-enabled ONE returns after this local barrier; stronger
     *       concerns may continue with remote acknowledgement waiting.
     */
    [[nodiscard]] EntityWALOutboxPublishResult publishThrough(
        uint64_t operation_id,
        WALCapacityReservation* capacity_reservation = nullptr);

    /**
     * @brief Reserve shared-WAL capacity without exposing the owner directly.
     * @param record_count Maximum number of records to publish.
     * @param payload_bytes Upper bound of serialized WAL payload bytes.
     * @param[out] reservation RAII lease consumed only by explicitly bound
     *        publication records.
     * @param[out] error Capacity or identity failure detail.
     * @return true when admission succeeded.
     */
    [[nodiscard]] bool reserveAppendCapacity(
        size_t record_count,
        size_t payload_bytes,
        WALCapacityReservation& reservation,
        std::string& error) const;

private:
    struct Record;

    [[nodiscard]] std::vector<Record> scanPendingBatch(
        std::optional<uint64_t> through_operation_id);
    [[nodiscard]] EntityWALOutboxPublishResult publishBatch(
        std::vector<Record> records,
        WALCapacityReservation* capacity_reservation);
    [[nodiscard]] EntityWALOutboxPublishResult publishRecord(
        const Record& record,
        WALCapacityReservation* capacity_reservation);
    [[nodiscard]] std::optional<Record> readRecord(
        uint64_t operation_id) const;
    void verifyPublishedRecords() const;
    void markPublished(const Record& record, const LSN& lsn);
    void workerLoop();

    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<WALManager> wal_manager_;
    EntityWALOutboxRelayConfig config_;
    mutable std::mutex mutex_;
    std::mutex lifecycle_mutex_;
    std::mutex wake_mutex_;
    std::condition_variable wake_cv_;
    std::thread worker_;
    bool stop_requested_ = true;
    bool wake_requested_ = false;
};

}  // namespace themis::sharding
