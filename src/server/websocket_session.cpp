/**
 * @file websocket_session.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.48
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#ifdef THEMIS_ENABLE_WEBSOCKET

#include "server/websocket_session.h"
#include "server/http_server.h"
#ifdef THEMIS_ENABLE_MCP
#include "server/mcp_server.h"
#endif
#include "cdc/changefeed.h"
#include "utils/logger.h"
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_generators.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <chrono>
#include <future>
#include <nlohmann/json.hpp>

namespace themis {
namespace server {

using json = nlohmann::json;

// WebSocketSession implementation

WebSocketSession::WebSocketSession(tcp::socket socket, HttpServer* server)
    : server_(server)
    , active_(false)
    , is_tls_(false)
    , writing_(false)
    , close_due_to_backpressure_(false)
    , cdc_subscribed_(false)
    , cdc_from_sequence_(0)
    , cdc_last_sent_sequence_(0)
{
    ws_plain_ = std::make_unique<websocket::stream<beast::tcp_stream>>(std::move(socket));
    
    // Generate unique session ID
    boost::uuids::uuid uuid = boost::uuids::random_generator()();
    session_id_ = boost::uuids::to_string(uuid);
    
    THEMIS_INFO("WebSocket session created (plain): {}", session_id_);
}

WebSocketSession::WebSocketSession(beast::ssl_stream<tcp::socket> stream, HttpServer* server)
    : server_(server)
    , active_(false)
    , is_tls_(true)
    , writing_(false)
    , close_due_to_backpressure_(false)
    , cdc_subscribed_(false)
    , cdc_from_sequence_(0)
    , cdc_last_sent_sequence_(0)
{
    ws_tls_ = std::make_unique<websocket::stream<beast::ssl_stream<tcp::socket>>>(std::move(stream));
    
    // Generate unique session ID
    boost::uuids::uuid uuid = boost::uuids::random_generator()();
    session_id_ = boost::uuids::to_string(uuid);
    
    THEMIS_INFO("WebSocket session created (TLS): {}", session_id_);
}

WebSocketSession::~WebSocketSession() {
    THEMIS_INFO("WebSocket session destroyed: {}", session_id_);
}

/**
 * @brief Run.
 * @param[in] req Input parameter.
 * @details Calls: get(), set_option(), websocket::stream_base::timeout::suggested(), websocket::stream_base::decorator(), set(), async_accept(), beast::bind_front_handler(), shared_from_this().
 */
void WebSocketSession::run(http::request<http::string_body> req) {
#ifdef THEMIS_ENABLE_MCP
    if (server_ && request_path_ == "/mcp/ws") {
        mcp_auth_request_ = std::make_unique<http::request<http::string_body>>(req);
        mcp_auth_request_->body().clear();
        const auto max_size = server_->config_.websocket_max_message_size;
        if (is_tls_) {
            ws_tls_->read_message_max(max_size);
        } else {
            ws_plain_->read_message_max(max_size);
        }
    }
#endif

    // Initialise the CdcWebSocketHandler for the /v2/cdc/stream endpoint so
    // that processMessage() can delegate named-subscription frames to it.
    if (request_path_ == "/v2/cdc/stream") {
        // Pass the ConsumerGroupManager (if available) so that group-protocol
        // subscriptions get durable offset tracking and partition filtering.
        cdc::ConsumerGroupManager* cgm =
            (server_ && server_->consumer_group_manager_)
                ? server_->consumer_group_manager_.get()
                : nullptr;
        cdc_stream_handler_ = std::make_unique<cdc::CdcWebSocketHandler>(
            cdc::CdcWebSocketHandler::kMaxPendingAck,
            cgm,
            cdc::CdcWebSocketHandler::makeIdentityScope(
                authenticated_tenant_id_, authenticated_user_id_));
    }

    // Set suggested timeout settings for the websocket
    if (is_tls_) {
        auto timeout = websocket::stream_base::timeout::suggested(beast::role_type::server);
#ifdef THEMIS_ENABLE_MCP
        if (request_path_ == "/mcp/ws") {
            timeout.handshake_timeout = std::chrono::seconds(5);
        }
#endif
        ws_tls_->set_option(timeout);
        ws_tls_->set_option(websocket::stream_base::decorator(
            [](websocket::response_type& res) {
                res.set(http::field::server, "ThemisDB WebSocket Server");
            }
        ));
        
        // Accept the WebSocket handshake
        ws_tls_->async_accept(
            req,
            beast::bind_front_handler(&WebSocketSession::onAccept, shared_from_this())
        );
    } else {
        auto timeout = websocket::stream_base::timeout::suggested(beast::role_type::server);
#ifdef THEMIS_ENABLE_MCP
        if (request_path_ == "/mcp/ws") {
            timeout.handshake_timeout = std::chrono::seconds(5);
        }
#endif
        ws_plain_->set_option(timeout);
        ws_plain_->set_option(websocket::stream_base::decorator(
            [](websocket::response_type& res) {
                res.set(http::field::server, "ThemisDB WebSocket Server");
            }
        ));
        
        // Accept the WebSocket handshake
        ws_plain_->async_accept(
            req,
            beast::bind_front_handler(&WebSocketSession::onAccept, shared_from_this())
        );
    }
}

/**
 * @brief On Accept.
 * @param[in] ec Input parameter.
 * @details Calls: THEMIS_ERROR(), message(), store(), THEMIS_INFO(), std::time(), send(), dump(), doRead().
 */
void WebSocketSession::onAccept(beast::error_code ec) {
    if (ec) {
        THEMIS_ERROR("WebSocket accept error ({}): {}", session_id_, ec.message());
        detachFromManager();
        return;
    }
    
    active_.store(true, std::memory_order_release);
    THEMIS_INFO("WebSocket connection accepted: {}", session_id_);
    
    if (request_path_ != "/mcp/ws") {
        json welcome = {
            {"type", "welcome"},
            {"session_id", session_id_},
            {"server", "ThemisDB"},
            {"protocol", "WebSocket"},
            {"timestamp", std::time(nullptr)}
        };
        send(welcome.dump());
    }
    
    // Start reading messages
    doRead();
}

/**
 * @brief Do Read.
 * @details Calls: async_read(), beast::bind_front_handler(), shared_from_this().
 */
void WebSocketSession::doRead() {
    if (is_tls_) {
        ws_tls_->async_read(
            buffer_,
            beast::bind_front_handler(&WebSocketSession::onRead, shared_from_this())
        );
    } else {
        ws_plain_->async_read(
            buffer_,
            beast::bind_front_handler(&WebSocketSession::onRead, shared_from_this())
        );
    }
}

/**
 * @brief On Read.
 * @param[in] ec Input parameter.
 * @param[in] bytes_transferred Input parameter.
 * @details Calls: boost::ignore_unused(), THEMIS_INFO(), store(), THEMIS_ERROR(), message(), got_binary(), data(), frame_data().
 */
void WebSocketSession::onRead(beast::error_code ec, std::size_t bytes_transferred) {
    boost::ignore_unused(bytes_transferred);
    
    if (ec == websocket::error::closed) {
        THEMIS_INFO("WebSocket connection closed by client: {}", session_id_);
        active_.store(false, std::memory_order_release);
        unsubscribeFromCDC();
        detachFromManager();
        return;
    }
    
    if (ec) {
        THEMIS_ERROR("WebSocket read error ({}): {}", session_id_, ec.message());
        active_.store(false, std::memory_order_release);
        unsubscribeFromCDC();
        detachFromManager();
        return;
    }
    
    // Determine whether the incoming frame is binary or text so that each
    // frame type is routed to the appropriate handler.
    const bool is_binary = is_tls_ ? ws_tls_->got_binary()
                                   : ws_plain_->got_binary();

    if (is_binary) {
        // Binary frame: collect the raw bytes and dispatch to the binary handler.
        const auto* raw = static_cast<const uint8_t*>(buffer_.data().data());
        std::vector<uint8_t> frame_data(raw, raw + buffer_.size() );
        buffer_.consume(buffer_.size());

        THEMIS_DEBUG("WebSocket binary frame received ({}): {} bytes",
                     session_id_,frame_data.size());
        processBinaryMessage(frame_data);
    } else {
        // Text frame: decode as UTF-8 string and dispatch to the JSON handler.
        std::string message = beast::buffers_to_string(buffer_.data());
        buffer_.consume(buffer_.size());

        THEMIS_DEBUG("WebSocket message received ({}): {}", session_id_, message);
        processMessage(message);
    }
    
    if (active_.load(std::memory_order_acquire)) {
        doRead();
    }
}

/**
 * @brief Process Message.
 * @param[in] message Input parameter.
 * @details Calls: json::parse(), handleFrame(), send(), dump(), contains(), value(), std::time(), THEMIS_INFO().
 */
void WebSocketSession::processMessage(const std::string& message) {
    try {
        // Parse JSON message
        auto msg = json::parse(message);

#ifdef THEMIS_ENABLE_MCP
        if (request_path_ == "/mcp/ws") {
            if (!server_ || !server_->mcp_server_ ||
                !server_->mcp_server_->isRunning()) {
                close();
                return;
            }
            HttpServer::AuthContext authenticated_identity;
            if (!mcp_auth_request_ || server_->authorizeMcpRequest(
                    *mcp_auth_request_, true, &authenticated_identity)) {
                THEMIS_WARN("MCP WebSocket access revoked for session {}", session_id_);
                if (msg.is_object() && msg.contains("id") &&
                    (msg["id"].is_string() || msg["id"].is_number_integer())) {
                    send(json{{"jsonrpc", "2.0"}, {"id", msg["id"]},
                              {"error", {{"code", -32001}, {"message", "Access denied"}}}}.dump());
                }
                return;
            }
            const json response = server_->mcp_server_->handleProtocolRequest(
                msg, authenticated_identity.user_id, authenticated_identity.tenant_id,
                authenticated_identity.groups,
                authenticated_identity.credential_revision_handle);
            if (!response.is_null()) {
                send(response.dump());
            }
            return;
        }
#endif

        // "/v2/cdc/stream" endpoint: delegate entirely to CdcWebSocketHandler
        // which handles the named-subscription protocol (subscribe/unsubscribe/ack).
        if (request_path_ == "/v2/cdc/stream" && cdc_stream_handler_) {
            const auto collection = cdc_stream_handler_->subscriptionCollection(msg);
            if (collection && !authorizeCDCCollection(*collection)) {
                rejectCDCSession();
                return;
            }
            auto responses = cdc_stream_handler_->handleFrame(msg);
            for (const auto& resp : responses) {
                send(resp.dump());
            }
            return;
        }

        // "/v2/changes" endpoint uses {"action":"subscribe","collection":"..."} frame format;
        // normalise to the generic {"type":"subscribe","channel":"..."} convention so the
        // rest of the handler remains path-agnostic.
        if (request_path_ == "/v2/changes") {
            if (msg.contains("action") && !msg.contains("type")) {
                msg["type"] = msg["action"];
            }
            if (msg.contains("collection") && !msg.contains("channel")) {
                msg["channel"] = "changefeed";
            }
        }

        std::string type = msg.value("type", "unknown");
        
        if (type == "ping") {
            // Respond with pong
            json response = {
                {"type", "pong"},
                {"timestamp", std::time(nullptr)}
            };
            send(response.dump());
        }
        else if (type == "subscribe") {
            // Handle subscription (e.g., to CDC feed)
            std::string channel = msg.value("channel", "");
            THEMIS_INFO("WebSocket subscribe request ({}) to channel: {}", session_id_, channel);
            
            if (channel == "cdc" || channel == "changefeed") {
                // Subscribe to CDC changefeed
                uint64_t from_seq = msg.value("from_sequence", 0);
                const auto collection = msg.value("collection", "");
                if (collection.empty() || msg.contains("key_prefix")) {
                    send(json{{"type", "error"},
                              {"message", "CDC subscribe requires one exact collection"}}.dump());
                    return;
                }
                if (!authorizeCDCCollection(collection)) {
                    rejectCDCSession();
                    return;
                }

                // Parse optional filter.type field (e.g. {"filter":{"type":"PUT"}})
                std::set<Changefeed::ChangeEventType> event_types = {};

                if (msg.contains("filter") && msg["filter"].is_object()) {
                    const auto& flt = msg["filter"];
                    if (flt.contains("type") && flt["type"].is_string()) {
                        const std::string& ft = flt["type"].get<std::string>();
                        if (ft == "PUT") {
                            event_types.insert(Changefeed::ChangeEventType::EVENT_PUT);
                        } else if (ft == "DELETE") {
                            event_types.insert(Changefeed::ChangeEventType::EVENT_DELETE);
                        } else if (ft == "TRANSACTION_COMMIT") {
                            event_types.insert(Changefeed::ChangeEventType::EVENT_TRANSACTION_COMMIT);
                        } else if (ft == "TRANSACTION_ROLLBACK") {
                            event_types.insert(Changefeed::ChangeEventType::EVENT_TRANSACTION_ROLLBACK);
                        }
                    }
                }

                subscribeToCDC(from_seq, collection, event_types);
                
                json response = {
                    {"type", "subscribed"},
                    {"channel", channel},
                    {"status", "ok"},
                    {"from_sequence", from_seq},
                    {"collection", collection}
                };
                send(response.dump());
            } else {
                json response = {
                    {"type", "subscribed"},
                    {"channel", channel},
                    {"status", "ok"}
                };
                send(response.dump());
            }
        }
        else if (type == "unsubscribe") {
            // Handle unsubscription
            std::string channel = msg.value("channel", "");
            THEMIS_INFO("WebSocket unsubscribe request ({}) from channel: {}", session_id_, channel);
            
            if (channel == "cdc" || channel == "changefeed") {
                const auto subscription = getCDCSubscription();
                if (!authorizeCDCCollection(subscription.collection)) {
                    rejectCDCSession();
                    return;
                }
                unsubscribeFromCDC();
            }
            
            json response = {
                {"type", "unsubscribed"},
                {"channel", channel},
                {"status", "ok"}
            };
            send(response.dump());
        }
        else if (type == "query") {
            // Dispatch to the server's query handler.
            // WebSocketSession is a friend of HttpServer, so we can access
            // the private query_api_ member directly.
            if (!server_ || !server_->query_api_) {
                json response = {
                    {"type", "query_response"},
                    {"status", "error"},
                    {"message", "Query engine not available"}
                };
                send(response.dump());
                return;
            }

            // Determine handler variant: "aql" key → AQL, otherwise regular query
            const bool is_aql = msg.contains("aql");

            // Build a synthetic HTTP POST request from the WebSocket message.
            // The body is the raw query JSON; strip out the "type" wrapper if present.
            json query_body = msg;
            query_body.erase("type");

            http::request<http::string_body> http_req{http::verb::post,
                                                       is_aql ? "/query/aql" : "/query", 11};
            http_req.set(http::field::content_type, "application/json");
            // Forward any Authorization header the WS client may have sent
            if (msg.contains("authorization"))
                http_req.set(http::field::authorization, msg["authorization"].get<std::string>());
            http_req.body() = query_body.dump();
            http_req.prepare_payload();

            try {
                http::response<http::string_body> http_resp =
                    is_aql ? server_->query_api_->handleQueryAql(http_req)
                           : server_->query_api_->handleQuery(http_req);

                const bool ok = (http_resp.result_int() >= 200 && http_resp.result_int() < 300);
                json ws_resp;
                try {
                    ws_resp = json::parse(http_resp.body());
                } catch (const json::parse_error&) {
                    ws_resp = {{"body", http_resp.body()}};
                }
                ws_resp["type"]        = "query_response";
                ws_resp["status"]      = ok ? "ok" : "error";
                ws_resp["http_status"] = http_resp.result_int();
                send(ws_resp.dump());
            } catch (const std::exception& e) {
                THEMIS_ERROR("WebSocket query error ({}): {}", session_id_, e.what());
                json response = {
                    {"type",    "query_response"},
                    {"status",  "error"},
                    {"message", e.what()}
                };
                send(response.dump());
            }
        }
        else {
            // Unknown message type
            THEMIS_WARN("WebSocket unknown message type ({}): {}", session_id_, type);
            
            json response = {
                {"type", "error"},
                {"message", "Unknown message type"},
                {"received_type", type}
            };
            send(response.dump());
        }
    }
    catch (const json::exception& e) {
        THEMIS_ERROR("WebSocket JSON parse error ({}): {}", session_id_, e.what());
#ifdef THEMIS_ENABLE_MCP
        if (request_path_ == "/mcp/ws") {
            send(json{
                {"jsonrpc", "2.0"},
                {"id", nullptr},
                {"error", {{"code", -32700}, {"message", "Parse error"}}}
            }.dump());
            return;
        }
#endif
        
        json response = {
            {"type", "error"},
            {"message", "Invalid JSON"},
            {"error", e.what()}
        };
        send(response.dump());
    }
}

/**
 * @brief Process Binary Message.
 * @param[in] data Input parameter.
 * @details Calls: THEMIS_WARN(), size(), send(), dump().
 */
void WebSocketSession::processBinaryMessage(const std::vector<uint8_t>& data) {
#ifdef THEMIS_ENABLE_MCP
    if (request_path_ == "/mcp/ws") {
        THEMIS_WARN("MCP WebSocket session {} received a binary frame; closing the custom transport",
                    session_id_);
        if (!active_.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
        auto self = shared_from_this();
        auto on_close = [self](beast::error_code ec) {
            if (ec) {
                THEMIS_WARN("MCP WebSocket close failed ({}): {}",
                            self->session_id_, ec.message());
            }
        };
        if (is_tls_) {
            ws_tls_->async_close(websocket::close_code::unknown_data, std::move(on_close));
        } else {
            ws_plain_->async_close(websocket::close_code::unknown_data, std::move(on_close));
        }
        return;
    }
#endif

    // The HTTP WebSocket endpoint (/v1/ws, /v2/changes, /v2/cdc/stream) uses a
    // text/JSON protocol.  Binary frames are not part of its contract.
    //
    // Clients that require binary wire-protocol frame transport should connect
    // to the dedicated wire-protocol WebSocket endpoint on port 8766 where
    // WireProtocolWebSocketSession handles the full binary frame dispatch.
    THEMIS_WARN("WebSocket session {} received unexpected binary frame ({} bytes); "
                "binary frames are not supported on this endpoint",
                session_id_,data.size());

    json response = {
        {"type",     "error"},
        {"status",   "unsupported"},
        {"message",  "Binary WebSocket frames are not supported on the HTTP API endpoint. "
                     "Connect to the wire-protocol WebSocket endpoint (port 8766) for "
                     "binary wire-protocol frame support."},
        {"bytes_received",data.size()}
    };
    send(response.dump());
}

/**
 * @brief Send.
 * @param[in] message Input parameter.
 * @details Calls: shared_from_this(), net::dispatch(), get_executor(), sendOnExecutor(), std::move().
 */
void WebSocketSession::send(const std::string& message) {
    if (!active_.load(std::memory_order_acquire)) {
        return;
    }

    auto self = shared_from_this();
    if (is_tls_) {
        net::dispatch(ws_tls_->get_executor(), [self, message]() mutable {
            self->sendOnExecutor(std::move(message));
        });
    } else {
        net::dispatch(ws_plain_->get_executor(), [self, message]() mutable {
            self->sendOnExecutor(std::move(message));
        });
    }
}

void WebSocketSession::sendCDC(const std::string& message,
                               const std::string& collection) {
    if (!active_.load(std::memory_order_acquire) ||
        !authorizeCDCCollection(collection)) {
        if (active_.load(std::memory_order_acquire)) {
            rejectCDCSession();
        }
        return;
    }
    auto self = shared_from_this();
    if (is_tls_) {
        net::dispatch(ws_tls_->get_executor(), [self, message, collection]() mutable {
            self->sendOnExecutor(std::move(message), std::move(collection));
        });
    } else {
        net::dispatch(ws_plain_->get_executor(), [self, message, collection]() mutable {
            self->sendOnExecutor(std::move(message), std::move(collection));
        });
    }
}

/**
 * @brief Send Binary.
 * @param[in] data Input parameter.
 * @details Calls: shared_from_this(), net::dispatch(), get_executor(), sendBinaryOnExecutor(), std::move().
 */
void WebSocketSession::sendBinary(const std::vector<uint8_t>& data) {
    if (!active_.load(std::memory_order_acquire)) {
        return;
    }
    auto self = shared_from_this();
    if (is_tls_) {
        net::dispatch(ws_tls_->get_executor(), [self, data]() mutable {
            self->sendBinaryOnExecutor(std::move(data));
        });
    } else {
        net::dispatch(ws_plain_->get_executor(), [self, data]() mutable {
            self->sendBinaryOnExecutor(std::move(data));
        });
    }
}

/**
 * @brief Send On Executor.
 * @param[in] message Input parameter.
 * @param[in] cdc_collection Exact collection for delayed CDC authorization; empty for control frames.
 * @details Calls: lock(), size(), THEMIS_WARN(), store(), push(), std::move(), startWriteLocked(), closeInternalErrorOnExecutor().
 */
void WebSocketSession::sendOnExecutor(std::string message,
                                      std::string cdc_collection) {
    if (!active_.load(std::memory_order_acquire)) {
        return;
    }
    bool close_now = false;
    bool authorization_failed = false;
    {
        std::lock_guard<std::mutex> lock(write_mutex_);

        // Back-pressure: close with code 1011 (Internal Error) when the outbound
        // queue is saturated to avoid unbounded memory growth.
        constexpr size_t kMaxQueueSize = 1000;
        if (write_queue_.size() >= kMaxQueueSize) {
            THEMIS_WARN("WebSocket session {} outbound queue full ({}), closing with 1011",
                        session_id_,write_queue_.size());
            active_.store(false, std::memory_order_release);
            // Signal the in-flight write (if any) to issue a 1011 close frame once
            // the current write drains.  The close frame will be sent via onWrite.
            close_due_to_backpressure_ = true;
            // If there is no in-flight write, onWrite will never run; close now.
            close_now = !writing_;
        } else {
            write_queue_.push({std::move(message), /*is_binary=*/false,
                               std::move(cdc_collection)});
            
            if (!writing_) {
                writing_ = true;
                authorization_failed = !startWriteLocked();
            }
        }
    }

    if (authorization_failed) {
        rejectCDCSession();
    } else if (close_now) {
        closeInternalErrorOnExecutor();
    }
}

/**
 * @brief Send Binary On Executor.
 * @param[in] data Input parameter.
 * @details Calls: lock(), size(), THEMIS_WARN(), store(), push(), std::string(), begin(), end().
 */
void WebSocketSession::sendBinaryOnExecutor(std::vector<uint8_t> data) {
    if (!active_.load(std::memory_order_acquire)) {
        return;
    }
    bool close_now = false;
    {
        std::lock_guard<std::mutex> lock(write_mutex_);
        
        // Back-pressure: same limit as send()
        if (write_queue_.size() >= kMaxQueueDepth) {
            THEMIS_WARN("WebSocket session {} binary queue depth {} >= {}: closing with 1011",
                        session_id_,write_queue_.size(), kMaxQueueDepth);
            active_.store(false, std::memory_order_release);
            close_due_to_backpressure_ = true;
            // If no write is active, force close immediately.
            close_now = !writing_;
        } else {
            // Store as binary entry so onWrite uses the correct frame type
            write_queue_.push({std::string(data.begin(), data.end()), /*is_binary=*/true});
            
            if (!writing_) {
                writing_ = true;
                startWriteLocked();
            }
        }
    }

    if (close_now) {
        closeInternalErrorOnExecutor();
    }
}

/**
 * @brief Start Write Locked.
 * @details Calls: empty(), front(), text(), async_write(), net::buffer(), beast::bind_front_handler(), shared_from_this().
 */
bool WebSocketSession::startWriteLocked() {
    if (write_queue_.empty()) {
        return true;
    }

    auto& front = write_queue_.front();
    if (!front.cdc_collection.empty() &&
        !authorizeCDCCollection(front.cdc_collection)) {
        writing_ = false;
        return false;
    }
    if (is_tls_) {
        ws_tls_->text(!front.is_binary);
        ws_tls_->async_write(
            net::buffer(front.data),
            beast::bind_front_handler(&WebSocketSession::onWrite, shared_from_this())
        );
    } else {
        ws_plain_->text(!front.is_binary);
        ws_plain_->async_write(
            net::buffer(front.data),
            beast::bind_front_handler(&WebSocketSession::onWrite, shared_from_this())
        );
    }
    return true;
}

/**
 * @brief Close Internal Error On Executor.
 * @details Calls: close(), lock().
 */
void WebSocketSession::closeInternalErrorOnExecutor() {
    beast::error_code close_ec;
    if (is_tls_) {
        ws_tls_->close(websocket::close_code::internal_error, close_ec);
    } else {
        ws_plain_->close(websocket::close_code::internal_error, close_ec);
    }

    std::lock_guard<std::mutex> lock(write_mutex_);
    close_due_to_backpressure_ = false;
}

/**
 * @brief On Write.
 * @param[in] ec Input parameter.
 * @param[in] bytes_transferred Input parameter.
 * @details Calls: boost::ignore_unused(), lock(), THEMIS_ERROR(), message(), store(), pop(), empty(), startWriteLocked().
 */
void WebSocketSession::onWrite(beast::error_code ec, std::size_t bytes_transferred) {
    boost::ignore_unused(bytes_transferred);
    
    bool authorization_failed = false;
    {
        std::lock_guard<std::mutex> lock(write_mutex_);

        if (ec) {
            THEMIS_ERROR("WebSocket write error ({}): {}", session_id_, ec.message());
            active_.store(false, std::memory_order_release);
            writing_ = false;
            unsubscribeFromCDC();
            detachFromManager();
            return;
        }

        write_queue_.pop();

        if (!write_queue_.empty()) {
            authorization_failed = !startWriteLocked();
        } else {
            writing_ = false;

            if (close_due_to_backpressure_) {
                close_due_to_backpressure_ = false;
                beast::error_code close_ec;
                if (is_tls_) {
                    ws_tls_->close(websocket::close_code::internal_error, close_ec);
                } else {
                    ws_plain_->close(websocket::close_code::internal_error, close_ec);
                }
                THEMIS_INFO("WebSocket session {} closed with 1011 after back-pressure",
                            session_id_);
            }
        }
    }
    if (authorization_failed) {
        rejectCDCSession();
    }
}

/**
 * @brief Close.
 * @details Calls: exchange(), unsubscribeFromCDC(), shared_from_this(), net::dispatch(), get_executor(), doClose().
 */
void WebSocketSession::close() {
    // Use exchange so only one caller wins and actually issues the close.
    // The atomic exchange ensures that concurrent calls (e.g. from
    // WebSocketManager::closeAll and the io_context read loop) are idempotent.
    if (!active_.exchange(false, std::memory_order_acq_rel)) {
        return;  // already inactive — nothing to do
    }

    unsubscribeFromCDC();

    // Dispatch doClose() onto the io_context executor that owns the stream.
    // Beast WebSocket streams are NOT thread-safe; calling close() from a
    // thread other than the executor thread (e.g. from the destructor thread
    // via WebSocketManager::closeAll) while an async_read is pending causes
    // undefined behaviour.  Dispatching ensures the close is serialised with
    // any pending async operations.
    auto self = shared_from_this();
    if (is_tls_) {
        net::dispatch(ws_tls_->get_executor(), [self]() { self->doClose(); });
    } else {
        net::dispatch(ws_plain_->get_executor(), [self]() { self->doClose(); });
    }
}

void WebSocketSession::closeAndWait() {
    close();
    auto completed = std::make_shared<std::promise<void>>();
    auto completed_future = completed->get_future();
    auto notify = [done = completed]() mutable {
        done->set_value();
    };
    if (is_tls_) {
        net::post(ws_tls_->get_executor(), std::move(notify));
    } else {
        net::post(ws_plain_->get_executor(), std::move(notify));
    }
    completed_future.wait();
}

/**
 * @brief Do Close.
 * @details Calls: close(), THEMIS_ERROR(), message(), THEMIS_INFO().
 */
void WebSocketSession::doClose() {
    beast::error_code ec;
    
    if (is_tls_) {
        ws_tls_->close(websocket::close_code::normal, ec);
    } else {
        ws_plain_->close(websocket::close_code::normal, ec);
    }
    
    if (ec) {
        THEMIS_ERROR("WebSocket close error ({}): {}", session_id_, ec.message());
    } else {
        THEMIS_INFO("WebSocket connection closed: {}", session_id_);
    }
    detachFromManager();
}

/**
 * @brief Subscribe To CDC.
 * @param[in] from_sequence Input parameter.
 * @param[in] key_prefix Input parameter.
 * @param[in] event_types Input parameter.
 * @details Calls: lock(), THEMIS_INFO(), size().
 */
void WebSocketSession::subscribeToCDC(uint64_t from_sequence, const std::string& collection,
                                      const std::set<Changefeed::ChangeEventType>& event_types) {
    std::lock_guard<std::mutex> lock(cdc_mutex_);
    cdc_subscribed_ = true;
    cdc_from_sequence_ = from_sequence;
    // Set last_sent to from_sequence - 1 so first poll gets events > from_sequence
    cdc_last_sent_sequence_ = (from_sequence > 0) ? (from_sequence - 1) : 0;
    cdc_collection_ = collection;
    cdc_event_types_ = event_types;
    
    THEMIS_INFO("WebSocket session {} subscribed to CDC (from_seq={}, last_sent={}, collection='{}', event_types={})",
                session_id_, from_sequence, cdc_last_sent_sequence_, collection,
                event_types.size());
}

/**
 * @brief Unsubscribe From CDC.
 * @details Calls: lock(), THEMIS_INFO().
 */
void WebSocketSession::unsubscribeFromCDC() {
    std::lock_guard<std::mutex> lock(cdc_mutex_);
    if (cdc_subscribed_) {
        cdc_subscribed_ = false;
        THEMIS_INFO("WebSocket session {} unsubscribed from CDC", session_id_);
    }
    if (cdc_stream_handler_) {
        cdc_stream_handler_->clearSubscriptions();
    }
}

/**
 * @brief Update CDCLast Sent Sequence.
 * @param[in] sequence Input parameter.
 * @details Calls: lock().
 */
void WebSocketSession::updateCDCLastSentSequence(uint64_t sequence) {
    std::lock_guard<std::mutex> lock(cdc_mutex_);
    cdc_last_sent_sequence_ = sequence;
}

WebSocketSession::CDCSubscription WebSocketSession::getCDCSubscription() const {
    /**
     * @brief Lock.
     * @param[in] cdc_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(cdc_mutex_);
    return CDCSubscription{
        cdc_from_sequence_,
        cdc_collection_,
        cdc_last_sent_sequence_,
        cdc_event_types_
    };
}

void WebSocketSession::setAuthenticatedIdentity(
    const std::string& authorization_header,
    const std::string& user_id,
    const std::string& tenant_id) {
    authorization_header_ = authorization_header;
    authenticated_user_id_ = user_id;
    authenticated_tenant_id_ = tenant_id;
}

bool WebSocketSession::authorizeCDCCollection(const std::string& collection) const {
    if (!server_ || !server_->auth_ || !server_->auth_->isEnabled() ||
        !server_->policy_engine_ || authorization_header_.empty() ||
        authenticated_user_id_.empty() || authenticated_tenant_id_.empty() ||
        collection.empty()) {
        return false;
    }
    if (authenticated_tenant_id_ != server_->getEntityTenantId()) {
        return false;
    }

    const auto credential =
        AuthMiddleware::extractAuthorizationCredential(authorization_header_);
    if (!credential) {
        return false;
    }
    const auto authorization = server_->auth_->authorizeCredential(
        credential->scheme, credential->value, "cdc:subscribe");
    if (!authorization.authorized ||
        authorization.user_id != authenticated_user_id_ ||
        authorization.tenant_id != authenticated_tenant_id_ ||
        authorization.tenant_id != server_->getEntityTenantId()) {
        return false;
    }

    const auto grant = server_->policy_engine_->authorizeTenantCollection(
        authenticated_user_id_, authenticated_tenant_id_, collection, "read");
    if (!grant.allowed || !grant.grant) {
        return false;
    }
    const auto canonical = PolicyEngine::canonicalTenantCollectionResource(
        authenticated_tenant_id_, collection);
    return canonical && grant.grant->resource == *canonical;
}

bool WebSocketSession::authorizeCDCDataDelivery() const {
    if (!isActive()) {
        return false;
    }
    if (cdc_stream_handler_) {
        const auto collections = cdc_stream_handler_->subscriptionCollections();
        if (collections.empty()) {
            return false;
        }
        for (const auto& collection : collections) {
            if (!authorizeCDCCollection(collection)) {
                return false;
            }
        }
        return true;
    }

    std::lock_guard<std::mutex> lock(cdc_mutex_);
    return cdc_subscribed_ && authorizeCDCCollection(cdc_collection_);
}

void WebSocketSession::rejectCDCSession() {
    THEMIS_WARN("CDC WebSocket authorization revoked for session {}", session_id_);
    {
        std::lock_guard<std::mutex> lock(write_mutex_);
        if (writing_ && !write_queue_.empty()) {
            WriteEntry in_flight = std::move(write_queue_.front());
            write_queue_ = {};
            write_queue_.push(std::move(in_flight));
        } else {
            write_queue_ = {};
        }
        close_due_to_backpressure_ = false;
    }
    unsubscribeFromCDC();
    detachFromManager();
    if (!active_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    auto self = shared_from_this();
    if (is_tls_) {
        net::dispatch(ws_tls_->get_executor(),
                      [self]() { self->abortTransportOnExecutor(); });
    } else {
        net::dispatch(ws_plain_->get_executor(),
                      [self]() { self->abortTransportOnExecutor(); });
    }
}

void WebSocketSession::abortTransportOnExecutor() {
    beast::error_code ignored;
    if (is_tls_) {
        auto& socket = beast::get_lowest_layer(*ws_tls_);
        socket.cancel(ignored);
        socket.close(ignored);
    } else {
        auto& stream = beast::get_lowest_layer(*ws_plain_);
        stream.cancel();
        stream.close();
    }
    detachFromManager();
}

bool WebSocketSession::isSubscribedToCDC() const {
    {
        std::lock_guard<std::mutex> lock(cdc_mutex_);
        if (cdc_subscribed_) {
            return true;
        }
    }
    return cdc_stream_handler_ && cdc_stream_handler_->hasSubscriptions();
}

void WebSocketSession::detachFromManager() {
    if (server_ && server_->websocket_manager_) {
        server_->websocket_manager_->removeSession(session_id_);
    }
}

// WebSocketManager implementation

WebSocketManager::WebSocketManager(Changefeed* changefeed, uint32_t cdc_poll_interval_ms)
    : changefeed_(changefeed)
    , cdc_polling_active_(false)
    , cdc_poll_interval_ms_(cdc_poll_interval_ms)
{
    THEMIS_INFO("WebSocketManager created with CDC support: {}, poll_interval={}ms", 
                changefeed != nullptr, cdc_poll_interval_ms);
}

WebSocketManager::~WebSocketManager() {
    stopCDCPolling();
    closeAll();
}

/**
 * @brief Start CDCPolling.
 * @param[in,out] ioc Input/output parameter.
 * @param[in] interval_ms Input parameter.
 * @details Calls: THEMIS_WARN(), load(), THEMIS_INFO(), pollCDCEvents().
 */
void WebSocketManager::startCDCPolling(net::io_context& ioc, uint32_t interval_ms) {
    if (!changefeed_) {
        THEMIS_WARN("Cannot start CDC polling: no changefeed configured");
        return;
    }
    
    if (cdc_polling_active_.load()) {
        THEMIS_WARN("CDC polling already active");
        return;
    }
    
    cdc_poll_interval_ms_ = interval_ms;
    cdc_polling_active_ = true;
    cdc_poll_timer_ = std::make_unique<net::steady_timer>(ioc);
    
    THEMIS_INFO("Starting CDC polling for WebSocket (interval={}ms)", interval_ms);
    pollCDCEvents();
}

/**
 * @brief Stop CDCPolling.
 * @details Calls: load(), cancel(), reset(), THEMIS_INFO().
 */
void WebSocketManager::stopCDCPolling() {
    if (cdc_polling_active_.load()) {
        cdc_polling_active_ = false;
        if (cdc_poll_timer_) {
            cdc_poll_timer_->cancel();
            cdc_poll_timer_.reset();
        }
        THEMIS_INFO("CDC polling stopped for WebSocket");
    }
}

/**
 * @brief Poll CDCEvents.
 * @details Calls: load(), getCDCSubscribedSessions(), empty(), isActive(), getCdcStreamHandler(), hasSubscriptions(), pollEvents(), send().
 */
void WebSocketManager::pollCDCEvents() {
    if (!cdc_polling_active_.load() || !cdc_poll_timer_) {
        return;
    }
    
    // Get all CDC-subscribed sessions
    auto cdc_sessions = getCDCSubscribedSessions();
    
    if (!cdc_sessions.empty()) {
        // Poll changefeed for each subscribed session
        for (auto& session : cdc_sessions) {
            if (!session->isActive()) {
                continue;
            }

            // /v2/cdc/stream sessions: delegate to CdcWebSocketHandler which
            // tracks named subscriptions and implements at-least-once delivery.
            if (auto* handler = session->getCdcStreamHandler()) {
                if (!handler->hasSubscriptions()) {
                  continue;
                }
                if (!session->authorizeCDCDataDelivery()) {
                    session->rejectCDCSession();
                    continue;
                }
                try {
                    auto frames = handler->pollEvents(*changefeed_);
                    bool authorized = session->isActive();
                    for (const auto& frame : frames) {
                        const std::string collection = frame.value("collection", "");
                        if (!session->authorizeCDCCollection(collection)) {
                            session->rejectCDCSession();
                            authorized = false;
                            break;
                        }
                        session->sendCDC(frame.dump(),
                                          frame.value("collection", ""));
                    }
                    std::vector<json> redeliveries;
                    if (authorized) {
                        redeliveries = handler->checkRedelivery();
                        for (const auto& frame : redeliveries) {
                            if (!session->authorizeCDCCollection(
                                    frame.value("collection", ""))) {
                                session->rejectCDCSession();
                                authorized = false;
                                break;
                            }
                            session->sendCDC(frame.dump(),
                                              frame.value("collection", ""));
                        }
                    }
                    if (authorized && (!frames.empty() || !redeliveries.empty())) {
                        THEMIS_DEBUG("Sent {} new + {} redelivered CDC events via "
                                     "CdcWebSocketHandler to session {}",
                                     frames.size(),redeliveries.size(),
                                     session->getSessionId());
                    }
                } catch (const std::exception& e) {
                    THEMIS_ERROR("Error polling CDC stream handler for session {}: {}",
                                 session->getSessionId(), e.what());
                }
                continue;
            }

            // Legacy /v2/changes polling path.
            auto sub = session->getCDCSubscription();
            if (!session->authorizeCDCDataDelivery()) {
                session->rejectCDCSession();
                continue;
            }
            
            // Get new events since last sent sequence (use last_sent + 1 to avoid re-sending)
            Changefeed::ListOptions options;
            options.from_sequence = sub.last_sent_sequence;  // ListOptions already excludes from_sequence
            options.limit = 100;
            options.long_poll_ms = 0; // No blocking
            options.key_prefix = sub.collection + ":";
            // Apply per-subscription event-type filter if set
            if (!sub.event_types.empty()) {
                options.event_types = sub.event_types;
            }
            
            try {
                auto events = changefeed_->listEvents(options);
                
                // Reuse JSON object for better performance
                json cdc_message;
                cdc_message["type"] = "cdc_event";
                
                for (const auto& event : events) {
                    if (!session->authorizeCDCCollection(sub.collection)) {
                        session->rejectCDCSession();
                        break;
                    }
                    cdc_message["sequence"] = event.sequence;
                    cdc_message["event_type"] = static_cast<int>(event.type);
                    cdc_message["key"] = event.key;
                    cdc_message["timestamp_ms"] = event.timestamp_ms;
                    
                    if (event.value.has_value()) {
                        cdc_message["value"] = event.value.value();
                    } else {
                        cdc_message.erase("value");
                    }
                    
                    if (!event.metadata.empty()) {
                        cdc_message["metadata"] = event.metadata;
                    } else {
                        cdc_message.erase("metadata");
                    }
                    
                    session->sendCDC(cdc_message.dump(), sub.collection);
                }
                
                // Always update last sent sequence after polling (even if empty)
                if (!events.empty()) {
                    session->updateCDCLastSentSequence(events.back().sequence);
                    
                    THEMIS_DEBUG("Sent {} CDC events to WebSocket session {}", 
                                events.size(), session->getSessionId());
                }
            } catch (const std::exception& e) {
                THEMIS_ERROR("Error polling CDC for WebSocket session {}: {}", 
                            session->getSessionId(), e.what());
            }
        }
    }
    
    // Schedule next poll
    cdc_poll_timer_->expires_after(std::chrono::milliseconds(cdc_poll_interval_ms_));
    cdc_poll_timer_->async_wait([this](beast::error_code ec) {
        if (!ec && cdc_polling_active_.load()) {
            pollCDCEvents();
        }
    });
}

std::vector<std::shared_ptr<WebSocketSession>> WebSocketManager::getCDCSubscribedSessions() const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    std::vector<std::shared_ptr<WebSocketSession>> cdc_sessions;
    for (const auto& [id, session] : sessions_) {
        if (session->isActive() && session->isSubscribedToCDC()) {
            cdc_sessions.push_back(session);
        }
    }
    return cdc_sessions;
}

/**
 * @brief Add Session.
 * @param[in] session Input parameter.
 * @details Calls: lock(), getSessionId(), THEMIS_INFO(), size().
 */
void WebSocketManager::addSession(std::shared_ptr<WebSocketSession> session) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    sessions_[session->getSessionId()] = session;
    THEMIS_INFO("WebSocket session added to manager: {} (total: {})", 
                session->getSessionId(),sessions_.size());
}

/**
 * @brief Remove Session.
 * @param[in] session_id Identifier of the session.
 * @details Calls: lock(), erase(), THEMIS_INFO(), size().
 */
void WebSocketManager::removeSession(const std::string& session_id) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    sessions_.erase(session_id);
    THEMIS_INFO("WebSocket session removed from manager: {} (remaining: {})", 
                session_id,sessions_.size());
}

/**
 * @brief Broadcast.
 * @param[in] message Input parameter.
 * @details Calls: lock(), THEMIS_DEBUG(), size(), isActive(), send().
 */
void WebSocketManager::broadcast(const std::string& message) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    THEMIS_DEBUG("Broadcasting WebSocket message to {} sessions",sessions_.size());
    
    for (auto& [id, session] : sessions_) {
        if (session->isActive()) {
            session->send(message);
        }
    }
}

/**
 * @brief Send To Session.
 * @param[in] session_id Identifier of the session.
 * @param[in] message Input parameter.
 * @details Calls: lock(), find(), end(), isActive(), send(), THEMIS_WARN().
 */
void WebSocketManager::sendToSession(const std::string& session_id, const std::string& message) {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    auto it = sessions_.find(session_id);
    if (it != sessions_.end() && it->second->isActive()) {
        it->second->send(message);
    } else {
        THEMIS_WARN("WebSocket session not found or inactive: {}", session_id);
    }
}

size_t WebSocketManager::getActiveSessionCount() const {
    /**
     * @brief Lock.
     * @param[in] sessions_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    
    size_t count = 0;
    for (const auto& [id, session] : sessions_) {
        if (session->isActive()) {
            count++;
        }
    }
    return count;
}

/**
 * @brief Close All.
 * @details Calls: lock(), THEMIS_INFO(), size(), isActive(), close(), clear().
 */
void WebSocketManager::closeAll() {
    std::vector<std::shared_ptr<WebSocketSession>> sessions;
    {
        std::lock_guard<std::mutex> lock(sessions_mutex_);
        THEMIS_INFO("Closing all WebSocket sessions ({} total)", sessions_.size());
        sessions.reserve(sessions_.size());
        for (auto& [id, session] : sessions_) {
            sessions.push_back(std::move(session));
        }
        sessions_.clear();
    }
    for (const auto& session : sessions) {
        session->closeAndWait();
    }
}

} // namespace server
} // namespace themis

#endif // THEMIS_ENABLE_WEBSOCKET
