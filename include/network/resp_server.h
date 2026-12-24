/**
 * @file resp_server.h
 * @brief Opt-in bounded RESP3 TCP listener.
 */
#pragma once

#ifdef THEMIS_ENABLE_RESP3

#include "api/resp_endpoint_registry.h"
#include "server/auth_middleware.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace themis::network {

/**
 * @brief Owns a RESP3 TCP acceptor, sessions and bounded operation workers.
 *
 * The listener owns protocol/session state only. Domain providers are retained
 * by endpoint handlers captured by the explicit immutable registry snapshot.
 * `start()` binds synchronously and launches workers; `stop()` closes intake,
 * cancels active sessions, joins operation workers, and only then returns.
 *
 * Handler calls are not cancellable after invocation. The operation deadline
 * prevents stale results from being published but shutdown can wait for an
 * in-progress provider call to return. Providers therefore must outlive this
 * server and all its callbacks.
 *
 * @thread_safety Lifecycle calls `start()`/`stop()` must be serialized.
 *                Metrics and state queries are thread-safe.
 */
class RespServer : public std::enable_shared_from_this<RespServer> {
public:
  struct Config {
    std::string host = "127.0.0.1";
    std::uint16_t port = 6380;
    std::size_t worker_threads = 2;
    std::size_t max_connections = 256;
    std::size_t max_frame_bytes = 256 * 1024;
    std::size_t max_commands_per_connection = 64;
    std::size_t max_arguments = 16;
    std::size_t max_argument_bytes = 64 * 1024;
    std::size_t max_result_bytes = 1024 * 1024;
    std::size_t max_write_queue_bytes = 2 * 1024 * 1024;
    std::chrono::milliseconds idle_timeout{std::chrono::minutes(5)};
    std::chrono::milliseconds read_timeout{std::chrono::seconds(30)};
    std::chrono::milliseconds operation_timeout{std::chrono::seconds(10)};
  };

  struct Metrics {
    std::uint64_t accepted_connections = 0;
    std::uint64_t rejected_connections = 0;
    std::uint64_t commands_received = 0;
    std::uint64_t command_errors = 0;
    std::uint64_t auth_failures = 0;
    std::uint64_t operation_timeouts = 0;
    std::uint64_t slow_reader_disconnects = 0;
  };

  /**
   * @brief Construct an inactive listener from complete host-owned inputs.
   * @param config Validated bounded listener settings.
   * @param registry Immutable command snapshot with exactly the pilot set.
   * @param auth Shared host middleware used for AUTH and credential revision.
   * @throws std::invalid_argument for absent dependencies, invalid bounds or
   *         a missing/duplicate command inventory.
   * @note No domain provider, policy engine, transaction manager or fallback
   *       transport is constructed here.
   */
  RespServer(
      Config config,
      std::shared_ptr<const api::RespEndpointRegistry::Snapshot> registry,
      std::shared_ptr<AuthMiddleware> auth);

  RespServer(const RespServer &) = delete;
  RespServer &operator=(const RespServer &) = delete;
  ~RespServer();

  /**
   * @brief Bind and start the accept/session workers.
   * @throws boost::system::system_error on bind failure and std::exception on
   *         worker startup failure. No degraded listener is started.
   */
  void start();

  /// @brief Stop intake and all active sessions and wait for workers.
  void stop() noexcept;

  [[nodiscard]] bool isRunning() const noexcept;
  [[nodiscard]] std::uint16_t boundPort() const noexcept;
  [[nodiscard]] std::size_t activeSessionCount() const;
  [[nodiscard]] Metrics metrics() const noexcept;

private:
  class Implementation;
  std::shared_ptr<Implementation> implementation_;
  std::atomic<bool> started_{false};
};

} // namespace themis::network

#endif
