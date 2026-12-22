/**
 * @file entity_wal_outbox.cpp
 * @brief Ordered RocksDB-to-WAL relay for canonical primary entity/graph mutations.
 */

#include "sharding/entity_wal_outbox.h"

#include "storage/entity_wal_outbox_schema.h"
#include "sharding/wal_replica_apply.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/logger.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

namespace themis::sharding {

using json = nlohmann::json;

struct EntityWALOutboxRelay::Record {
    std::string pending_key;
    uint64_t operation_id = 0;
    json value;
    WALEntry wal_entry;
};

namespace {

[[nodiscard]] uint64_t nowMilliseconds() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

[[nodiscard]] bool parsePublishedWALRecord(
    const json& encoded,
    uint64_t operation_id,
    WALEntry& entry,
    LSN& lsn,
    std::string& error) {
    if (operation_id == 0 ||
        !encoded.is_object() ||
        encoded.value("codec", std::string{}) !=
            storage::kEntityWALOutboxCodec ||
        encoded.value("state", std::string{}) != "published" ||
        encoded.value("operation_id", uint64_t{0}) != operation_id ||
        !encoded.contains("wal_lsn") ||
        !encoded.at("wal_lsn").is_string() ||
        !encoded.contains("wal_entry") ||
        !encoded.at("wal_entry").is_object()) {
        error = "published outbox record has invalid identity or state";
        return false;
    }
    const auto lsn_text = encoded.at("wal_lsn").get<std::string>();
    try {
        lsn = LSN::fromString(lsn_text);
    } catch (const std::exception& exception) {
        error =
            "published outbox LSN is invalid: " +
            std::string(exception.what());
        return false;
    }
    if (lsn.toString() != lsn_text || lsn < LSN(1, 1)) {
        error = "published outbox LSN is not canonical";
        return false;
    }

    const auto& wire = encoded.at("wal_entry");
    const auto operation_type = wire.value("type", std::string{});
    if (operation_type == "INSERT") {
        entry.type = WALEntryType::INSERT;
    } else if (operation_type == "UPDATE") {
        entry.type = WALEntryType::UPDATE;
    } else if (operation_type == "DELETE") {
        entry.type = WALEntryType::DELETE;
    } else {
        error = "published outbox operation type is unsupported";
        return false;
    }
    const auto transaction_id =
        storage::entityWALOutboxTransactionId(operation_id);
    if (wire.value("transaction_id", std::string{}) != transaction_id ||
        !wire.contains("data") ||
        !wire.at("data").is_object()) {
        error = "published outbox publication identity is invalid";
        return false;
    }
    entry.transaction_id = transaction_id;
    entry.timestamp = encoded.value("created_at_ms", uint64_t{0});
    entry.data = wire.at("data");
    entry.lsn = lsn;
    std::string semantic_error;
    if (!validateWalReplicaApplyEntry(entry, semantic_error)) {
        error = "published outbox semantic payload is invalid: " +
            semantic_error;
        return false;
    }
    return true;
}

[[nodiscard]] std::chrono::steady_clock::time_point nextAttemptAt(
    uint64_t delay_ms) {
    const auto now = std::chrono::steady_clock::now();
    const auto max_wait =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::time_point::max() - now);
    const auto bounded_delay =
        std::min(
            delay_ms,
            static_cast<uint64_t>(std::max<int64_t>(
                max_wait.count(), 0)));
    return now + std::chrono::milliseconds(
        static_cast<std::chrono::milliseconds::rep>(bounded_delay));
}

#if defined(THEMIS_TEST_BUILD)
[[noreturn]] void pauseAtDurableOutboxTestBoundary() {
    const char* marker_path =
        std::getenv("THEMIS_TEST_ENTITY_WAL_PAUSE_AFTER_DURABLE");
    if (!marker_path || marker_path[0] == '\0') {
        throw std::logic_error(
            "durable outbox test boundary has no marker path");
    }

    std::ofstream marker(marker_path, std::ios::binary | std::ios::trunc);
    if (!marker.is_open()) {
        throw std::runtime_error(
            "could not create durable outbox crash marker");
    }
    marker << "wal-flush-durable";
    marker.flush();
    if (!marker) {
        throw std::runtime_error(
            "could not publish durable outbox crash marker");
    }
    marker.close();

    // The parent process observes the marker and terminates this process.
    // Keeping this path blocked avoids advancing to RocksDB publication and
    // keeps the interruption a true process crash rather than an exception.
    for (;;) {
        std::this_thread::sleep_for(std::chrono::hours(24));
    }
}
#endif

}  // namespace

EntityWALOutboxRelay::EntityWALOutboxRelay(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<WALManager> wal_manager,
    EntityWALOutboxRelayConfig config)
    : storage_(std::move(storage)),
      wal_manager_(std::move(wal_manager)),
      config_(std::move(config)) {
    if (!storage_ || !wal_manager_) {
        throw std::invalid_argument(
            "entity WAL outbox relay requires RocksDB and WALManager");
    }
    if (config_.max_scan_records == 0 || config_.max_scan_bytes == 0) {
        throw std::invalid_argument(
            "entity WAL outbox relay scan limits must be positive");
    }
    constexpr auto max_delay =
        static_cast<uint64_t>(
            std::numeric_limits<std::chrono::milliseconds::rep>::max());
    if (config_.poll_interval_ms == 0 ||
        config_.poll_interval_ms > max_delay ||
        config_.retry_backoff_initial_ms == 0 ||
        config_.retry_backoff_initial_ms > max_delay ||
        config_.retry_backoff_max_ms < config_.retry_backoff_initial_ms ||
        config_.retry_backoff_max_ms > max_delay) {
        throw std::invalid_argument(
            "entity WAL outbox relay poll and retry delays are invalid");
    }
}

EntityWALOutboxRelay::~EntityWALOutboxRelay() {
    stop();
}

void EntityWALOutboxRelay::start() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (worker_.joinable()) {
        return;
    }
    verifyPublishedRecords();

    {
        std::lock_guard<std::mutex> wake_lock(wake_mutex_);
        stop_requested_ = false;
        wake_requested_ = true;
    }
    worker_ = std::thread(&EntityWALOutboxRelay::workerLoop, this);
    THEMIS_INFO(
        "Entity WAL outbox relay worker started (poll={}ms, retry={}..{}ms)",
        config_.poll_interval_ms,
        config_.retry_backoff_initial_ms,
        config_.retry_backoff_max_ms);
}

void EntityWALOutboxRelay::stop() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    {
        std::lock_guard<std::mutex> wake_lock(wake_mutex_);
        stop_requested_ = true;
    }
    wake_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void EntityWALOutboxRelay::notify() {
    {
        std::lock_guard<std::mutex> wake_lock(wake_mutex_);
        wake_requested_ = true;
    }
    wake_cv_.notify_one();
}

void EntityWALOutboxRelay::workerLoop() {
    auto next_attempt = std::chrono::steady_clock::now();
    auto retry_delay_ms = config_.retry_backoff_initial_ms;
    bool retrying = false;

    for (;;) {
        {
            std::unique_lock<std::mutex> wake_lock(wake_mutex_);
            wake_cv_.wait_until(
                wake_lock, next_attempt, [this, retrying] {
                    return stop_requested_ ||
                        (!retrying && wake_requested_);
                });
            if (stop_requested_) {
                return;
            }
            if (!retrying && wake_requested_) {
                wake_requested_ = false;
            }
        }

        try {
            const auto publication = publishPending();
            if (retrying && publication.records_published > 0) {
                THEMIS_INFO(
                    "Entity WAL outbox relay recovered and published {} "
                    "pending record(s) through {}",
                    publication.records_published,
                    publication.tail_lsn
                        ? publication.tail_lsn->toString()
                        : "no-tail");
            }
            retrying = false;
            retry_delay_ms = config_.retry_backoff_initial_ms;
            next_attempt = nextAttemptAt(config_.poll_interval_ms);
        } catch (const std::exception& error) {
            const auto wait_ms = retry_delay_ms;
            THEMIS_ERROR(
                "Entity WAL outbox relay publication failed; retrying in {}ms: {}",
                wait_ms, error.what());
            retrying = true;
            next_attempt = nextAttemptAt(wait_ms);
            if (retry_delay_ms >= config_.retry_backoff_max_ms) {
                retry_delay_ms = config_.retry_backoff_max_ms;
            } else if (retry_delay_ms >
                       config_.retry_backoff_max_ms - retry_delay_ms) {
                retry_delay_ms = config_.retry_backoff_max_ms;
            } else {
                retry_delay_ms *= 2;
            }
        } catch (...) {
            const auto wait_ms = retry_delay_ms;
            THEMIS_ERROR(
                "Entity WAL outbox relay publication failed with an unknown "
                "error; retrying in {}ms",
                wait_ms);
            retrying = true;
            next_attempt = nextAttemptAt(wait_ms);
            retry_delay_ms =
                retry_delay_ms >= config_.retry_backoff_max_ms / 2
                    ? config_.retry_backoff_max_ms
                    : retry_delay_ms * 2;
        }
    }
}

std::vector<EntityWALOutboxRelay::Record>
EntityWALOutboxRelay::scanPendingBatch(
    std::optional<uint64_t> through_operation_id) {
    std::vector<Record> records;
    records.reserve(std::min<size_t>(config_.max_scan_records, 256));
    size_t scanned_bytes = 0;

    auto scan_result = storage_->scanPrefix(
        storage::kEntityWALOutboxPendingPrefix,
        [this, through_operation_id, &records, &scanned_bytes](
            std::string_view key, std::string_view value) {
            if (records.size() >= config_.max_scan_records) {
                return false;
            }
            constexpr size_t operation_id_width = 20;
            if (key.size() !=
                    storage::kEntityWALOutboxPendingPrefix.size() +
                        operation_id_width ||
                !key.starts_with(
                    storage::kEntityWALOutboxPendingPrefix)) {
                throw std::runtime_error(
                    "entity WAL outbox pending key has an invalid shape");
            }
            uint64_t key_operation_id = 0;
            const auto* id_begin =
                key.data() +
                storage::kEntityWALOutboxPendingPrefix.size();
            const auto parsed = std::from_chars(
                id_begin, id_begin + operation_id_width,
                key_operation_id);
            if (parsed.ec != std::errc{} ||
                parsed.ptr != id_begin + operation_id_width ||
                key_operation_id == 0) {
                throw std::runtime_error(
                    "entity WAL outbox pending key ID is invalid");
            }
            if (through_operation_id &&
                key_operation_id > *through_operation_id) {
                return false;
            }
            if (value.size() > config_.max_scan_bytes) {
                throw std::runtime_error(
                    "entity WAL outbox pending record exceeds the scan byte bound");
            }
            if (!records.empty() &&
                scanned_bytes > config_.max_scan_bytes - value.size()) {
                return false;
            }

            json encoded;
            try {
                encoded = json::parse(value.begin(), value.end());
            } catch (const std::exception& error) {
                throw std::runtime_error(
                    "entity WAL outbox record is not valid JSON: " +
                    std::string(error.what()));
            }
            if (!encoded.is_object() ||
                encoded.value("codec", std::string{}) !=
                    storage::kEntityWALOutboxCodec ||
                encoded.value("state", std::string{}) != "pending") {
                throw std::runtime_error(
                    "entity WAL outbox pending record has an unsupported codec or state");
            }
            if (!encoded.contains("operation_id") ||
                !encoded.at("operation_id").is_number_unsigned()) {
                throw std::runtime_error(
                    "entity WAL outbox pending record has no unsigned operation ID");
            }
            const auto operation_id =
                encoded.at("operation_id").get<uint64_t>();
            if (operation_id == 0 ||
                operation_id != key_operation_id ||
                key != storage::entityWALOutboxPendingKey(operation_id)) {
                throw std::runtime_error(
                    "entity WAL outbox pending key and operation ID do not match");
            }
            if (!encoded.contains("wal_entry") ||
                !encoded.at("wal_entry").is_object()) {
                throw std::runtime_error(
                    "entity WAL outbox record is missing its WAL entry");
            }

            const auto& wire_entry = encoded.at("wal_entry");
            const auto operation_type =
                wire_entry.value("type", std::string{});
            WALEntry wal_entry;
            if (operation_type == "INSERT") {
                wal_entry.type = WALEntryType::INSERT;
            } else if (operation_type == "UPDATE") {
                wal_entry.type = WALEntryType::UPDATE;
            } else if (operation_type == "DELETE") {
                wal_entry.type = WALEntryType::DELETE;
            } else {
                throw std::runtime_error(
                    "entity WAL outbox record has an unsupported operation type");
            }
            if (wire_entry.value("transaction_id", std::string{}) !=
                    storage::entityWALOutboxTransactionId(operation_id) ||
                !wire_entry.contains("data") ||
                !wire_entry.at("data").is_object()) {
                throw std::runtime_error(
                    "entity WAL outbox record has invalid publication identity or data");
            }
            wal_entry.transaction_id =
                storage::entityWALOutboxTransactionId(operation_id);
            wal_entry.timestamp =
                encoded.value("created_at_ms", uint64_t{0});
            wal_entry.data = wire_entry.at("data");
            wal_entry.lsn = LSN(1, 1);
            std::string semantic_error;
            if (!validateWalReplicaApplyEntry(
                    wal_entry, semantic_error)) {
                throw std::runtime_error(
                    "entity/graph WAL outbox pending payload is invalid: " +
                    semantic_error);
            }

            records.push_back(Record{
                std::string(key),
                operation_id,
                std::move(encoded),
                std::move(wal_entry),
            });
            scanned_bytes += value.size();
            return true;
        });
    if (!scan_result) {
        throw std::runtime_error(
            "entity WAL outbox pending scan failed: " +
            scan_result.error().message());
    }
    return records;
}

std::optional<EntityWALOutboxRelay::Record>
EntityWALOutboxRelay::readRecord(uint64_t operation_id) const {
    const auto pending_key = storage::entityWALOutboxPendingKey(operation_id);
    auto pending = storage_->get(pending_key);
    if (!pending) {
        throw std::runtime_error(
            "entity WAL outbox pending read failed: " +
            pending.error().message());
    }
    if (!pending.value()) {
        const auto published_key =
            storage::entityWALOutboxPublishedKey(operation_id);
        auto published = storage_->get(published_key);
        if (!published) {
            throw std::runtime_error(
                "entity WAL outbox published read failed: " +
                published.error().message());
        }
        if (!published.value()) {
            return std::nullopt;
        }
        pending = std::move(published);
    }

    const auto bytes = *pending.value();
    json encoded;
    try {
        encoded = json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "entity WAL outbox target record is not valid JSON: " +
            std::string(error.what()));
    }
    if (!encoded.is_object() ||
        encoded.value("codec", std::string{}) !=
            storage::kEntityWALOutboxCodec ||
        encoded.value("operation_id", uint64_t{0}) != operation_id) {
        throw std::runtime_error(
            "entity WAL outbox target record has invalid identity");
    }

    const auto state = encoded.value("state", std::string{});
    Record record;
    record.operation_id = operation_id;
    record.pending_key = pending_key;
    record.value = std::move(encoded);
    if (state == "published") {
        LSN published_lsn;
        std::string verification_error;
        if (!parsePublishedWALRecord(
                record.value,
                operation_id,
                record.wal_entry,
                published_lsn,
                verification_error) ||
            !wal_manager_->verifyIdempotentPublication(
                record.wal_entry, published_lsn)) {
            throw std::runtime_error(
                "entity WAL outbox published state cannot be reconciled "
                "with the recovered WAL" +
                (verification_error.empty()
                     ? std::string{}
                     : ": " + verification_error));
        }
        return record;
    }
    if (state != "pending") {
        throw std::runtime_error(
            "entity WAL outbox target record has an unsupported state");
    }
    // Reuse the same strict parser through a bounded prefix scan. The direct
    // target is already validated as pending by identity; any malformed wire
    // payload is rejected when the pending scan performs publication.
    return record;
}

void EntityWALOutboxRelay::verifyPublishedRecords() const {
    const auto verification = storage_->scanPrefix(
        storage::kEntityWALOutboxPublishedPrefix,
        [this](
            std::string_view key, std::string_view value) {
            constexpr size_t operation_id_width = 20;
            if (value.size() > config_.max_scan_bytes) {
                throw std::runtime_error(
                    "entity WAL published-state record exceeds its byte bound");
            }
            if (key.size() !=
                    storage::kEntityWALOutboxPublishedPrefix.size() +
                        operation_id_width ||
                !key.starts_with(
                    storage::kEntityWALOutboxPublishedPrefix)) {
                throw std::runtime_error(
                    "entity WAL published-state key has invalid shape");
            }
            uint64_t operation_id = 0;
            const auto* id_begin =
                key.data() +
                storage::kEntityWALOutboxPublishedPrefix.size();
            const auto parsed = std::from_chars(
                id_begin, id_begin + operation_id_width,
                operation_id);
            if (parsed.ec != std::errc{} ||
                parsed.ptr != id_begin + operation_id_width ||
                operation_id == 0) {
                throw std::runtime_error(
                    "entity WAL published-state operation ID is invalid");
            }
            json encoded;
            try {
                encoded = json::parse(value.begin(), value.end());
            } catch (const std::exception& exception) {
                throw std::runtime_error(
                    "entity WAL published-state JSON is corrupt: " +
                    std::string(exception.what()));
            }
            WALEntry entry;
            LSN published_lsn;
            std::string parse_error;
            if (!parsePublishedWALRecord(
                    encoded,
                    operation_id,
                    entry,
                    published_lsn,
                    parse_error)) {
                throw std::runtime_error(
                    "entity WAL published-state record is invalid: " +
                    parse_error);
            }
            if (!wal_manager_->verifyIdempotentPublication(
                    entry, published_lsn)) {
                throw std::runtime_error(
                    "entity WAL published state " +
                    std::to_string(operation_id) +
                    " is absent or mismatched in the recovered WAL");
            }
            return true;
        });
    if (!verification) {
        throw std::runtime_error(
            "entity WAL published-state verification failed: " +
            verification.error().message());
    }
}

EntityWALOutboxPublishResult
EntityWALOutboxRelay::publishRecord(
    const Record& record,
    WALCapacityReservation* capacity_reservation) {
    const auto lsn = wal_manager_->appendIdempotent(
        record.wal_entry, capacity_reservation);
    if (!wal_manager_->flushDurable()) {
        throw std::runtime_error(
            "entity WAL outbox external WAL flush could not be confirmed");
    }
#if defined(THEMIS_TEST_BUILD)
    if (const char* boundary =
            std::getenv("THEMIS_TEST_ENTITY_WAL_PAUSE_AFTER_DURABLE");
        boundary && boundary[0] != '\0') {
        pauseAtDurableOutboxTestBoundary();
    }
#endif
    markPublished(record, lsn);

    EntityWALOutboxPublishResult result;
    result.records_published = 1;
    result.published_lsns.push_back(lsn);
    result.tail_lsn = lsn;
    return result;
}

void EntityWALOutboxRelay::markPublished(
    const Record& record, const LSN& lsn) {
    auto transaction =
        storage_->beginDurableTransaction(
            RocksDBWrapper::TransactionIsolationLevel::ReadCommitted);
    if (!transaction || !transaction->isActive()) {
        throw std::runtime_error(
            "entity WAL outbox could not begin its published-state transaction");
    }
    if (!transaction->getForUpdate(record.pending_key)) {
        throw std::runtime_error(
            "entity WAL outbox could not lock its pending record");
    }
    const auto published_key =
        storage::entityWALOutboxPublishedKey(record.operation_id);
    if (!transaction->getForUpdate(published_key)) {
        throw std::runtime_error(
            "entity WAL outbox could not lock its published record");
    }
    const auto current =
        transaction->getChecked(
            record.pending_key, config_.max_scan_bytes);
    if (!current) {
        throw std::runtime_error(
            "entity WAL outbox published-state read failed: " +
            current.error().message());
    }
    if (!current.value()) {
        throw std::runtime_error(
            "entity WAL outbox pending record disappeared before publication");
    }

    json current_json;
    try {
        current_json =
            json::parse(current.value()->begin(), current.value()->end());
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "entity WAL outbox pending record became corrupt: " +
            std::string(error.what()));
    }
    if (current_json != record.value ||
        current_json.value("state", std::string{}) != "pending") {
        throw std::runtime_error(
            "entity WAL outbox pending record changed before publication");
    }
    const auto existing_published =
        transaction->getChecked(published_key, config_.max_scan_bytes);
    if (!existing_published) {
        throw std::runtime_error(
            "entity WAL outbox published-state precheck failed: " +
            existing_published.error().message());
    }
    if (existing_published.value()) {
        throw std::runtime_error(
            "entity WAL outbox has both pending and published state");
    }

    auto published = current_json;
    published["state"] = "published";
    published["published_at_ms"] = nowMilliseconds();
    published["wal_lsn"] = lsn.toString();
    const auto published_value = published.dump();
    std::vector<uint8_t> bytes(
        published_value.begin(), published_value.end());
    if (!transaction->put(published_key, bytes) ||
        !transaction->del(record.pending_key)) {
        throw std::runtime_error(
            "entity WAL outbox failed to stage published state");
    }
    if (!transaction->commit()) {
        throw std::runtime_error(
            "entity WAL outbox published-state commit outcome is unconfirmed");
    }
}

EntityWALOutboxPublishResult EntityWALOutboxRelay::publishBatch(
    std::vector<Record> records,
    WALCapacityReservation* capacity_reservation) {
    EntityWALOutboxPublishResult result;
    for (const auto& record : records) {
        const bool uses_reservation =
            capacity_reservation &&
            capacity_reservation->containsOperationId(record.operation_id);
        auto record_result = publishRecord(
            record, uses_reservation ? capacity_reservation : nullptr);
        result.records_published += record_result.records_published;
        result.published_lsns.insert(
            result.published_lsns.end(),
            record_result.published_lsns.begin(),
            record_result.published_lsns.end());
        result.tail_lsn = record_result.tail_lsn;
    }
    return result;
}

EntityWALOutboxPublishResult EntityWALOutboxRelay::publishPending() {
    std::lock_guard<std::mutex> lock(mutex_);
    EntityWALOutboxPublishResult result;
    for (;;) {
        auto batch = scanPendingBatch(std::nullopt);
        if (batch.empty()) {
            return result;
        }
        auto batch_result = publishBatch(
            std::move(batch), nullptr);
        result.records_published += batch_result.records_published;
        result.tail_lsn = batch_result.tail_lsn;
    }
}

EntityWALOutboxPublishResult EntityWALOutboxRelay::publishThrough(
    uint64_t operation_id,
    WALCapacityReservation* capacity_reservation) {
    if (operation_id == 0) {
        throw std::invalid_argument(
            "entity WAL outbox operation ID must be positive");
    }
    if (capacity_reservation &&
        capacity_reservation->valid() &&
        !capacity_reservation->hasOperationBindings()) {
        throw std::invalid_argument(
            "entity WAL outbox capacity reservation has no operation bindings");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    EntityWALOutboxPublishResult result;
    for (;;) {
        auto existing = readRecord(operation_id);
        if (existing &&
            existing->value.value("state", std::string{}) == "published") {
            const auto lsn_text =
                existing->value.value("wal_lsn", std::string{});
            auto lsn = LSN::fromString(lsn_text);
            if (lsn.toString() != lsn_text || lsn < LSN(1, 1)) {
                throw std::runtime_error(
                    "entity WAL outbox published LSN is not canonical");
            }
            result.tail_lsn = lsn;
            return result;
        }

        auto batch = scanPendingBatch(operation_id);
        if (batch.empty()) {
            throw std::runtime_error(
                "entity WAL outbox target operation is missing");
        }
        auto batch_result = publishBatch(
            std::move(batch),
            capacity_reservation);
        result.records_published += batch_result.records_published;
        result.tail_lsn = batch_result.tail_lsn;
    }
}

bool EntityWALOutboxRelay::reserveAppendCapacity(
    size_t record_count,
    size_t payload_bytes,
    WALCapacityReservation& reservation,
    std::string& error) const {
    return wal_manager_->reserveAppendCapacity(
        record_count, payload_bytes, reservation, error);
}

}  // namespace themis::sharding
