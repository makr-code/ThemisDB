/**
 * @file outbox.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/outbox.h"
#include "storage/rocksdb_wrapper.h"

#include <charconv>
#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/utilities/transaction_db.h>
#include <stdexcept>
#include <unordered_set>

#include "utils/logger.h"

#ifdef FAILURE
#undef FAILURE
#endif

namespace themis {
namespace cdc {

namespace {

uint64_t nextOutboxSequence(std::string_view value) {
    if (value.empty()) {
        throw CDCException(ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
                           "OutboxWriter: corrupt outbox sequence", "empty counter");
    }
    uint64_t current = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), current);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
        throw CDCException(ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
                           "OutboxWriter: corrupt outbox sequence", "invalid counter encoding");
    }
    if (current == std::numeric_limits<uint64_t>::max()) {
        throw CDCException(ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
                           "OutboxWriter: outbox sequence exhausted", "counter overflow");
    }
    return current + 1;
}

} // namespace

// ============================================================
// OutboxRecord JSON serialisation
// ============================================================

/**
 * @brief Outbox State To String.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Implements outboxStateToString without additional internal calls.
 */
static std::string outboxStateToString(OutboxState s) {
    switch (s) {
        case OutboxState::PENDING:
            return "PENDING";
        case OutboxState::PUBLISHED:
            return "PUBLISHED";
        case OutboxState::FAILED:
            return "FAILED";
    }
    return "PENDING";
}

/**
 * @brief Outbox State From String.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Implements outboxStateFromString without additional internal calls.
 */
static OutboxState outboxStateFromString(const std::string &s) {
    if (s == "PUBLISHED") {
        return OutboxState::PUBLISHED;
    }
    if (s == "FAILED") {
        return OutboxState::FAILED;
    }
    return OutboxState::PENDING;
}

/**
 * @brief Change Event Type To String.
 * @param[in] t Input parameter.
 * @return Return value.
 * @details Implements changeEventTypeToString without additional internal calls.
 */
static std::string changeEventTypeToString(Changefeed::ChangeEventType t) {
    switch (t) {
        case Changefeed::ChangeEventType::EVENT_PUT:
            return "PUT";
        case Changefeed::ChangeEventType::EVENT_DELETE:
            return "DELETE";
        case Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT:
            return "TRANSACTION_COMMIT";
        case Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK:
            return "TRANSACTION_ROLLBACK";
    }
    return "PUT";
}

/**
 * @brief Change Event Type From String.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Implements changeEventTypeFromString without additional internal calls.
 */
static Changefeed::ChangeEventType changeEventTypeFromString(const std::string &s) {
    if (s == "DELETE") {
        return Changefeed::ChangeEventType::EVENT_DELETE;
    }
    if (s == "TRANSACTION_COMMIT") {
        return Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT;
    }
    if (s == "TRANSACTION_ROLLBACK") {
        return Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK;
    }
    return Changefeed::ChangeEventType::EVENT_PUT;
}

nlohmann::json OutboxRecord::toJson() const {
    nlohmann::json j;
    j["outbox_sequence"] = outbox_sequence;
    j["collection"]      = collection;
    j["key"]             = key;
    if (value.has_value()) {
        j["value"] = *value;
    } else {
        j["value"] = nullptr;
    }
    j["event_type"]      = changeEventTypeToString(event_type);
    j["state"]           = outboxStateToString(state);
    j["created_at_ms"]   = created_at_ms;
    j["published_at_ms"] = published_at_ms;
    j["relay_attempts"]  = relay_attempts;
    j["failure_reason"]  = failure_reason;
    j["metadata"]        = metadata;
    return j;
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), contains(), is_null(), changeEventTypeFromString(), outboxStateFromString().
 */
OutboxRecord OutboxRecord::fromJson(const nlohmann::json &j) {
    OutboxRecord r;
    r.outbox_sequence = j.value("outbox_sequence", uint64_t{0});
    r.collection      = j.value("collection", std::string{});
    r.key             = j.value("key", std::string{});
    if (j.contains("value") && !j["value"].is_null()) {
        r.value = j["value"].get<std::string>();
    }
    r.event_type      = changeEventTypeFromString(j.value("event_type", std::string{"PUT"}));
    r.state           = outboxStateFromString(j.value("state", std::string{"PENDING"}));
    r.created_at_ms   = j.value("created_at_ms", int64_t{0});
    r.published_at_ms = j.value("published_at_ms", int64_t{0});
    r.relay_attempts  = j.value("relay_attempts", 0);
    r.failure_reason  = j.value("failure_reason", std::string{});
    if (j.contains("metadata")) {
        r.metadata = j["metadata"];
    }
    return r;
}

// ============================================================
// OutboxWriter helpers
// ============================================================

OutboxWriter::OutboxWriter(rocksdb::TransactionDB *db, rocksdb::ColumnFamilyHandle *cf) : db_(db), cf_(cf) {
    if (!db_) {
        throw error::invalidArgument("OutboxWriter: db cannot be null");
    }
}

std::string OutboxWriter::makeKey(uint64_t seq) const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%020llu", KEY_PREFIX, static_cast<unsigned long long>(seq));
    return std::string(buf);
}

/**
 * @brief Next Sequence.
 * @return Return value.
 * @throws CDCException if an error occurs.
 * @details Reserves the counter in a separate RocksDB transaction.
 */
uint64_t OutboxWriter::nextSequence() {
    return reserveSequenceRange(1);
}

uint64_t OutboxWriter::reserveSequenceRange(size_t count) {
    if (count == 0) {
        throw error::invalidArgument(
            "OutboxWriter: sequence reservation count must be greater than zero");
    }

    std::unique_ptr<rocksdb::Transaction> reservation(
        db_->BeginTransaction(rocksdb::WriteOptions{}));
    if (!reservation) {
        throw CDCException(ErrorCode::DB_OPERATION_FAILED, ErrorSeverity::FAILURE,
                           "OutboxWriter: failed to create sequence reservation", "BeginTransaction failed");
    }

    rocksdb::ReadOptions read_opts;
    std::string seq_value = {};
    rocksdb::Status s;

    if (cf_) {
        s = reservation->GetForUpdate(read_opts, cf_, SEQUENCE_KEY, &seq_value);
    } else {
        s = reservation->GetForUpdate(read_opts, SEQUENCE_KEY, &seq_value);
    }

    uint64_t first = 1;
    if (s.ok()) {
        first = nextOutboxSequence(seq_value);
    } else if (!s.IsNotFound()) {
        throw CDCException(ErrorCode::DB_READ_FAILED, ErrorSeverity::FAILURE,
                           "OutboxWriter: failed to read outbox sequence", s.ToString());
    }

    const uint64_t range_offset = static_cast<uint64_t>(count - 1);
    if (range_offset > std::numeric_limits<uint64_t>::max() - first) {
        throw CDCException(
                           ErrorCode::DB_OPERATION_FAILED,
                           ErrorSeverity::FAILURE,
                           "OutboxWriter: outbox sequence exhausted",
                           "sequence range overflow");
    }
    const uint64_t last = first + range_offset;
    const std::string next_str = std::to_string(last);
    rocksdb::Status ws;
    if (cf_) {
        ws = reservation->Put(cf_, SEQUENCE_KEY, next_str);
    } else {
        ws = reservation->Put(SEQUENCE_KEY, next_str);
    }
    if (!ws.ok()) {
        throw CDCException(ErrorCode::DB_WRITE_FAILED, ErrorSeverity::CRITICAL,
                           "OutboxWriter: failed to persist sequence counter", ws.ToString());
    }
    const auto commit_status = reservation->Commit();
    if (!commit_status.ok()) {
        throw CDCException(ErrorCode::DB_WRITE_FAILED, ErrorSeverity::CRITICAL,
                           "OutboxWriter: sequence reservation commit unconfirmed",
                           commit_status.ToString());
    }
    return first;
}

// ============================================================
// OutboxWriter::writeToOutbox
// ============================================================

OutboxRecord &OutboxWriter::writeToOutbox(rocksdb::Transaction *txn, OutboxRecord &rec) {
    if (!txn) {
        throw error::invalidArgument("OutboxWriter::writeToOutbox: txn cannot be null");
    }
    if (rec.key.empty()) {
        throw error::invalidArgument("OutboxWriter::writeToOutbox: record key cannot be empty");
    }

    rec.outbox_sequence = nextSequence();
    rec.state           = OutboxState::PENDING;
    rec.relay_attempts  = 0;
    rec.published_at_ms = 0;

    auto now = std::chrono::system_clock::now();
    rec.created_at_ms
        = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());

    std::string serialised = rec.toJson().dump();
    std::string db_key     = makeKey(rec.outbox_sequence);

    rocksdb::Status s;
    if (cf_) {
        s = txn->Put(cf_, db_key, serialised);
    } else {
        s = txn->Put(db_key, serialised);
    }

    if (!s.ok()) {
        throw CDCException(ErrorCode::DB_WRITE_FAILED, ErrorSeverity::FAILURE,
                           "OutboxWriter: failed to write outbox record", s.ToString());
    }

    THEMIS_DEBUG("OutboxWriter: enqueued record seq={} key={}", rec.outbox_sequence, rec.key);
    return rec;
}

OutboxRecord &OutboxWriter::writeToOutbox(
    RocksDBWrapper::TransactionWrapper& txn, OutboxRecord& rec) {
    uint64_t sequence = 0;
    bool sequence_loaded = false;
    auto& result = writeToOutbox(
        txn, rec, sequence, sequence_loaded);
    publishSequence(txn, sequence);
    return result;
}

OutboxRecord& OutboxWriter::writeReservedToOutbox(
    RocksDBWrapper::TransactionWrapper& txn,
    OutboxRecord& rec,
    uint64_t sequence) {
    if (rec.key.empty()) {
        throw error::invalidArgument(
            "OutboxWriter::writeReservedToOutbox: record key cannot be empty");
    }
    if (cf_ && cf_ != db_->DefaultColumnFamily()) {
        throw error::invalidArgument(
            "OutboxWriter: transaction wrapper supports only the default column family");
    }
    if (sequence == 0) {
        throw error::invalidArgument(
            "OutboxWriter::writeReservedToOutbox: sequence must be greater than zero");
    }

    rec.outbox_sequence = sequence;
    rec.state = OutboxState::PENDING;
    rec.relay_attempts = 0;
    rec.published_at_ms = 0;
    const auto now = std::chrono::system_clock::now();
    rec.created_at_ms = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            now.time_since_epoch()).count());

    const std::string serialized = rec.toJson().dump();
    const std::vector<uint8_t> outbox_bytes(
        serialized.begin(), serialized.end());
    if (!txn.put(makeKey(sequence), outbox_bytes)) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxWriter: failed to stage outbox record",
            "TransactionWrapper put failed");
    }
    return rec;
}

OutboxRecord& OutboxWriter::writeToOutbox(
    RocksDBWrapper::TransactionWrapper& txn,
    OutboxRecord& rec,
    uint64_t& sequence,
    bool& sequence_loaded) {
    if (!sequence_loaded) {
        auto sequence_result = txn.getForUpdateChecked(SEQUENCE_KEY);
        if (!sequence_result) {
            throw CDCException(
                ErrorCode::DB_READ_FAILED,
                ErrorSeverity::FAILURE,
                "OutboxWriter: failed to reserve sequence in application transaction",
                sequence_result.error().message());
        }
        sequence = 0;
        if (sequence_result.value()) {
            const auto first =
                nextOutboxSequence(std::string(
                    sequence_result.value()->begin(),
                    sequence_result.value()->end()));
            sequence = first - 1;
        }
        sequence_loaded = true;
    }
    if (sequence == std::numeric_limits<uint64_t>::max()) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxWriter: outbox sequence exhausted",
            "counter overflow");
    }
    ++sequence;
    const uint64_t next = sequence;

    writeReservedToOutbox(txn, rec, next);

    THEMIS_DEBUG(
        "OutboxWriter: staged record seq={} key={} in application transaction",
        next, rec.key);
    return rec;
}

void OutboxWriter::publishSequence(
    RocksDBWrapper::TransactionWrapper& txn,
    uint64_t sequence) {
    const auto value = std::to_string(sequence);
    if (!txn.put(
            SEQUENCE_KEY,
            std::vector<uint8_t>(value.begin(), value.end()))) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxWriter: failed to publish sequence in application transaction",
            "TransactionWrapper put failed");
    }
}

// ============================================================
// OutboxRelay helpers
// ============================================================

OutboxRelay::OutboxRelay(rocksdb::TransactionDB *db, rocksdb::ColumnFamilyHandle *cf, Changefeed &changefeed,
                         OutboxRelayConfig config)
    : db_(db), cf_(cf), changefeed_(changefeed), config_(std::move(config)) {
    if (!db_) {
        throw error::invalidArgument("OutboxRelay: db cannot be null");
    }
}

OutboxRelay::~OutboxRelay() {
    stop();
}

std::string OutboxRelay::makeKey(uint64_t seq) const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%020llu", KEY_PREFIX, static_cast<unsigned long long>(seq));
    return std::string(buf);
}

/**
 * @brief Update Record.
 * @param[in] rec Input parameter.
 * @details Calls: makeKey(), toJson(), dump(), Put(), ok(), THEMIS_WARN(), ToString().
 */
bool OutboxRelay::updateRecord(const OutboxRecord &rec) {
    std::string db_key     = makeKey(rec.outbox_sequence);
    std::string serialised = rec.toJson().dump();

    rocksdb::WriteOptions write_opts;
    rocksdb::Status s;
    if (cf_) {
        s = db_->Put(write_opts, cf_, db_key, serialised);
    } else {
        s = db_->Put(write_opts, db_key, serialised);
    }
    if (!s.ok()) {
        THEMIS_WARN("OutboxRelay: failed to update record seq={}: {}", rec.outbox_sequence, s.ToString());
        return false;
    }
    return true;
}

std::vector<OutboxRecord> OutboxRelay::scanRecords(size_t limit, OutboxState filter_state, bool all_states) const {
    std::vector<OutboxRecord> result;

    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it(cf_ ? db_->NewIterator(read_opts, cf_) : db_->NewIterator(read_opts));

    it->Seek(KEY_PREFIX);
    for (; it->Valid(); it->Next()) {
        rocksdb::Slice k = it->key();
        if (!k.starts_with(KEY_PREFIX)) {
            break;
        }

        try {
            OutboxRecord rec = OutboxRecord::fromJson(nlohmann::json::parse(it->value().ToString()));

            if (all_states || rec.state == filter_state) {
                result.push_back(std::move(rec));
                if (limit > 0 && result.size() >= limit) {
                    break;
                }
            }
        } catch (const std::exception &e) {
            THEMIS_WARN("OutboxRelay: failed to parse outbox record at key={}: {}", k.ToString(), e.what());
        }
    }

    return result;
}

/**
 * @brief ============================================================ OutboxRelay::relayOnce ============================================================
 * @return Return value.
 * @details Calls: scanRecords(), empty(), recordEvent(), std::chrono::system_clock::now(), time_since_epoch(), count(), updateRecord(), fetch_add().
 */

size_t OutboxRelay::relayOnce() {
    std::vector<OutboxRecord> pending = scanRecords(config_.batch_size, OutboxState::PENDING, /*all_states=*/false);
    if (pending.empty()) {
        return 0;
    }

    Changefeed::ListOptions event_options;
    event_options.limit = std::numeric_limits<size_t>::max();
    const auto existing_events = changefeed_.listEvents(event_options);
    std::unordered_set<uint64_t> relayed_outbox_sequences;
    for (const auto& event : existing_events) {
        if (event.metadata.is_object() &&
            event.metadata.contains("_cdc_outbox_sequence") &&
            event.metadata["_cdc_outbox_sequence"].is_number_unsigned()) {
            relayed_outbox_sequences.insert(
                event.metadata["_cdc_outbox_sequence"].get<uint64_t>());
        }
    }

    size_t published = 0;
    for (OutboxRecord &rec : pending) {
        rec.relay_attempts++;

        try {
            Changefeed::ChangeEvent event;
            event.type     = rec.event_type;
            event.key      = rec.key;
            event.value    = rec.value;
            event.metadata = rec.metadata;
            if (!rec.collection.empty()) {
                event.metadata["collection"] = rec.collection;
            }
            event.timestamp_ms = rec.created_at_ms;

            if (relayed_outbox_sequences.find(rec.outbox_sequence) ==
                relayed_outbox_sequences.end()) {
                event.metadata["_cdc_outbox_sequence"] = rec.outbox_sequence;
                changefeed_.recordEvent(event);
                relayed_outbox_sequences.insert(rec.outbox_sequence);
            }

            rec.state           = OutboxState::PUBLISHED;
            rec.failure_reason.clear();
            auto now            = std::chrono::system_clock::now();
            rec.published_at_ms = static_cast<int64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count());

            if (!updateRecord(rec)) {
                rec.state = OutboxState::PENDING;
                rec.published_at_ms = 0;
                rec.failure_reason = "failed to persist PUBLISHED outbox state";
                (void)updateRecord(rec);
                THEMIS_ERROR("OutboxRelay: Changefeed event seq was appended but outbox state publication failed for seq={}",
                             rec.outbox_sequence);
                continue;
            }
            ++published;
            total_relayed_.fetch_add(1, std::memory_order_relaxed);

            THEMIS_DEBUG("OutboxRelay: published record seq={} key={}", rec.outbox_sequence, rec.key);

        } catch (const std::exception &e) {
            rec.failure_reason = e.what();

            bool exhausted = (config_.max_relay_attempts > 0 && rec.relay_attempts >= config_.max_relay_attempts);
            if (exhausted) {
                rec.state = OutboxState::FAILED;
                total_failed_.fetch_add(1, std::memory_order_relaxed);
                THEMIS_WARN("OutboxRelay: record seq={} failed permanently after {} attempts: {}", rec.outbox_sequence,
                            rec.relay_attempts, e.what());
            } else {
                THEMIS_WARN("OutboxRelay: record seq={} relay attempt {} failed (will retry): {}", rec.outbox_sequence,
                            rec.relay_attempts, e.what());
            }

            updateRecord(rec);
        }
    }

    return published;
}

// ============================================================
// OutboxRelay background thread
// ============================================================

/**
 * @brief Relay Thread Func.
 * @details Calls: load(), relayOnce(), lock(), wait_for().
 */
void OutboxRelay::relayThreadFunc() {
    while (running_.load(std::memory_order_acquire)) {
        relayOnce();

        std::unique_lock<std::mutex> lock(cv_mutex_);
        cv_.wait_for(lock, config_.poll_interval, [this] { return !running_.load(std::memory_order_acquire); });
    }
}

/**
 * @brief Start.
 * @details Calls: compare_exchange_strong(), std::thread(), THEMIS_INFO(), count().
 */
void OutboxRelay::start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return; // already running
    }
    relay_thread_ = std::thread(&OutboxRelay::relayThreadFunc, this);
    THEMIS_INFO("OutboxRelay: started (poll_interval={}ms)", config_.poll_interval.count());
}

/**
 * @brief Stop.
 * @details Calls: exchange(), notify_all(), joinable(), join(), THEMIS_INFO().
 */
void OutboxRelay::stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return; // was not running
    }
    cv_.notify_all();
    if (relay_thread_.joinable()) {
        relay_thread_.join();
    }
    THEMIS_INFO("OutboxRelay: stopped");
}

// ============================================================
// OutboxRelay query / maintenance helpers
// ============================================================

std::vector<OutboxRecord> OutboxRelay::listRecords(OutboxState state, size_t limit) const {
    return scanRecords(limit, state, /*all_states=*/false);
}

std::vector<OutboxRecord> OutboxRelay::listAllRecords(size_t limit) const {
    return scanRecords(limit, OutboxState::PENDING, /*all_states=*/true);
}

/**
 * @brief Remove Record.
 * @param[in] outbox_sequence Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: makeKey(), Delete(), ok().
 */
bool OutboxRelay::removeRecord(uint64_t outbox_sequence) {
    std::string db_key = makeKey(outbox_sequence);
    rocksdb::WriteOptions write_opts;
    rocksdb::Status s;
    if (cf_) {
        s = db_->Delete(write_opts, cf_, db_key);
    } else {
        s = db_->Delete(write_opts, db_key);
    }
    return s.ok();
}

/**
 * @brief Purge Published.
 * @return Return value.
 * @details Calls: scanRecords(), removeRecord().
 */
size_t OutboxRelay::purgePublished() {
    auto published = scanRecords(0, OutboxState::PUBLISHED, /*all_states=*/false);
    size_t removed = 0;
    for (const auto &rec : published) {
        if (removeRecord(rec.outbox_sequence)) {
            ++removed;
        }
    }
    return removed;
}

uint64_t OutboxRelay::totalRelayed() const {
    return total_relayed_.load(std::memory_order_relaxed);
}

uint64_t OutboxRelay::totalFailed() const {
    return total_failed_.load(std::memory_order_relaxed);
}

} // namespace cdc
} // namespace themis
