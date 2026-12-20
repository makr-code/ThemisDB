/**
 * @file postgres_wire_listener.h
 * @brief Production owner for the opt-in PostgreSQL wire accept loop.
 */

#pragma once

#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include <boost/asio.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace themis {
namespace query {
class RelationalSqlExecutor;
}
}

class PostgresSession;

namespace themis::server {

/**
 * @brief Owns the PostgreSQL acceptor, worker threads and accepted sessions.
 * @details The listener borrows no raw provider pointer: each accepted session
 *          receives the same host-owned persistent relational SQL provider
 *          supplied here.
 *          `start()` performs the bind before workers are launched, and
 *          `stop()` closes intake, terminates every live session and joins all
 *          listener workers.
 * @thread_safety `start()` and `stop()` are lifecycle operations and must not be
 *                called concurrently with each other. `isRunning()`,
 *                `boundPort()` and `activeSessionCount()` are thread-safe reads.
 */
class PostgresWireListener
    : public std::enable_shared_from_this<PostgresWireListener> {
public:
    /// @brief PostgreSQL listener bind and worker settings.
    struct Config {
        std::string host = "127.0.0.1";
        /// 0 is reserved for tests and selects an ephemeral operating-system port.
        std::uint16_t port = 5432;
        std::size_t worker_threads = 1;
        /// Explicit acknowledgement of the session's development trust auth.
        bool allow_insecure_trust = false;
    };

    /**
     * @brief Construct an inactive listener.
     * @param config Bind and worker configuration.
     * @param sql_executor Shared host-owned persistent SQL provider.
     * @throws std::invalid_argument when @p sql_executor is null, the host is
     *         empty, or trust authentication was not explicitly enabled.
     * @note No provider is created internally and no protocol-only fallback is
     *       available.
     */
    PostgresWireListener(
        Config config,
        std::shared_ptr<themis::query::RelationalSqlExecutor> sql_executor);

    PostgresWireListener(const PostgresWireListener&) = delete;
    PostgresWireListener& operator=(const PostgresWireListener&) = delete;

    /**
     * @brief Stop workers and accepted sessions if the listener is still live.
     * @note Destruction is noexcept because shutdown failures are best-effort
     *       only at teardown; startup bind failures are thrown by `start()`.
     */
    ~PostgresWireListener();

    /**
     * @brief Bind the configured endpoint and start accepting sessions.
     * @throws boost::system::system_error on address, open, bind, or listen
     *         failure. No degraded or protocol-only mode is entered.
     * @post `isRunning()` is true exactly when the acceptor and workers started.
     */
    void start();

    /**
     * @brief Stop accepting, close all sessions and join listener workers.
     * @note Safe to call repeatedly.
     */
    void stop() noexcept;

    [[nodiscard]] bool isRunning() const noexcept;

    /**
     * @brief Return the bound TCP port.
     * @return The configured port, or the OS-selected port when configured as 0.
     */
    [[nodiscard]] std::uint16_t boundPort() const noexcept;

    /// @brief Return the number of sessions retained by this listener.
    [[nodiscard]] std::size_t activeSessionCount() const noexcept;

private:
    void doAccept();
    void removeSession(std::uint64_t id) noexcept;

    Config config_;
    std::shared_ptr<themis::query::RelationalSqlExecutor> sql_executor_;
    boost::asio::io_context io_context_;
    boost::asio::ip::tcp::acceptor acceptor_;
    std::vector<std::thread> workers_;
    std::atomic<bool> running_{false};
    std::atomic<std::uint16_t> bound_port_{0};
    mutable std::mutex sessions_mutex_;
    std::unordered_map<std::uint64_t, std::shared_ptr<PostgresSession>>
        sessions_;
    std::uint64_t next_session_id_ = 1;
};

}  // namespace themis::server

#endif  // THEMIS_ENABLE_POSTGRES_WIRE
