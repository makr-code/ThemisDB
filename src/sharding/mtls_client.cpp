/**
 * @file mtls_client.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/mtls_client.h"
#include "sharding/mtls_connection_pool.h"
#include "sharding/pki_shard_certificate.h"
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <iostream>
#include <thread>

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;

namespace themis::sharding {

// PIMPL implementation to hide Boost details
struct MTLSClient::Impl {
    net::io_context ioc;
    ssl::context ssl_ctx{ssl::context::tlsv13_client};
    
    Impl() = default;
};

MTLSClient::MTLSClient(const Config& config)
    : config_(config), impl_(std::make_unique<Impl>()) {
    ssl_context_ready_ = initSSLContext();
    
    // Initialize connection pool manager if enabled
    if (ssl_context_ready_ && config_.use_connection_pool) {
        MTLSConnectionPoolManager::Config pool_config;
        pool_config.endpoint_config.min_connections = config_.pool_min_connections;
        pool_config.endpoint_config.max_connections = config_.pool_max_connections;
        pool_config.endpoint_config.connection_ttl = std::chrono::seconds(config_.pool_connection_ttl_s);
        pool_config.endpoint_config.idle_timeout = std::chrono::seconds(config_.pool_idle_timeout_s);
        
        pool_manager_ = std::make_shared<MTLSConnectionPoolManager>(pool_config);
    }
}

MTLSClient::~MTLSClient() = default;

/**
 * @brief Init SSLContext.
 * @return True when the operation succeeds.
 * @details Calls: set_options(), use_certificate_chain_file(), empty(), set_password_callback(), use_private_key_file(), load_verify_file(), set_verify_mode(), what().
 */
bool MTLSClient::initSSLContext() {
    try {
        // Set TLS version
        if (config_.tls_version == "TLSv1.2") {
            impl_->ssl_ctx.set_options(
                ssl::context::default_workarounds |
                ssl::context::no_sslv2 |
                ssl::context::no_sslv3 |
                ssl::context::no_tlsv1 |
                ssl::context::no_tlsv1_1
            );
        } else {
            // TLS 1.3 (default)
            impl_->ssl_ctx.set_options(
                ssl::context::default_workarounds |
                ssl::context::no_sslv2 |
                ssl::context::no_sslv3 |
                ssl::context::no_tlsv1 |
                ssl::context::no_tlsv1_1 |
                ssl::context::no_tlsv1_2
            );
        }
        
        // Load client certificate
        impl_->ssl_ctx.use_certificate_chain_file(config_.cert_path);
        
        // Load private key
        if (!config_.key_passphrase.empty()) {
            impl_->ssl_ctx.set_password_callback(
                [this](std::size_t, ssl::context::password_purpose) {
                    return config_.key_passphrase;
                }
            );
        }
        impl_->ssl_ctx.use_private_key_file(config_.key_path, ssl::context::pem);
        
        // Load Root CA certificate for verification
        impl_->ssl_ctx.load_verify_file(config_.ca_cert_path);
        
        // Enable peer verification
        if (config_.verify_peer) {
            impl_->ssl_ctx.set_verify_mode(ssl::verify_peer | ssl::verify_fail_if_no_peer_cert);
        }
        
        return true;
    } catch (const std::exception& e) {
        std::cerr << "MTLSClient: Failed to initialize SSL context: " << e.what() << std::endl;
        return false;
    }
}

/**
 * @brief Get.
 * @param[in] endpoint Input parameter.
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Calls: request().
 */
MTLSClient::Response MTLSClient::get(const std::string& endpoint, const std::string& path) {
    return request("GET", endpoint, path);
}

MTLSClient::Response MTLSClient::get(
    const std::string& endpoint,
    const std::string& path,
    const std::string& authorization_header) {
    return request(
        "GET", endpoint, path, std::nullopt, authorization_header);
}

/**
 * @brief Post.
 * @param[in] endpoint Input parameter.
 * @param[in] path Input parameter.
 * @param[in] body Input parameter.
 * @return Return value.
 * @details Calls: request().
 */
MTLSClient::Response MTLSClient::post(const std::string& endpoint,
                                      const std::string& path,
                                      const nlohmann::json& body) {
    return request("POST", endpoint, path, std::optional<nlohmann::json>(body));
}

/**
 * @brief Post.
 * @param[in] endpoint Input parameter.
 * @param[in] path Input parameter.
 * @param[in] body Input parameter.
 * @param[in] authorization_header Input parameter.
 * @return Return value.
 * @details Calls: request().
 */
MTLSClient::Response MTLSClient::post(const std::string& endpoint,
                                      const std::string& path,
                                      const nlohmann::json& body,
                                      const std::string& authorization_header) {
    return request("POST", endpoint, path, std::optional<nlohmann::json>(body),
                   authorization_header);
}

/**
 * @brief Put.
 * @param[in] endpoint Input parameter.
 * @param[in] path Input parameter.
 * @param[in] body Input parameter.
 * @return Return value.
 * @details Calls: request().
 */
MTLSClient::Response MTLSClient::put(const std::string& endpoint,
                                     const std::string& path,
                                     const nlohmann::json& body) {
    return request("PUT", endpoint, path, std::optional<nlohmann::json>(body));
}

/**
 * @brief Del.
 * @param[in] endpoint Input parameter.
 * @param[in] path Input parameter.
 * @return Return value.
 * @details Calls: request().
 */
MTLSClient::Response MTLSClient::del(const std::string& endpoint, const std::string& path) {
    return request("DELETE", endpoint, path);
}

/**
 * @brief Request.
 * @param[in] method Input parameter.
 * @param[in] endpoint Input parameter.
 * @param[in] path Input parameter.
 * @param[in] body Input parameter.
 * @param[in] authorization_header Input parameter.
 * @return Return value.
 * @throws beast::system_error if an error occurs.
 * @details Calls: parseEndpoint(), resolver(), resolve(), stream(), SSL_set_tlsext_host_name(), native_handle(), c_str(), beast::error_code().
 */
MTLSClient::Response MTLSClient::request(const std::string& method,
                                        const std::string& endpoint,
                                        const std::string& path,
                                        const std::optional<nlohmann::json>& body,
                                        const std::string& authorization_header) {
    Response response;
    response.success = false;
    
    uint32_t retry_count = 0;
    uint32_t retry_delay = config_.retry_delay_ms;
    
    while (retry_count <= config_.max_retries) {
        try {
            // Parse endpoint (e.g., "https://shard-001.dc1:8080" -> "shard-001.dc1", "8080")
            auto [host, port] = parseEndpoint(endpoint);
            
            // Resolve hostname
            tcp::resolver resolver(impl_->ioc);
            auto const results = resolver.resolve(host, port);
            
            // Create SSL stream
            beast::ssl_stream<beast::tcp_stream> stream(impl_->ioc, impl_->ssl_ctx);

            if (config_.verify_hostname) {
                stream.set_verify_callback(ssl::host_name_verification(host));
            }
            
            // Set SNI (Server Name Indication)
            if (!SSL_set_tlsext_host_name(stream.native_handle(), host.c_str())) {
                throw beast::system_error(
                    beast::error_code(static_cast<int>(::ERR_get_error()),
                                     net::error::get_ssl_category()),
                    "Failed to set SNI"
                );
            }
            
            // Connect with timeout
            beast::get_lowest_layer(stream).expires_after(
                std::chrono::milliseconds(config_.connect_timeout_ms)
            );
            beast::get_lowest_layer(stream).connect(results);
            
            // Perform SSL handshake
            stream.handshake(ssl::stream_base::client);
            
            // Verify peer certificate
            // Note: In production, we would extract and validate shard certificate here
            // using PKIShardCertificate::parseCertificatePEM and verify against expected shard_id
            
            // Build HTTP request
            http::request<http::string_body> req;
            if (method == "GET") {
                req.method(http::verb::get);
            } else if (method == "POST") {
                req.method(http::verb::post);
            } else if (method == "PUT") {
                req.method(http::verb::put);
            } else if (method == "DELETE") {
                req.method(http::verb::delete_);
            }
            
            req.target(path);
            req.version(11); // HTTP/1.1
            req.set(http::field::host, host);
            req.set(http::field::user_agent, "ThemisDB-MTLSClient/1.0");
            req.set(http::field::accept, "application/json");
            
            // Add Authorization header when provided (e.g. for service-to-service JWT)
            if (!authorization_header.empty()) {
                req.set(http::field::authorization, authorization_header);
            }
            
            // Add body for POST/PUT
            if (body && (method == "POST" || method == "PUT")) {
                std::string body_str = body->dump();
                req.body() = body_str;
                req.set(http::field::content_type, "application/json");
                req.set(http::field::content_length, std::to_string(body_str.size()));
            }
            req.prepare_payload();
            
            // Send request with timeout
            beast::get_lowest_layer(stream).expires_after(
                std::chrono::milliseconds(config_.request_timeout_ms)
            );
            http::write(stream, req);
            
            // Receive response
            beast::flat_buffer buffer;
            http::response<http::string_body> res;
            http::read(stream, buffer, res);
            
            // Populate response
            response.status_code = res.result_int();
            response.status_message = std::string(res.reason());
            response.raw_body = res.body();
            response.success = (response.status_code >= 200 && response.status_code < 300);
            
            // Parse JSON body if content-type is application/json
            if (res[http::field::content_type] == "application/json" && !response.raw_body.empty()) {
                try {
                    response.body = nlohmann::json::parse(response.raw_body);
                } catch (const nlohmann::json::exception& e) {
                    response.error = std::string("JSON parse error: ") + e.what();
                }
            }
            
            // Graceful shutdown
            beast::error_code ec;
            stream.shutdown(ec);
            // Ignore "stream truncated" error on shutdown
            if (ec && ec != beast::errc::not_connected) {
                // Log but don't fail the request
            }
            
            return response;
            
        } catch (const beast::system_error& e) {
            response.error = std::string("Network error: ") + e.what();
            
            // Retry logic
            if (retry_count < config_.max_retries) {
                retry_count++;
                std::this_thread::sleep_for(std::chrono::milliseconds(retry_delay));
                retry_delay *= 2; // Exponential backoff
                continue;
            }
            
            response.status_code = 0;
            return response;
            
        } catch (const std::exception& e) {
            response.error = std::string("Exception: ") + e.what();
            response.status_code = 0;
            return response;
        }
    }
    
    response.error = "Max retries exceeded";
    response.status_code = 0;
    return response;
}

// ---------------------------------------------------------------------------
// Cancellable asynchronous transport
// ---------------------------------------------------------------------------
namespace {

constexpr std::chrono::milliseconds kCancelPollInterval{10};
constexpr std::chrono::milliseconds kShutdownBudget{1000};

enum class AbortCause { None, Cancelled, DeadlineExceeded, StageTimeout };

/**
 * One HTTPS exchange as a chain of async operations on a caller-owned
 * io_context. All state is touched only from handlers running inside
 * io_context::run() on the calling thread, so no locking is needed. A poll
 * timer evaluates the RequestContext and the stage deadline and aborts the
 * pending operation; run() returns once every handler has completed.
 */
class CancellableExchange : public std::enable_shared_from_this<CancellableExchange> {
public:
    CancellableExchange(net::io_context& ioc, ssl::context& ssl_ctx,
                        const themis::query::RequestContext& ctx,
                        std::chrono::milliseconds connect_timeout,
                        std::chrono::milliseconds request_timeout,
                        bool verify_hostname)
        : resolver_(ioc), stream_(ioc, ssl_ctx), poll_(ioc), ctx_(ctx),
          connect_timeout_(connect_timeout), request_timeout_(request_timeout),
          verify_hostname_(verify_hostname) {}

    void start(const std::string& host, const std::string& port,
               http::request<http::string_body> req) {
        req_ = std::move(req);
        if (verify_hostname_) {
            stream_.set_verify_callback(ssl::host_name_verification(host));
        }
        if (!SSL_set_tlsext_host_name(stream_.native_handle(), host.c_str())) {
            ec_ = beast::error_code(static_cast<int>(::ERR_get_error()),
                                    net::error::get_ssl_category());
            stage_ = "sni";
            finished_ = true;
            return;
        }
        beginStage("resolve", connect_timeout_);
        resolver_.async_resolve(host, port,
            beast::bind_front_handler(&CancellableExchange::onResolve, shared_from_this()));
        armPoll();
    }

    bool responseReady() const { return response_ready_; }
    AbortCause cause() const { return cause_; }
    const beast::error_code& ec() const { return ec_; }
    const std::string& stage() const { return stage_; }
    http::response<http::string_body>& response() { return res_; }

private:
    void beginStage(const char* name, std::chrono::milliseconds budget) {
        stage_ = name;
        stage_deadline_ = themis::query::RequestContext::Clock::now() + budget;
    }

    void armPoll() {
        poll_.expires_after(kCancelPollInterval);
        poll_.async_wait([self = shared_from_this()](beast::error_code ec) {
            self->onPoll(ec);
        });
    }

    void onPoll(beast::error_code ec) {
        if (ec || finished_) {
            return;
        }
        if (!response_ready_) {
            switch (ctx_.stopReason()) {
                case themis::query::StopReason::Cancelled:
                    cause_ = AbortCause::Cancelled;
                    break;
                case themis::query::StopReason::DeadlineExceeded:
                    cause_ = AbortCause::DeadlineExceeded;
                    break;
                case themis::query::StopReason::None:
                    break;
            }
            if (cause_ == AbortCause::None &&
                themis::query::RequestContext::Clock::now() >= stage_deadline_) {
                cause_ = AbortCause::StageTimeout;
            }
            if (cause_ != AbortCause::None) {
                abortPending();
                return;  // pending handlers complete with operation_aborted
            }
        } else if (themis::query::RequestContext::Clock::now() >= stage_deadline_) {
            abortPending();  // graceful TLS shutdown budget exhausted
            return;
        }
        armPoll();
    }

    void abortPending() {
        resolver_.cancel();
        beast::get_lowest_layer(stream_).close();
    }

    void finish() {
        finished_ = true;
        poll_.cancel();
    }

    void fail(beast::error_code ec) {
        if (!ec_) {
            ec_ = ec;
        }
        finish();
    }

    void onResolve(beast::error_code ec, tcp::resolver::results_type results) {
        if (ec) return fail(ec);
        beginStage("connect", connect_timeout_);
        beast::get_lowest_layer(stream_).async_connect(results,
            beast::bind_front_handler(&CancellableExchange::onConnect, shared_from_this()));
    }

    void onConnect(beast::error_code ec, tcp::resolver::results_type::endpoint_type) {
        if (ec) return fail(ec);
        beginStage("handshake", connect_timeout_);
        stream_.async_handshake(ssl::stream_base::client,
            beast::bind_front_handler(&CancellableExchange::onHandshake, shared_from_this()));
    }

    void onHandshake(beast::error_code ec) {
        if (ec) return fail(ec);
        beginStage("write", request_timeout_);
        http::async_write(stream_, req_,
            beast::bind_front_handler(&CancellableExchange::onWrite, shared_from_this()));
    }

    void onWrite(beast::error_code ec, std::size_t) {
        if (ec) return fail(ec);
        beginStage("read", request_timeout_);
        http::async_read(stream_, buffer_, res_,
            beast::bind_front_handler(&CancellableExchange::onRead, shared_from_this()));
    }

    void onRead(beast::error_code ec, std::size_t) {
        if (ec) return fail(ec);
        response_ready_ = true;  // response is complete; later aborts are irrelevant
        beginStage("shutdown", kShutdownBudget);
        stream_.async_shutdown([self = shared_from_this()](beast::error_code) {
            self->finish();  // truncation/abort on shutdown is ignored
        });
    }

    tcp::resolver resolver_;
    beast::ssl_stream<beast::tcp_stream> stream_;
    net::steady_timer poll_;
    themis::query::RequestContext ctx_;
    std::chrono::milliseconds connect_timeout_;
    std::chrono::milliseconds request_timeout_;
    bool verify_hostname_;
    http::request<http::string_body> req_;
    beast::flat_buffer buffer_;
    http::response<http::string_body> res_;
    std::chrono::steady_clock::time_point stage_deadline_{};
    std::string stage_;
    beast::error_code ec_;
    AbortCause cause_ = AbortCause::None;
    bool response_ready_ = false;
    bool finished_ = false;
};

/// Sleep up to @p delay in short slices; returns false if ctx stopped first.
bool sleepUnlessStopped(std::chrono::milliseconds delay,
                        const themis::query::RequestContext& ctx) {
    const auto until = std::chrono::steady_clock::now() + delay;
    while (std::chrono::steady_clock::now() < until) {
        if (ctx.shouldStop()) {
            return false;
        }
        std::this_thread::sleep_for(kCancelPollInterval);
    }
    return !ctx.shouldStop();
}

} // namespace

MTLSClient::Response MTLSClient::get(const std::string& endpoint,
                                     const std::string& path,
                                     const themis::query::RequestContext& ctx) {
    return requestWithContext("GET", endpoint, path, std::nullopt, {}, ctx);
}

MTLSClient::Response MTLSClient::post(const std::string& endpoint,
                                      const std::string& path,
                                      const nlohmann::json& body,
                                      const themis::query::RequestContext& ctx) {
    return requestWithContext("POST", endpoint, path,
                              std::optional<nlohmann::json>(body), {}, ctx);
}

MTLSClient::Response MTLSClient::post(const std::string& endpoint,
                                      const std::string& path,
                                      const nlohmann::json& body,
                                      const std::string& authorization_header,
                                      const themis::query::RequestContext& ctx) {
    return requestWithContext("POST", endpoint, path,
                              std::optional<nlohmann::json>(body),
                              authorization_header, ctx);
}

MTLSClient::Response MTLSClient::put(const std::string& endpoint,
                                     const std::string& path,
                                     const nlohmann::json& body,
                                     const themis::query::RequestContext& ctx) {
    return requestWithContext("PUT", endpoint, path,
                              std::optional<nlohmann::json>(body), {}, ctx);
}

MTLSClient::Response MTLSClient::del(const std::string& endpoint,
                                     const std::string& path,
                                     const themis::query::RequestContext& ctx) {
    return requestWithContext("DELETE", endpoint, path, std::nullopt, {}, ctx);
}

MTLSClient::Response MTLSClient::requestWithContext(
    const std::string& method,
    const std::string& endpoint,
    const std::string& path,
    const std::optional<nlohmann::json>& body,
    const std::string& authorization_header,
    const themis::query::RequestContext& ctx) {
    Response response;
    response.success = false;

    const auto mark_stopped = [&response](themis::query::StopReason reason,
                                          const std::string& where) {
        response.status_code = 0;
        if (reason == themis::query::StopReason::Cancelled) {
            response.cancelled = true;
            response.error = "Request cancelled" + where;
        } else {
            response.timed_out = true;
            response.error = "Request deadline exceeded" + where;
        }
    };

    uint32_t retry_count = 0;
    uint32_t retry_delay = config_.retry_delay_ms;

    while (retry_count <= config_.max_retries) {
        if (const auto reason = ctx.stopReason(); reason != themis::query::StopReason::None) {
            mark_stopped(reason, " before send");
            return response;
        }

        try {
            auto [host, port] = parseEndpoint(endpoint);

            http::request<http::string_body> req;
            if (method == "GET") {
                req.method(http::verb::get);
            } else if (method == "POST") {
                req.method(http::verb::post);
            } else if (method == "PUT") {
                req.method(http::verb::put);
            } else if (method == "DELETE") {
                req.method(http::verb::delete_);
            } else {
                response.error = "Unsupported method for cancellable request: " + method;
                return response;
            }
            req.target(path);
            req.version(11);
            req.set(http::field::host, host);
            req.set(http::field::user_agent, "ThemisDB-MTLSClient/1.0");
            req.set(http::field::accept, "application/json");
            if (!authorization_header.empty()) {
                req.set(http::field::authorization, authorization_header);
            }
            if (body && (method == "POST" || method == "PUT")) {
                req.body() = body->dump();
                req.set(http::field::content_type, "application/json");
            }
            req.prepare_payload();

            // Private executor: driven only by this thread; every handler (and
            // the poll timer) completes before run() returns.
            net::io_context local_ioc;
            auto exchange = std::make_shared<CancellableExchange>(
                local_ioc, impl_->ssl_ctx, ctx,
                std::chrono::milliseconds(config_.connect_timeout_ms),
                std::chrono::milliseconds(config_.request_timeout_ms),
                config_.verify_hostname);
            exchange->start(host, port, std::move(req));
            local_ioc.run();

            if (exchange->responseReady()) {
                auto& res = exchange->response();
                response.status_code = res.result_int();
                response.status_message = std::string(res.reason());
                response.raw_body = res.body();
                response.success = (response.status_code >= 200 && response.status_code < 300);
                if (res[http::field::content_type] == "application/json" &&
                    !response.raw_body.empty()) {
                    try {
                        response.body = nlohmann::json::parse(response.raw_body);
                    } catch (const nlohmann::json::exception& e) {
                        response.error = std::string("JSON parse error: ") + e.what();
                    }
                }
                return response;
            }

            const std::string where = " during " + exchange->stage();
            switch (exchange->cause()) {
                case AbortCause::Cancelled:
                    mark_stopped(themis::query::StopReason::Cancelled, where);
                    return response;
                case AbortCause::DeadlineExceeded:
                    mark_stopped(themis::query::StopReason::DeadlineExceeded, where);
                    return response;
                case AbortCause::StageTimeout:
                    response.status_code = 0;
                    response.stage_timed_out = true;
                    response.error = "Timeout during " + exchange->stage();
                    return response;  // timeouts are not retried
                case AbortCause::None:
                    break;
            }

            response.error = "Network error: " + exchange->ec().message() + where;
            if (retry_count < config_.max_retries) {
                ++retry_count;
                const auto delay = std::chrono::milliseconds(retry_delay);
                retry_delay *= 2;
                if (!sleepUnlessStopped(delay, ctx)) {
                    mark_stopped(ctx.stopReason(), " during retry back-off");
                    return response;
                }
                continue;
            }
            response.status_code = 0;
            return response;
        } catch (const std::exception& e) {
            response.error = std::string("Exception: ") + e.what();
            response.status_code = 0;
            return response;
        }
    }

    response.error = "Max retries exceeded";
    response.status_code = 0;
    return response;
}

bool MTLSClient::isReady() const {
    return ssl_context_ready_ &&
           !config_.cert_path.empty() &&
           !config_.key_path.empty() && 
           !config_.ca_cert_path.empty();
}

/**
 * @brief Reset the modification detection flag.
 * @details Calls: initSSLContext(), shutdown(), std::chrono::seconds().
 */
void MTLSClient::reset() {
    // Recreate IO context and SSL context
    impl_ = std::make_unique<Impl>();
    ssl_context_ready_ = initSSLContext();
    
    // Reset connection pool if enabled
    if (pool_manager_) {
        pool_manager_->shutdown();
        pool_manager_.reset();
    }
    if (ssl_context_ready_ && config_.use_connection_pool) {
        // Reinitialize pool manager
        MTLSConnectionPoolManager::Config pool_config;
        pool_config.endpoint_config.min_connections = config_.pool_min_connections;
        pool_config.endpoint_config.max_connections = config_.pool_max_connections;
        pool_config.endpoint_config.connection_ttl = std::chrono::seconds(config_.pool_connection_ttl_s);
        pool_config.endpoint_config.idle_timeout = std::chrono::seconds(config_.pool_idle_timeout_s);
        
        pool_manager_ =
            std::make_shared<MTLSConnectionPoolManager>(pool_config);
    }
}

/**
 * @brief Verify Peer Certificate.
 * @param[in] preverified Input parameter.
 * @param[in,out] ctx Input/output parameter.
 * @return True when the operation succeeds.
 * @details Implements verifyPeerCertificate without additional internal calls.
 */
bool MTLSClient::verifyPeerCertificate(bool preverified, void* ctx) {
    // Future: extract certificate for detailed validation
    // In production, this would:
    // 1. Extract peer certificate from context
    // 2. Parse shard certificate info using PKIShardCertificate
    // 3. Verify shard_id matches expected value
    // 4. Check capabilities
    // 5. Verify against CRL if configured
    
    // For Phase 2, we rely on OpenSSL's built-in verification
    return preverified;
}

std::pair<std::string, std::string> MTLSClient::parseEndpoint(const std::string& endpoint) {
    // Parse endpoint: "https://host:port" or "host:port"
    // Supports both IPv4 and IPv6 addresses
    // IPv6 format: [2001:db8::1]:8080 or 2001:db8::1 (without port)
    // IPv4 format: 192.168.1.1:8080 or example.com:8080
    
    std::string host = {};
    std::string port = "8080"; // Default port
    
    std::string url = endpoint;
    
    // Remove protocol if present
    size_t proto_pos = url.find("://");
    if (proto_pos != std::string::npos) {
        url = url.substr(proto_pos + 3);
    }
    
    // Check for IPv6 address (enclosed in brackets)
    if (!url.empty() && url[0] == '[') {
        // IPv6 format: [host]:port or [host]
        size_t bracket_close = url.find(']');
        if (bracket_close != std::string::npos) {
            // Extract host (without brackets)
            host = url.substr(1, bracket_close - 1);
            
            // Check if port is specified after the bracket
            if (bracket_close + 1 < url.size() && url[bracket_close + 1] == ':') {
                port = url.substr(bracket_close + 2);
            }
        } else {
            // Malformed IPv6 address, treat entire string as host
            host = url;
        }
    } else {
        // IPv4 or hostname: find the last colon for port separation
        size_t colon_pos = url.find_last_of(':');
        if (colon_pos != std::string::npos) {
            // Check if this might be an IPv6 address without brackets
            // (contains multiple colons but no brackets)
            size_t first_colon = url.find(':');
            if (first_colon != colon_pos) {
                // Multiple colons found - likely IPv6 without port
                host = url;
            } else {
                // Single colon - IPv4/hostname with port
                host = url.substr(0, colon_pos);
                port = url.substr(colon_pos + 1);
            }
        } else {
            // No colon - just a host
            host = url;
        }
    }
    
    return {host, port};
}

nlohmann::json MTLSClient::getPoolStatistics() const {
    nlohmann::json result = nlohmann::json::object();
    
    if (!pool_manager_) {
        result["enabled"] = false;
        result["message"] = "Connection pool not enabled";
        return result;
    }
    
    auto stats = pool_manager_->getStatistics();
    
    result["enabled"] = true;
    result["total_active"] = stats.total_active_connections;
    result["total_idle"] = stats.total_idle_connections;
    result["endpoints_cached"] = stats.cached_endpoint_pools;
    
    // Add per-endpoint statistics
    nlohmann::json endpoints = nlohmann::json::object();
    for (const auto& [endpoint, endpoint_stats] : stats.per_endpoint_stats) {
        nlohmann::json ep_stats;
        ep_stats["active"] = endpoint_stats.active_connections;
        ep_stats["idle"] = endpoint_stats.idle_connections;
        ep_stats["total_created"] = endpoint_stats.total_created;
        ep_stats["failed"] = endpoint_stats.connections_failed;
        ep_stats["utilization_percent"] = endpoint_stats.utilization_percent;
        
        endpoints[endpoint] = ep_stats;
    }
    result["per_endpoint"] = endpoints;
    
    return result;
}

} // namespace themis::sharding
