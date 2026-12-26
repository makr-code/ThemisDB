/**
 * @file cdc_ws_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "cdc/cdc_ws_handler.h"

#include <chrono>
#include <optional>
#include <unordered_set>

#include "utils/logger.h"

namespace themis {
namespace cdc {

using json = nlohmann::json;

// ---------------------------------------------------------------------------
// handleFrame
// ---------------------------------------------------------------------------

/**
 * @brief Handle Frame.
 * @param[in] frame Input parameter.
 * @return Return value.
 * @details Calls: value(), empty(), push_back(), contains(), is_string(), is_array(), insert(), getCommittedOffset().
 */
std::vector<json> CdcWebSocketHandler::handleFrame(const json &frame) {
    std::vector<json> responses;

    const std::string action      = frame.value("action", "");
    const std::string id          = frame.value("id", "");
    const std::string group_id    = frame.value("group_id", "");
    const std::string consumer_id = frame.value("consumer_id", "");

    if (action == "subscribe") {
        if (!group_id.empty() && consumer_id.empty()) {
            responses.push_back({{"action", "error"},
                                 {"message", "consumer group subscribe requires 'consumer_id'"}});
            return responses;
        }
        if (!frame.contains("collection") ||
            !frame["collection"].is_string() ||
            frame["collection"].get_ref<const std::string&>().empty()) {
            responses.push_back({{"action", "error"},
                                 {"message", "subscribe requires one exact 'collection'"}});
            return responses;
        }
        if (frame.contains("key_prefix")) {
            responses.push_back({{"action", "error"},
                                 {"message", "key_prefix is not accepted; use 'collection'"}});
            return responses;
        }
        if (!group_id.empty() && !group_manager_) {
            responses.push_back({{"action", "error"},
                                 {"message", "consumer group manager is unavailable"}});
            return responses;
        }
        // Keep the protocol-facing ID stable while using an unambiguous
        // internal key for map lookup.
        std::string sub_key = id;
        if (sub_key.empty()) {
            if (!group_id.empty()) {
                sub_key = group_id + ":" + consumer_id;
            } else {
                responses.push_back({{"action", "error"}, {"message", "subscribe requires 'id' or 'group_id'"}});
                return responses;
            }
        }
        const std::string storage_key = subscriptionKey(frame);
        if (storage_key.empty()) {
            responses.push_back({{"action", "error"},
                                 {"message", "subscribe identity is incomplete"}});
            return responses;
        }

        Subscription sub;
        sub.id          = sub_key;
        sub.collection  = frame["collection"].get<std::string>();
        sub.group_id = group_id.empty()
            ? std::string{}
            : scopeGroupId(group_id, sub.collection);
        sub.consumer_id = consumer_id.empty()
            ? std::string{}
            : scopeConsumerId(consumer_id);

        // "collection" maps to key_prefix as "collection:" (convention used
        // across all CDC endpoints to scope events to a document collection).
        sub.key_prefix = sub.collection + ":";

        // Parse optional event_types filter.
        if (frame.contains("event_types") && frame["event_types"].is_array()) {
            for (const auto &et : frame["event_types"]) {
                if (!et.is_string()) {
                    continue;
                }
                const std::string s = et.get<std::string>();
                if (s == "PUT") {
                    sub.event_types.insert(Changefeed::ChangeEventType::EVENT_PUT);
                } else if (s == "DELETE") {
                    sub.event_types.insert(Changefeed::ChangeEventType::EVENT_DELETE);
                } else if (s == "TRANSACTION_COMMIT") {
                    sub.event_types.insert(Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT);
                } else if (s == "TRANSACTION_ROLLBACK") {
                    sub.event_types.insert(Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK);
                }
            }
        }

        // Consumer-group mode: resume from the group's durable committed offset.
        // This lets a consumer reconnect and continue from where the group left
        // off without scanning the full change log (v1.8.0 acceptance criterion).
        if (!group_id.empty() && group_manager_ != nullptr) {
            try {
                const uint64_t committed =
                    group_manager_->getCommittedOffset(
                        sub.group_id, sub.consumer_id);
                sub.last_acked_sequence  = committed;
                sub.last_sent_sequence   = committed;
                sub.last_scanned_sequence = committed;
                THEMIS_INFO("CdcWebSocketHandler: group subscription '{}' resuming from "
                            "committed_sequence+1={}",
                            sub_key, committed + 1);
            } catch (const std::exception &e) {
                THEMIS_WARN("CdcWebSocketHandler: rejected group subscription '{}': {}",
                            group_id, e.what());
                responses.push_back({{"action", "error"},
                                     {"message", "consumer group is unavailable"}});
                return responses;
            }
        }
        // Explicit from_sequence overrides the group committed offset.
        if (frame.contains("from_sequence") && frame["from_sequence"].is_number_unsigned()) {
            const uint64_t from_seq = frame["from_sequence"].get<uint64_t>();
            // last_acked and last_sent are set so the first poll fetches from
            // from_seq onwards (listEvents excludes the from_sequence itself).
            sub.last_acked_sequence = (from_seq > 0) ? (from_seq - 1) : 0;
            sub.last_sent_sequence  = sub.last_acked_sequence;
            sub.last_scanned_sequence = sub.last_acked_sequence;
        }

        const std::string key_prefix_copy = sub.key_prefix;
        {
            std::lock_guard<std::mutex> lock(mu_);
            subscriptions_[storage_key] = std::move(sub);
        }

        THEMIS_INFO("CdcWebSocketHandler: subscription '{}' created (prefix='{}', group='{}')", sub_key,
                    key_prefix_copy, group_id);

        responses.push_back({{"action", "subscribed"}, {"id", sub_key}});
    } else if (action == "unsubscribe") {
        const std::string unsub_key = subscriptionKey(frame);
        if (unsub_key.empty()) {
            responses.push_back({{"action", "error"}, {"message", "unsubscribe requires 'id' or 'group_id'"}});
            return responses;
        }
        const std::string response_id =
            !id.empty() ? id : (group_id + ":" + consumer_id);

        bool removed = {};
        {
            std::lock_guard<std::mutex> lock(mu_);
            removed = subscriptions_.erase(unsub_key) > 0;
        }

        THEMIS_INFO("CdcWebSocketHandler: subscription '{}' {}", unsub_key, removed ? "removed" : "not found");

        responses.push_back(removed
            ? json{{"action", "unsubscribed"}, {"id", response_id}}
            : json{{"action", "error"}, {"message", "subscription not found"}});
    } else if (action == "ack") {
        // Accept ack by explicit "id" or by "group_id" (v1.8.0 group protocol).
        // When acking by group_id, advance the durable committed offset in
        // ConsumerGroupManager so the group resumes correctly after reconnect.
        const uint64_t acked_seq = frame.value("sequence", uint64_t(0));

        const std::string ack_key = subscriptionKey(frame);
        if (ack_key.empty()) {
            responses.push_back({{"action", "error"},
                                 {"message", "ack requires 'id' or 'group_id'"}});
            return responses;
        }

        std::lock_guard<std::mutex> lock(mu_);
        const auto it = subscriptions_.find(ack_key);
        if (it == subscriptions_.end()) {
            responses.push_back({{"action", "error"},
                                 {"message", "subscription not found"}});
            return responses;
        }

        auto& sub = it->second;
        if (acked_seq > sub.last_sent_sequence) {
            responses.push_back({{"action", "error"},
                                 {"message", "ack exceeds delivered sequence"}});
            return responses;
        }
        if (acked_seq <= sub.last_acked_sequence) {
            return responses;
        }

        if (!sub.group_id.empty()) {
            if (group_manager_ == nullptr) {
                responses.push_back({{"action", "error"},
                                     {"message", "consumer group manager is unavailable"}});
                return responses;
            }
            try {
                group_manager_->acknowledgeEvents(
                    sub.group_id, sub.consumer_id, acked_seq);
            } catch (const std::exception& e) {
                THEMIS_ERROR("CdcWebSocketHandler: acknowledgeEvents failed for "
                             "group '{}', consumer '{}': {}",
                             sub.group_id, sub.consumer_id, e.what());
                responses.push_back({{"action", "error"},
                                     {"message", "ack persistence failed"}});
                return responses;
            }
        }

        // Pending state is released only after group persistence succeeds.
        while (!sub.pending_ack.empty()) {
            const uint64_t seq =
                sub.pending_ack.front().frame.value("sequence", uint64_t(0));
            if (seq > acked_seq) {
                break;
            }
            sub.pending_ack.pop_front();
        }
        sub.last_acked_sequence = acked_seq;
        THEMIS_DEBUG("CdcWebSocketHandler: ack '{}' up to seq {}", ack_key, acked_seq);
        // No response frame for ack; the client is only notified on error.
    } else {
        responses.push_back({{"action", "error"}, {"message", "unknown action: " + action}});
    }

    return responses;
}

std::string CdcWebSocketHandler::scopeGroupId(
    const std::string& group_id,
    const std::string& collection) const {
    if (identity_scope_.empty()) {
        return group_id;
    }
    std::string result = "cdc-ws-group:v1:";
    appendIdentityComponent(result, identity_scope_);
    appendIdentityComponent(result, collection);
    appendIdentityComponent(result, group_id);
    return result;
}

std::string CdcWebSocketHandler::scopeConsumerId(
    const std::string& consumer_id) const {
    if (identity_scope_.empty()) {
        return consumer_id;
    }
    std::string result = "cdc-ws-consumer:v1:";
    appendIdentityComponent(result, identity_scope_);
    appendIdentityComponent(result, consumer_id);
    return result;
}

void CdcWebSocketHandler::appendIdentityComponent(
    std::string& target, const std::string& value) {
    target += std::to_string(value.size());
    target.push_back(':');
    target += value;
}

std::string CdcWebSocketHandler::subscriptionKey(const json& frame) {
    const std::string id = frame.value("id", "");
    const std::string group_id = frame.value("group_id", "");
    const std::string consumer_id = frame.value("consumer_id", "");

    std::string result = "cdc-ws-subscription:v1:";
    if (!id.empty()) {
        result += "id:";
        appendIdentityComponent(result, id);
        return result;
    }
    if (group_id.empty() || consumer_id.empty()) {
        return {};
    }
    result += "group:";
    appendIdentityComponent(result, group_id);
    appendIdentityComponent(result, consumer_id);
    return result;
}

std::string CdcWebSocketHandler::makeIdentityScope(
    const std::string& tenant_id,
    const std::string& principal_id) {
    std::string result = "cdc-ws-identity:v1:";
    appendIdentityComponent(result, tenant_id);
    appendIdentityComponent(result, principal_id);
    return result;
}

// ---------------------------------------------------------------------------
// pollEvents
// ---------------------------------------------------------------------------

/**
 * @brief Poll Events.
 * @param[in,out] feed Input/output parameter.
 * @return Return value.
 * @details Calls: lock(), size(), fetch_add(), THEMIS_WARN(), load(), empty(), listEvents(), std::chrono::steady_clock::now().
 */
std::vector<json> CdcWebSocketHandler::pollEvents(Changefeed &feed) {
    std::vector<json> frames;

    std::lock_guard<std::mutex> lock(mu_);

    for (auto it = subscriptions_.begin(); it != subscriptions_.end();) {
        auto& sub = it->second;

        // Back-pressure: pause delivery when the pending-ack window is full.
        // Record the cdc_ws_overflow_total metric each time this fires.
        if (sub.pending_ack.size() >= static_cast<size_t>(max_pending_ack_)) {
            ws_overflow_total_.fetch_add(1, std::memory_order_relaxed);
            THEMIS_WARN("CdcWebSocketHandler: subscription '{}' pending_ack full "
                        "({}), pausing delivery (cdc_ws_overflow_total={})",
                        sub.id, sub.pending_ack.size(),
                        ws_overflow_total_.load(std::memory_order_relaxed));
            ++it;
            continue;
        }

        Changefeed::ListOptions opts;
        opts.from_sequence = sub.last_scanned_sequence;
        opts.limit         = 100;
        opts.long_poll_ms  = 0; // Non-blocking; caller drives the poll interval.
        if (!sub.key_prefix.empty()) {
            opts.key_prefix = sub.key_prefix;
        }
        if (!sub.event_types.empty()) {
            opts.event_types = sub.event_types;
        }

        try {
            auto events = feed.listEvents(opts);
            const auto now = std::chrono::steady_clock::now();
            std::vector<PendingEvent> pending_batch;
            std::vector<json> event_batch;
            pending_batch.reserve(events.size());
            event_batch.reserve(events.size());
            bool partition_lookup_failed = false;
            uint64_t last_scanned_sequence = sub.last_scanned_sequence;
            uint64_t last_delivered_sequence = sub.last_sent_sequence;

            for (const auto &ev : events) {
                // Re-check back-pressure within the batch.
                if (sub.pending_ack.size() + pending_batch.size() >=
                    static_cast<size_t>(max_pending_ack_)) {
                    break;
                }
                last_scanned_sequence = ev.sequence;

                // Consumer-group mode: filter events to the consumer's partition.
                // Each event's key is hashed modulo consumer_count; only events
                // whose partition matches this consumer's partition are delivered.
                if (!sub.group_id.empty() && group_manager_ != nullptr) {
                    try {
                        if (!group_manager_->consumerHandlesKey(sub.group_id, sub.consumer_id, ev.key)) {
                            continue; // Belongs to a different consumer's partition
                        }
                        group_manager_->recordDelivery(
                            sub.group_id, sub.consumer_id, ev);
                    } catch (const std::exception &e) {
                        THEMIS_WARN("CdcWebSocketHandler: consumer partition check failed for "
                                     "subscription '{}' (group='{}', consumer='{}'): {}",
                                     sub.id, sub.group_id, sub.consumer_id, e.what());
                        partition_lookup_failed = true;
                        break;
                    } catch (const std::string &e) {
                        THEMIS_WARN("CdcWebSocketHandler: consumer partition check failed for "
                                     "subscription '{}' (group='{}', consumer='{}'): {}",
                                     sub.id, sub.group_id, sub.consumer_id, e);
                        partition_lookup_failed = true;
                        break;
                    } catch (const char *e) {
                        THEMIS_WARN("CdcWebSocketHandler: consumer partition check failed for "
                                     "subscription '{}' (group='{}', consumer='{}'): {}",
                                     sub.id, sub.group_id, sub.consumer_id,
                                     (e ? e : "<null>"));
                        partition_lookup_failed = true;
                        break;
                    } catch (...) {
                        THEMIS_ERROR("CdcWebSocketHandler: consumer partition check failed for "
                                     "subscription '{}' (group='{}', consumer='{}')",
                                     sub.id, sub.group_id, sub.consumer_id);
                        partition_lookup_failed = true;
                        break;
                    }
                }

                auto event_frame = buildEventFrame(ev, sub.id);
                event_frame["collection"] = sub.collection;
                pending_batch.push_back({event_frame, now});
                event_batch.push_back(std::move(event_frame));
                last_delivered_sequence = ev.sequence;
            }

            if (partition_lookup_failed) {
                frames.push_back({{"action", "error"},
                                  {"id", sub.id},
                                  {"message", "consumer partition lookup failed"}});
                it = subscriptions_.erase(it);
                continue;
            }

            for (auto& pending : pending_batch) {
                sub.pending_ack.push_back(std::move(pending));
            }
            for (auto& frame : event_batch) {
                frames.push_back(std::move(frame));
            }
            sub.last_scanned_sequence = last_scanned_sequence;
            sub.last_sent_sequence = last_delivered_sequence;
        } catch (const std::exception &e) {
            THEMIS_ERROR(
                "CdcWebSocketHandler: poll error for subscription '{}': {}",
                sub.id, e.what());
            frames.push_back({
                {"action", "error"},
                {"id", sub.id},
                {"message", "changefeed replay failed"}});
            it = subscriptions_.erase(it);
            continue;
        }
        ++it;
    }

    return frames;
}

// ---------------------------------------------------------------------------
// checkRedelivery
// ---------------------------------------------------------------------------

/**
 * @brief Check Redelivery.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), std::chrono::milliseconds(), lock(), empty(), front(), THEMIS_INFO(), size(), count().
 */
std::vector<json> CdcWebSocketHandler::checkRedelivery() {
    std::vector<json> frames;

    const auto now     = std::chrono::steady_clock::now();
    const auto timeout = std::chrono::milliseconds(kRedeliveryTimeoutMs);

    std::lock_guard<std::mutex> lock(mu_);

    for (auto &[storage_id, sub] : subscriptions_) {
        (void)storage_id;
        if (sub.pending_ack.empty()) {
            continue;
        }

        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - sub.pending_ack.front().sent_at);

        if (age >= timeout) {
            THEMIS_INFO("CdcWebSocketHandler: redelivering {} event(s) for "
                        "subscription '{}' (oldest={}ms)",
                        sub.pending_ack.size(), sub.id, age.count());

            // Redeliver all pending events and reset their sent-at timestamps
            // so the redelivery timer restarts after this batch.
            for (auto &pending : sub.pending_ack) {
                pending.sent_at = now;
                frames.push_back(pending.frame);
            }
        }
    }

    return frames;
}

// ---------------------------------------------------------------------------
// hasSubscriptions
// ---------------------------------------------------------------------------

bool CdcWebSocketHandler::hasSubscriptions() const {
    /**
     * @brief Lock.
     * @param[in] mu_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mu_);
    return !subscriptions_.empty();
}

std::optional<std::string> CdcWebSocketHandler::subscriptionCollection(
    const json& frame) const {
    const std::string action = frame.value("action", "");
    if (action == "subscribe") {
        if (!frame.contains("collection") || !frame["collection"].is_string()) {
            return std::nullopt;
        }
        return frame["collection"].get<std::string>();
    }

    const std::string key = subscriptionKey(frame);
    if (key.empty()) {
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mu_);
    const auto it = subscriptions_.find(key);
    if (it == subscriptions_.end()) {
        return std::nullopt;
    }
    return it->second.collection;
}

std::vector<std::string> CdcWebSocketHandler::subscriptionCollections() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::unordered_set<std::string> collections;
    collections.reserve(subscriptions_.size());
    for (const auto& [id, subscription] : subscriptions_) {
        (void)id;
        collections.insert(subscription.collection);
    }
    return {collections.begin(), collections.end()};
}

void CdcWebSocketHandler::clearSubscriptions() {
    std::lock_guard<std::mutex> lock(mu_);
    subscriptions_.clear();
}

// ---------------------------------------------------------------------------
// buildEventFrame (static helper)
// ---------------------------------------------------------------------------

/**
 * @brief Build Event Frame.
 * @param[in] ev Input parameter.
 * @param[in] sub_id Identifier of the sub.
 * @return Return value.
 * @details Calls: toJson().
 */
json CdcWebSocketHandler::buildEventFrame(const Changefeed::ChangeEvent &ev, const std::string &sub_id) {
    // Start from the canonical ChangeEvent JSON representation so the format
    // is identical to the SSE transport and matches the external contract
    // documented in FUTURE_ENHANCEMENTS.md.
    auto frame      = ev.toJson();
    frame["sub_id"] = sub_id;
    return frame;
}

} // namespace cdc
} // namespace themis
