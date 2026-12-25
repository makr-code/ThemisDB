/**
 * @file changefeed.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/changefeed.h"
#include <stdexcept>
#include "cdc/cdc_error.h"
#include "utils/logger.h"
#include <rocksdb/utilities/transaction_db.h>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/merge_operator.h>
#include <thread>
#include <chrono>
#include <cstring>
#include <rocksdb/merge_operator.h>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/utilities/transaction_db.h>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <charconv>
#include <limits>
#include <rocksdb/write_batch.h>
#ifdef THEMIS_TEST_BUILD
#include <optional>
#endif

#include "cdc/cdc_error.h"
#include "utils/logger.h"

namespace themis {
using namespace themis::cdc;

// ---------------------------------------------------------------------------
// SequenceIncrementOperator
//
// An AssociativeMergeOperator that treats SEQUENCE_KEY as a little-endian
// uint64.  Each Merge operand is a little-endian uint64 delta (always 1 in
// practice).  Handles legacy decimal-string base values for backward
// compatibility with existing deployments.
// ---------------------------------------------------------------------------
namespace {

#ifdef THEMIS_TEST_BUILD
std::mutex changefeed_test_hook_mutex;
std::optional<size_t> list_iterator_failure_after;
std::optional<rocksdb::Status> list_iterator_injected_status;

bool injectListIteratorStatusIfReady(size_t matched_events) {
    std::lock_guard<std::mutex> lock(changefeed_test_hook_mutex);
    if (list_iterator_failure_after.has_value() &&
        matched_events >= *list_iterator_failure_after &&
        !list_iterator_injected_status.has_value()) {
        list_iterator_injected_status =
            rocksdb::Status::IOError("injected CDC list iterator failure");
    }
    return list_iterator_injected_status.has_value();
}

rocksdb::Status takeInjectedListIteratorStatus() {
    std::lock_guard<std::mutex> lock(changefeed_test_hook_mutex);
    rocksdb::Status status = list_iterator_injected_status.value_or(
        rocksdb::Status::OK());
    list_iterator_failure_after.reset();
    list_iterator_injected_status.reset();
    return status;
}
#endif

std::string sequenceValueForLog(const std::string& value) {
    constexpr char kHex[] = "0123456789abcdef";
    constexpr size_t kMaxLoggedBytes = 32;
    std::string hex;
    const size_t bytes_to_log = std::min(value.size(), kMaxLoggedBytes);
    hex.reserve(bytes_to_log * 2 + (value.size() > kMaxLoggedBytes ? 3 : 0));
    for (size_t i = 0; i < bytes_to_log; ++i) {
        const auto byte = static_cast<unsigned char>(value[i]);
        hex.push_back(kHex[byte >> 4]);
        hex.push_back(kHex[byte & 0x0f]);
    }
    if (value.size() > kMaxLoggedBytes) {
        hex += "...";
    }
    return hex;
}

uint64_t parseChangefeedEventKey(std::string_view key,
                                 std::string_view prefix) {
    constexpr size_t kDecimalSequenceWidth = 20;
    if (key.size() != prefix.size() + kDecimalSequenceWidth ||
        key.substr(0, prefix.size()) != prefix) {
        throw std::runtime_error(
            "Changefeed event key has an invalid format: " +
            std::string(key));
    }
    const auto sequence_text = key.substr(prefix.size());
    if (!std::all_of(
            sequence_text.begin(), sequence_text.end(),
            [](unsigned char ch) { return ch >= '0' && ch <= '9'; })) {
        throw std::runtime_error(
            "Changefeed event key has a non-decimal sequence: " +
            std::string(key));
    }
    uint64_t sequence = 0;
    const auto parsed = std::from_chars(
        sequence_text.data(),
        sequence_text.data() + sequence_text.size(),
        sequence);
    if (parsed.ec != std::errc{} ||
        parsed.ptr != sequence_text.data() + sequence_text.size() ||
        sequence == 0) {
        throw std::runtime_error(
            "Changefeed event key has an invalid sequence: " +
            std::string(key));
    }
    return sequence;
}

uint64_t parseChangefeedSequenceValue(std::string_view value) {
    if (value.empty()) {
        throw std::runtime_error(
            "Changefeed sequence counter value is empty");
    }
    uint64_t sequence = 0;
    const auto decimal = std::from_chars(
        value.data(), value.data() + value.size(), sequence);
    if (decimal.ec == std::errc{} &&
        decimal.ptr == value.data() + value.size()) {
        if (sequence == std::numeric_limits<uint64_t>::max()) {
            throw std::runtime_error(
                "Changefeed sequence counter is exhausted");
        }
        return sequence;
    }
    if (value.size() == sizeof(uint64_t)) {
        std::memcpy(&sequence, value.data(), sizeof(sequence));
        if (sequence != std::numeric_limits<uint64_t>::max()) {
            return sequence;
        }
        throw std::runtime_error(
            "Changefeed sequence counter is exhausted");
    }
    throw std::runtime_error(
        "Changefeed sequence counter has an unsupported encoding");
}

std::string checkpointKey(const std::string& checkpoint_id) {
    constexpr size_t kMaxCheckpointIdLength = 128;
    if (checkpoint_id.empty() ||
        checkpoint_id.size() > kMaxCheckpointIdLength) {
        throw std::invalid_argument(
            "Changefeed checkpoint identifier must be 1..128 bytes");
    }
    if (std::any_of(checkpoint_id.begin(), checkpoint_id.end(),
                    [](unsigned char ch) { return ch < 0x20 || ch == 0x7f; })) {
        throw std::invalid_argument(
            "Changefeed checkpoint identifier contains control characters");
    }
    return std::string("changefeed_consumer_checkpoint:") + checkpoint_id;
}

class SequenceIncrementOperator : public rocksdb::AssociativeMergeOperator {
  public:
    // Stateless RocksDB merge operator: no owned resources beyond the base class.
    ~SequenceIncrementOperator() override = default;

    bool Merge(const rocksdb::Slice & /*key*/, const rocksdb::Slice *existing_value, const rocksdb::Slice &value,
               std::string *new_value, rocksdb::Logger * /*logger*/) const override {
        // RocksDB passes immutable operand slices scoped to this callback. The
        // operator stores no mutable shared state, so these reads are thread-safe
        // without additional locking.
        uint64_t base = 0;
        if (existing_value != nullptr && !existing_value->empty()) {
            if (existing_value->size() == sizeof(uint64_t)) {
                // Binary little-endian uint64 (new format)
                memcpy(&base, existing_value->data(), sizeof(uint64_t));
            } else {
                // Legacy decimal-string format (backward compatibility)
                try {
                    base = std::stoull(std::string(existing_value->data(),
                                                   existing_value->size()));
                } catch (const std::string&) {
                    base = 0;
                } catch (const char*) {
                    base = 0;
                } catch (...) {
                    base = 0;
                }
            }
        }

        uint64_t delta = 0;
        if (value.size() == sizeof(uint64_t)) {
            memcpy(&delta, value.data(), sizeof(uint64_t));
        }

        const uint64_t result = base + delta;
        new_value->resize(sizeof(uint64_t));
        memcpy(&(*new_value)[0], &result, sizeof(uint64_t));
        return true;
    }

    const char *Name() const override {
        return "SequenceIncrementOperator";
    }
};

} // anonymous namespace

// ===== ChangeEvent JSON Serialization =====

nlohmann::json Changefeed::ChangeEvent::toJson() const {
    nlohmann::json j;
    j["sequence"] = sequence;

    // Convert ChangeEventType to string
    switch (type) {
        case ChangeEventType::EVENT_PUT:
            j["type"] = "PUT";
            break;
        case ChangeEventType::EVENT_DELETE:
            j["type"] = "DELETE";
            break;
        case ChangeEventType::EVENT_TRANSACTION_COMMIT:
            j["type"] = "TRANSACTION_COMMIT";
            break;
        case ChangeEventType::EVENT_TRANSACTION_ROLLBACK:
            j["type"] = "TRANSACTION_ROLLBACK";
            break;
    }

    j["key"] = key;
    if (value.has_value()) {
        j["value"] = *value;
    } else {
        j["value"] = nullptr;
    }
    j["timestamp_ms"] = timestamp_ms;
    j["metadata"]     = metadata;

    // Before/after document snapshots (optional; only present when enriched)
    if (before_snapshot.has_value()) {
        j["before_snapshot"] = *before_snapshot;
    }
    if (after_snapshot.has_value()) {
        j["after_snapshot"] = *after_snapshot;
    }

    // GDPR redaction marker (only written when true to keep the common case compact)
    if (redacted) {
        j["redacted"] = true;
    }

    return j;
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), uint64_t(), contains(), is_null(), int64_t(), is_string().
 */
Changefeed::ChangeEvent Changefeed::ChangeEvent::fromJson(const nlohmann::json &j) {
    if (!j.is_object()) {
        throw std::invalid_argument(
            "Changefeed event JSON must be an object");
    }
    if (!j.contains("sequence") || !j["sequence"].is_number_unsigned()) {
        throw std::invalid_argument(
            "Changefeed event sequence must be an unsigned integer");
    }
    ChangeEvent event;
    event.sequence = j.at("sequence").get<uint64_t>();
    if (event.sequence == 0) {
        throw std::invalid_argument(
            "Changefeed event sequence must be nonzero");
    }

    // Parse ChangeEventType
    if (!j.contains("type") || !j["type"].is_string()) {
        throw std::invalid_argument(
            "Changefeed event type must be a string");
    }
    const std::string type_str = j.at("type").get<std::string>();
    if (type_str == "PUT") {
        event.type = ChangeEventType::EVENT_PUT;
    } else if (type_str == "DELETE") {
        event.type = ChangeEventType::EVENT_DELETE;
    } else if (type_str == "TRANSACTION_COMMIT") {
        event.type = ChangeEventType::EVENT_TRANSACTION_COMMIT;
    } else if (type_str == "TRANSACTION_ROLLBACK") {
        event.type = ChangeEventType::EVENT_TRANSACTION_ROLLBACK;
    } else {
        throw std::invalid_argument(
            "Changefeed event type is unknown: " + type_str);
    }

    if (!j.contains("key") || !j["key"].is_string()) {
        throw std::invalid_argument(
            "Changefeed event key must be a string");
    }
    event.key = j.at("key").get<std::string>();
    if (event.key.empty()) {
        throw std::invalid_argument(
            "Changefeed event key must not be empty");
    }

    if (j.contains("value") && !j["value"].is_null()) {
        event.value = j["value"].get<std::string>();
    }

    event.timestamp_ms = j.value("timestamp_ms", int64_t(0));

    if (j.contains("metadata")) {
        event.metadata = j["metadata"];
    }

    // Before/after document snapshots (optional enrichment fields)
    if (j.contains("before_snapshot") && j["before_snapshot"].is_string()) {
        event.before_snapshot = j["before_snapshot"].get<std::string>();
    }
    if (j.contains("after_snapshot") && j["after_snapshot"].is_string()) {
        event.after_snapshot = j["after_snapshot"].get<std::string>();
    }

    // GDPR redaction marker
    event.redacted = j.value("redacted", false);

    return event;
}

/**
 * @brief ===== Changefeed Implementation =====
 * @return Return value.
 * @details Implements makeSequenceMergeOperator without additional internal calls.
 */

std::shared_ptr<rocksdb::MergeOperator> Changefeed::makeSequenceMergeOperator() {
    return std::make_shared<SequenceIncrementOperator>();
}

#ifdef THEMIS_TEST_BUILD
void Changefeed::TestHooks::failListIteratorStatusAfter(size_t matched_events) {
    std::lock_guard<std::mutex> lock(changefeed_test_hook_mutex);
    list_iterator_failure_after = matched_events;
    list_iterator_injected_status.reset();
}

void Changefeed::TestHooks::clearListIteratorStatusFailure() noexcept {
    std::lock_guard<std::mutex> lock(changefeed_test_hook_mutex);
    list_iterator_failure_after.reset();
    list_iterator_injected_status.reset();
}
#endif

uint64_t Changefeed::loadInitialSequence() const {
    std::string seq_value = {};
    rocksdb::ReadOptions read_opts;
    rocksdb::Status s;

    if (cf_) {
        s = db_->Get(read_opts, cf_, SEQUENCE_KEY, &seq_value);
    } else {
        s = db_->Get(read_opts, SEQUENCE_KEY, &seq_value);
    }

    if (s.ok()) {
        // Legacy decimal-string format (backward compatibility)
        if (!seq_value.empty()) {
            uint64_t val = 0;
            const auto result = std::from_chars(
                seq_value.data(), seq_value.data() + seq_value.size(), val);
            if (result.ec == std::errc{} &&
                result.ptr == seq_value.data() + seq_value.size() &&
                val < std::numeric_limits<uint64_t>::max()) {
                return val;
            }
        }

        // Binary little-endian uint64 format (new)
        if (seq_value.size() == sizeof(uint64_t)) {
            uint64_t val = 0;
            memcpy(&val, seq_value.data(), sizeof(val));
            if (val < std::numeric_limits<uint64_t>::max()) {
                return val;
            }
        }

        sequence_recovery_errors_.fetch_add(1, std::memory_order_relaxed);
        throw std::runtime_error(
            "Changefeed: corrupt sequence counter; raw_value_hex=" +
            sequenceValueForLog(seq_value));
    }

    if (s.IsNotFound()) {
        rocksdb::ReadOptions event_read_opts;
        std::unique_ptr<rocksdb::Iterator> it(
            cf_ ? db_->NewIterator(event_read_opts, cf_)
                : db_->NewIterator(event_read_opts));
        if (!it) {
            throw std::runtime_error(
                "Changefeed: failed to create recovery iterator");
        }
        it->Seek(KEY_PREFIX);
        if (it->Valid() &&
            it->key().ToString().rfind(KEY_PREFIX, 0) == 0) {
            sequence_recovery_errors_.fetch_add(
                1, std::memory_order_relaxed);
            throw std::runtime_error(
                "Changefeed: sequence counter is missing while events exist");
        }
        if (!it->status().ok()) {
            sequence_recovery_errors_.fetch_add(
                1, std::memory_order_relaxed);
            throw std::runtime_error(
                "Changefeed: failed to verify missing sequence counter: " +
                it->status().ToString());
        }
        std::unique_ptr<rocksdb::Iterator> marker_it(
            cf_ ? db_->NewIterator(event_read_opts, cf_)
                : db_->NewIterator(event_read_opts));
        if (!marker_it) {
            throw std::runtime_error(
                "Changefeed: failed to verify missing sequence counter markers");
        }
        marker_it->Seek(COMPACTED_KEY_PREFIX);
        if (marker_it->Valid() &&
            marker_it->key().ToString().rfind(COMPACTED_KEY_PREFIX, 0) == 0) {
            sequence_recovery_errors_.fetch_add(
                1, std::memory_order_relaxed);
            throw std::runtime_error(
                "Changefeed: sequence counter is missing while gap markers exist");
        }
        if (!marker_it->status().ok()) {
            throw std::runtime_error(
                "Changefeed: failed to verify missing counter markers: " +
                marker_it->status().ToString());
        }
        return 0;
    }

    sequence_recovery_errors_.fetch_add(1, std::memory_order_relaxed);
    throw std::runtime_error(
        "Changefeed: failed to read sequence counter: " + s.ToString());
}

Changefeed::Changefeed(rocksdb::TransactionDB *db, rocksdb::ColumnFamilyHandle *cf, RetentionPolicy retention)
    : db_(db), cf_(cf), retention_policy_(std::move(retention)) {
    if (!db_) {
        throw std::invalid_argument("Changefeed: db cannot be null");
    }

    // Initialise the in-process atomic counter from the persisted value so
    // that sequence numbers are monotonically increasing across restarts.
    const uint64_t initial_sequence = loadInitialSequence();
    sequence_counter_.store(initial_sequence, std::memory_order_relaxed);
    persisted_sequence_.store(initial_sequence, std::memory_order_relaxed);

    // Start retention cleanup if enabled
    if (retention_policy_.enabled) {
        startRetentionCleanup();
    }
}

Changefeed::~Changefeed() noexcept {
    stopRetentionCleanup();
}

std::optional<uint64_t> Changefeed::loadConsumerCheckpoint(
    const std::string& checkpoint_id) const {
    const std::string key = checkpointKey(checkpoint_id);
    std::string value;
    rocksdb::ReadOptions read_opts;
    const rocksdb::Status status = cf_
        ? db_->Get(read_opts, cf_, key, &value)
        : db_->Get(read_opts, key, &value);
    if (status.IsNotFound()) {
        return std::nullopt;
    }
    if (!status.ok()) {
        throw std::runtime_error(
            "Failed to load Changefeed checkpoint '" + checkpoint_id +
            "': " + status.ToString());
    }

    uint64_t sequence = 0;
    const auto begin = value.data();
    const auto end = begin + value.size();
    const auto [parsed, error] = std::from_chars(begin, end, sequence);
    if (error != std::errc{} || parsed != end) {
        throw std::runtime_error(
            "Malformed Changefeed checkpoint '" + checkpoint_id + "'");
    }
    return sequence;
}

bool Changefeed::storeConsumerCheckpoint(
    const std::string& checkpoint_id, uint64_t sequence) {
    const std::string key = checkpointKey(checkpoint_id);
    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    const std::string value = std::to_string(sequence);
    const rocksdb::Status status = cf_
        ? db_->Put(write_opts, cf_, key, value)
        : db_->Put(write_opts, key, value);
    if (!status.ok()) {
        THEMIS_ERROR("Failed to persist Changefeed checkpoint '{}': {}",
                     checkpoint_id, status.ToString());
        return false;
    }
    return true;
}

std::string Changefeed::makeKey(uint64_t sequence) const {
    // Zero-pad sequence for lexicographic ordering
    char buf[128];
    snprintf(buf, sizeof(buf), "%s%020llu", KEY_PREFIX, static_cast<unsigned long long>(sequence));
    return std::string(buf);
}

std::string Changefeed::makeCompactedKey(uint64_t sequence) const {
    char buf[128];
    snprintf(
        buf, sizeof(buf), "%s%020llu",
        COMPACTED_KEY_PREFIX, static_cast<unsigned long long>(sequence));
    return std::string(buf);
}

/**
 * @brief Record Event.
 * @param[in] event Input parameter.
 * @return Return value.
 * @throws error::eventRecordFailed if an error occurs.
 * @details The sequence counter and event are committed by one RocksDB
 *          transaction under the normal asynchronous WAL policy.
 */
Changefeed::ChangeEvent Changefeed::recordEvent(ChangeEvent event) {
    return recordEventAtomically(
        std::move(event), {}, /*synchronous_request=*/false);
}

Changefeed::ChangeEvent Changefeed::recordEventAtomically(
    ChangeEvent event,
    const AtomicEventWriter& stage_additional,
    bool synchronous_request) {
    if (event.key.empty()) {
        throw error::eventRecordFailed(
            "Changefeed: event key must not be empty");
    }
    switch (event.type) {
        case ChangeEventType::EVENT_PUT:
        case ChangeEventType::EVENT_DELETE:
        case ChangeEventType::EVENT_TRANSACTION_COMMIT:
        case ChangeEventType::EVENT_TRANSACTION_ROLLBACK:
            break;
        default:
            throw error::eventRecordFailed(
                "Changefeed: event type is unsupported");
    }

    std::unique_lock<std::mutex> sequence_lock(sequence_persist_mutex_);

    rocksdb::WriteOptions write_options;
    write_options.sync = synchronous_request;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        db_->BeginTransaction(write_options));
    if (!transaction) {
        throw error::eventRecordFailed(
            "Changefeed: failed to begin event transaction");
    }

    rocksdb::ReadOptions read_options;
    std::string persisted_value;
    const rocksdb::Status sequence_status = cf_
        ? transaction->GetForUpdate(
              read_options, cf_, SEQUENCE_KEY, &persisted_value)
        : transaction->GetForUpdate(
              read_options, SEQUENCE_KEY, &persisted_value);
    if (!sequence_status.ok() && !sequence_status.IsNotFound()) {
        throw error::eventRecordFailed(
            "Changefeed: failed to lock sequence counter: " +
            sequence_status.ToString());
    }

    uint64_t base_sequence = 0;
    if (sequence_status.ok() && !persisted_value.empty()) {
        try {
            base_sequence =
                parseChangefeedSequenceValue(persisted_value);
        } catch (const std::exception& error) {
            throw error::eventRecordFailed(
                std::string("Changefeed: malformed locked sequence counter: ") +
                error.what());
        }
    } else if (sequence_status.ok()) {
        throw error::eventRecordFailed(
            "Changefeed: locked sequence counter is empty");
    } else {
        std::unique_ptr<rocksdb::Iterator> event_iterator(
            cf_ ? db_->NewIterator(read_options, cf_)
                : db_->NewIterator(read_options));
        if (!event_iterator) {
            throw error::eventRecordFailed(
                "Changefeed: failed to verify absent sequence counter");
        }
        event_iterator->Seek(KEY_PREFIX);
        if (event_iterator->Valid() &&
            event_iterator->key().ToString().rfind(KEY_PREFIX, 0) == 0) {
            throw error::eventRecordFailed(
                "Changefeed: sequence counter is missing while events exist");
        }
        if (!event_iterator->status().ok()) {
            throw error::eventRecordFailed(
                "Changefeed: failed to verify absent sequence counter: " +
                event_iterator->status().ToString());
        }
        std::unique_ptr<rocksdb::Iterator> marker_iterator(
            cf_ ? db_->NewIterator(read_options, cf_)
                : db_->NewIterator(read_options));
        if (!marker_iterator) {
            throw error::eventRecordFailed(
                "Changefeed: failed to verify missing sequence counter markers");
        }
        marker_iterator->Seek(COMPACTED_KEY_PREFIX);
        if (marker_iterator->Valid() &&
            marker_iterator->key().ToString().rfind(
                COMPACTED_KEY_PREFIX, 0) == 0) {
            throw error::eventRecordFailed(
                "Changefeed: sequence counter is missing while gap markers exist");
        }
        if (!marker_iterator->status().ok()) {
            throw error::eventRecordFailed(
                "Changefeed: failed to verify absent gap markers: " +
                marker_iterator->status().ToString());
        }
    }

    if (base_sequence >= std::numeric_limits<uint64_t>::max() - 1) {
        throw error::eventRecordFailed(
            "Changefeed: sequence counter exhausted");
    }
    event.sequence = base_sequence + 1;

    rocksdb::ReadOptions candidate_read_opts;
    std::string candidate_event_value;
    const auto candidate_event_status = cf_
        ? transaction->GetForUpdate(
              candidate_read_opts, cf_, makeKey(event.sequence),
              &candidate_event_value)
        : transaction->GetForUpdate(
              candidate_read_opts, makeKey(event.sequence),
              &candidate_event_value);
    if (candidate_event_status.ok()) {
        throw error::eventRecordFailed(
            "Changefeed: durable counter is behind an existing event");
    }
    if (!candidate_event_status.IsNotFound()) {
        throw error::eventRecordFailed(
            "Changefeed: failed to verify candidate event key: " +
            candidate_event_status.ToString());
    }
    std::string candidate_marker;
    const auto candidate_marker_status = cf_
        ? transaction->GetForUpdate(
              candidate_read_opts, cf_, makeCompactedKey(event.sequence),
              &candidate_marker)
        : transaction->GetForUpdate(
              candidate_read_opts, makeCompactedKey(event.sequence),
              &candidate_marker);
    if (candidate_marker_status.ok()) {
        throw error::eventRecordFailed(
            "Changefeed: durable counter collides with a gap marker");
    }
    if (!candidate_marker_status.IsNotFound()) {
        throw error::eventRecordFailed(
            "Changefeed: failed to verify candidate gap marker: " +
            candidate_marker_status.ToString());
    }

    // Set timestamp if not set
    if (event.timestamp_ms == 0) {
        auto now           = std::chrono::system_clock::now().time_since_epoch();
        event.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    }

    // Serialize to JSON
    std::string value = event.toJson().dump();
    std::string key   = makeKey(event.sequence);

    std::string sequence_value(sizeof(uint64_t), '\0');
    std::memcpy(
        sequence_value.data(), &event.sequence, sizeof(event.sequence));
    rocksdb::Status status = cf_
        ? transaction->Put(cf_, SEQUENCE_KEY, sequence_value)
        : transaction->Put(SEQUENCE_KEY, sequence_value);
    if (!status.ok()) {
        throw error::eventRecordFailed(
            "Changefeed: failed to stage sequence " +
            status.ToString());
    }

    status = cf_
        ? transaction->Put(cf_, key, value)
        : transaction->Put(key, value);
    if (!status.ok()) {
        throw error::eventRecordFailed(
            "Changefeed: failed to stage event: " + status.ToString());
    }

    if (stage_additional && !stage_additional(*transaction, event)) {
        throw error::eventRecordFailed(
            "Changefeed: additional atomic event writes were aborted");
    }

    status = transaction->Commit();
    if (!status.ok()) {
        THEMIS_ERROR(
            "Failed to commit change event transaction {}: {}",
            event.sequence, status.ToString());
        throw error::eventRecordFailed(status.ToString());
    }

    sequence_counter_.store(event.sequence, std::memory_order_release);
    persisted_sequence_.store(event.sequence, std::memory_order_release);
    sequence_lock.unlock();

    THEMIS_DEBUG("Recorded change event {} (type={}, key={})", event.sequence, static_cast<int>(event.type), event.key);

    notifySubscribers(event);

    return event;
}

std::vector<Changefeed::ChangeEvent> Changefeed::listEvents(const ListOptions &options) const {
    std::vector<ChangeEvent> results;
    if (options.from_sequence == std::numeric_limits<uint64_t>::max()) {
        return results;
    }
    if (options.to_sequence > 0 &&
        options.to_sequence <= options.from_sequence) {
        return results;
    }

    // Long-poll support: wait for events if none available
    if (options.long_poll_ms > 0) {
        uint64_t latest = getLatestSequence();
        if (latest <= options.from_sequence) {
            // No new events, wait
            waitForEvents(options.from_sequence, options.long_poll_ms);
        }
    }

    const rocksdb::Snapshot* raw_snapshot = db_->GetSnapshot();
    if (raw_snapshot == nullptr) {
        throw std::runtime_error(
            "Changefeed: failed to create replay snapshot");
    }
    std::unique_ptr<const rocksdb::Snapshot, std::function<void(
        const rocksdb::Snapshot*)>> snapshot(
            raw_snapshot,
            [this](const rocksdb::Snapshot* value) {
                db_->ReleaseSnapshot(value);
            });

    rocksdb::ReadOptions read_opts;
    read_opts.snapshot = snapshot.get();
    std::string durable_sequence_value;
    const auto sequence_status = cf_
        ? db_->Get(read_opts, cf_, SEQUENCE_KEY, &durable_sequence_value)
        : db_->Get(read_opts, SEQUENCE_KEY, &durable_sequence_value);
    const bool counter_present = sequence_status.ok();
    if (!counter_present && !sequence_status.IsNotFound()) {
        throw std::runtime_error(
            "Changefeed: failed to read replay sequence watermark: " +
            sequence_status.ToString());
    }
    uint64_t durable_high_sequence = 0;
    if (counter_present) {
        try {
            durable_high_sequence =
                parseChangefeedSequenceValue(durable_sequence_value);
        } catch (const std::exception& error) {
            throw std::runtime_error(
                std::string("Changefeed: corrupt replay sequence watermark: ") +
                error.what());
        }
    }
    std::unique_ptr<rocksdb::Iterator> marker_it(
        cf_ ? db_->NewIterator(read_opts, cf_)
            : db_->NewIterator(read_opts));
    if (!marker_it) {
        throw std::runtime_error(
            "Changefeed: failed to inspect gap marker watermark");
    }
    marker_it->SeekForPrev(
        makeCompactedKey(std::numeric_limits<uint64_t>::max() - 1));
    if (marker_it->Valid()) {
        const auto marker_key = marker_it->key().ToString();
        if (marker_key.rfind(COMPACTED_KEY_PREFIX, 0) == 0) {
            const auto marker_sequence =
                parseChangefeedEventKey(
                    marker_key, COMPACTED_KEY_PREFIX);
            if (marker_sequence > durable_high_sequence) {
                throw std::runtime_error(
                    "Changefeed gap marker sequence " +
                    std::to_string(marker_sequence) +
                    " exceeds durable snapshot watermark " +
                    std::to_string(durable_high_sequence));
            }
            const auto marker_value = marker_it->value().ToString();
            if (marker_value != "compacted" &&
                marker_value != "retention") {
                throw std::runtime_error(
                    "Changefeed gap marker has an unknown classification");
            }
        }
    }
    if (!marker_it->status().ok()) {
        throw std::runtime_error(
            "Changefeed gap marker scan failed: " +
            marker_it->status().ToString());
    }
    std::unique_ptr<rocksdb::Iterator> it;

    if (cf_) {
        it.reset(db_->NewIterator(read_opts, cf_));
    } else {
        it.reset(db_->NewIterator(read_opts));
    }
    if (!it) {
        throw std::runtime_error("Changefeed iterator creation failed");
    }

    // Start from requested sequence
    std::string start_key = makeKey(options.from_sequence + 1);
    it->Seek(start_key);

    size_t count = 0;
    uint64_t expected_sequence = options.from_sequence + 1;
    for (; it->Valid(); it->Next()) {
        std::string key = it->key().ToString();

        // Stop if we've left the changefeed prefix
        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        // Check limit before parsing
        if (count >= options.limit) {
            break;
        }

        const uint64_t key_sequence =
            parseChangefeedEventKey(key, KEY_PREFIX);
        if (!counter_present) {
            throw std::runtime_error(
                "Changefeed replay sequence watermark is missing");
        }
        if (key_sequence > durable_high_sequence) {
            throw std::runtime_error(
                "Changefeed replay event sequence " +
                std::to_string(key_sequence) +
                " exceeds durable snapshot watermark " +
                std::to_string(durable_high_sequence));
        }
        if (key_sequence != expected_sequence) {
            for (uint64_t missing = expected_sequence;
                 missing < key_sequence;
                 ++missing) {
                std::string marker;
                const auto marker_status = cf_
                    ? db_->Get(
                          read_opts, cf_, makeCompactedKey(missing), &marker)
                    : db_->Get(
                          read_opts, makeCompactedKey(missing), &marker);
                if (marker_status.IsNotFound()) {
                    throw std::runtime_error(
                        "Changefeed replay gap: expected sequence " +
                        std::to_string(expected_sequence) + ", found " +
                        std::to_string(key_sequence));
                }
                if (!marker_status.ok()) {
                    throw std::runtime_error(
                        "Changefeed replay compaction marker read failed: " +
                        marker_status.ToString());
                }
                if (marker != "compacted") {
                    throw std::runtime_error(
                        "Changefeed replay cannot cross retention gap at " +
                        std::to_string(missing));
                }
            }
        }
        expected_sequence =
            key_sequence == std::numeric_limits<uint64_t>::max()
                ? key_sequence
                : key_sequence + 1;

        if (options.to_sequence > 0 &&
            key_sequence > options.to_sequence) {
            break;
        }

        nlohmann::json j;
        ChangeEvent event;
        try {
            j = nlohmann::json::parse(it->value().ToString());
            event = ChangeEvent::fromJson(j);
        } catch (const std::exception& e) {
            throw std::runtime_error(
                "changefeed event parse failed at " + key + ": " + e.what());
        }
        if (event.sequence != key_sequence) {
            throw std::runtime_error(
                "Changefeed event sequence " +
                std::to_string(event.sequence) +
                " does not match storage key " + key);
        }

        // Apply filters
        bool matches = true;

        if (options.key_prefix.has_value() && event.key.find(*options.key_prefix) != 0) {
            matches = false;
        }

        // Multi-type filter takes precedence; fall back to legacy single-type filter
        if (!options.event_types.empty()) {
            if (options.event_types.find(event.type) == options.event_types.end()) {
                matches = false;
            }
        } else if (options.event_type.has_value() && event.type != *options.event_type) {
            matches = false;
        }

        if (matches) {
            results.push_back(event);
            count++;
#ifdef THEMIS_TEST_BUILD
            if (injectListIteratorStatusIfReady(count)) {
                break;
            }
#endif
        }
    }

    rocksdb::Status status = it->status();
#ifdef THEMIS_TEST_BUILD
    const rocksdb::Status injected_status = takeInjectedListIteratorStatus();
    if (!injected_status.ok()) {
        status = injected_status;
    }
#endif
    if (!status.ok()) {
        throw std::runtime_error(
            "changefeed iterator failed: " + status.ToString());
    }
    if (count < options.limit) {
        const uint64_t target_high =
            options.to_sequence > 0
                ? std::min(options.to_sequence, durable_high_sequence)
                : durable_high_sequence;
        for (uint64_t missing = expected_sequence;
             missing <= target_high;
             ++missing) {
            std::string marker;
            const auto marker_status = cf_
                ? db_->Get(
                      read_opts, cf_, makeCompactedKey(missing), &marker)
                : db_->Get(read_opts, makeCompactedKey(missing), &marker);
            if (marker_status.IsNotFound()) {
                throw std::runtime_error(
                    "Changefeed replay ended before durable sequence " +
                    std::to_string(target_high) +
                    "; uncompacted sequence " +
                    std::to_string(missing) + " is missing");
            }
            if (!marker_status.ok()) {
                throw std::runtime_error(
                    "Changefeed replay tail marker read failed: " +
                    marker_status.ToString());
            }
            if (marker != "compacted") {
                throw std::runtime_error(
                    "Changefeed replay ended in retention gap at sequence " +
                    std::to_string(missing));
            }
            if (missing == std::numeric_limits<uint64_t>::max()) {
                break;
            }
        }
    }
    return results;
}

std::vector<Changefeed::ChangeEvent> Changefeed::listEvents() const {
    return listEvents(ListOptions{});
}

uint64_t Changefeed::getLatestSequence() const {
    return loadInitialSequence();
}

bool Changefeed::waitForEvents(uint64_t from_sequence, uint32_t timeout_ms) const {
    // Simple polling implementation (production would use event notifications)
    auto start   = std::chrono::steady_clock::now();
    auto timeout = std::chrono::milliseconds(timeout_ms);

    while (true) {
        uint64_t latest = getLatestSequence();
        if (latest > from_sequence) {
            return true; // New events available
        }

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (elapsed >= timeout) {
            return false; // Timeout
        }

        // Sleep for a short interval before checking again
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

Changefeed::Stats Changefeed::getStats() const {
    Stats stats{};
    stats.latest_sequence = getLatestSequence();
    stats.sequence_recovery_errors =
        sequence_recovery_errors_.load(std::memory_order_relaxed);
    stats.watermarks      = getWatermarks();

    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it;

    if (cf_) {
        it.reset(db_->NewIterator(read_opts, cf_));
    } else {
        it.reset(db_->NewIterator(read_opts));
    }

    it->Seek(KEY_PREFIX);

    for (; it->Valid(); it->Next()) {
        std::string key = it->key().ToString();

        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        stats.total_events++;
        stats.total_size_bytes += it->key().size() + it->value().size();
    }

    return stats;
}

/**
 * @brief Clear.
 * @details Calls: reset(), NewIterator(), Seek(), Valid(), Next(), key(), ToString(), compare().
 */
void Changefeed::clear() {
    std::lock_guard<std::mutex> sequence_lock(sequence_persist_mutex_);
    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    write_opts.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        db_->BeginTransaction(write_opts));
    if (!transaction) {
        throw error::dbOperationFailed(
            "Clear changefeed", "failed to begin transaction");
    }
    rocksdb::ReadOptions read_opts;
    std::string locked_sequence;
    const auto lock_status = cf_
        ? transaction->GetForUpdate(
              read_opts, cf_, SEQUENCE_KEY, &locked_sequence)
        : transaction->GetForUpdate(
              read_opts, SEQUENCE_KEY, &locked_sequence);
    if (!lock_status.ok() && !lock_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Lock changefeed sequence", lock_status.ToString());
    }

    std::unique_ptr<rocksdb::Iterator> it(
        cf_ ? db_->NewIterator(read_opts, cf_)
            : db_->NewIterator(read_opts));
    if (!it) {
        throw error::dbOperationFailed(
            "Scan changefeed for clear",
            "failed to create iterator after counter lock");
    }
    it->Seek(KEY_PREFIX);

    size_t count = 0;
    for (; it->Valid(); it->Next()) {
        std::string key = it->key().ToString();

        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        const rocksdb::Status status = cf_
            ? transaction->Delete(cf_, key)
            : transaction->Delete(key);
        if (!status.ok()) {
            throw error::dbOperationFailed(
                "Stage changefeed clear", status.ToString());
        }
        ++count;
    }
    if (!it->status().ok()) {
        throw error::dbOperationFailed(
            "Scan changefeed for clear", it->status().ToString());
    }

    std::unique_ptr<rocksdb::Iterator> compacted_it(
        cf_ ? db_->NewIterator(read_opts, cf_)
            : db_->NewIterator(read_opts));
    if (!compacted_it) {
        throw error::dbOperationFailed(
            "Scan compacted changefeed markers",
            "failed to create iterator");
    }
    compacted_it->Seek(COMPACTED_KEY_PREFIX);
    for (; compacted_it->Valid(); compacted_it->Next()) {
        const auto key = compacted_it->key().ToString();
        if (key.rfind(COMPACTED_KEY_PREFIX, 0) != 0) {
            break;
        }
        const auto status = cf_
            ? transaction->Delete(cf_, key)
            : transaction->Delete(key);
        if (!status.ok()) {
            throw error::dbOperationFailed(
                "Clear compacted changefeed marker", status.ToString());
        }
    }
    if (!compacted_it->status().ok()) {
        throw error::dbOperationFailed(
            "Scan compacted changefeed markers",
            compacted_it->status().ToString());
    }

    const uint64_t zero = 0;
    const std::string zero_bytes(reinterpret_cast<const char *>(&zero), sizeof(zero));
    const auto reset_status = cf_
        ? transaction->Put(cf_, SEQUENCE_KEY, zero_bytes)
        : transaction->Put(SEQUENCE_KEY, zero_bytes);
    if (!reset_status.ok()) {
        throw error::dbOperationFailed(
            "Reset changefeed sequence", reset_status.ToString());
    }
    const auto commit_status = transaction->Commit();
    if (!commit_status.ok()) {
        throw error::dbOperationFailed(
            "Commit changefeed clear", commit_status.ToString());
    }
    sequence_counter_.store(0, std::memory_order_release);
    persisted_sequence_.store(0, std::memory_order_release);

    THEMIS_INFO("Cleared {} change events", count);
}

Changefeed::ChangeEvent Changefeed::getEvent(uint64_t sequence) const {
    std::string key = makeKey(sequence);
    std::string value = {};
    rocksdb::ReadOptions read_opts;
    rocksdb::Status s;

    if (cf_) {
        s = db_->Get(read_opts, cf_, key, &value);
    } else {
        s = db_->Get(read_opts, key, &value);
    }

    if (!s.ok()) {
        throw error::dbOperationFailed("getEvent", s.ToString());
    }

    try {
        nlohmann::json j = nlohmann::json::parse(value);
        auto event = ChangeEvent::fromJson(j);
        if (event.sequence != sequence) {
            throw std::runtime_error(
                "Changefeed event sequence does not match requested key");
        }
        return event;
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "changefeed event parse failed at " + key + ": " + error.what());
    }
}

/**
 * @brief Compact By Key.
 * @return Return value.
 * @details Calls: reset(), NewIterator(), Seek(), Valid(), Next(), key(), ToString(), compare().
 */
Changefeed::CompactionResult Changefeed::compactByKey() {
    CompactionResult result;

    std::lock_guard<std::mutex> sequence_lock(sequence_persist_mutex_);
    rocksdb::ReadOptions read_opts;
    rocksdb::WriteOptions write_opts;
    std::unique_ptr<rocksdb::Transaction> publication_fence(
        db_->BeginTransaction(write_opts));
    if (!publication_fence) {
        throw error::dbOperationFailed(
            "Compact changefeed", "failed to begin publication fence");
    }
    std::string sequence_value;
    const auto lock_status = cf_
        ? publication_fence->GetForUpdate(
              read_opts, cf_, SEQUENCE_KEY, &sequence_value)
        : publication_fence->GetForUpdate(
              read_opts, SEQUENCE_KEY, &sequence_value);
    if (!lock_status.ok() && !lock_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Compact changefeed", lock_status.ToString());
    }

    // Phase 1: Scan all events and record the latest sequence per document key.
    // Use the rocksdb key string as the storage key (not the document key) to
    // iterate in sequence order so we naturally see events oldest-first.
    std::unordered_map<std::string, uint64_t> latest_seq_per_doc_key;

    {
        std::unique_ptr<rocksdb::Iterator> it = {};

        if (cf_) {
            it.reset(db_->NewIterator(read_opts, cf_));
        } else {
            it.reset(db_->NewIterator(read_opts));
        }

        it->Seek(KEY_PREFIX);
        for (; it->Valid(); it->Next()) {
            std::string k = it->key().ToString();
            if (k.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
                break;
            }

            result.events_scanned++;
            try {
                nlohmann::json j = nlohmann::json::parse(it->value().ToString());
                ChangeEvent ev   = ChangeEvent::fromJson(j);
                // Always overwrite: later iterations have higher sequence numbers
                // because we iterate in key (sequence) order.
                latest_seq_per_doc_key[ev.key] = ev.sequence;
            } catch (const std::exception &e) {
                throw std::runtime_error(
                    "compactByKey: failed to parse event at " + k + ": " +
                    e.what());
            }
        }
        if (!it->status().ok()) {
            throw error::dbOperationFailed(
                "Scan changefeed compaction phase one",
                it->status().ToString());
        }
    }

    // Phase 2: Re-scan and delete any event that is NOT the latest for its key,
    // unless it is a DELETE event (tombstone must be preserved for consumers).
    {
        std::unique_ptr<rocksdb::Iterator> it = {};

        if (cf_) {
            it.reset(db_->NewIterator(read_opts, cf_));
        } else {
            it.reset(db_->NewIterator(read_opts));
        }

        it->Seek(KEY_PREFIX);
        std::unordered_set<std::string> compacted_keys;

        for (; it->Valid(); it->Next()) {
            std::string k = it->key().ToString();
            if (k.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
                break;
            }

            try {
                nlohmann::json j = nlohmann::json::parse(it->value().ToString());
                ChangeEvent ev   = ChangeEvent::fromJson(j);

                auto it_latest = latest_seq_per_doc_key.find(ev.key);
                if (it_latest == latest_seq_per_doc_key.end()) {
                    // This can happen if the event was added after Phase 1 scan,
                    // or if Phase 1 failed to parse it.  Conservatively keep it.
                    THEMIS_WARN("compactByKey: doc key '{}' not found in phase-1 map; "
                                "retaining event seq={}",
                                ev.key, ev.sequence);
                    result.events_retained++;
                    continue;
                }

                bool is_latest = (ev.sequence == it_latest->second);
                bool is_delete = (ev.type == ChangeEventType::EVENT_DELETE);

                if (!is_latest && !is_delete) {
                    rocksdb::WriteBatch batch;
                    if (cf_) {
                        batch.Delete(cf_, k);
                        batch.Put(
                            cf_, makeCompactedKey(ev.sequence), "compacted");
                    } else {
                        batch.Delete(k);
                        batch.Put(
                            makeCompactedKey(ev.sequence), "compacted");
                    }
                    write_opts.sync = true;
                    write_opts.disableWAL = false;
                    const auto status = db_->Write(write_opts, &batch);
                    if (status.ok()) {
                        result.events_deleted++;
                        compacted_keys.insert(ev.key);
                    } else {
                        THEMIS_WARN(
                            "compactByKey: failed to compact event {}: {}",
                            k, status.ToString());
                        result.events_retained++;
                    }
                } else {
                    result.events_retained++;
                }
            } catch (const std::exception &e) {
                throw std::runtime_error(
                    "compactByKey: failed to parse event at " + k + ": " +
                    e.what());
            }
        }
        if (!it->status().ok()) {
            throw error::dbOperationFailed(
                "Scan changefeed compaction phase two",
                it->status().ToString());
        }

        result.keys_compacted = compacted_keys.size();
    }

    THEMIS_INFO("compactByKey: scanned={} deleted={} keys_compacted={} retained={}", result.events_scanned,
                result.events_deleted, result.keys_compacted, result.events_retained);
    return result;
}

/**
 * @brief Redact By Key Prefix.
 * @param[in] key_prefix Input parameter.
 * @return Return value.
 * @throws error::invalidArgument if an error occurs.
 * @details Calls: empty(), reset(), NewIterator(), Seek(), makeKey(), Valid(), Next(), key().
 */
Changefeed::RedactionResult Changefeed::redactByKeyPrefix(const std::string &key_prefix) {
    if (key_prefix.empty()) {
        throw error::invalidArgument("redactByKeyPrefix: key_prefix cannot be empty");
    }

    RedactionResult result;

    rocksdb::ReadOptions read_opts;
    rocksdb::WriteOptions write_opts;
    std::unique_ptr<rocksdb::Iterator> it;

    if (cf_) {
        it.reset(db_->NewIterator(read_opts, cf_));
    } else {
        it.reset(db_->NewIterator(read_opts));
    }

    // Seek to the first changefeed entry (sequence 1)
    it->Seek(makeKey(1));

    for (; it->Valid(); it->Next()) {
        const std::string rocksdb_key = it->key().ToString();

        // Stop as soon as we leave the changefeed key-space
        if (rocksdb_key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        result.events_scanned++;

        try {
            nlohmann::json j  = nlohmann::json::parse(it->value().ToString());
            ChangeEvent event = ChangeEvent::fromJson(j);

            // Skip events whose key does not start with key_prefix
            if (event.key.compare(0,key_prefix.size(), key_prefix) != 0) {
                continue;
            }

            // Skip events that are already redacted
            if (event.redacted) {
                continue;
            }

            // Scrub PII-bearing fields; preserve audit-critical fields
            const std::string affected_key = event.key;
            event.value                    = "[REDACTED]";
            event.before_snapshot          = std::nullopt;
            event.after_snapshot           = std::nullopt;
            event.redacted                 = true;

            const std::string new_value = event.toJson().dump();
            rocksdb::Status s;
            if (cf_) {
                s = db_->Put(write_opts, cf_, rocksdb_key, new_value);
            } else {
                s = db_->Put(write_opts, rocksdb_key, new_value);
            }

            if (!s.ok()) {
                THEMIS_ERROR("redactByKeyPrefix: failed to overwrite event {}: {}", rocksdb_key, s.ToString());
                continue;
            }

            result.events_redacted++;
            result.affected_keys.push_back(affected_key);

        } catch (const std::exception &e) {
            THEMIS_WARN("redactByKeyPrefix: failed to parse event at {}: {}", rocksdb_key, e.what());
        }
    }

    THEMIS_INFO("redactByKeyPrefix: key_prefix='{}' scanned={} redacted={}", key_prefix, result.events_scanned,
                result.events_redacted);
    return result;
}

/**
 * @brief Delete Old Events.
 * @param[in] before_sequence Input parameter.
 * @return Return value.
 * @details Calls: reset(), NewIterator(), Seek(), Valid(), Next(), key(), ToString(), compare().
 */
size_t Changefeed::deleteOldEvents(uint64_t before_sequence) {
    std::lock_guard<std::mutex> sequence_lock(sequence_persist_mutex_);
    rocksdb::ReadOptions read_opts;
    rocksdb::WriteOptions write_opts;
    std::unique_ptr<rocksdb::Transaction> publication_fence(
        db_->BeginTransaction(write_opts));
    if (!publication_fence) {
        throw error::dbOperationFailed(
            "Delete old changefeed events",
            "failed to begin publication fence");
    }
    std::string sequence_value;
    const auto lock_status = cf_
        ? publication_fence->GetForUpdate(
              read_opts, cf_, SEQUENCE_KEY, &sequence_value)
        : publication_fence->GetForUpdate(
              read_opts, SEQUENCE_KEY, &sequence_value);
    if (!lock_status.ok() && !lock_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Lock changefeed sequence for retention",
            lock_status.ToString());
    }

    std::unique_ptr<rocksdb::Iterator> it;

    if (cf_) {
        it.reset(db_->NewIterator(read_opts, cf_));
    } else {
        it.reset(db_->NewIterator(read_opts));
    }

    it->Seek(KEY_PREFIX);

    size_t count = 0;
    for (; it->Valid(); it->Next()) {
        std::string key = it->key().ToString();

        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        try {
            nlohmann::json j  = nlohmann::json::parse(it->value().ToString());
            ChangeEvent event = ChangeEvent::fromJson(j);

            if (event.sequence < before_sequence) {
                rocksdb::WriteBatch batch;
                if (cf_) {
                    batch.Delete(cf_, key);
                    batch.Put(
                        cf_, makeCompactedKey(event.sequence), "retention");
                } else {
                    batch.Delete(key);
                    batch.Put(
                        makeCompactedKey(event.sequence), "retention");
                }
                write_opts.sync = true;
                write_opts.disableWAL = false;
                const auto status = db_->Write(write_opts, &batch);
                if (status.ok()) {
                    count++;
                }
            }
        } catch (const std::exception &e) {
            THEMIS_WARN("Failed to parse change event for deletion: {}", e.what());
            continue;
        }
    }
    if (!it->status().ok()) {
        throw error::dbOperationFailed(
            "Scan changefeed retention range", it->status().ToString());
    }

    THEMIS_INFO("Deleted {} old change events (before sequence {})", count, before_sequence);
    return count;
}

Changefeed::Watermarks Changefeed::getWatermarks() const {
    Watermarks wm{};
    wm.low_watermark       = 0;
    wm.high_watermark      = 0;
    wm.oldest_timestamp_ms = 0;
    wm.newest_timestamp_ms = 0;

    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it;

    if (cf_) {
        it.reset(db_->NewIterator(read_opts, cf_));
    } else {
        it.reset(db_->NewIterator(read_opts));
    }

    // Find first (oldest) event
    it->Seek(KEY_PREFIX);
    if (it->Valid()) {
        std::string key = it->key().ToString();
        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) == 0) {
            try {
                nlohmann::json j       = nlohmann::json::parse(it->value().ToString());
                ChangeEvent event      = ChangeEvent::fromJson(j);
                wm.low_watermark       = event.sequence;
                wm.oldest_timestamp_ms = event.timestamp_ms;
            } catch (const std::exception &e) {
                THEMIS_WARN("Failed to parse oldest event: {}", e.what());
            }
        }
    }

    // Find last (newest) event - iterate to end
    it->SeekToLast();
    while (it->Valid()) {
        std::string key = it->key().ToString();
        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) == 0) {
            try {
                nlohmann::json j       = nlohmann::json::parse(it->value().ToString());
                ChangeEvent event      = ChangeEvent::fromJson(j);
                wm.high_watermark      = event.sequence;
                wm.newest_timestamp_ms = event.timestamp_ms;
                break;
            } catch (const std::exception &e) {
                THEMIS_WARN("Failed to parse newest event: {}", e.what());
                it->Prev();
            }
        } else {
            it->Prev();
        }
    }

    return wm;
}

/**
 * @brief Delete Old Events By Timestamp.
 * @param[in] before_timestamp_ms Input parameter.
 * @return Return value.
 * @details Calls: reset(), NewIterator(), Seek(), Valid(), Next(), key(), ToString(), compare().
 */
size_t Changefeed::deleteOldEventsByTimestamp(int64_t before_timestamp_ms) {
    std::lock_guard<std::mutex> sequence_lock(sequence_persist_mutex_);
    rocksdb::ReadOptions read_opts;
    rocksdb::WriteOptions write_opts;
    std::unique_ptr<rocksdb::Transaction> publication_fence(
        db_->BeginTransaction(write_opts));
    if (!publication_fence) {
        throw error::dbOperationFailed(
            "Delete timestamp-expired changefeed events",
            "failed to begin publication fence");
    }
    std::string sequence_value;
    const auto lock_status = cf_
        ? publication_fence->GetForUpdate(
              read_opts, cf_, SEQUENCE_KEY, &sequence_value)
        : publication_fence->GetForUpdate(
              read_opts, SEQUENCE_KEY, &sequence_value);
    if (!lock_status.ok() && !lock_status.IsNotFound()) {
        throw error::dbOperationFailed(
            "Lock changefeed sequence for timestamp retention",
            lock_status.ToString());
    }

    std::unique_ptr<rocksdb::Iterator> it;

    if (cf_) {
        it.reset(db_->NewIterator(read_opts, cf_));
    } else {
        it.reset(db_->NewIterator(read_opts));
    }

    it->Seek(KEY_PREFIX);

    size_t count = 0;
    for (; it->Valid(); it->Next()) {
        std::string key = it->key().ToString();

        if (key.compare(0, strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        try {
            nlohmann::json j  = nlohmann::json::parse(it->value().ToString());
            ChangeEvent event = ChangeEvent::fromJson(j);

            if (event.timestamp_ms < before_timestamp_ms) {
                rocksdb::WriteBatch batch;
                if (cf_) {
                    batch.Delete(cf_, key);
                    batch.Put(
                        cf_, makeCompactedKey(event.sequence), "retention");
                } else {
                    batch.Delete(key);
                    batch.Put(
                        makeCompactedKey(event.sequence), "retention");
                }
                write_opts.sync = true;
                write_opts.disableWAL = false;
                const auto status = db_->Write(write_opts, &batch);
                if (status.ok()) {
                    count++;
                }
            }
        } catch (const std::exception &e) {
            THEMIS_WARN("Failed to parse change event for deletion: {}", e.what());
            continue;
        }
    }
    if (!it->status().ok()) {
        throw error::dbOperationFailed(
            "Scan changefeed timestamp retention range",
            it->status().ToString());
    }

    THEMIS_INFO("Deleted {} old change events (before timestamp {})", count, before_timestamp_ms);
    return count;
}

/**
 * @brief Apply Retention Policy.
 * @return Return value.
 * @details Calls: plk(), getStats(), count(), std::chrono::system_clock::now(), time_since_epoch(), deleteOldEventsByTimestamp(), THEMIS_DEBUG(), deleteOldEvents().
 */
size_t Changefeed::applyRetentionPolicy() {
    // Take a local snapshot of the policy under the lock to avoid data races
    // with concurrent calls to updateRetentionPolicy().
    RetentionPolicy policy;
    {
        std::lock_guard<std::mutex> plk(retention_mutex_);
        policy = retention_policy_;
    }

    if (!policy.enabled) {
        return 0;
    }

    size_t total_deleted = 0;

    // Get current stats
    auto stats = getStats();
    auto wm    = stats.watermarks;

    // Apply time-based retention
    if (policy.max_age_hours.count() > 0) {
        auto now       = std::chrono::system_clock::now().time_since_epoch();
        auto now_ms    = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        auto cutoff_ms = now_ms - std::chrono::duration_cast<std::chrono::milliseconds>(policy.max_age_hours).count();

        size_t deleted_by_time = deleteOldEventsByTimestamp(cutoff_ms);
        total_deleted += deleted_by_time;
        THEMIS_DEBUG("Retention: deleted {} events older than {}ms", deleted_by_time, cutoff_ms);
    }

    // Apply count-based retention
    if (stats.total_events > policy.max_event_count) {
        // Delete oldest events to get under the limit
        size_t to_delete         = stats.total_events - policy.max_event_count;
        uint64_t cutoff_sequence = wm.low_watermark + to_delete;

        size_t deleted_by_count = deleteOldEvents(cutoff_sequence);
        total_deleted += deleted_by_count;
        THEMIS_DEBUG("Retention: deleted {} events to maintain count limit", deleted_by_count);
    }

    // Apply size-based retention
    if (stats.total_size_bytes > policy.max_size_bytes) {
        // Estimate how many events to delete based on average event size
        size_t avg_event_size = stats.total_events > 0 ? (stats.total_size_bytes / stats.total_events) : 1024;
        size_t excess_bytes   = stats.total_size_bytes - policy.max_size_bytes;

        // Add buffer to ensure we get under the limit (account for estimation error)
        constexpr size_t SIZE_RETENTION_BUFFER_EVENTS = 100;
        size_t events_to_delete                       = (excess_bytes / avg_event_size) + SIZE_RETENTION_BUFFER_EVENTS;

        uint64_t cutoff_sequence = wm.low_watermark + events_to_delete;
        size_t deleted_by_size   = deleteOldEvents(cutoff_sequence);
        total_deleted += deleted_by_size;
        THEMIS_DEBUG("Retention: deleted {} events to maintain size limit", deleted_by_size);
    }

    if (total_deleted > 0) {
        THEMIS_INFO("Retention policy applied: deleted {} total events", total_deleted);
    }

    return total_deleted;
}

/**
 * @brief Update Retention Policy.
 * @param[in] policy Input parameter.
 * @details Calls: lock(), THEMIS_INFO(), count(), startRetentionCleanup(), stopRetentionCleanup(), notify_all().
 */
void Changefeed::updateRetentionPolicy(const RetentionPolicy &policy) {
    bool was_enabled = 0;
    {
        std::lock_guard<std::mutex> lock(retention_mutex_);
        was_enabled       = retention_policy_.enabled;
        retention_policy_ = policy;
    }
    THEMIS_INFO("RetentionPolicy updated: enabled={} max_age_hours={} max_event_count={} compact_on_cleanup={}",
                policy.enabled, policy.max_age_hours.count(), policy.max_event_count, policy.compact_on_cleanup);

    if (policy.enabled && !was_enabled) {
        // Retention was disabled; start the background cleanup thread now.
        startRetentionCleanup();
    } else if (!policy.enabled && was_enabled) {
        // Retention was enabled; stop the background cleanup thread.
        stopRetentionCleanup();
    } else if (policy.enabled) {
        // Policy remains enabled but settings may have changed (e.g. new interval).
        // Wake the thread so it picks up the updated configuration immediately.
        retention_cv_.notify_all();
    }
}

Changefeed::RetentionPolicy Changefeed::getRetentionPolicy() const {
    /**
     * @brief Lock.
     * @param[in] retention_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(retention_mutex_);
    return retention_policy_;
}

/**
 * @brief Start Retention Cleanup.
 * @details Calls: exchange(), THEMIS_WARN(), std::thread(), lk(), THEMIS_INFO(), count().
 */
void Changefeed::startRetentionCleanup() {
    if (retention_thread_running_.exchange(true)) {
        THEMIS_WARN("Retention cleanup thread already running");
        return;
    }

    retention_thread_ = std::thread(&Changefeed::retentionCleanupThread, this);
    {
        std::lock_guard<std::mutex> lk(retention_mutex_);
        THEMIS_INFO("Started retention cleanup thread (interval: {}min)", retention_policy_.cleanup_interval.count());
    }
}

/**
 * @brief Stop Retention Cleanup.
 * @details Calls: exchange(), notify_all(), joinable(), join(), THEMIS_INFO().
 */
void Changefeed::stopRetentionCleanup() {
    if (!retention_thread_running_.exchange(false)) {
        return;
    }

    retention_cv_.notify_all();

    if (retention_thread_.joinable()) {
        // Safe blocking join: the stop flag is already cleared and notify_all()
        // wakes both the normal cleanup wait and the error-backoff wait below,
        // so the worker has no indefinite blocking point after shutdown begins.
        retention_thread_.join();
    }

    THEMIS_INFO("Stopped retention cleanup thread");
}

bool Changefeed::isRetentionCleanupRunning() const noexcept {
    return retention_thread_running_.load();
}

/**
 * @brief Retention Cleanup Thread.
 * @details Calls: load(), applyRetentionPolicy(), plk(), compactByKey(), THEMIS_DEBUG(), lock(), wait_for(), THEMIS_ERROR().
 */
void Changefeed::retentionCleanupThread() {
    constexpr int ERROR_RETRY_DELAY_SECONDS = 60;

    while (retention_thread_running_.load()) {
        try {
            // Apply TTL/count/size-based retention
            applyRetentionPolicy();

            // Take a local copy of the policy fields we need, holding the lock
            bool do_compact = {};
            {
                std::lock_guard<std::mutex> plk(retention_mutex_);
                do_compact = retention_policy_.compact_on_cleanup;
            }

            // If configured, also compact superseded entries by key
            if (do_compact) {
                auto cr = compactByKey();
                THEMIS_DEBUG("Retention compact pass: deleted={} keys_compacted={}", cr.events_deleted,
                             cr.keys_compacted);
            }

            // Wait for next cleanup interval
            std::unique_lock<std::mutex> lock(retention_mutex_);
            retention_cv_.wait_for(lock, retention_policy_.cleanup_interval,
                                   [this]() { return !retention_thread_running_.load(); });
        } catch (const std::exception &e) {
            THEMIS_ERROR("Error in retention cleanup thread: {}", e.what());
            // Wait with the condition variable so shutdown can interrupt the
            // retry delay instead of leaving stopRetentionCleanup() blocked.
            std::unique_lock<std::mutex> lock(retention_mutex_);
            retention_cv_.wait_for(lock, std::chrono::seconds(ERROR_RETRY_DELAY_SECONDS),
                                   [this]() { return !retention_thread_running_.load(); });
        }
    }

    THEMIS_DEBUG("Retention cleanup thread exiting");
}

// ---------------------------------------------------------------------------
// Push-based subscription API
// ---------------------------------------------------------------------------

bool Changefeed::SubscriptionFilter::matches(const ChangeEvent &ev) const noexcept {
    if (!key_prefix.empty() && ev.key.rfind(key_prefix, 0) != 0) {
        return false;
    }
    if (!event_types.empty() && event_types.find(ev.type) == event_types.end()) {
        return false;
    }
    return true;
}

/**
 * @brief Subscribe.
 * @param[in] filter Input parameter.
 * @param[in] callback Input parameter.
 * @return Return value.
 * @details Calls: fetch_add(), lk(), emplace(), std::move(), THEMIS_DEBUG().
 */
Changefeed::SubscriptionHandle Changefeed::subscribe(SubscriptionFilter filter, SubscriptionCallback callback) {
    const uint64_t id = next_subscription_id_.fetch_add(1, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(subscriptions_mutex_);
        subscriptions_.emplace(id, SubscriptionEntry{std::move(filter), std::move(callback)});
        subscription_count_.fetch_add(1, std::memory_order_release);
    }
    THEMIS_DEBUG("Changefeed: subscription {} registered", id);
    return SubscriptionHandle{this, id};
}

void Changefeed::unsubscribe(uint64_t subscription_id) noexcept {
    /**
     * @brief Lk.
     * @param[in] subscriptions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(subscriptions_mutex_);
    if (subscriptions_.erase(subscription_id) > 0) {
        subscription_count_.fetch_sub(1, std::memory_order_release);
    }
    THEMIS_DEBUG("Changefeed: subscription {} cancelled", subscription_id);
}

/**
 * @brief Notify Subscribers.
 * @param[in] event Input parameter.
 * @details Calls: load(), lk(), reserve(), size(), push_back(), matches(), callback(), THEMIS_WARN().
 */
void Changefeed::notifySubscribers(const ChangeEvent &event) {
    // Fast path: skip snapshot + mutex acquisition when no subscribers registered.
    if (subscription_count_.load(std::memory_order_acquire) == 0) {
        return;
    }

    // Take a snapshot of the current subscriber map under the lock so that
    // callbacks can themselves call subscribe/unsubscribe without deadlocking.
    std::vector<SubscriptionEntry> snapshot;
    {
        std::lock_guard<std::mutex> lk(subscriptions_mutex_);
        snapshot.reserve(subscriptions_.size());
        for (const auto &[id, entry] : subscriptions_) {
            snapshot.push_back(entry);
        }
    }

    for (const auto &entry : snapshot) {
        if (entry.filter.matches(event)) {
            try {
                entry.callback(event);
            } catch (const std::exception &ex) {
                // Callbacks must not throw; log and continue.
                THEMIS_WARN("Changefeed: subscriber callback threw an exception: {} - ignored", ex.what());
            } catch (const char *ex) {
                // Callbacks must not throw; log and continue.
                THEMIS_WARN("Changefeed: subscriber callback threw an exception: {} - ignored",
                            (ex ? ex : "<null>"));
            } catch (const std::string &ex) {
                // Callbacks must not throw; log and continue.
                THEMIS_WARN("Changefeed: subscriber callback threw an exception: {} - ignored", ex);
            } catch (...) {
                // Callbacks must not throw; log and continue.
                THEMIS_WARN("Changefeed: subscriber callback threw an unknown exception - ignored");
            }
        }
    }
}

void Changefeed::SubscriptionHandle::cancel() noexcept {
    if (feed_) {
        feed_->unsubscribe(id_);
        feed_ = nullptr;
        id_   = 0;
    }
}

} // namespace themis
