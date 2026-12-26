/**
 * @file cdc_ws_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "cdc/changefeed.h"
#include "cdc/consumer_group.h"
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <deque>
#include <set>
#include <mutex>
#include <atomic>
#include <optional>
#include <vector>
#include <chrono>

namespace themis {
namespace cdc {

class CdcWebSocketHandler {
public:
    static constexpr size_t kMaxPendingAck = 1000;

    static constexpr int64_t kRedeliveryTimeoutMs = 5000;

    explicit CdcWebSocketHandler(size_t max_pending_ack = kMaxPendingAck,
                                  ConsumerGroupManager* group_manager = nullptr,
                                  std::string identity_scope = "")
        : max_pending_ack_(max_pending_ack)
        , group_manager_(group_manager)
        , identity_scope_(std::move(identity_scope)) {}

    /**
     * @brief Build an unambiguous persistent identity scope.
     * @param tenant_id Verified database tenant identifier.
     * @param principal_id Authenticated principal identifier.
     * @return Length-delimited, versioned scope safe for persistent CDC IDs.
     * @note Identifiers may contain delimiter characters; callers must pass the
     *       authenticated values without normalizing away significant bytes.
     */
    [[nodiscard]] static std::string makeIdentityScope(
        const std::string& tenant_id,
        const std::string& principal_id);

    /**
     * @brief Apply a subscribe, unsubscribe, or acknowledgement control frame.
     * @param frame JSON control frame; acknowledgements must identify an active
     *        subscription and must not exceed the last sequence sent.
     * @return Zero or one protocol response. Group subscriptions fail closed on
     *         missing/corrupt offsets, and a failed durable ACK is returned as
     *         an error without releasing pending frames.
     * @note Subscription state access is serialized internally. Persistent
     *       acknowledgement writes complete before pending state is advanced.
     */
    std::vector<nlohmann::json> handleFrame(const nlohmann::json& frame);

    /**
     * @brief Poll active subscriptions and build bounded delivery frames.
     * @param feed Changefeed read source.
     * @return Delivery frames and, when a partition lookup fails, one
     *         subscription error frame. The failed subscription is removed and
     *         no events from its partial poll are returned.
     * @note Polling is serialized with acknowledgement and subscription state.
     *       Partition lookup must succeed for the complete candidate batch.
     */
    std::vector<nlohmann::json> pollEvents(Changefeed& feed);

    /**
     * @brief Check Redelivery.
     * @return Return value.
     */
    std::vector<nlohmann::json> checkRedelivery();

    /// @brief Return the monotonic number of pending-ACK backpressure pauses.
    uint64_t getWsOverflowTotal() const {
        return ws_overflow_total_.load(std::memory_order_relaxed);
    }

    /**
     * @brief Has Subscriptions.
     * @return True when the operation succeeds.
     */
    bool hasSubscriptions() const;

    /**
     * @brief Return the exact collection bound to a frame's subscription.
     * @param frame Subscribe, unsubscribe, or acknowledgement frame.
     * @return Collection name, or no value for a missing/ambiguous subscription.
     */
    std::optional<std::string> subscriptionCollection(
        const nlohmann::json& frame) const;

    /**
     * @brief Snapshot all exact collections currently owned by the session.
     * @return De-duplicated collection names; an empty result means no scope.
     */
    std::vector<std::string> subscriptionCollections() const;

    /**
     * @brief Remove all named and group subscriptions after authorization loss.
     */
    void clearSubscriptions();

private:
    struct PendingEvent {
        nlohmann::json frame;
        std::chrono::steady_clock::time_point sent_at;
    };

    struct Subscription {
        std::string id;
        std::string collection;
        std::string key_prefix;
        std::set<Changefeed::ChangeEventType> event_types;
        uint64_t last_acked_sequence{0};
        uint64_t last_sent_sequence{0};
        uint64_t last_scanned_sequence{0};
        std::deque<PendingEvent> pending_ack;
        // Consumer-group fields (empty when not in group mode)
        std::string group_id;
        std::string consumer_id;
    };

    /**
     * @brief Build Event Frame.
     * @param[in] ev Input parameter.
     * @param[in] sub_id Identifier of the sub.
     * @return Return value.
     */
    static nlohmann::json buildEventFrame(const Changefeed::ChangeEvent& ev,
                                          const std::string& sub_id);
    [[nodiscard]] std::string scopeGroupId(
        const std::string& group_id,
        const std::string& collection) const;
    [[nodiscard]] std::string scopeConsumerId(
        const std::string& consumer_id) const;
    /**
     * @brief Resolve the internal key for a control frame.
     * @param frame Subscribe, unsubscribe, or acknowledgement frame.
     * @return Tagged, length-delimited key, or an empty value when no complete
     *         explicit/group identity is present. Explicit `id` is authoritative
     *         when `group_id` fields are also supplied.
     */
    static std::string subscriptionKey(const nlohmann::json& frame);
    static void appendIdentityComponent(
        std::string& target, const std::string& value);

    std::unordered_map<std::string, Subscription> subscriptions_;
    mutable std::mutex mu_;
    std::atomic<uint64_t> ws_overflow_total_{0};
    size_t max_pending_ack_{kMaxPendingAck};
    ConsumerGroupManager* group_manager_{nullptr};  ///< Not owned; may be nullptr
    std::string identity_scope_;
};

} // namespace cdc
} // namespace themis
