/**
 * @file delivery_tracker.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/delivery_tracker.h"
#include "utils/logger.h"
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction.h>
#include <rocksdb/utilities/transaction_db.h>
#include <algorithm>
#include <charconv>
#include <limits>
#include <memory>
#include <set>

namespace themis {
namespace cdc {

DeliveryTracker::DeliveryTracker(DeliveryTrackerConfig config,
                                 RedeliveryCallback callback,
                                 rocksdb::TransactionDB* storage_db)
    : config_(std::move(config))
    , redelivery_callback_(std::move(callback))
    , storage_db_(storage_db)
{
}

DeliveryTracker::~DeliveryTracker() {
    stop();
}

std::string DeliveryTracker::ackKey(const std::string& consumer_id) const {
    std::string key = "cdc_delivery_ack:v1:";
    key += std::to_string(consumer_id.size());
    key += ':';
    key += consumer_id;
    return key;
}

std::string DeliveryTracker::stateKey(const std::string& consumer_id) const {
    std::string key = "cdc_delivery_state:v1:";
    key += std::to_string(consumer_id.size());
    key += ':';
    key += consumer_id;
    return key;
}

std::string DeliveryTracker::serializeConsumerState(
    const ConsumerState& state) const {
    nlohmann::json pending = nlohmann::json::array();
    for (const auto& [sequence, pending_event] : state.pending) {
        (void)sequence;
        const int64_t delivered_at_unix_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                pending_event.delivered_at.time_since_epoch())
                .count();
        pending.push_back({
            {"event", pending_event.event.toJson()},
            {"attempt", pending_event.attempt},
            {"delivered_at_unix_ms", delivered_at_unix_ms}
        });
    }

    return nlohmann::json{
        {"state_type", "cdc_delivery_state"},
        {"schema_version", uint64_t{1}},
        {"acknowledged_up_to", state.acknowledged_up_to},
        {"highest_delivered_sequence", state.highest_delivered_sequence},
        {"pending", std::move(pending)},
        {"total_accepted", state.total_accepted},
        {"total_delivered", state.total_delivered},
        {"total_acknowledged", state.total_acknowledged},
        {"total_redeliveries", state.total_redeliveries},
        {"total_expired", state.total_expired}
    }.dump();
}

DeliveryTracker::ConsumerState DeliveryTracker::deserializeConsumerState(
    const std::string& serialized,
    const std::string& consumer_id) const {
    try {
        const auto durable = nlohmann::json::parse(serialized);
        static const std::vector<std::string> required_fields{
            "state_type",
            "schema_version",
            "acknowledged_up_to",
            "highest_delivered_sequence",
            "pending",
            "total_accepted",
            "total_delivered",
            "total_acknowledged",
            "total_redeliveries",
            "total_expired"
        };
        const auto unsignedValue =
            [](const nlohmann::json& value, const char* field) {
                if (value.is_number_unsigned()) {
                    return value.get<uint64_t>();
                }
                if (value.is_number_integer()) {
                    const int64_t signed_value = value.get<int64_t>();
                    if (signed_value >= 0) {
                        return static_cast<uint64_t>(signed_value);
                    }
                }
                throw std::invalid_argument(
                    std::string(field) + " must be an unsigned integer");
            };

        if (!durable.is_object() ||
            durable.size() != required_fields.size() ||
            std::any_of(required_fields.begin(), required_fields.end(),
                        [&durable](const std::string& field) {
                            return !durable.contains(field);
                        }) ||
            durable.at("state_type") != "cdc_delivery_state" ||
            unsignedValue(
                durable.at("schema_version"), "schema_version") != 1) {
            throw std::invalid_argument(
                "unknown or malformed CDC delivery state schema");
        }

        ConsumerState state;
        state.acknowledged_up_to = unsignedValue(
            durable.at("acknowledged_up_to"), "acknowledged_up_to");
        state.highest_delivered_sequence = unsignedValue(
            durable.at("highest_delivered_sequence"),
            "highest_delivered_sequence");
        state.total_accepted =
            unsignedValue(durable.at("total_accepted"), "total_accepted");
        state.total_delivered =
            unsignedValue(durable.at("total_delivered"), "total_delivered");
        state.total_acknowledged = unsignedValue(
            durable.at("total_acknowledged"), "total_acknowledged");
        state.total_redeliveries = unsignedValue(
            durable.at("total_redeliveries"), "total_redeliveries");
        state.total_expired =
            unsignedValue(durable.at("total_expired"), "total_expired");

        if (state.acknowledged_up_to >
            state.highest_delivered_sequence ||
            !durable.at("pending").is_array()) {
            throw std::invalid_argument(
                "CDC delivery state cursor or pending set is invalid");
        }

        for (const auto& durable_pending : durable.at("pending")) {
            if (!durable_pending.is_object() ||
                durable_pending.size() != 3 ||
                !durable_pending.contains("event") ||
                !durable_pending.contains("attempt") ||
                !durable_pending.contains("delivered_at_unix_ms") ||
                !durable_pending.at("delivered_at_unix_ms").is_number_integer()) {
                throw std::invalid_argument(
                    "malformed pending CDC delivery event");
            }

            PendingEvent pending;
            pending.event =
                Changefeed::ChangeEvent::fromJson(
                    durable_pending.at("event"));
            const uint64_t attempt =
                unsignedValue(
                    durable_pending.at("attempt"), "attempt");
            if (attempt > std::numeric_limits<uint32_t>::max()) {
                throw std::invalid_argument(
                    "pending CDC delivery attempt exceeds uint32");
            }
            pending.attempt = static_cast<uint32_t>(attempt);
            const int64_t delivered_at_unix_ms =
                durable_pending.at("delivered_at_unix_ms").get<int64_t>();
            if (pending.attempt == 0 ||
                delivered_at_unix_ms < 0 ||
                pending.event.sequence <= state.acknowledged_up_to ||
                pending.event.sequence >
                    state.highest_delivered_sequence) {
                throw std::invalid_argument(
                    "pending CDC delivery event has invalid metadata");
            }
            pending.delivered_at =
                std::chrono::system_clock::time_point{
                    std::chrono::duration_cast<
                        std::chrono::system_clock::duration>(
                        std::chrono::milliseconds{
                            delivered_at_unix_ms})};
            if (!state.pending.emplace(
                    pending.event.sequence, std::move(pending)).second) {
                throw std::invalid_argument(
                    "duplicate pending CDC delivery sequence");
            }
        }
        return state;
    } catch (const std::exception& e) {
        throw std::runtime_error(
            "malformed durable CDC consumer state for '" +
            consumer_id + "': " + e.what());
    }
}

std::optional<DeliveryTracker::ConsumerState>
DeliveryTracker::loadConsumerState(
    const std::string& consumer_id) const {
    if (!storage_db_) {
        return std::nullopt;
    }

    std::string value;
    rocksdb::Status status = storage_db_->Get(
        rocksdb::ReadOptions{}, stateKey(consumer_id), &value);
    if (status.ok()) {
        return deserializeConsumerState(value, consumer_id);
    }
    if (!status.IsNotFound()) {
        throw std::runtime_error(
            "failed to read durable CDC consumer state: " +
            status.ToString());
    }

    value.clear();
    status = storage_db_->Get(
        rocksdb::ReadOptions{}, ackKey(consumer_id), &value);
    if (status.IsNotFound()) {
        return std::nullopt;
    }
    if (!status.ok()) {
        throw std::runtime_error(
            "failed to read durable CDC consumer ACK: " + status.ToString());
    }
    if (value.empty()) {
        throw std::runtime_error("empty durable CDC consumer ACK");
    }

    uint64_t sequence = 0;
    const auto result = std::from_chars(
        value.data(), value.data() + value.size(), sequence);
    if (result.ec != std::errc{} ||
        result.ptr != value.data() + value.size() ||
        sequence == std::numeric_limits<uint64_t>::max()) {
        throw std::runtime_error("malformed durable CDC consumer ACK");
    }

    ConsumerState migrated;
    migrated.acknowledged_up_to = sequence;
    migrated.highest_delivered_sequence = sequence;
    return migrated;
}

void DeliveryTracker::persistConsumerState(
    const std::string& consumer_id,
    const ConsumerState& state) const {
    if (!storage_db_) {
        return;
    }

    rocksdb::WriteOptions write_options;
    write_options.sync = true;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        storage_db_->BeginTransaction(write_options));
    if (!transaction) {
        throw std::runtime_error(
            "failed to begin durable CDC consumer state transaction");
    }

    rocksdb::Status status = transaction->Put(
        stateKey(consumer_id), serializeConsumerState(state));
    if (status.ok()) {
        status = transaction->Put(
            ackKey(consumer_id),
            std::to_string(state.acknowledged_up_to));
    }
    if (status.ok()) {
        status = transaction->Commit();
    } else {
        (void)transaction->Rollback();
    }
    if (!status.ok()) {
        throw std::runtime_error(
            "failed to persist durable CDC consumer state for '" +
            consumer_id + "': " + status.ToString());
    }
}

void DeliveryTracker::deleteConsumerState(
    const std::string& consumer_id) const {
    if (!storage_db_) {
        return;
    }

    rocksdb::WriteOptions write_options;
    write_options.sync = true;
    write_options.disableWAL = false;
    std::unique_ptr<rocksdb::Transaction> transaction(
        storage_db_->BeginTransaction(write_options));
    if (!transaction) {
        throw std::runtime_error(
            "failed to begin durable CDC consumer deletion transaction");
    }

    rocksdb::Status status =
        transaction->Delete(stateKey(consumer_id));
    if (status.ok()) {
        status = transaction->Delete(ackKey(consumer_id));
    }
    if (status.ok()) {
        status = transaction->Commit();
    } else {
        (void)transaction->Rollback();
    }
    if (!status.ok()) {
        throw std::runtime_error(
            "failed to remove durable CDC consumer state for '" +
            consumer_id + "': " + status.ToString());
    }
}

bool DeliveryTracker::loadOrCacheConsumerState(
    const std::string& consumer_id,
    ConsumerState& state) const {
    const auto cached = consumers_.find(consumer_id);
    if (cached != consumers_.end()) {
        state = cached->second;
        return true;
    }

    auto durable = loadConsumerState(consumer_id);
    if (!durable.has_value()) {
        return false;
    }
    state = *durable;
    consumers_.emplace(consumer_id, std::move(*durable));
    return true;
}

uint64_t DeliveryTracker::getAcknowledgedUpTo(
    const std::string& consumer_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerState state;
    if (!loadOrCacheConsumerState(consumer_id, state)) {
        return 0;
    }
    return state.acknowledged_up_to;
}

/**
 * @brief Start.
 * @details Calls: exchange(), std::thread(), THEMIS_INFO(), count().
 */
void DeliveryTracker::start() {
    if (running_.exchange(true)) {
        return; // already running
    }

    redelivery_thread_ = std::thread(&DeliveryTracker::redeliveryThreadFunc, this);
    THEMIS_INFO("DeliveryTracker: background redelivery thread started "
                "(ack_timeout={}ms, recheck_interval={}ms)",
                std::chrono::duration_cast<std::chrono::milliseconds>(config_.ack_timeout).count(),
                std::chrono::duration_cast<std::chrono::milliseconds>(config_.recheck_interval).count());
}

/**
 * @brief Stop.
 * @details Calls: exchange(), notify_all(), joinable(), join(), THEMIS_INFO().
 */
void DeliveryTracker::stop() {
    if (!running_.exchange(false)) {
        return; // not running
    }

    cv_.notify_all();

    if (redelivery_thread_.joinable()) {
        redelivery_thread_.join();
    }

    THEMIS_INFO("DeliveryTracker: background redelivery thread stopped");
}

/**
 * @brief Track Delivery.
 * @param[in] consumer_id Identifier of the consumer.
 * @param[in] events Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), lock(), size(), THEMIS_WARN(), std::chrono::steady_clock::now(), emplace(), std::move(), THEMIS_DEBUG().
 */
bool DeliveryTracker::trackDelivery(const std::string& consumer_id,
                                     const std::vector<Changefeed::ChangeEvent>& events) {
    if (events.empty()) {
        return true;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerState current;
    try {
        (void)loadOrCacheConsumerState(consumer_id, current);
    } catch (const std::exception& e) {
        THEMIS_ERROR(
            "DeliveryTracker: cannot load durable state for consumer '{}': {}",
            consumer_id, e.what());
        return false;
    }

    std::set<uint64_t> new_sequences;
    for (const auto& ev : events) {
        if (ev.sequence <= current.acknowledged_up_to ||
            current.pending.count(ev.sequence) != 0) {
            continue;
        }
        new_sequences.insert(ev.sequence);
    }
    const size_t new_pending = new_sequences.size();

    if (config_.max_pending_per_consumer > 0 &&
        current.pending.size() + new_pending >
            config_.max_pending_per_consumer) {
        THEMIS_WARN("DeliveryTracker: consumer '{}' pending limit ({}) would be exceeded "
                    "(current={}, adding={}); rejecting delivery",
                    consumer_id, config_.max_pending_per_consumer,
                    current.pending.size(), new_pending);
        return false;
    }
    if (new_pending == 0) {
        return true;
    }

    ConsumerState next = current;
    const auto now = std::chrono::system_clock::now();
    for (const auto& ev : events) {
        if (ev.sequence <= next.acknowledged_up_to ||
            next.pending.count(ev.sequence) != 0) {
            continue;
        }
        PendingEvent pending;
        pending.event = ev;
        pending.delivered_at = now;
        pending.attempt = 1;
        next.pending.emplace(ev.sequence, std::move(pending));
        next.highest_delivered_sequence =
            std::max(next.highest_delivered_sequence, ev.sequence);
    }
    next.total_accepted += new_pending;
    next.total_delivered += new_pending;

    try {
        persistConsumerState(consumer_id, next);
    } catch (const std::exception& e) {
        THEMIS_ERROR(
            "DeliveryTracker: delivery persistence failed for consumer '{}': {}",
            consumer_id, e.what());
        return false;
    }
    consumers_[consumer_id] = std::move(next);

    THEMIS_DEBUG("DeliveryTracker: tracked {} event(s) for consumer '{}' (pending={})",
                 new_pending, consumer_id,
                 consumers_.find(consumer_id)->second.pending.size());
    return true;
}

/**
 * @brief Acknowledge.
 * @param[in] consumer_id Identifier of the consumer.
 * @param[in] sequence Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), erase(), THEMIS_DEBUG(), size().
 */
bool DeliveryTracker::acknowledge(const std::string& consumer_id, uint64_t sequence) {
    std::lock_guard<std::mutex> lock(mutex_);

    ConsumerState current;
    try {
        if (!loadOrCacheConsumerState(consumer_id, current)) {
            return false;
        }
    } catch (const std::exception& e) {
        THEMIS_ERROR(
            "DeliveryTracker: cannot load durable ACK for consumer '{}': {}",
            consumer_id, e.what());
        return false;
    }
    if (sequence <= current.acknowledged_up_to ||
        sequence > current.highest_delivered_sequence) {
        return false;
    }

    ConsumerState next = current;
    next.acknowledged_up_to = sequence;
    size_t removed = 0;
    for (auto it = next.pending.begin(); it != next.pending.end();) {
        if (it->first <= sequence) {
            it = next.pending.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    next.total_acknowledged += removed;

    try {
        persistConsumerState(consumer_id, next);
    } catch (const std::exception& e) {
        THEMIS_ERROR(
            "DeliveryTracker: ACK persistence failed for consumer '{}': {}",
            consumer_id, e.what());
        return false;
    }
    consumers_[consumer_id] = std::move(next);

    THEMIS_DEBUG("DeliveryTracker: consumer '{}' acknowledged sequence {} (pending={})",
                 consumer_id, sequence,
                 consumers_.find(consumer_id)->second.pending.size());
    return true;
}

/**
 * @brief Acknowledge Up To.
 * @param[in] consumer_id Identifier of the consumer.
 * @param[in] up_to_sequence Input parameter.
 * @return Return value.
 * @details Calls: lock(), find(), end(), begin(), erase(), THEMIS_DEBUG(), size().
 */
size_t DeliveryTracker::acknowledgeUpTo(const std::string& consumer_id,
                                         uint64_t up_to_sequence) {
    std::lock_guard<std::mutex> lock(mutex_);

    ConsumerState current;
    const bool known = loadOrCacheConsumerState(consumer_id, current);
    if (!known) {
        current.acknowledged_up_to = 0;
        current.highest_delivered_sequence = 0;
    }
    if (up_to_sequence <= current.acknowledged_up_to) {
        return 0;
    }
    if (up_to_sequence > current.highest_delivered_sequence) {
        throw std::invalid_argument(
            "CDC ACK sequence exceeds the highest delivered sequence");
    }

    ConsumerState next = current;
    next.acknowledged_up_to = up_to_sequence;
    size_t removed = 0;
    auto it = next.pending.begin();
    while (it != next.pending.end() && it->first <= up_to_sequence) {
        it = next.pending.erase(it);
        removed++;
    }
    next.total_acknowledged += removed;

    persistConsumerState(consumer_id, next);
    consumers_[consumer_id] = std::move(next);

    THEMIS_DEBUG("DeliveryTracker: consumer '{}' cumulative-acked up to seq {} "
                 "(removed={}, pending={})",
                 consumer_id, up_to_sequence, removed,
                 consumers_.find(consumer_id)->second.pending.size());
    return removed;
}

std::vector<Changefeed::ChangeEvent>
DeliveryTracker::getPendingRedelivery(const std::string& consumer_id,
                                       std::optional<std::chrono::milliseconds> timeout_override,
                                       size_t max_events,
                                       size_t max_serialized_bytes) {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    ConsumerState current;
    if (!loadOrCacheConsumerState(consumer_id, current)) {
        return {};
    }

    ConsumerState next = current;
    const auto now = std::chrono::system_clock::now();
    const auto effective_timeout = timeout_override.value_or(config_.ack_timeout);

    std::vector<Changefeed::ChangeEvent> to_redeliver;
    std::vector<uint64_t> to_expire;
    size_t serialized_bytes = 0;

    for (auto& [seq, pending] : next.pending) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - pending.delivered_at);

        if (elapsed >= effective_timeout) {
            if (config_.max_redelivery_attempts > 0 &&
                pending.attempt >= config_.max_redelivery_attempts) {
                // Max attempts reached — expire the event
                to_expire.push_back(seq);
                next.total_expired++;
            } else if (to_redeliver.size() < max_events) {
                const auto event_json = pending.event.toJson().dump();
                const size_t frame_bytes =
                    std::string("id: ").size() +
                    std::to_string(pending.event.sequence).size() + 1 +
                    std::string("data: ").size() +
                    event_json.size() + 2;
                if (frame_bytes > max_serialized_bytes ||
                    serialized_bytes >
                        max_serialized_bytes - frame_bytes) {
                    break;
                }
                to_redeliver.push_back(pending.event);
                serialized_bytes += frame_bytes;
                pending.delivered_at = now; // reset timer for next round
                pending.attempt++;
                next.total_redeliveries++;
            }
        }
    }

    for (uint64_t seq : to_expire) {
        next.pending.erase(seq);
    }

    if (!to_redeliver.empty() || !to_expire.empty()) {
        persistConsumerState(consumer_id, next);
        consumers_[consumer_id] = std::move(next);
    }

    for (uint64_t seq : to_expire) {
        THEMIS_WARN(
            "DeliveryTracker: consumer '{}' event seq={} expired",
            consumer_id, seq);
    }
    if (!to_redeliver.empty()) {
        THEMIS_INFO("DeliveryTracker: redelivering {} event(s) to consumer '{}'",
                    to_redeliver.size(), consumer_id);
    }

    return to_redeliver;
}

std::vector<uint64_t> DeliveryTracker::getPendingSequences(
    const std::string& consumer_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerState state;
    if (!loadOrCacheConsumerState(consumer_id, state)) {
        return {};
    }
    std::vector<uint64_t> sequences;
    sequences.reserve(state.pending.size());
    for (const auto& [sequence, pending] : state.pending) {
        (void)pending;
        sequences.push_back(sequence);
    }
    return sequences;
}

bool DeliveryTracker::pendingRedeliveryFits(
    const std::string& consumer_id,
    std::optional<std::chrono::milliseconds> timeout_override,
    size_t max_events,
    size_t max_serialized_bytes) const {
    std::lock_guard<std::mutex> lock(mutex_);
    ConsumerState state;
    if (!loadOrCacheConsumerState(consumer_id, state)) {
        return true;
    }
    const auto now = std::chrono::system_clock::now();
    const auto effective_timeout =
        timeout_override.value_or(config_.ack_timeout);
    size_t eligible = 0;
    size_t serialized_bytes = 0;
    for (const auto& [sequence, pending] : state.pending) {
        (void)sequence;
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                now - pending.delivered_at);
        if (elapsed < effective_timeout) {
            continue;
        }
        if (config_.max_redelivery_attempts > 0 &&
            pending.attempt >= config_.max_redelivery_attempts) {
            continue;
        }
        if (eligible++ >= max_events) {
            return false;
        }
        const auto event_json = pending.event.toJson().dump();
        const size_t frame_bytes =
            std::string("id: ").size() +
            std::to_string(pending.event.sequence).size() + 1 +
            std::string("data: ").size() +
            event_json.size() + 2;
        if (frame_bytes > max_serialized_bytes ||
            serialized_bytes > max_serialized_bytes - frame_bytes) {
            return false;
        }
        serialized_bytes += frame_bytes;
    }
    return true;
}

/**
 * @brief Remove Consumer.
 * @param[in] consumer_id Identifier of the consumer.
 * @details Calls: lock(), erase(), THEMIS_INFO().
 */
void DeliveryTracker::removeConsumer(const std::string& consumer_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    deleteConsumerState(consumer_id);
    size_t erased = consumers_.erase(consumer_id);
    if (erased > 0) {
        THEMIS_INFO("DeliveryTracker: removed consumer '{}'", consumer_id);
    }
}

std::optional<ConsumerDeliveryStats>
DeliveryTracker::getStats(const std::string& consumer_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    ConsumerState loaded;
    if (!loadOrCacheConsumerState(consumer_id, loaded)) {
        return std::nullopt;
    }

    const ConsumerState& state = loaded;
    ConsumerDeliveryStats stats;
    stats.consumer_id = consumer_id;
    stats.pending_count = state.pending.size();
    stats.total_accepted = state.total_accepted;
    stats.total_delivered = state.total_delivered;
    stats.total_acknowledged = state.total_acknowledged;
    stats.total_redeliveries = state.total_redeliveries;
    stats.total_expired = state.total_expired;
    return stats;
}

std::vector<ConsumerDeliveryStats> DeliveryTracker::getAllStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<ConsumerDeliveryStats> result = {};

    result.reserve(consumers_.size());
    for (const auto& [consumer_id, state] : consumers_) {
        ConsumerDeliveryStats stats;
        stats.consumer_id = consumer_id;
        stats.pending_count = state.pending.size();
        stats.total_accepted = state.total_accepted;
        stats.total_delivered = state.total_delivered;
        stats.total_acknowledged = state.total_acknowledged;
        stats.total_redeliveries = state.total_redeliveries;
        stats.total_expired = state.total_expired;
        result.push_back(std::move(stats));
    }
    return result;
}

size_t DeliveryTracker::consumerCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return consumers_.size();
}

/**
 * @brief ===== Background Redelivery Thread =====
 * @details Calls: THEMIS_DEBUG(), load(), lock(), wait_for(), checkAndRedeliver(), THEMIS_ERROR(), what().
 */

void DeliveryTracker::redeliveryThreadFunc() {
    THEMIS_DEBUG("DeliveryTracker: redelivery thread running");

    while (running_.load(std::memory_order_relaxed)) {
        {
            std::unique_lock<std::mutex> lock(cv_mutex_);
            cv_.wait_for(lock, config_.recheck_interval, [this] {
                return !running_.load(std::memory_order_relaxed);
            });
        }

        if (!running_.load(std::memory_order_relaxed)) {
            break;
        }

        try {
            checkAndRedeliver();
        } catch (const std::exception& e) {
            THEMIS_ERROR("DeliveryTracker: error in redelivery thread: {}", e.what());
        }
    }

    THEMIS_DEBUG("DeliveryTracker: redelivery thread exiting");
}

/**
 * @brief Check And Redeliver.
 * @details Calls: lock(), reserve(), size(), push_back(), getPendingRedelivery(), empty(), redelivery_callback_().
 */
void DeliveryTracker::checkAndRedeliver() {
    if (!redelivery_callback_) {
        return;
    }

    // Collect consumer IDs under lock, then call getPendingRedelivery per consumer
    // (getPendingRedelivery acquires the lock itself).
    std::vector<std::string> consumer_ids;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        consumer_ids.reserve(consumers_.size());
        for (const auto& [id, _] : consumers_) {
            consumer_ids.push_back(id);
        }
    }

    for (const auto& cid : consumer_ids) {
        auto events = getPendingRedelivery(cid);
        if (!events.empty()) {
            redelivery_callback_(cid, events);
        }
    }
}

} // namespace cdc
} // namespace themis
