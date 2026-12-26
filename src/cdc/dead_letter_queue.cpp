/**
 * @file dead_letter_queue.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/dead_letter_queue.h"
#include "cdc/cdc_error.h"
#include "utils/logger.h"
#include "utils/zstd_codec.h"
#include <rocksdb/utilities/transaction_db.h>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/write_batch.h>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <string_view>

namespace themis {
namespace cdc {

#ifdef THEMIS_TEST_BUILD
std::atomic<bool> DeadLetterQueue::test_fail_next_remove_{false};

void DeadLetterQueue::TestHooks::failNextRemove() noexcept {
    DeadLetterQueue::test_fail_next_remove_.store(true);
}
#endif

namespace {

std::string hexEncode(std::string_view input) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string encoded;
    encoded.resize(input.size() * 2);
    for (size_t i = 0; i < input.size(); ++i) {
        const auto byte = static_cast<unsigned char>(input[i]);
        encoded[i * 2] = kHex[byte >> 4];
        encoded[i * 2 + 1] = kHex[byte & 0x0f];
    }
    return encoded;
}

std::string hexDecode(std::string_view encoded) {
    if (encoded.size() % 2 != 0) {
        throw std::invalid_argument("DLQ compressed payload hex is not byte-aligned");
    }
    const auto nibble = [](char value) -> unsigned char {
        if (value >= '0' && value <= '9') {
            return static_cast<unsigned char>(value - '0');
        }
        if (value >= 'a' && value <= 'f') {
            return static_cast<unsigned char>(value - 'a' + 10);
        }
        if (value >= 'A' && value <= 'F') {
            return static_cast<unsigned char>(value - 'A' + 10);
        }
        throw std::invalid_argument("DLQ compressed payload contains invalid hex");
    };

    std::string decoded;
    decoded.resize(encoded.size() / 2);
    for (size_t i = 0; i < decoded.size(); ++i) {
        decoded[i] = static_cast<char>(
            (nibble(encoded[i * 2]) << 4) | nibble(encoded[i * 2 + 1]));
    }
    return decoded;
}

} // namespace

// ===== DLQEntry JSON Serialization =====

nlohmann::json DLQEntry::toJson() const {
    Changefeed::ChangeEvent encoded_event = event;
    if (encoded_event.value.has_value() &&
        encoded_event.metadata.is_object() &&
        encoded_event.metadata.value("_compressed", false)) {
        encoded_event.value = hexEncode(*encoded_event.value);
        encoded_event.metadata["_dlq_value_encoding"] = "hex";
    }
    return {
        {"dlq_sequence",    dlq_sequence},
        {"event",           encoded_event.toJson()},
        {"failure_reason",  failure_reason},
        {"attempt_count",   attempt_count},
        {"enqueued_at_ms",  enqueued_at_ms}
    };
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), uint64_t(), int64_t(), contains().
 */
DLQEntry DLQEntry::fromJson(const nlohmann::json& j) {
    DLQEntry entry;
    entry.dlq_sequence    = j.value("dlq_sequence",   uint64_t(0));
    entry.failure_reason  = j.value("failure_reason", std::string{});
    entry.attempt_count   = j.value("attempt_count",  0);
    entry.enqueued_at_ms  = j.value("enqueued_at_ms", int64_t(0));
    if (j.contains("event")) {
        auto encoded_event = j["event"];
        const bool unpublished =
            encoded_event.value("sequence", uint64_t(0)) == 0;
        if (unpublished) {
            // Buffers transfer pre-publication events to the DLQ with sequence
            // zero. Decode the canonical event shape without weakening the
            // Changefeed's published-event invariant, then retain the
            // unpublished marker for replay.
            encoded_event["sequence"] = uint64_t(1);
        }
        entry.event = Changefeed::ChangeEvent::fromJson(encoded_event);
        if (unpublished) {
            entry.event.sequence = 0;
        }
        if (entry.event.metadata.is_object() &&
            entry.event.metadata.value("_dlq_value_encoding", "") == "hex") {
            if (!entry.event.value.has_value()) {
                throw std::invalid_argument("DLQ encoded event is missing its payload");
            }
            entry.event.value = hexDecode(*entry.event.value);
            entry.event.metadata.erase("_dlq_value_encoding");
        }
    }
    return entry;
}

// ===== DeadLetterQueue Implementation =====

DeadLetterQueue::DeadLetterQueue(rocksdb::TransactionDB* db,
                                 rocksdb::ColumnFamilyHandle* cf)
    : db_(db), cf_(cf) {
    if (!db_) {
        throw std::invalid_argument("DeadLetterQueue: db cannot be null");
    }
}

std::string DeadLetterQueue::makeKey(uint64_t dlq_sequence) const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%020llu",
                  KEY_PREFIX, static_cast<unsigned long long>(dlq_sequence));
    return std::string(buf);
}

/**
 * @brief Enqueue.
 * @param[in] event Input parameter.
 * @param[in] failure_reason Input parameter.
 * @param[in] attempt_count Input parameter.
 * @return Return value.
 * @throws error::dbOperationFailed if an error occurs.
 * @details Calls: nextSequence(), std::chrono::system_clock::now(), time_since_epoch(), count(), makeKey(), toJson(), dump(), Put().
 */
DLQEntry DeadLetterQueue::enqueue(const Changefeed::ChangeEvent& event,
                                  const std::string& failure_reason,
                                  int attempt_count) {
    std::lock_guard<std::mutex> lock(sequence_mutex_);

    rocksdb::ReadOptions read_opts;
    std::string seq_value;
    auto* column_family = cf_ ? cf_ : db_->DefaultColumnFamily();
    const auto read_status =
        db_->Get(read_opts, column_family, SEQUENCE_KEY, &seq_value);

    uint64_t previous_sequence = 0;
    if (read_status.ok()) {
        const auto parsed = std::from_chars(
            seq_value.data(), seq_value.data() + seq_value.size(),
            previous_sequence);
        if (seq_value.empty() || parsed.ec != std::errc{} ||
            parsed.ptr != seq_value.data() + seq_value.size()) {
            throw error::sequenceGenerationFailed(
                "invalid persisted DLQ sequence counter");
        }
    } else if (!read_status.IsNotFound()) {
        throw error::sequenceGenerationFailed(read_status.ToString());
    }

    DLQEntry entry;
    entry.dlq_sequence   = previous_sequence + 1;
    entry.event          = event;
    entry.failure_reason = failure_reason;
    entry.attempt_count  = attempt_count;
    entry.enqueued_at_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::system_clock::now().time_since_epoch())
                               .count();

    const std::string key   = makeKey(entry.dlq_sequence);
    const std::string value = entry.toJson().dump();

    rocksdb::WriteBatch batch;
    batch.Put(column_family, SEQUENCE_KEY,
              std::to_string(entry.dlq_sequence));
    batch.Put(column_family, key, value);

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    const rocksdb::Status s = db_->Write(write_opts, &batch);
    if (!s.ok()) {
        THEMIS_ERROR("DeadLetterQueue: failed to enqueue event (key={}): {}",
                     event.key, s.ToString());
        throw error::dbOperationFailed("DLQ enqueue", s.ToString());
    }

    THEMIS_WARN("DeadLetterQueue: enqueued event (key={}, dlq_seq={}, attempts={}): {}",
                event.key, entry.dlq_sequence, attempt_count, failure_reason);
    return entry;
}

DLQEntry DeadLetterQueue::getEntry(uint64_t dlq_sequence) const {
    const std::string key = makeKey(dlq_sequence);
    std::string value = {};
    rocksdb::ReadOptions read_opts;
    rocksdb::Status s;

    s = db_->Get(read_opts, cf_ ? cf_ : db_->DefaultColumnFamily(),
                 key, &value);

    if (!s.ok()) {
        throw error::invalidArgument("dlq_sequence",
                                     "DLQ entry not found: " + std::to_string(dlq_sequence));
    }

    return DLQEntry::fromJson(nlohmann::json::parse(value));
}

/**
 * @brief Replay.
 * @param[in] dlq_sequence Input parameter.
 * @param[in,out] changefeed Input/output parameter.
 * @return Return value.
 * @details Calls: getEntry(), recordEvent(), remove(), THEMIS_WARN(), THEMIS_INFO().
 */
Changefeed::ChangeEvent DeadLetterQueue::replay(uint64_t dlq_sequence,
                                                 Changefeed& changefeed) {
    DLQEntry entry = getEntry(dlq_sequence);

    if (entry.event.metadata.contains("_compressed") &&
        entry.event.metadata["_compressed"] == true) {
        if (!entry.event.value.has_value()) {
            throw CDCException(ErrorCode::DECOMPRESSION_FAILED,
                               ErrorSeverity::FAILURE,
                               "Compressed DLQ event has no payload",
                               "dlq_sequence=" + std::to_string(dlq_sequence));
        }
        try {
            const std::vector<uint8_t> compressed(
                entry.event.value->begin(), entry.event.value->end());
            const auto decompressed = utils::zstd_decompress(compressed);
            if (decompressed.empty()) {
                throw std::runtime_error("decompression returned empty result");
            }
            entry.event.value =
                std::string(decompressed.begin(), decompressed.end());
            entry.event.metadata.erase("_compressed");
        } catch (const std::exception& e) {
            throw CDCException(ErrorCode::DECOMPRESSION_FAILED,
                               ErrorSeverity::FAILURE,
                               "Failed to decompress DLQ event",
                               "dlq_sequence=" + std::to_string(dlq_sequence) +
                               "; error=" + e.what());
        }
    }

    // Reset sequence so the Changefeed assigns a fresh one
    entry.event.sequence = 0;

    Changefeed::ChangeEvent recorded = changefeed.recordEvent(entry.event);

    // Remove from DLQ on successful replay
    if (!remove(dlq_sequence)) {
        throw error::dbOperationFailed(
            "DLQ replay removal",
            "replay published sequence=" + std::to_string(recorded.sequence) +
            " but dlq_seq=" + std::to_string(dlq_sequence) +
            " remains retry-owned");
    }

    THEMIS_INFO("DeadLetterQueue: replayed dlq_seq={} → new seq={}",
                dlq_sequence, recorded.sequence);
    return recorded;
}

/**
 * @brief Remove.
 * @param[in] dlq_sequence Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: makeKey(), Get(), IsNotFound(), ok(), THEMIS_ERROR(), ToString(), Delete(), THEMIS_DEBUG().
 */
bool DeadLetterQueue::remove(uint64_t dlq_sequence) {
#ifdef THEMIS_TEST_BUILD
    if (test_fail_next_remove_.exchange(false)) {
        THEMIS_ERROR("DeadLetterQueue: injected removal failure for dlq_seq={}",
                     dlq_sequence);
        return false;
    }
#endif

    const std::string key = makeKey(dlq_sequence);
    rocksdb::ReadOptions read_opts;
    std::string existing = {};
    rocksdb::Status read_status;

    auto* column_family = cf_ ? cf_ : db_->DefaultColumnFamily();
    read_status = db_->Get(read_opts, column_family, key, &existing);

    if (read_status.IsNotFound()) {
        return false;
    }
    if (!read_status.ok()) {
        THEMIS_ERROR("DeadLetterQueue: failed to read dlq_seq={} before remove: {}",
                     dlq_sequence, read_status.ToString());
        return false;
    }

    rocksdb::WriteOptions write_opts;
    write_opts.sync = true;
    rocksdb::Status s;

    s = db_->Delete(write_opts, column_family, key);

    if (s.ok()) {
        THEMIS_DEBUG("DeadLetterQueue: removed dlq_seq={}", dlq_sequence);
        return true;
    }

    THEMIS_ERROR("DeadLetterQueue: failed to remove dlq_seq={}: {}",
                 dlq_sequence, s.ToString());
    return false;
}

/**
 * @brief Drain.
 * @return Return value.
 * @details Calls: reset(), NewIterator(), makeKey(), Seek(), Valid(), key(), ToString(), compare().
 */
size_t DeadLetterQueue::drain() {
    rocksdb::ReadOptions  read_opts;
    rocksdb::WriteOptions write_opts;

    std::unique_ptr<rocksdb::Iterator> it = {};

    auto* column_family = cf_ ? cf_ : db_->DefaultColumnFamily();
    it.reset(db_->NewIterator(read_opts, column_family));

    const std::string prefix_start = makeKey(0);
    it->Seek(prefix_start);

    size_t deleted = 0;
    while (it->Valid()) {
        const std::string key = it->key().ToString();
        if (key.compare(0, std::strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        rocksdb::Status s;
        s = db_->Delete(write_opts, column_family, key);

        if (s.ok()) {
            ++deleted;
        } else {
            THEMIS_WARN("DeadLetterQueue: drain failed to delete key={}: {}",
                        key, s.ToString());
        }

        it->Next();
    }

    THEMIS_INFO("DeadLetterQueue: drained {} entries", deleted);
    return deleted;
}

std::vector<DLQEntry> DeadLetterQueue::listEntries(size_t limit) const {
    std::vector<DLQEntry> results;

    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it;

    it.reset(db_->NewIterator(
        read_opts, cf_ ? cf_ : db_->DefaultColumnFamily()));

    const std::string start = makeKey(0);
    it->Seek(start);

    while (it->Valid()) {
        const std::string key = it->key().ToString();
        if (key.compare(0, std::strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }

        try {
            DLQEntry entry = DLQEntry::fromJson(
                nlohmann::json::parse(it->value().ToString()));
            results.push_back(std::move(entry));
        } catch (const std::exception& e) {
            THEMIS_WARN("DeadLetterQueue: failed to parse entry at key={}: {}",
                        key, e.what());
        }

        if (limit > 0 && results.size() >= limit) {
            break;
        }
        it->Next();
    }

    return results;
}

size_t DeadLetterQueue::size() const {
    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it;

    it.reset(db_->NewIterator(
        read_opts, cf_ ? cf_ : db_->DefaultColumnFamily()));

    const std::string start = makeKey(0);
    it->Seek(start);

    size_t count = 0;
    while (it->Valid()) {
        const std::string key = it->key().ToString();
        if (key.compare(0, std::strlen(KEY_PREFIX), KEY_PREFIX) != 0) {
            break;
        }
        ++count;
        it->Next();
    }

    return count;
}

} // namespace cdc
} // namespace themis
