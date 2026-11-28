#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <boost/asio.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <nlohmann/json.hpp>

#include "utils/logger.h"

namespace themis::server::detail {

namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using json = nlohmann::json;

class McpSubscription {
public:
    virtual ~McpSubscription() = default;
    virtual void shutdown() = 0;
};

class McpSubscriptionManager {
public:
    // The authorizer may be called concurrently; its dependencies must be thread-safe.
    using Authorizer = std::function<bool(const http::request<http::string_body>&)>;

    explicit McpSubscriptionManager(Authorizer authorizer)
        : authorizer_(std::move(authorizer)) {}

    void asyncAuthorize(const http::request<http::string_body>& request,
                        net::any_io_executor executor,
                        std::function<void(bool)> completion) {
        net::post(authorization_pool_,
            [this, request, executor = std::move(executor),
             completion = std::move(completion)]() mutable {
                bool allowed = false;
                try {
                    std::shared_lock lock(authorizer_mutex_);
                    allowed = authorizer_ && authorizer_(request);
                } catch (const std::exception& error) {
                    THEMIS_ERROR("MCP subscription authorization failed: {}", error.what());
                }
                net::post(executor,
                    [completion = std::move(completion), allowed]() mutable {
                        completion(allowed);
                    });
            });
    }

    void invalidateAuthorizer() {
        std::unique_lock lock(authorizer_mutex_);
        authorizer_ = {};
    }

    std::uint64_t reserve() {
        std::lock_guard lock(mutex_);
        if (stopping_ || sessions_.size() >= 64) {
            return 0;
        }
        const auto id = next_id_++;
        sessions_.emplace(id, std::weak_ptr<McpSubscription>{});
        return id;
    }

    bool attach(std::uint64_t id, const std::shared_ptr<McpSubscription>& session) {
        std::lock_guard lock(mutex_);
        const auto it = sessions_.find(id);
        if (stopping_ || it == sessions_.end()) {
            return false;
        }
        it->second = session;
        return true;
    }

    void release(std::uint64_t id) {
        std::lock_guard lock(mutex_);
        sessions_.erase(id);
        changed_.notify_all();
    }

    bool shutdown() {
        std::vector<std::shared_ptr<McpSubscription>> sessions;
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
            for (const auto& [id, weak] : sessions_) {
                if (auto session = weak.lock()) {
                    sessions.push_back(std::move(session));
                }
            }
        }
        for (const auto& session : sessions) {
            session->shutdown();
        }
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(4),
                                 [this] { return sessions_.empty(); });
    }

private:
    std::shared_mutex authorizer_mutex_;
    Authorizer authorizer_;
    // Parallel workers keep slow audit/policy callbacks from serializing all 64 session rechecks.
    net::thread_pool authorization_pool_{8};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::unordered_map<std::uint64_t, std::weak_ptr<McpSubscription>> sessions_;
    std::uint64_t next_id_ = 1;
    bool stopping_ = false;
};

template <typename Stream>
class McpSubscriptionStream final : public McpSubscription,
                                    public std::enable_shared_from_this<McpSubscriptionStream<Stream>> {
    static_assert(std::is_same_v<Stream, net::ip::tcp::socket> ||
                  std::is_same_v<Stream, beast::ssl_stream<net::ip::tcp::socket>>);

public:
    using RevisionReader = std::function<std::array<std::uint64_t, 3>()>;

    McpSubscriptionStream(Stream stream, std::shared_ptr<McpSubscriptionManager> manager,
                          std::uint64_t slot, json id, json filter, RevisionReader revisions,
                          const http::request<http::string_body>& auth_request, bool secure)
        : stream_(std::move(stream)),
          strand_(net::make_strand(stream_.get_executor())),
          timer_(strand_),
        authorization_timer_(strand_),
          manager_(std::move(manager)),
          slot_(slot),
          id_(std::move(id)),
          filter_(std::move(filter)),
          revisions_(std::move(revisions)),
          observed_(revisions_()),
          auth_request_(auth_request.method(), auth_request.target(), auth_request.version()),
          serializer_(response_) {
        for (const auto& field : auth_request) {
            auth_request_.insert(field.name_string(), field.value());
        }
        response_.version(11);
        response_.result(http::status::ok);
        response_.set(http::field::content_type, "text/event-stream; charset=utf-8");
        response_.set(http::field::cache_control, "no-cache");
        response_.set("X-Accel-Buffering", "no");
        if (secure) {
            response_.set(http::field::strict_transport_security,
                          "max-age=31536000; includeSubDomains");
        }
        response_.chunked(true);
    }

    ~McpSubscriptionStream() override {
        manager_->release(slot_);
    }

    void watchPeerClose() {
        if (closed_ || closing_ || writing_ || peer_wait_active_) {
            return;
        }
        peer_wait_active_ = true;
        const auto generation = ++peer_wait_generation_;
        auto self = this->shared_from_this();
        beast::get_lowest_layer(stream_).async_wait(
            net::ip::tcp::socket::wait_read,
            net::bind_executor(strand_,
                [self, generation](beast::error_code ec) {
                    if (generation != self->peer_wait_generation_) {
                        return;
                    }
                    self->peer_wait_active_ = false;
                    if (!ec && !self->closed_) {
                        self->peerClosed(self->stream_);
                    }
                }));
    }

    void cancelPeerWait() {
        if (!peer_wait_active_) {
            return;
        }
        peer_wait_active_ = false;
        ++peer_wait_generation_;
        beast::error_code ec;
        beast::get_lowest_layer(stream_).cancel(ec);
        if (ec) {
            THEMIS_WARN("MCP subscription peer-close wait cancellation failed: {}", ec.message());
        }
    }

    void start() {
        auto self = this->shared_from_this();
        net::post(strand_, [self] {
            if (self->closed_ || self->started_) {
                return;
            }
            self->started_ = true;
            self->writing_ = true;
            http::async_write_header(self->stream_, self->serializer_,
                net::bind_executor(self->strand_,
                    [self](beast::error_code ec, std::size_t) {
                        self->writing_ = false;
                        if (self->closed_) {
                            return;
                        }
                        if (ec) {
                            self->close();
                            return;
                        }
                        if (self->peer_closed_) {
                            self->finishTransport(self->stream_);
                            return;
                        }
                        self->writeEvent({
                            {"jsonrpc", "2.0"},
                            {"method", "notifications/subscriptions/acknowledged"},
                            {"params", {
                                {"_meta", {{"io.modelcontextprotocol/subscriptionId", self->id_}}},
                                {"notifications", self->filter_}
                            }}
                        }, false);
                    }));
        });
    }

    /// @brief Request completion and transport shutdown on the stream executor.
    /// @note A three-second deadline bounds the attempt; slow peers may be closed
    /// without receiving completion or TLS close-notify. If shutdown precedes
    /// start, completion waits for the response header and acknowledgment.
    /// Repeated calls are inert.
    void shutdown() override {
        auto self = this->shared_from_this();
        net::post(strand_, [self] {
            if (self->closed_ || self->closing_) {
                return;
            }
            self->closing_ = true;
            self->timer_.cancel();
            self->authorization_timer_.cancel();
            self->timer_.expires_after(std::chrono::seconds(3));
            self->timer_.async_wait([self](beast::error_code ec) {
                if (!ec) {
                    THEMIS_WARN("MCP subscription shutdown deadline expired");
                    self->close();
                }
            });
            if (self->started_ && !self->writing_ && !self->authorizing_) {
                self->writeCompletion();
            }
        });
    }

private:
    void scheduleAuthorizationCheck() {
        if (closed_ || closing_) {
            return;
        }
        authorization_timer_.expires_after(std::chrono::seconds(5));
        auto self = this->shared_from_this();
        authorization_timer_.async_wait(net::bind_executor(strand_,
            [self](beast::error_code error) {
                if (error || self->closed_ || self->closing_) {
                    return;
                }
                try {
                    self->manager_->asyncAuthorize(
                        self->auth_request_, self->strand_,
                        [self](bool allowed) {
                            if (self->closed_ || self->closing_) {
                                return;
                            }
                            if (!allowed) {
                                THEMIS_WARN("MCP idle subscription authorization denied");
                                self->close();
                                return;
                            }
                            self->scheduleAuthorizationCheck();
                        });
                } catch (const std::exception& error) {
                    THEMIS_ERROR("Could not schedule MCP subscription authorization: {}",
                                 error.what());
                    self->close();
                }
            }));
    }

    void writeEvent(const json& message, bool reauthorize) {
        if (closed_ || authorizing_) {
            return;
        }
        if (reauthorize) {
            authorizing_ = true;
            auto self = this->shared_from_this();
            try {
                manager_->asyncAuthorize(auth_request_, strand_,
                    [self, message](bool allowed) {
                        self->authorizing_ = false;
                        if (self->closed_) {
                            return;
                        }
                        if (self->closing_) {
                            self->writeCompletion();
                            return;
                        }
                        if (!allowed) {
                            THEMIS_WARN("MCP subscription authorization denied");
                            self->close();
                            return;
                        }
                        self->writeEvent(message, false);
                    });
            } catch (const std::exception& error) {
                authorizing_ = false;
                THEMIS_ERROR("Could not schedule MCP event authorization: {}", error.what());
                close();
            }
            return;
        }
        cancelPeerWait();
        const auto payload = "data: " + message.dump() + "\r\n\r\n";
        std::ostringstream size;
        size << std::hex << payload.size();
        output_ = size.str() + "\r\n" + payload + "\r\n";
        writing_ = true;
        auto self = this->shared_from_this();
        net::async_write(stream_, net::buffer(output_),
            net::bind_executor(strand_,
            [self](beast::error_code ec, std::size_t) {
                self->writing_ = false;
                if (self->closed_) {
                    return;
                }
                if (ec) {
                    if (self->peer_closed_) {
                        self->finishTransport(self->stream_);
                    } else {
                        THEMIS_WARN("MCP subscription event write failed: {}", ec.message());
                        self->close();
                    }
                } else if (self->closing_) {
                    if (self->peer_closed_) {
                        self->finishTransport(self->stream_);
                    } else {
                        self->writeCompletion();
                    }
                } else {
                    self->watchPeerClose();
                    self->poll();
                    self->scheduleAuthorizationCheck();
                }
            }));
    }

    void writeCompletion() {
        if (closed_) {
            return;
        }
        cancelPeerWait();
        const json completion = {
            {"jsonrpc", "2.0"}, {"id", id_},
            {"result", {{"resultType", "complete"},
                        {"_meta", {{"io.modelcontextprotocol/subscriptionId", id_}}}}}
        };
        const auto payload = "data: " + completion.dump() + "\r\n\r\n";
        std::ostringstream size;
        size << std::hex << payload.size();
        output_ = size.str() + "\r\n" + payload + "\r\n0\r\n\r\n";
        writing_ = true;
        auto self = this->shared_from_this();
        net::async_write(stream_, net::buffer(output_),
            net::bind_executor(strand_,
            [self](beast::error_code ec, std::size_t) {
                self->writing_ = false;
                // A successful write can already be queued when the deadline
                // closes the socket. Never start TLS shutdown on that socket.
                if (self->closed_) {
                    return;
                }
                if (ec) {
                    if (self->peer_closed_) {
                        self->finishTransport(self->stream_);
                    } else {
                        THEMIS_WARN("MCP subscription completion write failed: {}", ec.message());
                        self->close();
                    }
                } else {
                    self->finishTransport(self->stream_);
                }
            }));
    }

    void peerClosed(net::ip::tcp::socket&) {
        close();
    }

    template <typename T>
    void finishTransport(T& stream) {
        if (closed_ || transport_shutdown_started_) {
            return;
        }
        transport_shutdown_started_ = true;
        if constexpr (std::is_same_v<T, beast::ssl_stream<net::ip::tcp::socket>>) {
            beast::error_code ec;
            beast::get_lowest_layer(stream).cancel(ec);
            auto self = this->shared_from_this();
            stream.async_shutdown(net::bind_executor(strand_,
                [self](beast::error_code ec) {
                    if (ec && !self->closed_) {
                        THEMIS_WARN("MCP TLS subscription shutdown failed: {}", ec.message());
                    }
                    self->close();
                }));
        } else {
            close();
        }
    }

    template <typename NextLayer>
    void peerClosed(beast::ssl_stream<NextLayer>& stream) {
        if (closed_ || peer_closed_) {
            return;
        }
        const bool was_closing = closing_;
        closing_ = true;
        peer_closed_ = true;
        authorization_timer_.cancel();
        if (!was_closing) {
            timer_.cancel();
            timer_.expires_after(std::chrono::seconds(3));
            auto self = this->shared_from_this();
            timer_.async_wait([self](beast::error_code ec) {
                if (!ec) {
                    THEMIS_WARN("MCP subscription peer shutdown deadline expired");
                    self->close();
                }
            });
        }
        if (!writing_) {
            finishTransport(stream);
        }
    }

    void poll() {
        if (closed_ || closing_) {
            return;
        }
        const auto current = revisions_();
        static constexpr std::array<const char*, 3> fields = {
            "toolsListChanged", "resourcesListChanged", "promptsListChanged"
        };
        static constexpr std::array<const char*, 3> methods = {
            "notifications/tools/list_changed", "notifications/resources/list_changed",
            "notifications/prompts/list_changed"
        };
        for (std::size_t i = 0; i < current.size(); ++i) {
            if (current[i] != observed_[i]) {
                observed_[i] = current[i];
                if (filter_.value(fields[i], false)) {
                    writeEvent({
                        {"jsonrpc", "2.0"}, {"method", methods[i]},
                        {"params", {{"_meta", {{"io.modelcontextprotocol/subscriptionId", id_}}}}}
                    }, true);
                    return;
                }
            }
        }
        timer_.expires_after(std::chrono::milliseconds(250));
        auto self = this->shared_from_this();
        timer_.async_wait([self](beast::error_code ec) {
            if (!ec) {
                self->poll();
            }
        });
    }

    void close() {
        if (closed_) {
            return;
        }
        closed_ = true;
        beast::error_code ec;
        timer_.cancel();
        authorization_timer_.cancel();
        auto& socket = beast::get_lowest_layer(stream_);
        socket.close(ec);
        manager_->release(slot_);
    }

    Stream stream_;
    net::strand<net::any_io_executor> strand_;
    net::steady_timer timer_;
    net::steady_timer authorization_timer_;
    std::shared_ptr<McpSubscriptionManager> manager_;
    std::uint64_t slot_;
    json id_;
    json filter_;
    RevisionReader revisions_;
    std::array<std::uint64_t, 3> observed_;
    http::request<http::string_body> auth_request_;
    http::response<http::empty_body> response_;
    http::response_serializer<http::empty_body> serializer_;
    std::string output_;
    bool started_ = false;
    bool writing_ = false;
    bool authorizing_ = false;
    bool closing_ = false;
    bool closed_ = false;
    bool peer_closed_ = false;
    bool peer_wait_active_ = false;
    std::uint64_t peer_wait_generation_ = 0;
    bool transport_shutdown_started_ = false;
};

} // namespace themis::server::detail
