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
#include "utils/uuid.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/utilities/transaction_db.h>
#include <stdexcept>
#include <string_view>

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

uint64_t parseOutboxSequence(std::string_view value) {
    if (value.empty()) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: corrupt persisted sequence",
            "empty value");
    }
    uint64_t sequence = 0;
    const auto result =
        std::from_chars(value.data(), value.data() + value.size(), sequence);
    if (result.ec != std::errc{} ||
        result.ptr != value.data() + value.size() ||
        sequence == 0) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: corrupt persisted sequence",
            "invalid value");
    }
    return sequence;
}

struct OutboxPublicationLease {
    std::string owner_id;
    uint64_t epoch{0};
    int64_t expires_at_ms{0};
};

thread_local const OutboxRelay* g_active_publication_relay = nullptr;

OutboxPublicationLease parsePublicationLease(const std::string& value) {
    try {
        const auto json = nlohmann::json::parse(value);
        if (!json.is_object() ||
            !json.contains("version") ||
            !json["version"].is_number_integer() ||
            json["version"].get<int64_t>() != 1 ||
            !json.contains("owner_id") ||
            !json["owner_id"].is_string() ||
            json["owner_id"].get_ref<const std::string&>().empty() ||
            !json.contains("epoch") ||
            !json["epoch"].is_number_unsigned() ||
            json["epoch"].get<uint64_t>() == 0 ||
            !json.contains("expires_at_ms") ||
            !json["expires_at_ms"].is_number_integer() ||
            json["expires_at_ms"].get<int64_t>() <= 0) {
            throw std::invalid_argument("unsupported or incomplete lease schema");
        }
        return OutboxPublicationLease{
            json["owner_id"].get<std::string>(),
            json["epoch"].get<uint64_t>(),
            json["expires_at_ms"].get<int64_t>()};
    } catch (const CDCException&) {
        throw;
    } catch (const std::exception& error) {
        throw CDCException(
            ErrorCode::EVENT_DESERIALIZATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: malformed durable publication lease",
            error.what());
    }
}

std::string serializePublicationLease(const OutboxPublicationLease& lease) {
    return nlohmann::json{
        {"version", 1},
        {"owner_id", lease.owner_id},
        {"epoch", lease.epoch},
        {"expires_at_ms", lease.expires_at_ms}}.dump();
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
    if (s == "PENDING") {
        return OutboxState::PENDING;
    }
    if (s == "PUBLISHED") {
        return OutboxState::PUBLISHED;
    }
    if (s == "FAILED") {
        return OutboxState::FAILED;
    }
    throw CDCException(ErrorCode::EVENT_DESERIALIZATION_FAILED, ErrorSeverity::FAILURE,
                       "OutboxRelay: corrupt outbox state",
                       "unknown state: " + s);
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
    j["envelope_id"]     = envelope_id;
    j["collection"]      = collection;
    j["key"]             = key;
    if (value.has_value()) {
        j["value"] = *value;
    } else {
        j["value"] = nullptr;
    }
    if (before_snapshot) {
        j["before_snapshot"] = *before_snapshot;
    }
    if (after_snapshot) {
        j["after_snapshot"] = *after_snapshot;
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
    if (r.outbox_sequence == 0) {
        throw CDCException(
            ErrorCode::EVENT_DESERIALIZATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: corrupt outbox identity",
            "outbox_sequence must be nonzero");
    }
    r.envelope_id      = j.value("envelope_id", std::string{});
    if (r.envelope_id.empty()) {
        r.envelope_id = legacyEnvelopeId(r.outbox_sequence);
    }
    r.collection      = j.value("collection", std::string{});
    r.key             = j.value("key", std::string{});
    if (j.contains("value") && !j["value"].is_null()) {
        r.value = j["value"].get<std::string>();
    }
    if (j.contains("before_snapshot") && !j["before_snapshot"].is_null()) {
        r.before_snapshot = j["before_snapshot"].get<std::string>();
    }
    if (j.contains("after_snapshot") && !j["after_snapshot"].is_null()) {
        r.after_snapshot = j["after_snapshot"].get<std::string>();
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

std::string OutboxRecord::legacyEnvelopeId(uint64_t outbox_sequence) {
    if (outbox_sequence == 0) {
        throw std::invalid_argument(
            "OutboxRecord::legacyEnvelopeId: sequence must be nonzero");
    }
    char buffer[80];
    std::snprintf(
        buffer,
        sizeof(buffer),
        "cdc-outbox-legacy:%020llu",
        static_cast<unsigned long long>(outbox_sequence));
    return std::string(buffer);
}

// ============================================================
// OutboxWriter helpers
// ============================================================

OutboxWriter::OutboxWriter(
    rocksdb::TransactionDB* db,
    rocksdb::ColumnFamilyHandle* cf,
    bool enabled)
    : db_(db), cf_(cf), enabled_(enabled) {
    if (!db_) {
        throw error::invalidArgument("OutboxWriter: db cannot be null");
    }
}

std::string OutboxWriter::makeKey(uint64_t seq) const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%020llu", KEY_PREFIX, static_cast<unsigned long long>(seq));
    return std::string(buf);
}

std::string OutboxWriter::makePendingKey(uint64_t seq) const {
    char buf[64];
    std::snprintf(
        buf,
        sizeof(buf),
        "%s%020llu",
        PENDING_KEY_PREFIX,
        static_cast<unsigned long long>(seq));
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
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    requireEnabled();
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
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    requireEnabled();
    if (!txn) {
        throw error::invalidArgument("OutboxWriter::writeToOutbox: txn cannot be null");
    }
    if (rec.key.empty()) {
        throw error::invalidArgument("OutboxWriter::writeToOutbox: record key cannot be empty");
    }

    rec.outbox_sequence = nextSequence();
    if (rec.envelope_id.empty()) {
        rec.envelope_id = ::utils::generate_uuid_v4();
    }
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

    const std::string pending_key = makePendingKey(rec.outbox_sequence);
    const std::string pending_value = std::to_string(rec.outbox_sequence);
    if (cf_) {
        s = txn->Put(cf_, pending_key, pending_value);
    } else {
        s = txn->Put(pending_key, pending_value);
    }
    if (!s.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxWriter: failed to write pending outbox index",
            s.ToString());
    }

    THEMIS_DEBUG("OutboxWriter: enqueued record seq={} key={}", rec.outbox_sequence, rec.key);
    return rec;
}

OutboxRecord &OutboxWriter::writeToOutbox(
    RocksDBWrapper::TransactionWrapper& txn, OutboxRecord& rec) {
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    requireEnabled();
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
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    requireEnabled();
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
    if (rec.envelope_id.empty()) {
        rec.envelope_id = ::utils::generate_uuid_v4();
    }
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
    const auto pending_key = makePendingKey(sequence);
    const auto pending_value = std::to_string(sequence);
    if (!txn.put(
            pending_key,
            std::vector<uint8_t>(
                pending_value.begin(), pending_value.end()))) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxWriter: failed to stage pending outbox index",
            "TransactionWrapper put failed");
    }
    return rec;
}

OutboxRecord& OutboxWriter::writeToOutbox(
    RocksDBWrapper::TransactionWrapper& txn,
    OutboxRecord& rec,
    uint64_t& sequence,
    bool& sequence_loaded) {
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    requireEnabled();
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

void OutboxWriter::setEnabled(bool enabled) {
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    enabled_.store(enabled, std::memory_order_release);
}

bool OutboxWriter::isEnabled() const {
    std::lock_guard<std::recursive_mutex> enabled_lock(enabled_mutex_);
    return enabled_.load(std::memory_order_acquire);
}

void OutboxWriter::requireEnabled() const {
    if (!isEnabled()) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "OutboxWriter is disabled");
    }
}

// ============================================================
// OutboxRelay helpers
// ============================================================

OutboxRelay::OutboxRelay(rocksdb::TransactionDB *db, rocksdb::ColumnFamilyHandle *cf, Changefeed &changefeed,
                         OutboxRelayConfig config)
    : db_(db), cf_(cf), changefeed_(changefeed), config_(std::move(config)),
      instance_id_(config_.instance_id.empty()
                       ? ::utils::generate_uuid_v4()
                       : std::move(config_.instance_id)),
      wall_clock_([] { return std::chrono::system_clock::now(); }) {
    if (!db_) {
        throw error::invalidArgument("OutboxRelay: db cannot be null");
    }
    if (config_.publication_lease_ms <= std::chrono::milliseconds::zero()) {
        throw error::invalidArgument(
            "OutboxRelay: publication lease duration must be positive");
    }
    enabled_.store(config_.enabled, std::memory_order_release);
}

OutboxRelay::OutboxRelay(
    rocksdb::TransactionDB* db,
    rocksdb::ColumnFamilyHandle* cf,
    Changefeed& changefeed,
    OutboxRelayConfig config,
    std::shared_ptr<utils::IWallClockProvider> wall_clock)
    : OutboxRelay(db, cf, changefeed, std::move(config)) {
    wall_clock_ = utils::wallClockProvider(std::move(wall_clock));
}

OutboxRelay::~OutboxRelay() {
    stop();
}

std::string OutboxRelay::makeKey(uint64_t seq) const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%020llu", KEY_PREFIX, static_cast<unsigned long long>(seq));
    return std::string(buf);
}

std::string OutboxRelay::makePendingKey(uint64_t seq) const {
    char buf[64];
    std::snprintf(
        buf,
        sizeof(buf),
        "%s%020llu",
        PENDING_KEY_PREFIX,
        static_cast<unsigned long long>(seq));
    return std::string(buf);
}

std::string OutboxRelay::makePublishKey(const std::string& envelope_id) const {
    return std::string(PUBLISH_KEY_PREFIX) + envelope_id;
}

#ifdef THEMIS_TEST_BUILD
namespace {
std::atomic<bool> g_fail_next_outbox_outcome_write{false};
std::atomic<bool> g_pause_next_outbox_failure_persistence{false};
std::atomic<bool> g_outbox_failure_persistence_paused{false};
std::atomic<bool> g_resume_outbox_failure_persistence{true};
std::atomic<bool> g_pause_next_outbox_publication_lease_fence{false};
std::atomic<bool> g_outbox_publication_lease_fence_paused{false};
std::atomic<bool> g_resume_outbox_publication_lease_fence{true};
}

void OutboxRelay::TestHooks::failNextOutcomeWrite() noexcept {
    g_fail_next_outbox_outcome_write.store(true, std::memory_order_release);
}

void OutboxRelay::TestHooks::clearOutcomeWriteFailure() noexcept {
    g_fail_next_outbox_outcome_write.store(false, std::memory_order_release);
}

void OutboxRelay::TestHooks::pauseNextFailurePersistence() noexcept {
    g_outbox_failure_persistence_paused.store(
        false, std::memory_order_release);
    g_resume_outbox_failure_persistence.store(
        false, std::memory_order_release);
    g_pause_next_outbox_failure_persistence.store(
        true, std::memory_order_release);
}

bool OutboxRelay::TestHooks::waitForFailurePersistencePause(
    std::chrono::milliseconds timeout) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!g_outbox_failure_persistence_paused.load(
        std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

void OutboxRelay::TestHooks::resumeFailurePersistence() noexcept {
    g_resume_outbox_failure_persistence.store(
        true, std::memory_order_release);
}

void OutboxRelay::TestHooks::clearFailurePersistencePause() noexcept {
    g_pause_next_outbox_failure_persistence.store(
        false, std::memory_order_release);
    g_resume_outbox_failure_persistence.store(
        true, std::memory_order_release);
    g_outbox_failure_persistence_paused.store(
        false, std::memory_order_release);
}

void OutboxRelay::TestHooks::pauseNextPublicationBeforeLeaseFence() noexcept {
    g_outbox_publication_lease_fence_paused.store(
        false, std::memory_order_release);
    g_resume_outbox_publication_lease_fence.store(
        false, std::memory_order_release);
    g_pause_next_outbox_publication_lease_fence.store(
        true, std::memory_order_release);
}

bool OutboxRelay::TestHooks::waitForPublicationLeaseFencePause(
    std::chrono::milliseconds timeout) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!g_outbox_publication_lease_fence_paused.load(
        std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

void OutboxRelay::TestHooks::resumePublicationLeaseFence() noexcept {
    g_resume_outbox_publication_lease_fence.store(
        true, std::memory_order_release);
}

void OutboxRelay::TestHooks::clearPublicationLeaseFencePause() noexcept {
    g_pause_next_outbox_publication_lease_fence.store(
        false, std::memory_order_release);
    g_resume_outbox_publication_lease_fence.store(
        true, std::memory_order_release);
    g_outbox_publication_lease_fence_paused.store(
        false, std::memory_order_release);
}
#endif

bool OutboxRelay::acquirePublicationLease() {
    rocksdb::WriteOptions write_options;
    write_options.sync = true;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        db_->BeginTransaction(write_options));
    if (!transaction) {
        return false;
    }

    rocksdb::ReadOptions read_options;
    std::string persisted;
    const rocksdb::Status status = cf_
        ? transaction->GetForUpdate(
              read_options, cf_, PUBLICATION_LEASE_KEY, &persisted)
        : transaction->GetForUpdate(
              read_options, PUBLICATION_LEASE_KEY, &persisted);
    if (!status.ok() && !status.IsNotFound()) {
        return false;
    }

    const auto now_ms = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            wall_clock_().time_since_epoch()).count());
    const auto duration_ms = static_cast<int64_t>(
        config_.publication_lease_ms.count());
    if (duration_ms > 0 &&
        now_ms > std::numeric_limits<int64_t>::max() - duration_ms) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: publication lease expiry overflow",
            "clock plus lease duration is outside int64 range");
    }

    OutboxPublicationLease next;
    if (status.ok()) {
        const auto current = parsePublicationLease(persisted);
        if (current.owner_id != instance_id_ &&
            current.expires_at_ms > now_ms) {
            return false;
        }
        if (current.owner_id == instance_id_) {
            next.epoch = current.epoch;
        } else {
            if (current.epoch == std::numeric_limits<uint64_t>::max()) {
                throw CDCException(
                    ErrorCode::DB_OPERATION_FAILED,
                    ErrorSeverity::FAILURE,
                    "OutboxRelay: publication lease epoch exhausted",
                    "fencing epoch overflow");
            }
            next.epoch = current.epoch + 1;
        }
    } else {
        next.epoch = 1;
    }
    next.owner_id = instance_id_;
    next.expires_at_ms = now_ms + duration_ms;

    const rocksdb::Status put_status = cf_
        ? transaction->Put(
              cf_, PUBLICATION_LEASE_KEY, serializePublicationLease(next))
        : transaction->Put(
              PUBLICATION_LEASE_KEY, serializePublicationLease(next));
    if (!put_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to stage durable publication lease",
            put_status.ToString());
    }
    const auto commit_status = transaction->Commit();
    if (!commit_status.ok()) {
        return false;
    }
    lease_epoch_ = next.epoch;
    return true;
}

bool OutboxRelay::fencePublicationTransaction(
    rocksdb::Transaction& transaction,
    bool& lease_lost) {
    rocksdb::ReadOptions read_options;
    std::string persisted;
    const auto status = cf_
        ? transaction.GetForUpdate(
              read_options, cf_, PUBLICATION_LEASE_KEY, &persisted)
        : transaction.GetForUpdate(
              read_options, PUBLICATION_LEASE_KEY, &persisted);
    if (status.IsNotFound()) {
        lease_lost = true;
        return false;
    }
    if (!status.ok()) {
        throw CDCException(
            ErrorCode::DB_READ_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to fence durable publication lease",
            status.ToString());
    }

    const auto current = parsePublicationLease(persisted);
    const auto now_ms = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            wall_clock_().time_since_epoch()).count());
    if (current.owner_id != instance_id_ ||
        current.epoch != lease_epoch_ ||
        current.expires_at_ms <= now_ms) {
        lease_lost = true;
        return false;
    }
    const auto duration_ms = static_cast<int64_t>(
        config_.publication_lease_ms.count());
    if (now_ms > std::numeric_limits<int64_t>::max() - duration_ms) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: publication lease renewal overflow",
            "clock plus lease duration is outside int64 range");
    }
    OutboxPublicationLease renewed = current;
    renewed.expires_at_ms = now_ms + duration_ms;
    const auto put_status = cf_
        ? transaction.Put(
              cf_, PUBLICATION_LEASE_KEY,
              serializePublicationLease(renewed))
        : transaction.Put(
              PUBLICATION_LEASE_KEY,
              serializePublicationLease(renewed));
    if (!put_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to renew fenced publication lease",
            put_status.ToString());
    }
    return true;
}

bool OutboxRelay::loadRecord(
    uint64_t outbox_sequence,
    OutboxRecord& rec) const {
    std::string value;
    rocksdb::ReadOptions read_options;
    const rocksdb::Status status = cf_
        ? db_->Get(read_options, cf_, makeKey(outbox_sequence), &value)
        : db_->Get(read_options, makeKey(outbox_sequence), &value);
    if (status.IsNotFound()) {
        return false;
    }
    if (!status.ok()) {
        throw CDCException(
            ErrorCode::DB_READ_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to load outbox record",
            status.ToString());
    }
    rec = OutboxRecord::fromJson(nlohmann::json::parse(value));
    if (rec.outbox_sequence != outbox_sequence) {
        throw CDCException(
            ErrorCode::EVENT_DESERIALIZATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: outbox key/value sequence mismatch",
            "key=" + std::to_string(outbox_sequence) +
                " value=" + std::to_string(rec.outbox_sequence));
    }
    return true;
}

std::vector<uint64_t> OutboxRelay::scanPendingSequences(size_t limit) const {
    std::vector<uint64_t> result;
    if (limit == 0) {
        return result;
    }
    result.reserve(limit);

    rocksdb::ReadOptions read_options;
    std::unique_ptr<rocksdb::Iterator> iterator(
        cf_ ? db_->NewIterator(read_options, cf_)
            : db_->NewIterator(read_options));
    iterator->Seek(PENDING_KEY_PREFIX);
    for (; iterator->Valid() && result.size() < limit; iterator->Next()) {
        if (!iterator->key().starts_with(PENDING_KEY_PREFIX)) {
            break;
        }
        const std::string_view key_value = iterator->key().ToStringView();
        result.push_back(parseOutboxSequence(
            key_value.substr(std::string_view(PENDING_KEY_PREFIX).size())));
    }

    const rocksdb::Status status = iterator->status();
    if (!status.ok()) {
        throw CDCException(
            ErrorCode::DB_READ_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: pending index scan failed",
            status.ToString());
    }
    return result;
}

size_t OutboxRelay::migrateLegacyRecords(size_t limit) {
    if (limit == 0) {
        return 0;
    }

    rocksdb::WriteOptions write_options;
    write_options.sync = true;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> migration(
        db_->BeginTransaction(write_options));
    if (!migration) {
        throw CDCException(
            ErrorCode::DB_OPERATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to begin outbox migration transaction",
            "BeginTransaction failed");
    }

    uint64_t cursor = 0;
    std::string cursor_value;
    rocksdb::ReadOptions read_options;
    const rocksdb::Status cursor_status = cf_
        ? migration->GetForUpdate(
              read_options, cf_, MIGRATION_CURSOR_KEY, &cursor_value)
        : migration->GetForUpdate(
              read_options, MIGRATION_CURSOR_KEY, &cursor_value);
    if (cursor_status.ok()) {
        cursor = parseOutboxSequence(cursor_value);
    } else if (!cursor_status.IsNotFound()) {
        throw CDCException(
            ErrorCode::DB_READ_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to lock migration cursor",
            cursor_status.ToString());
    }

    if (cursor == std::numeric_limits<uint64_t>::max()) {
        return 0;
    }

    std::unique_ptr<rocksdb::Iterator> iterator(
        cf_ ? db_->NewIterator(read_options, cf_)
            : db_->NewIterator(read_options));
    iterator->Seek(makeKey(cursor + 1));
    size_t examined = 0;
    uint64_t last_examined = cursor;
    for (; iterator->Valid() && examined < limit; iterator->Next()) {
        if (!iterator->key().starts_with(KEY_PREFIX)) {
            break;
        }

        const auto key_value = iterator->key().ToString();
        const std::string_view suffix = std::string_view(key_value).substr(
            std::string_view(KEY_PREFIX).size());
        uint64_t key_sequence = 0;
        const auto key_parse = std::from_chars(
            suffix.data(), suffix.data() + suffix.size(), key_sequence);
        if (key_parse.ec != std::errc{} ||
            key_parse.ptr != suffix.data() + suffix.size() ||
            key_sequence == 0) {
            throw CDCException(
                ErrorCode::EVENT_DESERIALIZATION_FAILED,
                ErrorSeverity::FAILURE,
                "OutboxRelay: corrupt persisted outbox key",
                key_value);
        }
        last_examined = key_sequence;
        ++examined;

        try {
            std::string locked_value;
            rocksdb::Status status = cf_
                ? migration->GetForUpdate(
                      read_options, cf_, key_value, &locked_value)
                : migration->GetForUpdate(
                      read_options, key_value, &locked_value);
            if (status.IsNotFound()) {
                continue;
            }
            if (!status.ok()) {
                throw CDCException(
                    ErrorCode::DB_READ_FAILED,
                    ErrorSeverity::FAILURE,
                    "OutboxRelay: failed to lock outbox migration record",
                    status.ToString());
            }

            const auto json = nlohmann::json::parse(locked_value);
            const bool needs_envelope_migration =
                !json.contains("envelope_id") ||
                !json["envelope_id"].is_string() ||
                json["envelope_id"].get<std::string>().empty();
            OutboxRecord rec = OutboxRecord::fromJson(json);
            if (rec.outbox_sequence != key_sequence) {
                throw CDCException(
                    ErrorCode::EVENT_DESERIALIZATION_FAILED,
                    ErrorSeverity::FAILURE,
                    "OutboxRelay: outbox key/value sequence mismatch",
                    key_value);
            }

            if (needs_envelope_migration) {
                const auto serialized = rec.toJson().dump();
                status = cf_
                    ? migration->Put(cf_, key_value, serialized)
                    : migration->Put(key_value, serialized);
                if (!status.ok()) {
                    throw CDCException(
                        ErrorCode::DB_WRITE_FAILED,
                        ErrorSeverity::FAILURE,
                        "OutboxRelay: failed to persist legacy identity migration",
                        status.ToString());
                }
            }

            const auto pending_key = makePendingKey(key_sequence);
            if (rec.state == OutboxState::PENDING) {
                const auto pending_value = std::to_string(key_sequence);
                status = cf_
                    ? migration->Put(cf_, pending_key, pending_value)
                    : migration->Put(pending_key, pending_value);
            } else {
                status = cf_
                    ? migration->Delete(cf_, pending_key)
                    : migration->Delete(pending_key);
            }
            if (!status.ok()) {
                throw CDCException(
                    ErrorCode::DB_WRITE_FAILED,
                    ErrorSeverity::FAILURE,
                    "OutboxRelay: failed to stage migrated pending index",
                    status.ToString());
            }
        } catch (const CDCException&) {
            throw;
        } catch (const std::exception& error) {
            THEMIS_WARN(
                "OutboxRelay: skipped malformed outbox record during migration "
                "key={}: {}",
                key_value, error.what());
        }
    }

    const rocksdb::Status iterator_status = iterator->status();
    if (!iterator_status.ok()) {
        throw CDCException(
            ErrorCode::DB_READ_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: migration scan failed",
            iterator_status.ToString());
    }
    if (examined == 0) {
        return 0;
    }

    const auto status = cf_
        ? migration->Put(
              cf_, MIGRATION_CURSOR_KEY, std::to_string(last_examined))
        : migration->Put(
              MIGRATION_CURSOR_KEY, std::to_string(last_examined));
    if (!status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to persist migration cursor",
            status.ToString());
    }

    const auto commit_status = migration->Commit();
    if (!commit_status.ok()) {
        throw CDCException(
            ErrorCode::DB_WRITE_FAILED,
            ErrorSeverity::CRITICAL,
            "OutboxRelay: outbox migration commit failed",
            commit_status.ToString());
    }
    return examined;
}

std::optional<uint64_t> OutboxRelay::findPublishedSequence(
    const OutboxRecord& rec) const {
    std::string value;
    rocksdb::ReadOptions read_options;
    const auto key = makePublishKey(rec.envelope_id);
    const rocksdb::Status status = cf_
        ? db_->Get(read_options, cf_, key, &value)
        : db_->Get(read_options, key, &value);
    if (status.IsNotFound()) {
        return std::nullopt;
    }
    if (!status.ok()) {
        throw CDCException(
            ErrorCode::DB_READ_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: failed to read publication marker",
            status.ToString());
    }
    return parseOutboxSequence(value);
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

bool OutboxRelay::persistFailure(
    uint64_t outbox_sequence,
    const std::string& failure_reason) {
    OutboxRecord identity;
    if (!loadRecord(outbox_sequence, identity) ||
        identity.state == OutboxState::PUBLISHED ||
        identity.state == OutboxState::FAILED) {
        return false;
    }

    rocksdb::WriteOptions write_options;
    write_options.sync = true;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        db_->BeginTransaction(write_options));
    if (!transaction) {
        return false;
    }

#ifdef THEMIS_TEST_BUILD
    if (g_pause_next_outbox_failure_persistence.exchange(
            false, std::memory_order_acq_rel)) {
        g_outbox_failure_persistence_paused.store(
            true, std::memory_order_release);
        while (!g_resume_outbox_failure_persistence.load(
            std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        g_outbox_failure_persistence_paused.store(
            false, std::memory_order_release);
    }
#endif

    bool lease_lost = false;
    if (!fencePublicationTransaction(*transaction, lease_lost)) {
        return false;
    }

    // Publication locks the marker before updating the outbox record. Use
    // the same order so a failed relay cannot race a concurrent publication
    // and overwrite its committed PUBLISHED state.
    const auto publish_key = makePublishKey(identity.envelope_id);
    std::string marker_value;
    rocksdb::ReadOptions read_options;
    rocksdb::Status status = cf_
        ? transaction->GetForUpdate(
              read_options, cf_, publish_key, &marker_value)
        : transaction->GetForUpdate(
              read_options, publish_key, &marker_value);
    if (status.ok()) {
        (void)parseOutboxSequence(marker_value);
        return false;
    }
    if (!status.IsNotFound()) {
        return false;
    }

    const auto record_key = makeKey(outbox_sequence);
    std::string record_value;
    status = cf_
        ? transaction->GetForUpdate(
              read_options, cf_, record_key, &record_value)
        : transaction->GetForUpdate(
              read_options, record_key, &record_value);
    if (status.IsNotFound()) {
        return false;
    }
    if (!status.ok()) {
        return false;
    }

    OutboxRecord rec =
        OutboxRecord::fromJson(nlohmann::json::parse(record_value));
    if (rec.outbox_sequence != outbox_sequence) {
        throw CDCException(
            ErrorCode::EVENT_DESERIALIZATION_FAILED,
            ErrorSeverity::FAILURE,
            "OutboxRelay: outbox key/value sequence mismatch",
            record_key);
    }
    // Envelope identities are immutable. Refuse to update a record if it was
    // concurrently migrated or repaired to use a different publication marker.
    if (rec.envelope_id != identity.envelope_id ||
        rec.state != OutboxState::PENDING) {
        return false;
    }

    ++rec.relay_attempts;
    rec.failure_reason = failure_reason;
    const bool exhausted =
        config_.max_relay_attempts > 0 &&
        rec.relay_attempts >= config_.max_relay_attempts;
    if (exhausted) {
        rec.state = OutboxState::FAILED;
    }

    const auto serialized = rec.toJson().dump();
    status = cf_
        ? transaction->Put(cf_, record_key, serialized)
        : transaction->Put(record_key, serialized);
    if (!status.ok()) {
        return false;
    }
    const auto pending_key = makePendingKey(outbox_sequence);
    if (rec.state == OutboxState::PENDING) {
        const auto pending_value = std::to_string(outbox_sequence);
        status = cf_
            ? transaction->Put(cf_, pending_key, pending_value)
            : transaction->Put(pending_key, pending_value);
    } else {
        status = cf_
            ? transaction->Delete(cf_, pending_key)
            : transaction->Delete(pending_key);
    }
    if (!status.ok()) {
        return false;
    }
    if (!transaction->Commit().ok()) {
        return false;
    }

    if (exhausted) {
        total_failed_.fetch_add(1, std::memory_order_relaxed);
    }
    return true;
}

bool OutboxRelay::relayRecord(uint64_t outbox_sequence) {
    OutboxRecord rec;
    if (!loadRecord(outbox_sequence, rec)) {
        // A stale pending index is removable without touching the Changefeed.
        rocksdb::WriteOptions write_options;
        write_options.sync = true;
        const auto pending_key = makePendingKey(outbox_sequence);
        const auto status = cf_
            ? db_->Delete(write_options, cf_, pending_key)
            : db_->Delete(write_options, pending_key);
        if (!status.ok()) {
            throw CDCException(
                ErrorCode::DB_WRITE_FAILED,
                ErrorSeverity::FAILURE,
                "OutboxRelay: failed to remove stale pending index",
                status.ToString());
        }
        return false;
    }
    if (rec.state != OutboxState::PENDING) {
        rocksdb::WriteOptions write_options;
        write_options.sync = true;
        const auto pending_key = makePendingKey(outbox_sequence);
        const auto status = cf_
            ? db_->Delete(write_options, cf_, pending_key)
            : db_->Delete(write_options, pending_key);
        if (!status.ok()) {
            throw CDCException(
                ErrorCode::DB_WRITE_FAILED,
                ErrorSeverity::FAILURE,
                "OutboxRelay: failed to remove stale pending state",
                status.ToString());
        }
        return false;
    }

    ++rec.relay_attempts;
    rec.state = OutboxState::PUBLISHED;
    rec.failure_reason.clear();
    rec.published_at_ms = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());

    const auto reconcile_published_from_marker = [this, &rec]() {
        rocksdb::WriteOptions write_options;
        write_options.sync = true;
        write_options.disableWAL = false;
        std::unique_ptr<rocksdb::Transaction> reconciliation(
            db_->BeginTransaction(write_options));
        if (!reconciliation) {
            throw CDCException(
                ErrorCode::DB_OPERATION_FAILED,
                ErrorSeverity::FAILURE,
                "OutboxRelay: failed to begin marker reconciliation",
                "BeginTransaction failed");
        }
        const auto pending_key = makePendingKey(rec.outbox_sequence);
        rocksdb::Status status = cf_
            ? reconciliation->Put(
                  cf_, makeKey(rec.outbox_sequence), rec.toJson().dump())
            : reconciliation->Put(
                  makeKey(rec.outbox_sequence), rec.toJson().dump());
        if (status.ok()) {
            status = cf_
                ? reconciliation->Delete(cf_, pending_key)
                : reconciliation->Delete(pending_key);
        }
        if (!status.ok()) {
            throw CDCException(
                ErrorCode::DB_WRITE_FAILED,
                ErrorSeverity::CRITICAL,
                "OutboxRelay: marker reconciliation failed",
                status.ToString());
        }
        const auto commit_status = reconciliation->Commit();
        if (!commit_status.ok()) {
            throw CDCException(
                ErrorCode::DB_WRITE_FAILED,
                ErrorSeverity::CRITICAL,
                "OutboxRelay: marker reconciliation commit failed",
                commit_status.ToString());
        }
    };

    if (findPublishedSequence(rec).has_value()) {
        reconcile_published_from_marker();
        return true;
    }

    Changefeed::ChangeEvent event;
    event.type = rec.event_type;
    event.key = rec.key;
    event.value = rec.value;
    event.metadata = rec.metadata;
    event.before_snapshot = rec.before_snapshot;
    event.after_snapshot = rec.after_snapshot;
    if (!event.metadata.is_object()) {
        if (event.metadata.is_null()) {
            event.metadata = nlohmann::json::object();
        } else {
            throw CDCException(
                ErrorCode::EVENT_RECORD_FAILED,
                ErrorSeverity::FAILURE,
                "OutboxRelay: invalid outbox metadata",
                "metadata must be an object");
        }
    }
    if (!rec.collection.empty()) {
        event.metadata["collection"] = rec.collection;
    }
    event.metadata["cdc_event_id"] = rec.envelope_id;
    event.metadata["_cdc_outbox_sequence"] = rec.outbox_sequence;
    event.metadata["_cdc_outbox_envelope_id"] = rec.envelope_id;
    event.timestamp_ms = rec.created_at_ms;

#ifdef THEMIS_TEST_BUILD
    if (g_pause_next_outbox_publication_lease_fence.exchange(
            false, std::memory_order_acq_rel)) {
        g_outbox_publication_lease_fence_paused.store(
            true, std::memory_order_release);
        while (!g_resume_outbox_publication_lease_fence.load(
            std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        g_outbox_publication_lease_fence_paused.store(
            false, std::memory_order_release);
    }
#endif

    bool marker_observed_during_publish = false;
    bool lease_lost_during_publish = false;
    const auto previous_publication_relay = g_active_publication_relay;
    g_active_publication_relay = this;
    struct PublicationThreadGuard {
        const OutboxRelay* previous;
        ~PublicationThreadGuard() {
            g_active_publication_relay = previous;
        }
    } publication_thread_guard{previous_publication_relay};
    try {
        (void)changefeed_.recordEventAtomically(
            event,
            [this, &rec, &marker_observed_during_publish,
             &lease_lost_during_publish](
                rocksdb::Transaction& transaction,
                const Changefeed::ChangeEvent& committed_event) {
#ifdef THEMIS_TEST_BUILD
                if (g_fail_next_outbox_outcome_write.exchange(
                        false, std::memory_order_acq_rel)) {
                    return false;
                }
#endif
                bool lease_lost = false;
                if (!fencePublicationTransaction(transaction, lease_lost)) {
                    lease_lost_during_publish = lease_lost;
                    return false;
                }
                const auto publish_key = makePublishKey(rec.envelope_id);
                std::string marker_value;
                rocksdb::ReadOptions read_options;
                const rocksdb::Status marker_status = cf_
                    ? transaction.GetForUpdate(
                          read_options, cf_, publish_key, &marker_value)
                    : transaction.GetForUpdate(
                          read_options, publish_key, &marker_value);
                if (marker_status.ok()) {
                    marker_observed_during_publish = true;
                    return false;
                }
                if (!marker_status.IsNotFound()) {
                    return false;
                }

                rocksdb::Status status = cf_
                    ? transaction.Put(
                          cf_, publish_key,
                          std::to_string(committed_event.sequence))
                    : transaction.Put(
                          publish_key,
                          std::to_string(committed_event.sequence));
                if (!status.ok()) {
                    return false;
                }
                status = cf_
                    ? transaction.Put(
                          cf_, makeKey(rec.outbox_sequence),
                          rec.toJson().dump())
                    : transaction.Put(
                          makeKey(rec.outbox_sequence),
                          rec.toJson().dump());
                if (!status.ok()) {
                    return false;
                }
                const auto pending_key =
                    makePendingKey(rec.outbox_sequence);
                status = cf_
                    ? transaction.Delete(cf_, pending_key)
                    : transaction.Delete(pending_key);
                return status.ok();
            },
            /*synchronous_request=*/true);
    } catch (...) {
        if (lease_lost_during_publish) {
            return false;
        }
        if (!marker_observed_during_publish) {
            throw;
        }
        if (!findPublishedSequence(rec).has_value()) {
            throw;
        }
        reconcile_published_from_marker();
    }
    return true;
}

size_t OutboxRelay::relayOnce() {
    std::lock_guard<std::mutex> relay_lock(relay_mutex_);
    if (!enabled_.load(std::memory_order_acquire)) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "OutboxRelay is disabled");
    }
    if (!acquirePublicationLease()) {
        return 0;
    }
    const size_t batch_limit =
        std::max<size_t>(config_.batch_size, size_t{1});

    // Progress legacy/index migration by at most one batch per call. This
    // keeps relay I/O bounded even when upgrading a database with a large
    // retained outbox history.
    (void)migrateLegacyRecords(batch_limit);
    if (!acquirePublicationLease()) {
        return 0;
    }

    const auto pending_sequences =
        scanPendingSequences(batch_limit);
    size_t published = 0;
    for (const uint64_t sequence : pending_sequences) {
        if (!acquirePublicationLease()) {
            break;
        }
        try {
            if (relayRecord(sequence)) {
                ++published;
                total_relayed_.fetch_add(
                    1, std::memory_order_relaxed);
            }
        } catch (const std::exception& error) {
            if (!persistFailure(sequence, error.what())) {
                THEMIS_WARN(
                    "OutboxRelay: failed to persist relay failure for seq={}: {}",
                    sequence, error.what());
            }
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
        try {
            relayOnce();
        } catch (const std::exception& error) {
            THEMIS_ERROR(
                "OutboxRelay: batch relay failed; retrying on the next poll: {}",
                error.what());
        } catch (...) {
            THEMIS_ERROR(
                "OutboxRelay: batch relay failed with an unknown error; "
                "retrying on the next poll");
        }

        std::unique_lock<std::mutex> lock(cv_mutex_);
        cv_.wait_for(lock, config_.poll_interval, [this] { return !running_.load(std::memory_order_acquire); });
    }
}

/**
 * @brief Start.
 * @details Calls: compare_exchange_strong(), std::thread(), THEMIS_INFO(), count().
 */
void OutboxRelay::start() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (!isEnabled()) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "OutboxRelay is disabled");
    }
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
    if (g_active_publication_relay == this) {
        // A synchronous publication subscriber requested stop. Defer joining
        // and final drain to the relay thread's external owner.
        running_.store(false, std::memory_order_release);
        cv_.notify_all();
        return;
    }
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    const bool was_running =
        running_.exchange(false, std::memory_order_acq_rel);
    if (was_running) {
        cv_.notify_all();
    }
    if (relay_thread_.joinable()) {
        relay_thread_.join();
    }
    if (!was_running) {
        return;
    }
    try {
        // Graceful host shutdown drains work committed before request
        // admission stopped. Failed records remain pending for restart.
        (void)relayOnce();
    } catch (const std::exception& error) {
        THEMIS_WARN(
            "OutboxRelay: final shutdown drain failed; pending work remains: {}",
            error.what());
    } catch (...) {
        THEMIS_WARN(
            "OutboxRelay: final shutdown drain failed with an unknown error; "
            "pending work remains");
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
    rocksdb::WriteOptions write_options;
    write_options.sync = true;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        db_->BeginTransaction(write_options));
    if (!transaction) {
        return false;
    }
    rocksdb::Status status = cf_
        ? transaction->Delete(cf_, makeKey(outbox_sequence))
        : transaction->Delete(makeKey(outbox_sequence));
    if (status.ok()) {
        status = cf_
            ? transaction->Delete(cf_, makePendingKey(outbox_sequence))
            : transaction->Delete(makePendingKey(outbox_sequence));
    }
    if (!status.ok()) {
        return false;
    }
    return transaction->Commit().ok();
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

void OutboxRelay::setEnabled(bool enabled) {
    if (g_active_publication_relay == this) {
        // Mutation is visible to subsequent batches without re-entering the
        // relay mutex currently held by this publication callback.
        enabled_.store(enabled, std::memory_order_release);
        return;
    }
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    std::lock_guard<std::mutex> relay_lock(relay_mutex_);
    if (running_.load(std::memory_order_acquire)) {
        throw CDCException(
            ErrorCode::INVALID_CONFIGURATION,
            ErrorSeverity::FAILURE,
            "OutboxRelay feature state cannot change while running");
    }
    enabled_.store(enabled, std::memory_order_release);
}

bool OutboxRelay::isEnabled() const {
    return enabled_.load(std::memory_order_acquire);
}

} // namespace cdc
} // namespace themis
