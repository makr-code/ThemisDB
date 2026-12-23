/**
 * @file changefeed_api_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <optional>
#include <atomic>
#include <vector>
#include <set>
#include <ostream>
#include <boost/beast/http.hpp>
#include <nlohmann/json.hpp>
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "cdc/delivery_tracker.h"

namespace themis {

// Forward declarations
class RocksDBWrapper;
class Changefeed;

namespace server {

namespace beast = boost::beast;
namespace http = beast::http;

class SseConnectionManager;

struct AsyncSSEStreamConfig {
    size_t max_buffered_events = 1000;
    size_t max_events_per_drain = 100;
    size_t initial_output_bytes = 0;
    size_t max_output_bytes = 8 * 1024 * 1024;
    uint32_t heartbeat_interval_ms = 15000;
    uint32_t max_duration_seconds = 300;
    bool drop_oldest_on_overflow = true;
};

class AsyncSSEStream {
public:
    using Config = AsyncSSEStreamConfig;
    using DeliveryAuthorizer =
        std::function<bool(const std::function<void()>&)>;

    AsyncSSEStream(
        std::shared_ptr<Changefeed> changefeed,
        std::ostream& output,
        const std::string& consumer_id = "",
        const Config& config = Config{}
    );

    ~AsyncSSEStream() noexcept;

    size_t run(
        const std::string& key_prefix = "",
        const std::set<Changefeed::ChangeEventType>& event_types = {},
        DeliveryAuthorizer delivery_authorizer = {}
    );

    /**
     * @brief Stop delivery and cancel the active subscription.
     * @details Any callback already copied by Changefeed observes only the
     *          retained callback state and cannot dereference this stream.
     * @note Safe to call more than once and from an external teardown thread.
     * @note Exception safety: noexcept.
     */
    void close() noexcept;

    size_t getEventCount() const noexcept { return event_count_; }

    size_t getDroppedEventCount() const noexcept;

    size_t getHeartbeatCount() const noexcept { return heartbeat_count_; }
    [[nodiscard]] bool outputLimitExceeded() const noexcept;
    [[nodiscard]] static uint64_t getTotalDroppedEventCount() noexcept;

    /**
     * @brief Get Delivered Events.
     * @return Return value.
     * @note Exception safety: noexcept.
     */
    std::vector<Changefeed::ChangeEvent> getDeliveredEvents() const noexcept;

private:
    struct QueuedEvent {
        Changefeed::ChangeEvent event;
        int64_t enqueued_at_ms = 0;
    };

    /**
     * @brief On Change Event.
     * @param[in] evt Input parameter.
     * @note Exception safety: noexcept.
     */
    struct CallbackState;
    static void onChangeEvent(
        const std::shared_ptr<CallbackState>& state,
        const Changefeed::ChangeEvent& evt) noexcept;

    /**
     * @brief Drain Event Queue.
     * @note Exception safety: noexcept.
     */
    void drainEventQueue() noexcept;

    /**
     * @brief Send Heartbeat.
     * @note Exception safety: noexcept.
     */
    void sendHeartbeat() noexcept;

    std::shared_ptr<Changefeed> changefeed_;
    std::ostream& output_;
    std::string consumer_id_;
    Config config_;

    Changefeed::SubscriptionHandle subscription_handle_;

    struct CallbackState {
        explicit CallbackState(const Config& stream_config)
            : config(stream_config)
        {
        }

        Config config;
        std::mutex queue_mutex;
        std::vector<QueuedEvent> event_queue;
        std::atomic<bool> active{true};
        std::atomic<size_t> dropped_events{0};
        std::atomic<size_t> output_bytes{0};
        std::atomic<bool> output_limit_exceeded{false};
    };

    std::shared_ptr<CallbackState> callback_state_;
    
    mutable std::mutex delivered_mutex_;
    std::vector<Changefeed::ChangeEvent> delivered_events_;

    std::atomic<bool> should_close_{false};

    std::atomic<size_t> event_count_{0};
    std::atomic<size_t> heartbeat_count_{0};

    std::chrono::steady_clock::time_point last_heartbeat_time_;
    std::chrono::steady_clock::time_point stream_start_time_;
    DeliveryAuthorizer delivery_authorizer_;
};

class ChangefeedApiHandler {
public:
    /**
     * @brief Construct the CDC HTTP handler with host-owned authorization dependencies.
     * @param storage RocksDB used by the durable delivery tracker.
     * @param changefeed Canonical production changefeed provider.
     * @param auth Verified credential and revision provider.
     * @param feature_cdc Whether CDC HTTP routes are enabled.
     * @param tenant_id Sole tenant owned by the configured database.
     * @param trusted_single_tenant_mode Explicit unauthenticated compatibility
     *        for trusted single-tenant deployments; not an authorization bypass
     *        when authentication is enabled.
     * @param policy_engine Exact tenant/collection policy provider, borrowed
     *        for the handler lifetime.
     */
    ChangefeedApiHandler(
        std::shared_ptr<RocksDBWrapper> storage,
        std::shared_ptr<Changefeed> changefeed,
        std::shared_ptr<themis::AuthMiddleware> auth,
        bool feature_cdc,
        std::string tenant_id,
        bool trusted_single_tenant_mode,
        themis::PolicyEngine* policy_engine
    );

    /**
     * @brief Handle Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Stream Sse.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleStreamSse(const http::request<http::string_body>& req);

    /**
     * @brief Handle Stats.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleStats(const http::request<http::string_body>& req);

    /**
     * @brief Handle Retention.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleRetention(const http::request<http::string_body>& req);

    /**
     * @brief Handle Retention Get.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleRetentionGet(const http::request<http::string_body>& req);

    /**
     * @brief Handle Retention Put.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleRetentionPut(const http::request<http::string_body>& req);

    /**
     * @brief Handle Compact.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleCompact(const http::request<http::string_body>& req);

    /**
     * @brief Handle Stream Ack.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleStreamAck(const http::request<http::string_body>& req);

    /**
     * @brief Handle Gdpr Redact.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> handleGdprRedact(const http::request<http::string_body>& req);

private:
    std::shared_ptr<RocksDBWrapper> storage_;
    std::shared_ptr<Changefeed> changefeed_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    bool feature_cdc_;
    std::string tenant_id_;
    bool trusted_single_tenant_mode_;
    themis::PolicyEngine* policy_engine_;

    cdc::DeliveryTracker delivery_tracker_;

    /**
     * @brief Make Error Response.
     * @param[in] status Input parameter.
     * @param[in] message Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> makeErrorResponse(
        http::status status, const std::string& message, const http::request<http::string_body>& req);
    /**
     * @brief Make Response.
     * @param[in] status Input parameter.
     * @param[in] body Input parameter.
     * @param[in] req Input parameter.
     * @return Return value.
     */
    http::response<http::string_body> makeResponse(
        http::status status, const std::string& body, const http::request<http::string_body>& req);
    
    // Authorization helper
    /**
     * @brief Check Auth.
     * @param[in] req Input parameter.
     * @param[in] required_scope Input parameter.
     * @return Return value.
     */
    std::optional<http::response<http::string_body>> checkAuth(
        const http::request<http::string_body>& req, const std::string& required_scope);

    struct TenantAuthContext {
        std::string user_id;
        std::string tenant_id;
        std::vector<std::string> groups;
    };
    std::optional<http::response<http::string_body>> checkAuthAndResolveTenant(
        const http::request<http::string_body>& req,
        const std::string& required_scope,
        TenantAuthContext& out_context);
    
    struct CollectionReadAuthorization {
        std::string principal;
        std::string tenant_id;
        std::string collection;
        std::string scoped_consumer_id;
        std::optional<themis::PolicyEngine::AuthorizationCommitFence> policy_fence;
        std::optional<AuthMiddleware::CredentialCommitFence> credential_fence;
    };

    /**
     * @brief Authorize one exact CDC collection and fence credential/policy state.
     * @param req HTTP request containing a supported bearer credential.
     * @param collection Server-resolved logical collection name.
     * @param[out] authorization Move-only fences held through provider access.
     * @return A typed denial response, or no value after authorization succeeds.
     * @throws No exceptions; invalid/unavailable authorization state fails closed.
     */
    std::optional<http::response<http::string_body>> authorizeCollectionRead(
        const http::request<http::string_body>& req,
        const std::string& collection,
        CollectionReadAuthorization& authorization);

    /**
     * @brief Namespace a caller consumer ID by verified principal, tenant and collection.
     */
    [[nodiscard]] static std::string scopedConsumerId(
        const CollectionReadAuthorization& authorization,
        const std::string& consumer_id);

    // Governance headers
    /**
     * @brief Apply Governance Headers.
     * @param[in] req Input parameter.
     * @param[in,out] res Input/output parameter.
     */
    void applyGovernanceHeaders(
        const http::request<http::string_body>& req,
        http::response<http::string_body>& res);
};

} // namespace server
} // namespace themis
