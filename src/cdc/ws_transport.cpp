/**
 * @file ws_transport.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


/**
 * ThemisDB - CDC WebSocket Transport (implementation)
 *
 * See include/cdc/ws_transport.h for class documentation.
 *
 * Copyright (c) 2025 ThemisDB Project
 * SPDX-License-Identifier: Apache-2.0
 */

#ifdef THEMIS_ENABLE_WEBSOCKET

#include "cdc/ws_transport.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>

namespace themis {
namespace cdc {

using json = nlohmann::json;

// ── Construction / destruction ────────────────────────────────────────────────

WsTransport::WsTransport(Changefeed* changefeed, uint32_t poll_interval_ms,
                         cdc::CDCMetrics* metrics,
                         size_t max_pending_events)
    : changefeed_(changefeed)
    , poll_interval_ms_(poll_interval_ms)
    , metrics_(metrics)
    , max_pending_events_(max_pending_events == 0
                              ? kMaxPendingEvents
                              : max_pending_events)
{
    THEMIS_INFO("WsTransport created (poll_interval={}ms)", poll_interval_ms_);
}

WsTransport::~WsTransport() {
    stopPolling();
}

/**
 * @brief ── Session lifecycle ─────────────────────────────────────────────────────────
 * @param[in] session_id Identifier of the session.
 * @details Calls: lock(), find(), end(), emplace(), THEMIS_INFO().
 */

uint64_t WsTransport::addSession(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto existing = sessions_.find(session_id);
    if (existing != sessions_.end()) {
        return existing->second.generation;
    }
    const uint64_t generation = next_session_generation_++;
    sessions_.emplace(
        session_id,
        Session{session_id, generation, {}, 0});
        THEMIS_INFO("WsTransport: session registered: {}", session_id);
    return generation;
}

/**
 * @brief Remove Session.
 * @param[in] session_id Identifier of the session.
 * @details Calls: lock(), find(), end(), THEMIS_INFO(), size(), erase().
 */
void WsTransport::removeSession(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(session_id);
    if (it != sessions_.end()) {
        THEMIS_INFO("WsTransport: session removed: {} ({} subscriptions)",
                    session_id, it->second.subscriptions.size());
        sessions_.erase(it);
    }
}

/**
 * @brief ── Subscription management ───────────────────────────────────────────────────
 * @param[in] session_id Identifier of the session.
 * @param[in] sub_id Identifier of the sub.
 * @param[in] filter Input parameter.
 * @details Calls: lock(), find(), end(), THEMIS_WARN(), std::move(), THEMIS_INFO(), size().
 */

void WsTransport::subscribe(const std::string& session_id,
                            const std::string& sub_id,
                            const SubscriptionFilter& filter) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(session_id);
    if (it == sessions_.end()) {
        THEMIS_WARN("WsTransport::subscribe: unknown session {}", session_id);
        return;
    }

    Subscription sub;
    sub.id = sub_id;
    sub.filter = filter;
    // last_sent_sequence is set to from_sequence so the first poll retrieves
    // events with sequence strictly greater than from_sequence.
    sub.last_sent_sequence = filter.from_sequence;

    it->second.subscriptions[sub_id] = std::move(sub);
    THEMIS_INFO("WsTransport: session {} subscribed '{}' (prefix='{}', from_seq={}, event_types={})",
                session_id, sub_id, filter.key_prefix, filter.from_sequence,
                filter.event_types.size());
}

/**
 * @brief Unsubscribe.
 * @param[in] session_id Identifier of the session.
 * @param[in] sub_id Identifier of the sub.
 * @details Calls: lock(), find(), end(), erase(), THEMIS_INFO().
 */
void WsTransport::unsubscribe(const std::string& session_id,
                              const std::string& sub_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(session_id);
    if (it == sessions_.end()) {
        return;
    }
    if (it->second.subscriptions.erase(sub_id)) {
        THEMIS_INFO("WsTransport: session {} unsubscribed '{}'", session_id, sub_id);
    }
}

/**
 * @brief ── Event delivery ────────────────────────────────────────────────────────────
 * @param[in] send_fn Input parameter.
 * @param[in] close_fn Input parameter.
 * @details Calls: lock(), empty(), push_back(), std::move(), listEvents(), THEMIS_ERROR(), what(), find().
 */

WsTransport::PollResult WsTransport::pollAndDeliver(
    const SendFn& send_fn, const CloseFn& close_fn) {
    PollResult poll_result;
    if (!changefeed_) {
        total_poll_cycles_++;
        poll_result.complete = false;
        poll_result.failed = 1;
        poll_result.failure_class =
            CdcTransportFailureClass::BackendUnreachable;
        return poll_result;
    }

    total_poll_cycles_++;

    // Phase 1: snapshot the active subscriptions (fast, under lock).
    struct QueryItem {
        std::string session_id = {};
        uint64_t session_generation{0};
        std::string sub_id = {};
        Changefeed::ListOptions opts;
    };
    std::vector<QueryItem> query_items;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [sid, session] : sessions_) {
            for (const auto& [sub_id, sub] : session.subscriptions) {
                Changefeed::ListOptions opts;
                opts.from_sequence = sub.last_sent_sequence;
                opts.limit = 100;
                opts.long_poll_ms = 0; // non-blocking
                if (!sub.filter.key_prefix.empty()) {
                    opts.key_prefix = sub.filter.key_prefix;
                }
                if (!sub.filter.event_types.empty()) {
                    opts.event_types = sub.filter.event_types;
                }
                query_items.push_back(
                    {sid, session.generation, sub_id, std::move(opts)});
            }
        }
    }

    if (query_items.empty()) {
        return poll_result;
    }

    // Phase 2: query changefeed without holding the mutex (may take time).
    struct QueryResult {
        std::string session_id = {};
        uint64_t session_generation{0};
        std::string sub_id = {};
        std::vector<Changefeed::ChangeEvent> events;
    };
    std::vector<QueryResult> results;

    for (auto& item : query_items) {
        try {
            auto events = changefeed_->listEvents(item.opts);
            if (!events.empty()) {
                results.push_back({
                    item.session_id,
                    item.session_generation,
                    item.sub_id,
                    std::move(events)});
            }
        } catch (const std::exception& ex) {
            THEMIS_ERROR("WsTransport: changefeed query failed for session {} sub {}: {}",
                         item.session_id, item.sub_id, ex.what());
            poll_result.complete = false;
            poll_result.failed++;
            poll_result.failure_class =
                CdcTransportFailureClass::BackendUnreachable;
        }
    }

    if (results.empty()) {
        return poll_result;
    }

    // Phase 3: apply back-pressure checks and update sequence pointers (under lock).
    struct Delivery {
        std::string session_id = {};
        uint64_t session_generation{0};
        std::string sub_id = {};
        std::vector<Changefeed::ChangeEvent> events;
    };
    std::vector<Delivery> deliveries;
    struct OverflowSession {
        std::string session_id;
        uint64_t generation;
    };
    std::vector<OverflowSession> overflow_sessions;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& result : results) {
            auto sit = sessions_.find(result.session_id);
            if (sit == sessions_.end()) {
                continue; // session was removed while we queried
            }
            Session& session = sit->second;
            if (session.generation != result.session_generation) {
                continue;
            }

            auto sub_it = session.subscriptions.find(result.sub_id);
            if (sub_it == session.subscriptions.end()) {
                continue; // subscription was removed while we queried
            }

            // Back-pressure: close and remove sessions that cannot accept more events.
            if (session.pending_events + result.events.size() >
                max_pending_events_) {
                THEMIS_WARN("WsTransport: session {} back-pressure limit reached "
                            "(pending={}, new={}), closing with 1011",
                            result.session_id, session.pending_events,
                            result.events.size());
                const auto exists = std::any_of(
                    overflow_sessions.begin(),
                    overflow_sessions.end(),
                    [&](const OverflowSession& overflow) {
                        return overflow.session_id == result.session_id &&
                               overflow.generation ==
                                   result.session_generation;
                    });
                if (!exists) {
                    overflow_sessions.push_back({
                        result.session_id,
                        result.session_generation});
                }
                poll_result.complete = false;
                poll_result.failed += result.events.size();
                poll_result.failure_class =
                    CdcTransportFailureClass::BackpressureRequired;
                continue;
            }

            session.pending_events += result.events.size();
            deliveries.push_back({
                result.session_id,
                result.session_generation,
                result.sub_id,
                std::move(result.events)});
        }
    }

    // Phase 4: deliver events outside the lock.
    for (auto& delivery : deliveries) {
        bool advance_cursor = true;
        uint64_t committed_sequence = 0;
        for (const auto& event : delivery.events) {
            if (!advance_cursor) {
                break;
            }
            // Each frame matches ChangeEvent::toJson() extended with transport metadata.
            json frame = event.toJson();
            frame["type"] = "cdc_event";
            frame["subscription_id"] = delivery.sub_id;

            try {
                total_events_accepted_++;
                poll_result.accepted++;
                if (metrics_) {
                    metrics_->transport_events_accepted++;
                }

                const auto provider_result =
                    send_fn(
                        delivery.session_id,
                        delivery.session_generation,
                        frame.dump());
                if (provider_result.isComplete()) {
                    const uint64_t count =
                        std::max<std::uint64_t>(1, provider_result.completed_count);
                    total_events_delivered_ += count;
                    poll_result.delivered += count;
                    committed_sequence = event.sequence;
                    if (metrics_) {
                        metrics_->ws_events_delivered += count;
                        metrics_->transport_events_delivered += count;
                    }
                    if (provider_result.stage ==
                        CdcDeliveryStage::Acknowledged) {
                        if (metrics_) {
                            metrics_->transport_events_acknowledged += count;
                        }
                    }
                } else {
                    poll_result.complete = false;
                    poll_result.failed++;
                    poll_result.failure_class =
                        provider_result.isFailure()
                            ? provider_result.failure_class
                            : CdcTransportFailureClass::Transient;
                    advance_cursor = false;
                }
            } catch (const std::exception& ex) {
                THEMIS_ERROR("WsTransport: send_fn threw for session {}: {}",
                             delivery.session_id, ex.what());
                poll_result.complete = false;
                poll_result.failed++;
                poll_result.failure_class =
                    CdcTransportFailureClass::InternalError;
                advance_cursor = false;
            }
        }

        // Cursor and pending accounting follow explicit provider evidence.
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = sessions_.find(delivery.session_id);
            if (it != sessions_.end()) {
                if (it->second.generation != delivery.session_generation) {
                    continue;
                }
                if (committed_sequence != 0) {
                    auto sub = it->second.subscriptions.find(delivery.sub_id);
                    if (sub != it->second.subscriptions.end()) {
                        sub->second.last_sent_sequence =
                            std::max(sub->second.last_sent_sequence,
                                     committed_sequence);
                    }
                }
                const size_t delivered = delivery.events.size();
                if (it->second.pending_events >= delivered) {
                    it->second.pending_events -= delivered;
                } else {
                    it->second.pending_events = 0;
                }
            }
        }
    }

    // Phase 5: close and remove overflow sessions.
    for (const auto& overflow : overflow_sessions) {
        total_overflow_closes_++;
        if (metrics_) {
            metrics_->ws_overflow_total++;
        }
        if (close_fn) {
            try {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    const auto it = sessions_.find(overflow.session_id);
                    if (it == sessions_.end() ||
                        it->second.generation != overflow.generation) {
                        continue;
                    }
                }
                close_fn(overflow.session_id, overflow.generation);
            } catch (const std::exception& ex) {
                THEMIS_ERROR(
                    "WsTransport: close_fn threw for session {} generation {}: {}",
                    overflow.session_id,
                    overflow.generation,
                    ex.what());
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto it = sessions_.find(overflow.session_id);
            if (it != sessions_.end() &&
                it->second.generation == overflow.generation) {
                sessions_.erase(it);
            }
        }
    }

    return poll_result;
}

/**
 * @brief ── Background polling ────────────────────────────────────────────────────────
 * @param[in,out] ioc Input/output parameter.
 * @param[in] send_fn Input parameter.
 * @param[in] close_fn Input parameter.
 * @details Calls: load(), THEMIS_WARN(), std::move(), THEMIS_INFO(), scheduleNextPoll().
 */

void WsTransport::startPolling(boost::asio::io_context& ioc,
                               SendFn send_fn,
                               CloseFn close_fn) {
    if (polling_active_.load()) {
        THEMIS_WARN("WsTransport: polling already active");
        return;
    }

    bg_send_fn_ = std::move(send_fn);
    bg_close_fn_ = std::move(close_fn);
    polling_active_ = true;
    poll_timer_ = std::make_unique<boost::asio::steady_timer>(ioc);

    THEMIS_INFO("WsTransport: background polling started (interval={}ms)", poll_interval_ms_);
    scheduleNextPoll();
}

/**
 * @brief Stop Polling.
 * @details Calls: exchange(), cancel(), reset(), THEMIS_INFO().
 */
void WsTransport::stopPolling() {
    if (polling_active_.exchange(false)) {
        if (poll_timer_) {
            poll_timer_->cancel();
            poll_timer_.reset();
        }
        THEMIS_INFO("WsTransport: background polling stopped");
    }
}

/**
 * @brief Schedule Next Poll.
 * @details Calls: load(), expires_after(), std::chrono::milliseconds(), async_wait(), pollAndDeliver().
 */
void WsTransport::scheduleNextPoll() {
    if (!polling_active_.load() || !poll_timer_) {
        return;
    }

    poll_timer_->expires_after(std::chrono::milliseconds(poll_interval_ms_));
    poll_timer_->async_wait([this](const boost::system::error_code& ec) {
        if (ec || !polling_active_.load()) {
            return;
        }
        (void)pollAndDeliver(bg_send_fn_, bg_close_fn_);
        scheduleNextPoll();
    });
}

// ── Observability ─────────────────────────────────────────────────────────────

WsTransport::Stats WsTransport::getStats() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    size_t total_subs = 0;
    for (const auto& [sid, session] : sessions_) {
        total_subs += session.subscriptions.size();
    }

    return Stats{
        sessions_.size(),
        total_subs,
        total_events_accepted_.load(),
        total_events_delivered_.load(),
        total_overflow_closes_.load(),
        total_poll_cycles_.load()
    };
}

} // namespace cdc
} // namespace themis

#endif // THEMIS_ENABLE_WEBSOCKET
