/**
 * @file postgres_wire_listener.cpp
 * @brief Production PostgreSQL wire listener lifecycle implementation.
 */

#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include "server/postgres_wire_listener.h"

#include "query/relational_sql_executor.h"
#include "server/postgres_session.h"
#include "utils/logger.h"

#include <future>
#include <stdexcept>
#include <utility>

namespace themis::server {

PostgresWireListener::PostgresWireListener(
    Config config,
    std::shared_ptr<themis::query::RelationalSqlExecutor> sql_executor)
    : config_(std::move(config))
    , sql_executor_(std::move(sql_executor))
    , acceptor_(io_context_) {
    if (!sql_executor_) {
        throw std::invalid_argument(
            "PostgresWireListener requires the host relational SQL provider");
    }
    if (config_.host.empty()) {
        throw std::invalid_argument(
            "PostgresWireListener host must not be empty");
    }
    if (config_.worker_threads == 0) {
        config_.worker_threads = 1;
    }
    if (!config_.allow_insecure_trust) {
        throw std::invalid_argument(
            "PostgresWireListener requires explicit insecure trust-auth opt-in");
    }
}

PostgresWireListener::~PostgresWireListener() {
    stop();
}

void PostgresWireListener::start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel)) {
        return;
    }

    try {
        const auto endpoint = boost::asio::ip::tcp::endpoint(
            boost::asio::ip::make_address(config_.host), config_.port);
        acceptor_.open(endpoint.protocol());
        acceptor_.set_option(
            boost::asio::socket_base::reuse_address(true));
        acceptor_.bind(endpoint);
        acceptor_.listen(
            boost::asio::socket_base::max_listen_connections);
        bound_port_.store(
            acceptor_.local_endpoint().port(),
            std::memory_order_release);
    } catch (...) {
        boost::system::error_code ignored;
        acceptor_.close(ignored);
        running_.store(false, std::memory_order_release);
        bound_port_.store(0, std::memory_order_release);
        throw;
    }

    if (io_context_.stopped()) {
        io_context_.restart();
    }
    doAccept();
    workers_.reserve(config_.worker_threads);
    try {
        for (std::size_t index = 0; index < config_.worker_threads; ++index) {
            workers_.emplace_back([this] {
                io_context_.run();
            });
        }
    } catch (...) {
        running_.store(false, std::memory_order_release);
        boost::system::error_code ignored;
        acceptor_.cancel(ignored);
        acceptor_.close(ignored);
        io_context_.stop();
        for (auto& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
        workers_.clear();
        throw;
    }

    THEMIS_INFO(
        "PostgreSQL wire listener started on {}:{} (workers={})",
        config_.host,
        bound_port_.load(std::memory_order_acquire),
        config_.worker_threads);
}

void PostgresWireListener::stop() noexcept {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    std::promise<void> stopped_on_io;
    auto stopped_on_io_result = stopped_on_io.get_future();
    boost::asio::post(io_context_, [this, barrier = &stopped_on_io]() {
        boost::system::error_code ignored;
        acceptor_.cancel(ignored);
        acceptor_.close(ignored);

        std::vector<std::shared_ptr<PostgresSession>> sessions;
        {
            std::lock_guard<std::mutex> lock(sessions_mutex_);
            sessions.reserve(sessions_.size());
            for (auto& [id, session] : sessions_) {
                static_cast<void>(id);
                sessions.push_back(std::move(session));
            }
            sessions_.clear();
        }
        for (const auto& session : sessions) {
            session->stop();
        }

        io_context_.stop();
        barrier->set_value();
    });

    try {
        stopped_on_io_result.wait();
    } catch (...) {
    }
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
    bound_port_.store(0, std::memory_order_release);

    THEMIS_INFO("PostgreSQL wire listener stopped");
}

bool PostgresWireListener::isRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

std::uint16_t PostgresWireListener::boundPort() const noexcept {
    return bound_port_.load(std::memory_order_acquire);
}

std::size_t PostgresWireListener::activeSessionCount() const noexcept {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    return sessions_.size();
}

void PostgresWireListener::doAccept() {
    auto self = shared_from_this();
    acceptor_.async_accept(
        [this, self](const boost::system::error_code& error,
                     boost::asio::ip::tcp::socket socket) {
            if (error) {
                if (running_.load(std::memory_order_acquire) &&
                    error != boost::asio::error::operation_aborted) {
                    THEMIS_ERROR(
                        "PostgreSQL wire accept failed: {}", error.message());
                    doAccept();
                }
                return;
            }
            if (!running_.load(std::memory_order_acquire)) {
                boost::system::error_code ignored;
                socket.shutdown(
                    boost::asio::ip::tcp::socket::shutdown_both,
                    ignored);
                socket.close(ignored);
                return;
            }

            std::uint64_t id = 0;
            {
                std::lock_guard<std::mutex> lock(sessions_mutex_);
                id = next_session_id_++;
            }
            auto weak_self = weak_from_this();
            auto session = std::make_shared<PostgresSession>(
                std::move(socket),
                sql_executor_,
                [weak_self, id] {
                    if (const auto listener = weak_self.lock()) {
                        listener->removeSession(id);
                    }
                });
            {
                std::lock_guard<std::mutex> lock(sessions_mutex_);
                sessions_.emplace(id, session);
            }
            session->start();
            doAccept();
        });
}

void PostgresWireListener::removeSession(std::uint64_t id) noexcept {
    std::lock_guard<std::mutex> lock(sessions_mutex_);
    sessions_.erase(id);
}

}  // namespace themis::server

#endif  // THEMIS_ENABLE_POSTGRES_WIRE
