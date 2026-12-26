/**
 * @file changefeed_api_handler.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/changefeed_api_handler.h"
#include <stdexcept>
#include "server/tenant_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "cdc/changefeed.h"
#include "cdc/cdc_admin.h"
#ifdef THEMIS_ENABLE_SSE
#endif
#include "server/auth_middleware.h"
#include "utils/input_validator.h"
#include "utils/logger.h"
#include "utils/tracing.h"
#include "updates/updates_diagnostic_emitter.h"
#include <sstream>
#include <thread>
#include <chrono>
#include <charconv>
#include <limits>

namespace themis {
namespace server {

namespace beast = boost::beast;
namespace http = beast::http;
using json = nlohmann::json;

namespace {

constexpr size_t kMaxChangefeedIdentifierLength = 256;
constexpr size_t kMaxCdcResponseBytes = 8 * 1024 * 1024;
std::atomic<uint64_t> g_sse_dropped_events{0};

/**
 * @brief Is Valid Changefeed Identifier.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), validateStringLength(), validatePathSegment(), validateHeaderValue().
 */
bool isValidChangefeedIdentifier(const std::string& value) {
    themis::utils::InputValidator validator;
    return !value.empty() &&
           validator.validateStringLength(value, kMaxChangefeedIdentifierLength) &&
           validator.validatePathSegment(value) &&
           validator.validateHeaderValue(value);
}

std::optional<std::string> queryParameter(
    std::string_view target, std::string_view name) {
    const auto query_pos = target.find('?');
    if (query_pos == std::string_view::npos) {
        return std::nullopt;
    }

    auto query = target.substr(query_pos + 1);
    while (!query.empty()) {
        const auto ampersand = query.find('&');
        const auto pair = query.substr(0, ampersand);
        const auto equals = pair.find('=');
        const auto key = pair.substr(0, equals);
        if (key == name) {
            return std::string(
                equals == std::string_view::npos
                    ? std::string_view{}
                    : pair.substr(equals + 1));
        }
        if (ampersand == std::string_view::npos) {
            break;
        }
        query.remove_prefix(ampersand + 1);
    }
    return std::nullopt;
}

} // namespace

// Helper: parse a comma-separated list of event type names into a set
// Accepted values: "PUT", "DELETE", "TRANSACTION_COMMIT", "TRANSACTION_ROLLBACK"
// Maximum length for the event_types query parameter value to prevent DoS via oversized input
static constexpr size_t EVENT_TYPES_MAX_LEN = 256;
// Length of the "event_types=" query parameter prefix
static constexpr size_t EVENT_TYPES_PARAM_LEN = sizeof("event_types=") - 1;

/**
 * @brief Parse Event Types.
 * @param[in] types_str Input parameter.
 * @return Return value.
 * @details Calls: size(), THEMIS_WARN(), ss(), std::getline(), find_first_not_of(), find_last_not_of(), substr(), insert().
 */
static bool parseEventTypes(
    const std::string& types_str,
    std::set<Changefeed::ChangeEventType>& result,
    std::string& error) {
    result.clear();

    if (types_str.size() > EVENT_TYPES_MAX_LEN) {
        error = "event_types exceeds the maximum length";
        return false;
    }
    if (types_str.empty()) {
        error = "event_types must not be empty";
        return false;
    }
    std::istringstream ss(types_str);
    std::string token = {};
    while (std::getline(ss, token, ',')) {
        // Trim leading and trailing whitespace
        auto start = token.find_first_not_of(" \t");
        auto end = token.find_last_not_of(" \t");
        if (start == std::string::npos) {
            error = "event_types contains an empty value";
            return false;
        }
        token = token.substr(start, end - start + 1);

        if (token == "PUT") {
            result.insert(Changefeed::ChangeEventType::EVENT_PUT);
        } else if (token == "DELETE") {
            result.insert(Changefeed::ChangeEventType::EVENT_DELETE);
        } else if (token == "TRANSACTION_COMMIT") {
            result.insert(Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT);
        } else if (token == "TRANSACTION_ROLLBACK") {
            result.insert(Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK);
        } else {
            error = "event_types contains an unsupported value";
            return false;
        }
    }
    if (result.empty()) {
        error = "event_types must contain at least one supported value";
        return false;
    }
    return true;
}

static bool parseUnsignedInteger(
    std::string_view text,
    uint64_t minimum,
    uint64_t maximum,
    uint64_t& value) {
    if (text.empty() || text.front() < '0' || text.front() > '9') {
        return false;
    }
    uint64_t parsed = 0;
    const auto result = std::from_chars(
        text.data(), text.data() + text.size(), parsed);
    if (result.ec != std::errc{} ||
        result.ptr != text.data() + text.size() ||
        parsed < minimum || parsed > maximum) {
        return false;
    }
    value = parsed;
    return true;
}

// ============================================================================
// Static members — SSE stream writer bridge (stub #305 resolution)
// ============================================================================

// ============================================================================
// AsyncSSEStream implementation — Event-driven async SSE stream lifecycle
// ============================================================================

AsyncSSEStream::AsyncSSEStream(
    std::shared_ptr<Changefeed> changefeed,
    std::ostream& output,
    const std::string& consumer_id,
    const Config& config
)
    : changefeed_(std::move(changefeed))
    , output_(output)
    , consumer_id_(consumer_id)
    , config_(config)
    , already_emitted_sequences_(config.already_emitted_sequences)
    , last_scanned_sequence_(config.from_sequence)
    , rate_window_events_(config.initial_rate_window_events)
    , last_heartbeat_time_(std::chrono::steady_clock::now())
    , stream_start_time_(std::chrono::steady_clock::now())
{
    output_bytes_.store(
        config.initial_output_bytes, std::memory_order_relaxed);
    // Initialize heartbeat timer
    last_heartbeat_time_ = std::chrono::steady_clock::now();
}

AsyncSSEStream::~AsyncSSEStream() noexcept {
    close();
}

size_t AsyncSSEStream::getDroppedEventCount() const noexcept {
    return dropped_events_.load(std::memory_order_relaxed);
}

uint64_t AsyncSSEStream::getTotalDroppedEventCount() noexcept {
    return g_sse_dropped_events.load(std::memory_order_relaxed);
}

bool AsyncSSEStream::outputLimitExceeded() const noexcept {
    return output_limit_exceeded_.load(
        std::memory_order_acquire);
}

bool AsyncSSEStream::pollAndDeliver(
    const std::string& key_prefix,
    const std::set<Changefeed::ChangeEventType>& event_types) {
    const auto now = std::chrono::steady_clock::now();
    if (now - rate_window_start_ >= std::chrono::seconds(1)) {
        rate_window_start_ = now;
        rate_window_events_ = 0;
    }
    const size_t poll_limit = config_.max_events_per_drain;

    const uint64_t poll_high_watermark =
        changefeed_->getLatestSequence();
    Changefeed::ListOptions options;
    options.from_sequence = last_scanned_sequence_;
    options.to_sequence = poll_high_watermark;
    options.limit = poll_limit;
    if (!key_prefix.empty()) {
        options.key_prefix = key_prefix;
    }
    if (!event_types.empty()) {
        options.event_types = event_types;
    }
    const auto events = changefeed_->listEvents(options);
    bool stopped_for_rate_limit = false;

    for (const auto& event : events) {
        if (already_emitted_sequences_.contains(event.sequence)) {
            last_scanned_sequence_ = event.sequence;
            continue;
        }
        if (config_.max_events_per_second > 0 &&
            rate_window_events_ >=
                config_.max_events_per_second) {
            stopped_for_rate_limit = true;
            break;
        }
        last_scanned_sequence_ = event.sequence;
        if (event_count_.load(std::memory_order_relaxed) >=
            config_.max_tracked_events) {
            dropped_events_.fetch_add(1, std::memory_order_relaxed);
            g_sse_dropped_events.fetch_add(
                1, std::memory_order_relaxed);
            should_close_.store(true, std::memory_order_release);
            return false;
        }

        const std::string event_json = event.toJson().dump();
        const size_t frame_bytes =
            std::string("id: ").size() +
            std::to_string(event.sequence).size() + 1 +
            std::string("data: ").size() + event_json.size() + 2;
        const size_t current_bytes =
            output_bytes_.load(std::memory_order_relaxed);
        if (frame_bytes > config_.max_output_bytes ||
            current_bytes > config_.max_output_bytes - frame_bytes) {
            output_limit_exceeded_.store(
                true, std::memory_order_release);
            should_close_.store(true, std::memory_order_release);
            return false;
        }

        const auto deliver = [&] {
            output_ << "id: " << event.sequence << "\n";
            output_ << "data: " << event_json << "\n\n";
            output_.flush();
            output_bytes_.fetch_add(
                frame_bytes, std::memory_order_relaxed);
        };
        if (delivery_authorizer_ && !delivery_authorizer_(deliver)) {
            should_close_.store(true, std::memory_order_release);
            return false;
        }
        if (!delivery_authorizer_) {
            deliver();
        }

        event_count_.fetch_add(1, std::memory_order_relaxed);
        ++rate_window_events_;
        already_emitted_sequences_.insert(event.sequence);
        std::lock_guard<std::mutex> lock(delivered_mutex_);
        delivered_events_.push_back(event);
    }
    if (!stopped_for_rate_limit && events.size() < poll_limit) {
        last_scanned_sequence_ =
            std::max(last_scanned_sequence_, poll_high_watermark);
    }
    return true;
}

void AsyncSSEStream::sendHeartbeat() noexcept {
    try {
        constexpr std::string_view heartbeat = ": heartbeat\n\n";
        const size_t current_bytes =
            output_bytes_.load(std::memory_order_relaxed);
        if (heartbeat.size() > config_.max_output_bytes ||
            current_bytes > config_.max_output_bytes - heartbeat.size()) {
            output_limit_exceeded_.store(
                true, std::memory_order_release);
            should_close_.store(true, std::memory_order_release);
            return;
        }
        output_ << ": heartbeat\n\n";
        output_.flush();
        output_bytes_.fetch_add(
            heartbeat.size(), std::memory_order_relaxed);
        heartbeat_count_.fetch_add(1, std::memory_order_relaxed);
    } catch (const std::exception& ex) {
        THEMIS_WARN("AsyncSSEStream::sendHeartbeat write failed: {}", ex.what());
        should_close_.store(true, std::memory_order_release);
    }
}

/**
 * @brief Run.
 * @param[in] key_prefix Input parameter.
 * @param[in] event_types Input parameter.
 * @return Return value.
 * @throws std::runtime_error when strict replay or storage access fails.
 */
size_t AsyncSSEStream::run(
    const std::string& key_prefix,
    const std::set<Changefeed::ChangeEventType>& event_types,
    DeliveryAuthorizer delivery_authorizer
) {
    if (!changefeed_) {
        THEMIS_WARN("AsyncSSEStream::run: changefeed is null");
        return 0;
    }

    delivery_authorizer_ = std::move(delivery_authorizer);
    const auto max_duration =
        std::chrono::seconds(config_.max_duration_seconds);
    const auto heartbeat_interval =
        std::chrono::milliseconds(config_.heartbeat_interval_ms);

    while (active_.load(std::memory_order_acquire) &&
           !should_close_.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() - stream_start_time_ <
               max_duration) {
        if (delivery_authorizer_ && !delivery_authorizer_([] {})) {
            should_close_.store(true, std::memory_order_release);
            break;
        }
        pollAndDeliver(key_prefix, event_types);

        const auto now = std::chrono::steady_clock::now();
        if (config_.heartbeat_interval_ms > 0 &&
            now - last_heartbeat_time_ >= heartbeat_interval) {
            sendHeartbeat();
            last_heartbeat_time_ = now;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    const uint64_t latest_sequence = changefeed_->getLatestSequence();
    if (last_scanned_sequence_ < latest_sequence) {
        const uint64_t incomplete =
            latest_sequence - last_scanned_sequence_;
        dropped_events_.fetch_add(
            static_cast<size_t>(incomplete),
            std::memory_order_relaxed);
        g_sse_dropped_events.fetch_add(
            incomplete, std::memory_order_relaxed);
        should_close_.store(true, std::memory_order_release);
    }

    THEMIS_DEBUG("AsyncSSEStream::run: stream closed after {} events",
                event_count_.load(std::memory_order_acquire));
    return event_count_.load(std::memory_order_acquire);
}

void AsyncSSEStream::close() noexcept {
    active_.store(false, std::memory_order_release);
    should_close_.store(true, std::memory_order_release);
}

std::vector<Changefeed::ChangeEvent> AsyncSSEStream::getDeliveredEvents() const noexcept {
    try {
        /**
         * @brief Lock.
         * @param[in] delivered_mutex_ Input parameter.
         * @return Return value.
         */
        std::lock_guard<std::mutex> lock(delivered_mutex_);
        return delivered_events_;
    } catch (...) {
        THEMIS_DEBUG("changefeed_api_handler: unhandled exception caught");
        return {};
    }
}

ChangefeedApiHandler::ChangefeedApiHandler(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<Changefeed> changefeed,
    std::shared_ptr<AuthMiddleware> auth,
    bool feature_cdc,
    std::string tenant_id,
    bool trusted_single_tenant_mode,
    themis::PolicyEngine* policy_engine,
    uint32_t sse_max_events_per_second
)
    : storage_(std::move(storage))
    , changefeed_(std::move(changefeed))
    , auth_(std::move(auth))
    , feature_cdc_(feature_cdc)
    , tenant_id_(std::move(tenant_id))
    , trusted_single_tenant_mode_(trusted_single_tenant_mode)
    , policy_engine_(policy_engine)
    , sse_max_events_per_second_(sse_max_events_per_second)
    , delivery_tracker_(cdc::DeliveryTrackerConfig{}, nullptr,
                       storage_ ? storage_->getRawDB() : nullptr)
{
    // Start the at-least-once delivery tracker background thread.
    // The tracker accumulates per-consumer in-flight state across SSE requests.
    delivery_tracker_.start();
}

/**
 * @brief Handle Get.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: std::string(), empty(), std::chrono::system_clock::now(), time_since_epoch(), count(), std::to_string(), fetch_add(), std::chrono::steady_clock::now().
 */
http::response<http::string_body> ChangefeedApiHandler::handleGet(
    const http::request<http::string_body>& req
) {
    // OP-CORRELATION-ID-001: Extract correlation ID from request headers
    std::string correlation_id = std::string(req["X-Correlation-ID"]);
    if (correlation_id.empty()) {
        // Generate new correlation ID if not provided
        static std::atomic<uint64_t> cdf_counter{0};
        auto ts = std::chrono::system_clock::now().time_since_epoch().count();
        correlation_id = "cdf-" + std::to_string(ts) + "-" + 
                         std::to_string(cdf_counter.fetch_add(1, std::memory_order_relaxed));
    }
    
    // OP-TIMEOUT-001: Set deadline for changefeed query (10 second max)
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    
    // Authorization check
    if (auto auth_resp = checkAuth(req, "cdc:read")) {
        // OP-AUDIT-001: Log auth failure with correlation ID
        THEMIS_WARN("Changefeed GET denied (correlation_id={})", correlation_id);
        return *auth_resp;
    }
    
    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }
    
    auto span = Tracer::startSpan("handleChangefeedGet");
    span.setAttribute("http.path", "/changefeed");
    span.setAttribute("correlation_id", correlation_id);
    
    try {
        // OP-TIMEOUT-002: Check deadline before main operation
        if (std::chrono::steady_clock::now() > deadline) {
            THEMIS_WARN("Changefeed GET timeout (correlation_id={}): deadline exceeded", correlation_id);
            span.setStatus(false, "Timeout");
            return makeErrorResponse(http::status::gateway_timeout, "Changefeed query timeout", req);
        }
        
        // Parse query parameters
        Changefeed::ListOptions options;
        const auto collection = queryParameter(req.target(), "collection");
        if (queryParameter(req.target(), "key_prefix")) {
            return makeErrorResponse(
                http::status::bad_request,
                "key_prefix is not accepted; use collection", req);
        }
        if (!collection || !isValidChangefeedIdentifier(*collection)) {
            return makeErrorResponse(
                http::status::bad_request,
                "A valid collection is required", req);
        }
        options.key_prefix = *collection + ":";
        
        std::string target = std::string(req.target());
        size_t query_pos = target.find('?');
        if (query_pos != std::string::npos) {
            std::string query_str = target.substr(query_pos + 1);
            
            // Parse from_seq
            size_t from_pos = query_str.find("from_seq=");
            if (from_pos != std::string::npos) {
                size_t from_end = query_str.find('&', from_pos);
                std::string from_str = query_str.substr(from_pos + 9,
                    from_end == std::string::npos ? std::string::npos : from_end - from_pos - 9);
                uint64_t from_sequence = 0;
                if (!parseUnsignedInteger(
                        from_str, 0, std::numeric_limits<uint64_t>::max(),
                        from_sequence)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "from_seq must be an unsigned 64-bit integer", req);
                }
                options.from_sequence = from_sequence;
            }
            
            // Parse limit
            size_t limit_pos = query_str.find("limit=");
            if (limit_pos != std::string::npos) {
                size_t limit_end = query_str.find('&', limit_pos);
                std::string limit_str = query_str.substr(limit_pos + 6,
                    limit_end == std::string::npos ? std::string::npos : limit_end - limit_pos - 6);
                uint64_t limit = 0;
                if (!parseUnsignedInteger(limit_str, 1, 1000, limit)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "limit must be between 1 and 1000", req);
                }
                options.limit = static_cast<size_t>(limit);
            }
            
            // Parse long_poll_ms
            size_t poll_pos = query_str.find("long_poll_ms=");
            if (poll_pos != std::string::npos) {
                size_t poll_end = query_str.find('&', poll_pos);
                std::string poll_str = query_str.substr(poll_pos + 13,
                    poll_end == std::string::npos ? std::string::npos : poll_end - poll_pos - 13);
                uint64_t long_poll_ms = 0;
                if (!parseUnsignedInteger(
                        poll_str, 0, 5000, long_poll_ms)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "long_poll_ms must be between 0 and 5000", req);
                }
                options.long_poll_ms =
                    static_cast<uint32_t>(long_poll_ms);
            }
            
            // Parse event_types (comma-separated: PUT,DELETE,TRANSACTION_COMMIT,TRANSACTION_ROLLBACK)
            size_t et_pos = query_str.find("event_types=");
            if (et_pos != std::string::npos) {
                size_t et_end = query_str.find('&', et_pos);
                std::string et_str = query_str.substr(et_pos + EVENT_TYPES_PARAM_LEN,
                    et_end == std::string::npos ? std::string::npos : et_end - et_pos - EVENT_TYPES_PARAM_LEN);
                std::string event_type_error;
                if (!parseEventTypes(
                        et_str, options.event_types, event_type_error)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        event_type_error, req);
                }
            }
        }

        CollectionReadAuthorization authorization;
        if (auto denied = authorizeCollectionRead(
                req, *collection, authorization)) {
            return *denied;
        }
        
        // OP-LATENCY-001: Measure changefeed query latency
        auto query_start = std::chrono::steady_clock::now();
        auto events = changefeed_->listEvents(options);
        auto query_latency = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - query_start);
        
        // Build response
        json response;
        response["events"] = json::array();
        for (const auto& event : events) {
            response["events"].push_back(event.toJson());
        }
        response["count"] = events.size();
        response["latest_sequence"] = changefeed_->getLatestSequence();
        response["completion"] = "complete";
        const std::string response_body = response.dump();
        if (response_body.size() > kMaxCdcResponseBytes) {
            return makeErrorResponse(
                http::status::payload_too_large,
                "CDC response exceeds the serialized byte limit", req);
        }
        
        span.setAttribute("events.count", static_cast<int64_t>(events.size()));
        span.setAttribute("events.from_seq", static_cast<int64_t>(options.from_sequence));
        span.setStatus(true);
        
        // OP-AUDIT-002: Log successful query with latency and correlation ID
        THEMIS_DEBUG("Changefeed GET success (correlation_id={}, events={}, latency_ms={})",
                    correlation_id,events.size(), query_latency.count());
        
        return makeResponse(http::status::ok, response_body, req);
        
    } catch (const std::exception& e) {
        // OP-AUDIT-003: Log errors with correlation ID
        THEMIS_WARN("Changefeed GET failed (correlation_id={}): {}", correlation_id, e.what());
        span.recordError(e.what());
        span.setStatus(false, "storage_unavailable");
        return makeErrorResponse(
            http::status::service_unavailable,
            "CDC replay provider failed before a complete result was available",
            req);
    }
}

/**
 * @brief Handle Stream Sse.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), std::string(), target(), find(), substr().
 */
http::response<http::string_body> ChangefeedApiHandler::handleStreamSse(
    const http::request<http::string_body>& req
) {
    // Authorization check
    if (auto auth_resp = checkAuth(req, "cdc:read")) {
        return *auth_resp;
    }
    
    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }
    
    auto span = Tracer::startSpan("handleChangefeedStreamSse");
    span.setAttribute("http.path", "/changefeed/stream");
    
    try {
        const auto collection = queryParameter(req.target(), "collection");
        if (queryParameter(req.target(), "key_prefix")) {
            return makeErrorResponse(
                http::status::bad_request,
                "key_prefix is not accepted; use collection", req);
        }
        if (!collection || !isValidChangefeedIdentifier(*collection)) {
            return makeErrorResponse(
                http::status::bad_request,
                "A valid collection is required", req);
        }

        // Parse query parameters
        uint64_t from_seq = 0;
        size_t batch_limit = 1000;
        const std::string key_prefix = *collection + ":";
        std::set<Changefeed::ChangeEventType> event_types;
        bool keep_alive = true; // New parameter for production streaming
        int max_seconds = 30;   // Optional limit for testability
        int heartbeat_ms_override = -1; // Optional per-request heartbeat interval
        int retry_ms = 3000;
        size_t max_events_per_drain = 100;
        // At-least-once delivery: optional consumer identifier and ack timeout override.
        // When consumer_id is set, unacknowledged events from previous requests are
        // redelivered before new events; clients ACK via POST /changefeed/stream/ack.
        std::string consumer_id = {};
        std::optional<std::chrono::milliseconds> ack_timeout_override;
        
        std::string target = std::string(req.target());
        size_t query_pos = target.find('?');
        if (query_pos != std::string::npos) {
            std::string query_str = target.substr(query_pos + 1);
            
            // Parse from_seq
            size_t from_pos = query_str.find("from_seq=");
            if (from_pos != std::string::npos) {
                size_t from_end = query_str.find('&', from_pos);
                std::string from_str = query_str.substr(from_pos + 9,
                    from_end == std::string::npos ? std::string::npos : from_end - from_pos - 9);
                uint64_t from_sequence = 0;
                if (!parseUnsignedInteger(
                        from_str, 0, std::numeric_limits<uint64_t>::max(),
                        from_sequence)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "from_seq must be an unsigned 64-bit integer", req);
                }
                from_seq = from_sequence;
            }
            
            // Parse event_types (comma-separated: PUT,DELETE,TRANSACTION_COMMIT,TRANSACTION_ROLLBACK)
            size_t et_pos = query_str.find("event_types=");
            if (et_pos != std::string::npos) {
                size_t et_end = query_str.find('&', et_pos);
                std::string et_str = query_str.substr(et_pos + EVENT_TYPES_PARAM_LEN,
                    et_end == std::string::npos ? std::string::npos : et_end - et_pos - EVENT_TYPES_PARAM_LEN);
                std::string event_type_error;
                if (!parseEventTypes(
                        et_str, event_types, event_type_error)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        event_type_error, req);
                }

            }

            const auto limit_parameter = queryParameter(req.target(), "limit");
            if (limit_parameter) {
                uint64_t limit = 0;
                if (!parseUnsignedInteger(
                        *limit_parameter, 1, 1000, limit)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "limit must be between 1 and 1000", req);
                }
                batch_limit = static_cast<size_t>(limit);
            }
            
            // Parse keep_alive (default true for production)
            size_t ka_pos = query_str.find("keep_alive=");
            if (ka_pos != std::string::npos) {
                size_t ka_end = query_str.find('&', ka_pos);
                std::string ka_str = query_str.substr(ka_pos + 11,
                    ka_end == std::string::npos ? std::string::npos : ka_end - ka_pos - 11);
                keep_alive = (ka_str == "true" || ka_str == "1");
            }

            // Parse max_seconds (bounds 1..60)
            size_t ms_pos = query_str.find("max_seconds=");
            if (ms_pos != std::string::npos) {
                size_t ms_end = query_str.find('&', ms_pos);
                std::string ms_str = query_str.substr(ms_pos + 12,
                    ms_end == std::string::npos ? std::string::npos : ms_end - ms_pos - 12);
                try {
                    int v = std::stoi(ms_str);
                    if (v < 1) {
                        v = 1;
                    }
                    if (v > 60) {
                        v = 60;
                    }
                    max_seconds = v;
                } catch (...) {
                    THEMIS_DEBUG("changefeed: ignoring invalid max_seconds query param");
                }
            }

            // Parse heartbeat_ms (test override)
            size_t hb_pos = query_str.find("heartbeat_ms=");
            if (hb_pos != std::string::npos) {
                size_t hb_end = query_str.find('&', hb_pos);
                std::string hb_str = query_str.substr(hb_pos + 13,
                    hb_end == std::string::npos ? std::string::npos : hb_end - hb_pos - 13);
                try {
                    int v = std::stoi(hb_str);
                    if (v < 100) v = 100; // minimum 100ms
                    if (v > 60000) {
                      v = 60000;
                    }
                    heartbeat_ms_override = v;
                } catch (...) {
                    THEMIS_DEBUG("changefeed: ignoring invalid heartbeat_ms query param");
                }
            }

            // Parse retry_ms
            size_t r_pos = query_str.find("retry_ms=");
            if (r_pos != std::string::npos) {
                size_t r_end = query_str.find('&', r_pos);
                std::string r_str = query_str.substr(r_pos + 9,
                    r_end == std::string::npos ? std::string::npos : r_end - r_pos - 9);
                try {
                    int v = std::stoi(r_str);
                    if (v < 100) {
                        v = 100;
                    }
                    if (v > 120000) {
                        v = 120000;
                    }
                    retry_ms = v;
                } catch (...) {
                    THEMIS_DEBUG("changefeed: ignoring invalid retry_ms query param");
                }
            }

            size_t me_pos = query_str.find("max_events=");
            if (me_pos != std::string::npos) {
                size_t me_end = query_str.find('&', me_pos);
                const std::string value = query_str.substr(
                    me_pos + 11,
                    me_end == std::string::npos
                        ? std::string::npos
                        : me_end - me_pos - 11);
                try {
                    const auto parsed = std::stoull(value);
                    if (parsed == 0 || parsed > 1000) {
                        return makeErrorResponse(
                            http::status::bad_request,
                            "max_events must be between 1 and 1000", req);
                    }
                    max_events_per_drain =
                        static_cast<size_t>(parsed);
                } catch (...) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "max_events must be an integer", req);
                }
            }

            // Parse consumer_id for at-least-once delivery tracking.
            // Maximum length for consumer_id to prevent DoS via oversized input.
            static constexpr size_t CONSUMER_ID_MAX_LEN = 128;
            size_t cid_pos = query_str.find("consumer_id=");
            if (cid_pos != std::string::npos) {
                size_t cid_end = query_str.find('&', cid_pos);
                std::string cid_str = query_str.substr(cid_pos + 12,
                    cid_end == std::string::npos ? std::string::npos : cid_end - cid_pos - 12);
                if (!cid_str.empty() && cid_str.size() <= CONSUMER_ID_MAX_LEN &&
                    isValidChangefeedIdentifier(cid_str)) {
                    consumer_id = std::move(cid_str);
                } else if (!cid_str.empty() && !isValidChangefeedIdentifier(cid_str)) {
                    return makeErrorResponse(http::status::bad_request,
                                             "Invalid consumer_id", req);
                } else if (cid_str.size() > CONSUMER_ID_MAX_LEN) {
                    THEMIS_WARN("changefeed: consumer_id exceeds max length ({}), ignoring", CONSUMER_ID_MAX_LEN);
                }
            }

            // Parse ack_timeout_ms: per-request override for the at-least-once
            // redelivery timeout (useful for testing with short timeouts).
            size_t at_pos = query_str.find("ack_timeout_ms=");
            if (at_pos != std::string::npos) {
                size_t at_end = query_str.find('&', at_pos);
                std::string at_str = query_str.substr(at_pos + 15,
                    at_end == std::string::npos ? std::string::npos : at_end - at_pos - 15);
                try {
                    int v = std::stoi(at_str);
                    if (v >= 0) {
                        ack_timeout_override = std::chrono::milliseconds(v);
                    }
                } catch (...) {
                    THEMIS_DEBUG("changefeed: ignoring invalid ack_timeout_ms query param");
                }
            }
        }

        std::string scoped_consumer_id;
        {
            CollectionReadAuthorization initial_authorization;
            if (auto denied = authorizeCollectionRead(
                    req, *collection, initial_authorization)) {
                return *denied;
            }
            scoped_consumer_id =
                scopedConsumerId(initial_authorization, consumer_id);
        }
        const auto delivery_authorizer =
            [this, &req, collection](const std::function<void()>& deliver) {
                CollectionReadAuthorization authorization;
                if (authorizeCollectionRead(
                        req, *collection, authorization)) {
                    return false;
                }
                deliver();
                return true;
            };

        // Support Last-Event-ID header for resume
        // Search case-insensitively
        for (const auto& h : req) {
            auto name = h.name_string();
            if (beast::iequals(name, "Last-Event-ID")) {
                uint64_t last_id = 0;
                if (!parseUnsignedInteger(
                        std::string_view(h.value().data(), h.value().size()),
                        0, std::numeric_limits<uint64_t>::max(), last_id)) {
                    return makeErrorResponse(
                        http::status::bad_request,
                        "Last-Event-ID must be an unsigned 64-bit integer",
                        req);
                }
                if (from_seq == 0) {
                    from_seq = last_id;
                }
            }
        }
        
        // Build SSE response
        http::response<http::string_body> res{http::status::ok, req.version()};
        res.set(http::field::server, "THEMIS/0.1.0");
        res.set(http::field::content_type, "text/event-stream");
        res.set(http::field::cache_control, "no-cache, no-transform");
        res.set(http::field::connection, "keep-alive");
        res.set("X-CDC-Completion", "window-complete");
        // GAP-012 fixed: CORS header is omitted here; the central CORS policy in
        // HttpServer::applyCORSHeaders() (and the THEMIS_CORS_* env vars) governs
        // which origins are allowed.  SSE responses go through the main dispatch
        // loop which already applies CORS before reaching this handler.
        res.keep_alive(true);
        
        std::ostringstream body = {};
        // Advise client reconnect delay
        body << "retry: " << retry_ms << "\n\n";
        
        // One bounded polling owner serves backlog and live events; no callback
        // queue or parallel manager poller can fork cursor ownership.
#ifdef THEMIS_ENABLE_SSE
        if (keep_alive) {
            span.setAttribute("sse.consumer_id", consumer_id);

            try {
                AsyncSSEStream::Config stream_config;
                stream_config.max_tracked_events = 1000;
                stream_config.max_events_per_drain = max_events_per_drain;
                stream_config.from_sequence = from_seq;
                stream_config.max_events_per_second =
                    sse_max_events_per_second_;
                stream_config.heartbeat_interval_ms = heartbeat_ms_override > 0
                    ? heartbeat_ms_override : 15000;
                stream_config.max_duration_seconds = max_seconds;
                stream_config.max_output_bytes = kMaxCdcResponseBytes;

                if (!consumer_id.empty()) {
                    for (const auto sequence :
                         delivery_tracker_.getPendingSequences(
                             scoped_consumer_id)) {
                        stream_config.already_emitted_sequences.insert(
                            sequence);
                    }
                    size_t pending_budget =
                        stream_config.max_tracked_events;
                    if (stream_config.max_events_per_second > 0) {
                        pending_budget = std::min(
                            pending_budget,
                            static_cast<size_t>(
                                stream_config.max_events_per_second));
                    }
                    const size_t pending_byte_budget =
                        body.str().size() >= kMaxCdcResponseBytes
                            ? 0
                            : kMaxCdcResponseBytes - body.str().size();
                    if (!delivery_tracker_.pendingRedeliveryFits(
                            scoped_consumer_id,
                            ack_timeout_override,
                            pending_budget,
                            pending_byte_budget)) {
                        return makeErrorResponse(
                            http::status::service_unavailable,
                            "CDC SSE redelivery window is incomplete",
                            req);
                    }
                    const auto pending =
                        delivery_tracker_.getPendingRedelivery(
                            scoped_consumer_id,
                            ack_timeout_override,
                            pending_budget,
                            pending_byte_budget);
                    pending_budget = pending.size();
                    const bool authorized =
                        delivery_authorizer([&] {
                            for (size_t index = 0;
                                 index < pending_budget;
                                 ++index) {
                                const auto& ev = pending[index];
                                const std::string frame =
                                    "id: " + std::to_string(ev.sequence) +
                                    "\ndata: " + ev.toJson().dump() + "\n\n";
                                if (frame.size() > kMaxCdcResponseBytes ||
                                    body.str().size() >
                                        kMaxCdcResponseBytes - frame.size()) {
                                    throw std::overflow_error(
                                        "CDC SSE response byte limit exceeded");
                                }
                                body << frame;
                                stream_config.already_emitted_sequences.insert(
                                    ev.sequence);
                            }
                        });
                    if (!authorized) {
                        return makeErrorResponse(
                            http::status::unauthorized,
                            "CDC credential or policy is no longer current", req);
                    }
                    stream_config.initial_rate_window_events = pending_budget;
                }

                stream_config.initial_output_bytes = body.str().size();
                AsyncSSEStream stream(
                    changefeed_,
                    body,
                    consumer_id,
                    stream_config
                );
                const size_t events_delivered =
                    stream.run(key_prefix, event_types, delivery_authorizer);
                if (stream.outputLimitExceeded()) {
                    return makeErrorResponse(
                        http::status::payload_too_large,
                        "CDC SSE response exceeds the serialized byte limit",
                        req);
                }
                if (stream.getDroppedEventCount() != 0) {
                    span.setStatus(false, "delivery_tracking_limit");
                    return makeErrorResponse(
                        http::status::service_unavailable,
                        "CDC SSE delivery tracking limit; window is incomplete",
                        req);
                }

                if (!consumer_id.empty()) {
                    auto delivered = stream.getDeliveredEvents();
                    if (!delivered.empty()) {
                        if (!delivery_tracker_.trackDelivery(
                                scoped_consumer_id, delivered)) {
                            span.setStatus(false, "delivery_queue_overflow");
                            return makeErrorResponse(
                                http::status::service_unavailable,
                                "CDC delivery tracker rejected the window; "
                                "completion is not established",
                                req);
                        }
                        THEMIS_DEBUG("Async SSE stream tracked {} events for consumer '{}'",
                                    delivered.size(), consumer_id);
                    }
                }

                span.setAttribute("sse.delivery_mode", "single_owner_polling");
                span.setAttribute("sse.events_delivered", static_cast<int64_t>(events_delivered));
                span.setAttribute("sse.heartbeats", static_cast<int64_t>(stream.getHeartbeatCount()));
                span.setAttribute("sse.dropped_events", static_cast<int64_t>(stream.getDroppedEventCount()));

                THEMIS_INFO("Async SSE stream completed: consumer_id='{}', events={}, heartbeats={}, dropped={}",
                            consumer_id, events_delivered, stream.getHeartbeatCount(),
                            stream.getDroppedEventCount());
            } catch (const std::overflow_error&) {
                span.setStatus(false, "response_too_large");
                return makeErrorResponse(
                    http::status::payload_too_large,
                    "CDC SSE response exceeds the serialized byte limit",
                    req);
            } catch (const std::exception& ex) {
                THEMIS_ERROR("AsyncSSEStream failed: {}", ex.what());
                span.recordError(ex.what());
                return makeErrorResponse(
                    http::status::internal_server_error,
                    "CDC stream delivery failed", req);
            }

            span.setAttribute("sse.duration_s", static_cast<int64_t>(max_seconds));
            THEMIS_INFO("SSE stream completed: consumer_id='{}'", consumer_id);

        } else
#endif
        {
            // MVP mode: Send one batch and close (backward compatible).
            // At-least-once delivery: when a consumer_id is provided, unacknowledged
            // events from the previous delivery window are redelivered first, then
            // new events are fetched and tracked as in-flight.
            size_t finite_event_budget = batch_limit;
            if (sse_max_events_per_second_ > 0) {
                finite_event_budget = std::min(
                    finite_event_budget,
                    static_cast<size_t>(sse_max_events_per_second_));
            }
            Changefeed::ListOptions options;
            options.from_sequence = from_seq;
            options.limit = finite_event_budget;
            
            if (!key_prefix.empty()) {
                options.key_prefix = key_prefix;
            }
            
            if (!event_types.empty()) {
                options.event_types = event_types;
            }

            // --- At-least-once: prepend any pending redelivery events ---
            std::vector<Changefeed::ChangeEvent> redelivery_events = {};

            if (!consumer_id.empty()) {
                const size_t pending_byte_budget =
                    body.str().size() >= kMaxCdcResponseBytes
                        ? 0
                        : kMaxCdcResponseBytes - body.str().size();
                    if (!delivery_tracker_.pendingRedeliveryFits(
                        scoped_consumer_id,
                        ack_timeout_override,
                        finite_event_budget,
                        pending_byte_budget)) {
                        return makeErrorResponse(
                        http::status::service_unavailable,
                        "CDC SSE redelivery window is incomplete",
                        req);
                    }
                redelivery_events = delivery_tracker_.getPendingRedelivery(
                    scoped_consumer_id,
                    ack_timeout_override,
                    std::min<size_t>(finite_event_budget, 1000),
                    pending_byte_budget);
                for (const auto& ev : redelivery_events) {
                    body << "id: " << ev.sequence << "\n";
                    body << "data: " << ev.toJson().dump() << "\n\n";
                }
            }

            options.limit =
                finite_event_budget - redelivery_events.size();
            auto events = changefeed_->listEvents(options);
            
            for (const auto& ev : events) {
                const std::string frame =
                    "id: " + std::to_string(ev.sequence) +
                    "\ndata: " + ev.toJson().dump() + "\n\n";
                if (frame.size() > kMaxCdcResponseBytes ||
                    body.str().size() > kMaxCdcResponseBytes - frame.size()) {
                    return makeErrorResponse(
                        http::status::payload_too_large,
                        "CDC SSE response exceeds the serialized byte limit",
                        req);
                }
                body << frame;
            }
            
            if (events.empty() && redelivery_events.empty()) {
                body << ": heartbeat\n\n";
            }

            // --- At-least-once: track newly delivered events ---
            if (!consumer_id.empty() && !events.empty()) {
                if (!delivery_tracker_.trackDelivery(
                        scoped_consumer_id, events)) {
                    return makeErrorResponse(
                        http::status::service_unavailable,
                        "CDC delivery tracker rejected the window; "
                        "completion is not established",
                        req);
                }
            }

            span.setAttribute("sse.mode", "mvp_batch");
            span.setAttribute("sse.consumer_id", consumer_id);
            span.setAttribute("events.count", static_cast<int64_t>(events.size()));
            span.setAttribute("events.redelivered", static_cast<int64_t>(redelivery_events.size()));
        }
        
        const std::string response_body = body.str();
        if (response_body.size() > kMaxCdcResponseBytes) {
            return makeErrorResponse(
                http::status::payload_too_large,
                "CDC SSE response exceeds the serialized byte limit", req);
        }
        res.body() = response_body;
        applyGovernanceHeaders(req, res);
        res.prepare_payload();
        
        span.setStatus(true);
        return res;
        
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "storage_unavailable");
        return makeErrorResponse(
            http::status::service_unavailable,
            "CDC stream failed before a complete window was available", req);
    }
}

/**
 * @brief Handle Stream Ack.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), nlohmann::json::parse(), body(), contains(), empty().
 */
http::response<http::string_body> ChangefeedApiHandler::handleStreamAck(
    const http::request<http::string_body>& req
) {
    // Authorization check
    if (auto auth_resp = checkAuth(req, "cdc:read")) {
        return *auth_resp;
    }

    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedStreamAck");
    span.setAttribute("http.path", "/changefeed/stream/ack");

    try {
        auto body_json = nlohmann::json::parse(req.body());

        if (!body_json.contains("collection") ||
            !body_json.contains("consumer_id") ||
            !body_json.contains("up_to_sequence")) {
            return makeErrorResponse(http::status::bad_request,
                "Required fields: 'collection' (string), 'consumer_id' (string), "
                "and 'up_to_sequence' (uint64)", req);
        }

        const std::string collection = body_json["collection"].get<std::string>();
        if (!isValidChangefeedIdentifier(collection)) {
            return makeErrorResponse(
                http::status::bad_request, "Invalid 'collection'", req);
        }
        std::string consumer_id = body_json["consumer_id"].get<std::string>();
        if (consumer_id.empty()) {
            return makeErrorResponse(http::status::bad_request, "'consumer_id' must not be empty", req);
        }
        if (!isValidChangefeedIdentifier(consumer_id)) {
            return makeErrorResponse(http::status::bad_request, "Invalid 'consumer_id'", req);
        }

        uint64_t up_to_sequence = body_json["up_to_sequence"].get<uint64_t>();
        CollectionReadAuthorization authorization;
        if (auto denied = authorizeCollectionRead(
                req, collection, authorization)) {
            return *denied;
        }
        const auto scoped_consumer_id =
            scopedConsumerId(authorization, consumer_id);

        span.setAttribute("sse.consumer_id", consumer_id);
        span.setAttribute("sse.up_to_sequence", static_cast<int64_t>(up_to_sequence));

        size_t removed =
            delivery_tracker_.acknowledgeUpTo(scoped_consumer_id, up_to_sequence);
        const uint64_t committed_up_to =
            delivery_tracker_.getAcknowledgedUpTo(scoped_consumer_id);
        if (committed_up_to < up_to_sequence) {
            span.setStatus(false, "ack_commit_unavailable");
            return makeErrorResponse(
                http::status::service_unavailable,
                "CDC ACK was not committed; no completion status is available",
                req);
        }

        nlohmann::json response = {
            {"consumer_id",     consumer_id},
            {"up_to_sequence",  up_to_sequence},
            {"acknowledged",    removed},
            {"commit_status",   "committed"},
            {"committed_up_to", committed_up_to}
        };

        span.setAttribute("sse.acknowledged", static_cast<int64_t>(removed));
        span.setStatus(true);

        THEMIS_DEBUG("SSE ACK: consumer='{}', up_to_seq={}, acknowledged={}",
                     consumer_id, up_to_sequence, removed);

        return makeResponse(http::status::ok, response.dump(), req);

    } catch (const std::invalid_argument& e) {
        span.recordError(e.what());
        span.setStatus(false, "ack_not_delivered");
        return makeErrorResponse(
            http::status::conflict,
            "ACK sequence exceeds the highest delivered sequence", req);
    } catch (const nlohmann::json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "json_parse_error");
        return makeErrorResponse(http::status::bad_request, std::string("JSON error: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Stats.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), getStats(), setStatus(), makeResponse(), dump().
 */
http::response<http::string_body> ChangefeedApiHandler::handleStats(
    const http::request<http::string_body>& req
) {
    // Authorization check
    if (auto auth_resp = checkAuth(req, "cdc:admin")) {
        return *auth_resp;
    }
    
    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedStats");
    span.setAttribute("http.path", "/changefeed/stats");

    try {
        auto stats = changefeed_->getStats();
        const auto delivery_stats = delivery_tracker_.getAllStats();
        uint64_t accepted = 0;
        uint64_t delivered = 0;
        uint64_t acknowledged = 0;
        for (const auto& delivery : delivery_stats) {
            accepted += delivery.total_accepted;
            delivered += delivery.total_delivered;
            acknowledged += delivery.total_acknowledged;
        }
        nlohmann::json response = {
            {"total_events", stats.total_events},
            {"latest_sequence", stats.latest_sequence},
            {"total_size_bytes", stats.total_size_bytes},
            {"delivery", {
                {"accepted", accepted},
                {"delivered", delivered},
                {"acknowledged", acknowledged}
            }}
        };
        span.setAttribute("events.total", static_cast<int64_t>(stats.total_events));
        span.setAttribute("events.latest_seq", static_cast<int64_t>(stats.latest_sequence));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Retention.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), nlohmann::json::parse(), body(), contains(), deleteOldEvents().
 */
http::response<http::string_body> ChangefeedApiHandler::handleRetention(
    const http::request<http::string_body>& req
) {
    // Authorization check
    if (auto auth_resp = checkAuth(req, "cdc:admin")) {
        return *auth_resp;
    }
    
    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedRetention");
    span.setAttribute("http.path", "/changefeed/retention");

    try {
        auto body = nlohmann::json::parse(req.body());
        // Support either before_sequence (explicit) or max_age_ms (relative)
        uint64_t before_seq = 0;
        if (body.contains("before_sequence")) {
            before_seq = body["before_sequence"].get<uint64_t>();
        } else if (body.contains("max_age_ms")) {
            // Compute a cut based on timestamp: scan stats.latest_sequence backwards is expensive;
            // MVP: if max_age_ms is provided, require also current latest_sequence from client or ignore.
            // For simplicity, we ignore timestamp-based deletion in MVP and return 400 if latest not provided.
            return makeErrorResponse(http::status::bad_request, "Only 'before_sequence' is supported for retention in MVP", req);
        } else {
            return makeErrorResponse(http::status::bad_request, "Provide 'before_sequence' (uint64)", req);
        }

        span.setAttribute("retention.before_seq", static_cast<int64_t>(before_seq));
        auto deleted = changefeed_->deleteOldEvents(before_seq);
        nlohmann::json response = {
            {"deleted", deleted},
            {"before_sequence", before_seq}
        };
        span.setAttribute("retention.deleted", static_cast<int64_t>(deleted));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
    } catch (const nlohmann::json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "json_parse_error");
        return makeErrorResponse(http::status::bad_request, std::string("JSON error: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Compact.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), admin(), get(), compactLog(), setStatus().
 */
http::response<http::string_body> ChangefeedApiHandler::handleCompact(
    const http::request<http::string_body>& req
) {
    // Authorization check
    if (auto auth_resp = checkAuth(req, "cdc:admin")) {
        return *auth_resp;
    }

    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedCompact");
    span.setAttribute("http.path", "/changefeed/compact");

    try {
        themis::cdc::CDCAdmin admin(changefeed_.get());
        auto result = admin.compactLog();

        nlohmann::json response = {
            {"events_scanned",  result.events_scanned},
            {"events_deleted",  result.events_deleted},
            {"keys_compacted",  result.keys_compacted},
            {"events_retained", result.events_retained}
        };
        span.setAttribute("compact.deleted", static_cast<int64_t>(result.events_deleted));
        span.setStatus(true);
        return makeResponse(http::status::ok, response.dump(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Retention Get.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), admin(), get(), getRetentionStatus(), setStatus().
 */
http::response<http::string_body> ChangefeedApiHandler::handleRetentionGet(
    const http::request<http::string_body>& req
) {
    if (auto auth_resp = checkAuth(req, "cdc:read")) {
        return *auth_resp;
    }

    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedRetentionGet");
    span.setAttribute("http.path", "/changefeed/retention");

    try {
        themis::cdc::CDCAdmin admin(changefeed_.get());
        auto status = admin.getRetentionStatus();
        span.setStatus(true);
        return makeResponse(http::status::ok, status.toJson().dump(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Retention Put.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), nlohmann::json::parse(), body(), getRetentionPolicy(), contains().
 */
http::response<http::string_body> ChangefeedApiHandler::handleRetentionPut(
    const http::request<http::string_body>& req
) {
    if (auto auth_resp = checkAuth(req, "cdc:admin")) {
        return *auth_resp;
    }

    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedRetentionPut");
    span.setAttribute("http.path", "/changefeed/retention");

    try {
        auto body = nlohmann::json::parse(req.body());

        // Read existing policy and overlay with provided fields
        Changefeed::RetentionPolicy policy = changefeed_->getRetentionPolicy();

        if (body.contains("enabled")) {
            policy.enabled = body["enabled"].get<bool>();
        }
        if (body.contains("max_age_hours")) {
            auto v = body["max_age_hours"].get<uint32_t>();
            if (v < 1 || v > 87600) { // 1h .. 10 years
                return makeErrorResponse(http::status::bad_request,
                    "max_age_hours must be 1-87600", req);
            }
            policy.max_age_hours = std::chrono::hours(v);
        }
        if (body.contains("max_event_count")) {
            auto v = body["max_event_count"].get<uint64_t>();
            if (v < 1) {
                return makeErrorResponse(http::status::bad_request,
                    "max_event_count must be >= 1", req);
            }
            policy.max_event_count = v;
        }
        if (body.contains("max_size_bytes")) {
            auto v = body["max_size_bytes"].get<uint64_t>();
            if (v < 1024 * 1024) { // min 1 MB
                return makeErrorResponse(http::status::bad_request,
                    "max_size_bytes must be >= 1048576 (1 MB)", req);
            }
            policy.max_size_bytes = v;
        }
        if (body.contains("cleanup_interval_minutes")) {
            auto v = body["cleanup_interval_minutes"].get<uint32_t>();
            if (v < 1 || v > 10080) { // 1 min .. 1 week
                return makeErrorResponse(http::status::bad_request,
                    "cleanup_interval_minutes must be 1-10080", req);
            }
            policy.cleanup_interval = std::chrono::minutes(v);
        }
        if (body.contains("compact_on_cleanup")) {
            policy.compact_on_cleanup = body["compact_on_cleanup"].get<bool>();
        }

        changefeed_->updateRetentionPolicy(policy);

        // Return current status after the update
        themis::cdc::CDCAdmin admin(changefeed_.get());
        auto status = admin.getRetentionStatus();
        span.setStatus(true);
        return makeResponse(http::status::ok, status.toJson().dump(), req);
    } catch (const nlohmann::json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "json_parse_error");
        return makeErrorResponse(http::status::bad_request,
                                 std::string("JSON error: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Handle Gdpr Redact.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: checkAuth(), makeErrorResponse(), Tracer::startSpan(), setAttribute(), nlohmann::json::parse(), body(), value(), empty().
 */
http::response<http::string_body> ChangefeedApiHandler::handleGdprRedact(
    const http::request<http::string_body>& req
) {
    // Authorization check - requires admin scope (data erasure is a privileged operation)
    if (auto auth_resp = checkAuth(req, "cdc:admin")) {
        return *auth_resp;
    }

    // Feature flag check
    if (!feature_cdc_) {
        return makeErrorResponse(http::status::not_found, "Feature 'cdc' disabled", req);
    }

    auto span = Tracer::startSpan("handleChangefeedGdprRedact");
    span.setAttribute("http.path", "/changefeed/redact");

    try {
        auto body = nlohmann::json::parse(req.body());

        const std::string key_prefix  = body.value("key_prefix",  "");
        const std::string tenant_id   = body.value("tenant_id",   "");
        const std::string operator_id = body.value("operator_id", "");

        if (key_prefix.empty()) {
            return makeErrorResponse(http::status::bad_request,
                "key_prefix is required and must not be empty", req);
        }
        if (!isValidChangefeedIdentifier(key_prefix)) {
            return makeErrorResponse(http::status::bad_request,
                "Invalid key_prefix", req);
        }
        if (!tenant_id.empty() && !isValidChangefeedIdentifier(tenant_id)) {
            return makeErrorResponse(http::status::bad_request,
                "Invalid tenant_id", req);
        }
        if (!operator_id.empty() && !isValidChangefeedIdentifier(operator_id)) {
            return makeErrorResponse(http::status::bad_request,
                "Invalid operator_id", req);
        }

        themis::cdc::CDCAdmin admin(changefeed_.get());
        admin.setAuditStorage(storage_.get());
        auto result = admin.redactByKeyPrefix(tenant_id, key_prefix, operator_id);

        span.setAttribute("redact.scanned",  static_cast<int64_t>(result.events_scanned));
        span.setAttribute("redact.redacted", static_cast<int64_t>(result.events_redacted));
        span.setStatus(true);
        return makeResponse(http::status::ok, result.toJson().dump(), req);
    } catch (const nlohmann::json::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "json_parse_error");
        return makeErrorResponse(http::status::bad_request,
                                 std::string("JSON error: ") + e.what(), req);
    } catch (const std::exception& e) {
        span.recordError(e.what());
        span.setStatus(false, "internal_error");
        return makeErrorResponse(http::status::internal_server_error, e.what(), req);
    }
}

/**
 * @brief Make Error Response.
 * @param[in] status Input parameter.
 * @param[in] message Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: makeResponse(), dump().
 */
http::response<http::string_body> ChangefeedApiHandler::makeErrorResponse(
    http::status status, const std::string& message, const http::request<http::string_body>& req
) {
    nlohmann::json error_body = {
        {"error", true},
        {"message", message},
        {"status_code", static_cast<int>(status)}
    };
    return makeResponse(status, error_body.dump(), req);
}

/**
 * @brief Make Response.
 * @param[in] status Input parameter.
 * @param[in] body Input parameter.
 * @param[in] req Input parameter.
 * @return Return value.
 * @details Calls: version(), set(), keep_alive(), body(), applyGovernanceHeaders(), prepare_payload().
 */
http::response<http::string_body> ChangefeedApiHandler::makeResponse(
    http::status status, const std::string& body, const http::request<http::string_body>& req
) {
    http::response<http::string_body> res{status, req.version()};
    res.set(http::field::server, "THEMIS/0.1.0");
    res.set(http::field::content_type, "application/json");
    res.keep_alive(req.keep_alive());
    res.body() = body;
    applyGovernanceHeaders(req, res);
    res.prepare_payload();
    return res;
}

/**
 * @brief Check Auth.
 * @param[in] req Input parameter.
 * @param[in] required_scope Input parameter.
 * @return Return value.
 * @details Calls: isEnabled(), empty(), version(), set(), keep_alive(), body(), prepare_payload(), AuthMiddleware::extractBearerToken().
 */
std::optional<http::response<http::string_body>> ChangefeedApiHandler::checkAuth(
    const http::request<http::string_body>& req, const std::string& required_scope
) {
    // If auth is disabled, allow access
    if (!auth_ || !auth_->isEnabled()) {
        return std::nullopt;
    }
    
    // Check for Authorization header
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        http::response<http::string_body> res{http::status::unauthorized, req.version()};
        res.set(http::field::www_authenticate, "Bearer realm=\"themis\"");
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        res.body() = R"({"error":"missing_authorization","message":"Missing Authorization header"})";
        res.prepare_payload();
        return res;
    }
    
    // Extract and validate token
    auto token = AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    
    if (!token) {
        http::response<http::string_body> res{http::status::unauthorized, req.version()};
        res.set(http::field::www_authenticate, "Bearer realm=\"themis\"");
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        res.body() = R"({"error":"invalid_token","message":"Invalid Authorization header format"})";
        res.prepare_payload();
        return res;
    }
    
    // Validate token and check required scope
    auto auth_result = auth_->authorize(*token, required_scope);
    if (!auth_result.authorized) {
        http::response<http::string_body> res{http::status::forbidden, req.version()};
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        nlohmann::json error_body = {
            {"error", "insufficient_scope"},
            {"message", "Token does not have required scope: " + required_scope}
        };
        res.body() = error_body.dump();
        res.prepare_payload();
        return res;
    }
    
    // Authorization successful
    return std::nullopt;
}

std::optional<http::response<http::string_body>>
ChangefeedApiHandler::authorizeCollectionRead(
    const http::request<http::string_body>& req,
    const std::string& collection,
    CollectionReadAuthorization& authorization) {
    authorization = {};
    if (!isValidChangefeedIdentifier(collection)) {
        return makeErrorResponse(
            http::status::bad_request, "Invalid CDC collection", req);
    }

    if (!auth_ || !auth_->isEnabled()) {
        if (!trusted_single_tenant_mode_) {
            return makeErrorResponse(
                http::status::forbidden,
                "CDC collection access requires authentication", req);
        }
        authorization.principal = "trusted-single-tenant";
        authorization.tenant_id =
            tenant_id_.empty() ? "trusted-single-tenant" : tenant_id_;
        authorization.collection = collection;
        return std::nullopt;
    }

    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        auto response = makeErrorResponse(
            http::status::unauthorized, "Missing Authorization header", req);
        response.set(
            http::field::www_authenticate, "Bearer realm=\"themis\"");
        return response;
    }
    const auto token = AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(), auth_header.size()));
    if (!token) {
        return makeErrorResponse(
            http::status::unauthorized,
            "Invalid Authorization header format", req);
    }

    const auto identity = auth_->authorize(*token, "cdc:read");
    if (!identity.authorized) {
        const auto status =
            identity.failure == AuthMiddleware::AuthResult::Failure::InvalidCredentials ||
            identity.failure == AuthMiddleware::AuthResult::Failure::ValidatorUnavailable
                ? http::status::unauthorized
                : http::status::forbidden;
        return makeErrorResponse(
            status,
            status == http::status::unauthorized
                ? "Invalid CDC credential"
                : "Required CDC scope is missing", req);
    }
    if (identity.user_id.empty() || identity.tenant_id.empty() ||
        tenant_id_.empty() || identity.tenant_id != tenant_id_) {
        return makeErrorResponse(
            http::status::forbidden,
            "Verified tenant does not match the database tenant", req);
    }
    if (!policy_engine_) {
        return makeErrorResponse(
            http::status::service_unavailable,
            "CDC collection policy provider is unavailable", req);
    }

    const auto grant = policy_engine_->authorizeTenantCollection(
        identity.user_id, tenant_id_, collection, "read");
    if (!grant.allowed || !grant.grant) {
        return makeErrorResponse(
            http::status::forbidden,
            "Exact CDC collection read policy is required", req);
    }
    auto policy_fence =
        policy_engine_->acquireTenantCollectionCommitFence(*grant.grant);
    if (!policy_fence) {
        return makeErrorResponse(
            http::status::conflict,
            "CDC collection policy changed during authorization", req);
    }
    auto credential_fence = auth_->acquireCredentialCommitFence({{
        identity.credential_revision_handle,
        identity.user_id,
        identity.tenant_id,
        "cdc:read"
    }});
    if (!credential_fence) {
        return makeErrorResponse(
            http::status::unauthorized,
            "CDC credential is no longer current", req);
    }

    authorization.principal = identity.user_id;
    authorization.tenant_id = identity.tenant_id;
    authorization.collection = collection;
    authorization.policy_fence = std::move(policy_fence);
    authorization.credential_fence = std::move(credential_fence);
    return std::nullopt;
}

std::string ChangefeedApiHandler::scopedConsumerId(
    const CollectionReadAuthorization& authorization,
    const std::string& consumer_id) {
    if (consumer_id.empty()) {
        return {};
    }
    const auto append = [](std::string& result, const std::string& value) {
        result += std::to_string(value.size());
        result.push_back(':');
        result += value;
    };
    std::string result = "cdc-consumer:v1:";
    append(result, authorization.tenant_id);
    append(result, authorization.principal);
    append(result, authorization.collection);
    append(result, consumer_id);
    return result;
}

/**
 * @brief Check Auth And Resolve Tenant.
 * @param[in] req Input parameter.
 * @param[in] required_scope Input parameter.
 * @param[in,out] out_context Input/output parameter.
 * @return Return value.
 * @details Calls: isEnabled(), TenantManager::instance(), std::string(), name_string(), value(), path_str(), target(), extractTenantId().
 */
std::optional<http::response<http::string_body>> ChangefeedApiHandler::checkAuthAndResolveTenant(
    const http::request<http::string_body>& req,
    const std::string& required_scope,
    TenantAuthContext& out_context
) {
    // If auth is disabled, allow access but still require tenant ID from headers
    if (!auth_ || !auth_->isEnabled()) {
        // Try to extract tenant from headers/path even without auth
        auto& tm = TenantManager::instance();
        
        // Build headers map
        std::unordered_map<std::string, std::string> headers_map = {};

        for (const auto& h : req) {
            headers_map[std::string(h.name_string())] = std::string(h.value());
        }
        
        std::string path_str(req.target());
        auto tenant_id = tm.extractTenantId(headers_map, path_str);
        
        if (!tenant_id) {
            http::response<http::string_body> res{http::status::bad_request, req.version()};
            res.set(http::field::content_type, "application/json");
            res.set(http::field::server, "THEMIS/0.1.0");
            res.keep_alive(req.keep_alive());
            res.body() = R"({"error":"missing_tenant","message":"Missing X-Tenant-ID header or tenant in path"})";
            res.prepare_payload();
            return res;
        }
        
        // Verify tenant exists and is enabled
        auto tenant_config = tm.getTenant(*tenant_id);
        if (!tenant_config || !tenant_config->enabled) {
            http::response<http::string_body> res{http::status::forbidden, req.version()};
            res.set(http::field::content_type, "application/json");
            res.set(http::field::server, "THEMIS/0.1.0");
            res.keep_alive(req.keep_alive());
            res.body() = R"({"error":"invalid_tenant","message":"Tenant not found or disabled"})";
            res.prepare_payload();
            return res;
        }
        
        out_context.tenant_id = *tenant_id;
        out_context.user_id = "anonymous";
        return std::nullopt;
    }
    
    // Check for Authorization header
    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        http::response<http::string_body> res{http::status::unauthorized, req.version()};
        res.set(http::field::www_authenticate, "Bearer realm=\"themis\"");
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        res.body() = R"({"error":"missing_authorization","message":"Missing Authorization header"})";
        res.prepare_payload();
        return res;
    }
    
    // Extract and validate token
    auto token = AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(),auth_header.size())
    );
    
    if (!token) {
        http::response<http::string_body> res{http::status::unauthorized, req.version()};
        res.set(http::field::www_authenticate, "Bearer realm=\"themis\"");
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        res.body() = R"({"error":"invalid_token","message":"Invalid Authorization header format"})";
        res.prepare_payload();
        return res;
    }
    
    // Validate token and check required scope
    auto auth_result = auth_->authorize(*token, required_scope);
    if (!auth_result.authorized) {
        http::response<http::string_body> res{http::status::forbidden, req.version()};
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        nlohmann::json error_body = {
            {"error", "insufficient_scope"},
            {"message", "Token does not have required scope: " + required_scope}
        };
        res.body() = error_body.dump();
        res.prepare_payload();
        return res;
    }
    
    // Extract tenant from JWT or request headers
    auto& tm = TenantManager::instance();
    std::string tenant_id_from_auth = auth_result.tenant_id;
    
    // Build headers map
    std::unordered_map<std::string, std::string> headers_map = {};

    for (const auto& h : req) {
        headers_map[std::string(h.name_string())] = std::string(h.value());
    }
    
    std::string path_str(req.target());
    auto tenant_id_from_request = tm.extractTenantId(headers_map, path_str);
    
    // Determine which tenant ID to use
    std::string final_tenant_id = {};
    if (!tenant_id_from_auth.empty()) {
        // Use tenant from JWT/token
        final_tenant_id = tenant_id_from_auth;
        
        // If request also specified tenant, they must match (prevent cross-tenant access)
        if (tenant_id_from_request && *tenant_id_from_request != tenant_id_from_auth) {
            http::response<http::string_body> res{http::status::forbidden, req.version()};
            res.set(http::field::content_type, "application/json");
            res.set(http::field::server, "THEMIS/0.1.0");
            res.keep_alive(req.keep_alive());
            nlohmann::json error_body = {
                {"error", "tenant_mismatch"},
                {"message", "Tenant ID in request does not match authenticated tenant"}
            };
            res.body() = error_body.dump();
            res.prepare_payload();
            return res;
        }
    } else if (tenant_id_from_request) {
        // Use tenant from request header/path
        final_tenant_id = *tenant_id_from_request;
    } else {
        // No tenant specified - FAIL CLOSED
        http::response<http::string_body> res{http::status::bad_request, req.version()};
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        nlohmann::json error_body = {
            {"error", "missing_tenant"},
            {"message", "Tenant ID must be provided via X-Tenant-ID header, path, or JWT claim"}
        };
        res.body() = error_body.dump();
        res.prepare_payload();
        return res;
    }
    
    // Verify tenant exists and is enabled
    auto tenant_config = tm.getTenant(final_tenant_id);
    if (!tenant_config || !tenant_config->enabled) {
        http::response<http::string_body> res{http::status::forbidden, req.version()};
        res.set(http::field::content_type, "application/json");
        res.set(http::field::server, "THEMIS/0.1.0");
        res.keep_alive(req.keep_alive());
        nlohmann::json error_body = {
            {"error", "invalid_tenant"},
            {"message", "Tenant not found or disabled"}
        };
        res.body() = error_body.dump();
        res.prepare_payload();
        return res;
    }
    
    // Set output context
    out_context.user_id = auth_result.user_id;
    out_context.tenant_id = final_tenant_id;
    out_context.groups = auth_result.groups;
    
    // Record request for tenant
    tm.recordRequest(final_tenant_id);
    
    // Authorization and tenant validation successful
    return std::nullopt;
}

/**
 * @brief Apply Governance Headers.
 * @param[in] req Input parameter.
 * @param[in,out] res Input/output parameter.
 * @details Calls: tolower(), std::string(), target(), find(), substr(), name_string(), beast::iequals(), to_lower().
 */
void ChangefeedApiHandler::applyGovernanceHeaders(
    const http::request<http::string_body>& req,
    http::response<http::string_body>& res
) {
    // Apply governance headers to changefeed events
    // This ensures compliance and audit requirements are met
    
    auto to_lower = [](std::string s) {
        for (auto& c : s) {
          c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    
    std::string path_only = std::string(req.target());
    auto qpos = path_only.find('?');
    if (qpos != std::string::npos) {
      path_only = path_only.substr(0, qpos);
    }
    
    // Read incoming governance hints from request headers
    std::string classification = ""; // offen | geheim | streng-geheim | vs-nfd
    std::string mode = "observe";    // observe (default) | enforce
    bool encrypt_logs = false;
    
    for (const auto& h : req) {
        auto name = h.name_string();
        if (beast::iequals(name, "X-Classification")) {
            classification = to_lower(std::string(h.value()));
        } else if (beast::iequals(name, "X-Governance-Mode")) {
            mode = to_lower(std::string(h.value()));
        } else if (beast::iequals(name, "X-Encrypt-Logs")) {
            std::string v = to_lower(std::string(h.value()));
            encrypt_logs = (v == "true" || v == "1" || v == "yes");
        }
    }
    
    // Resource-based default classification if none provided
    // Changefeeds typically contain sensitive data, default to vs-nfd for CDC
    if (classification.empty()) {
        if (path_only.rfind("/changefeed", 0) == 0) {
            classification = "vs-nfd"; // CDC data is sensitive by default
        } else {
            classification = "offen";
        }
    }
    
    // Normalize/validate known values
    if (classification != "offen" && classification != "geheim" && 
        classification != "streng-geheim" && classification != "vs-nfd") {
        // Unknown classification -> keep text but apply restrictive defaults
        // (no-op: classification value is preserved as-is)
    }
    if (mode != "observe" && mode != "enforce") {
      mode = "observe";
    }
    
    // Derive header values from classification level
    std::string content_enc = "optional";
    std::string export_perm = "allowed";
    std::string cache_perm = "disabled"; // CDC streams should not be cached
    std::string retention_days = "365";
    std::string redaction = "none";
    std::string cdc_encryption = "optional";
    std::string cdc_audit = "enabled"; // Always audit CDC access
    
    if (classification == "geheim") {
        cache_perm = "disabled";
        cdc_encryption = "recommended";
        retention_days = "730"; // 2 years for geheim
    } else if (classification == "streng-geheim") {
        content_enc = "required";
        export_perm = "forbidden";
        cache_perm = "disabled";
        redaction = "strict";
        retention_days = "1095"; // 3 years
        cdc_encryption = "required";
    } else if (classification == "vs-nfd") {
        content_enc = "required";
        retention_days = "730"; // 2 years
        cdc_encryption = "recommended";
    } else if (classification == "offen") {
        retention_days = "365"; // 1 year for public data
    }
    
    // Compose policy summary
    std::string policy_summary = "classification=" + classification + 
                                ";mode=" + mode + 
                                ";encrypt_logs=" + (encrypt_logs ? "true" : "false") + 
                                ";redaction=" + redaction;
    
    // Write governance headers
    res.set("X-Themis-Policy", policy_summary);
    res.set("X-Themis-Content-Enc", content_enc);
    res.set("X-Themis-Export", export_perm);
    res.set("X-Themis-Cache", cache_perm);
    res.set("X-Themis-Retention-Days", retention_days);
    
    // CDC-specific governance headers
    res.set("X-Themis-CDC-Encryption", cdc_encryption);
    res.set("X-Themis-CDC-Audit", cdc_audit);
    res.set("X-Themis-CDC-Classification", classification);
    
    // Add lineage tracking header
    res.set("X-Themis-CDC-Source", "ThemisDB");
    
    // Add timestamp for audit trail
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()
    ).count();
    res.set("X-Themis-CDC-Timestamp", std::to_string(ms));
    
    // Security headers for CDC endpoints
    res.set("X-Frame-Options", "DENY");
    res.set("X-Content-Type-Options", "nosniff");
    res.set("Referrer-Policy", "no-referrer");
    res.set("Content-Security-Policy", "default-src 'none'; frame-ancestors 'none'; base-uri 'none'");
    res.set("X-XSS-Protection", "0");
}

} // namespace server
} // namespace themis


