/**
 * @file resp_server.cpp
 * @brief Production RESP3 listener, session and bounded worker implementation.
 */

#ifdef THEMIS_ENABLE_RESP3

#include "network/resp_server.h"

#include "network/resp_protocol.h"
#include "utils/logger.h"

#include <boost/asio.hpp>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace themis::network {
namespace {

using Clock = std::chrono::steady_clock;
using boost::asio::ip::tcp;

std::uint64_t increment(std::atomic<std::uint64_t> &value) noexcept {
  return value.fetch_add(1, std::memory_order_relaxed) + 1;
}

} // namespace

class RespServer::Implementation final
    : public std::enable_shared_from_this<Implementation> {
  struct Session;

  struct WorkItem {
    std::weak_ptr<Session> session;
    std::shared_ptr<const api::RespEndpointRegistry::Snapshot> registry;
    const api::RespEndpoint *endpoint = nullptr;
    api::RespCommandInvocation invocation;
    std::uint64_t sequence = 0;
    Clock::time_point deadline;
    std::shared_future<void> predecessor;
    std::shared_ptr<std::promise<void>> completed;
  };

  struct Session final : std::enable_shared_from_this<Session> {
    Session(Implementation &owner, tcp::socket socket, std::uint64_t identifier,
            std::function<void()> removed)
        : owner_(owner), socket_(std::move(socket)), timer_(owner_.io_),
          read_timer_(owner_.io_), identifier_(identifier),
          removed_(std::move(removed)),
          parser_({owner_.config_.max_frame_bytes, owner_.config_.max_arguments,
                   owner_.config_.max_argument_bytes}) {
      std::promise<void> ready;
      ready.set_value();
      command_tail_ = ready.get_future().share();
    }

    ~Session() { stop(); }

    void start() {
      if (stopped_.exchange(false)) {
        armIdleTimer();
        beginRead();
      }
    }

    void stop() noexcept {
      if (stopped_.exchange(true, std::memory_order_acq_rel)) {
        return;
      }
      boost::system::error_code ignored;
      timer_.cancel();
      read_timer_.cancel();
      socket_.cancel(ignored);
      socket_.shutdown(tcp::socket::shutdown_both, ignored);
      socket_.close(ignored);
      try {
        removed_();
      } catch (...) {
      }
    }

    void beginRead() {
      if (stopped_ || reading_ || !owner_.running_.load()) {
        return;
      }
      reading_ = true;
      armReadTimer();
      auto self = shared_from_this();
      socket_.async_read_some(
          boost::asio::buffer(read_buffer_),
          [this, self](const boost::system::error_code &error,
                       std::size_t bytes) { onRead(error, bytes); });
    }

    void onRead(const boost::system::error_code &error, std::size_t bytes) {
      if (stopped_) {
        return;
      }
      reading_ = false;
      if (error) {
        stop();
        return;
      }
      armIdleTimer();
      read_timer_.cancel();
      std::vector<RespParsedCommand> commands;
      try {
        if (!parser_.feed(std::span<const char>(read_buffer_.data(), bytes),
                          commands)) {
          queueTerminalError("PROTOERR", parser_.error());
          return;
        }
        if (!admit(std::move(commands))) {
          return;
        }
      } catch (...) {
        stop();
        return;
      }
      if (in_flight_ < owner_.config_.max_commands_per_connection) {
        beginRead();
      }
    }

    bool admit(std::vector<RespParsedCommand> commands) {
      for (auto &parsed : std::move(commands)) {
        if (stopped_) {
          return false;
        }
        if (parsed.values.empty() ||
            in_flight_ >= owner_.config_.max_commands_per_connection) {
          queueTerminalError("LIMIT", "RESP pipeline command limit exceeded");
          return false;
        }
        increment(owner_.metrics_.commands_received);
        const auto *endpoint = owner_.registry_->find(parsed.values.front());
        if (!endpoint) {
          queueReply(next_sequence_++,
                     RespReplyEncoder::error("ERR", "unknown command"), false);
          increment(owner_.metrics_.command_errors);
          ++in_flight_;
          continue;
        }
        const auto arity = parsed.values.size();
        if (arity < endpoint->minimum_arity ||
            arity > endpoint->maximum_arity) {
          queueReply(
              next_sequence_++,
              RespReplyEncoder::error("WRONGARG", "invalid command arity"),
              false);
          increment(owner_.metrics_.command_errors);
          ++in_flight_;
          continue;
        }

        const auto sequence = next_sequence_++;
        auto [owned, inserted] =
            owned_arguments_.emplace(sequence, std::move(parsed.values));
        (void)inserted;

        api::RespCommandInvocation invocation;
        invocation.command = endpoint->command;
        invocation.arguments.reserve(owned->second.size() - 1);
        for (std::size_t index = 1; index < owned->second.size(); ++index) {
          invocation.arguments.emplace_back(owned->second[index]);
        }
        invocation.identity.reset();
        invocation.max_result_bytes = owner_.config_.max_result_bytes;

        ++in_flight_;
        WorkItem item;
        item.session = weak_from_this();
        item.registry = owner_.registry_;
        item.endpoint = endpoint;
        item.invocation = std::move(invocation);
        item.sequence = sequence;
        item.deadline = Clock::now() + owner_.config_.operation_timeout;
        item.predecessor = command_tail_;
        item.completed = std::make_shared<std::promise<void>>();
        command_tail_ = item.completed->get_future().share();
        if (!owner_.enqueue(std::move(item))) {
          owned_arguments_.erase(sequence);
          queueTerminalError("LIMIT", "RESP operation queue is full");
          return false;
        }
      }
      return true;
    }

    void complete(std::uint64_t sequence, api::RespCommandResult result,
                  bool deadline_exceeded) noexcept {
      if (stopped_) {
        return;
      }
      try {
        owned_arguments_.erase(sequence);
        if (deadline_exceeded) {
          increment(owner_.metrics_.operation_timeouts);
          queueReply(sequence,
                     RespReplyEncoder::error(
                         "TIMEOUT", "RESP operation deadline exceeded"),
                     false);
          return;
        }
        if (result.kind != api::RespCommandResult::Kind::Hello &&
            result.kind != api::RespCommandResult::Kind::Null &&
            result.kind != api::RespCommandResult::Kind::Error &&
            result.kind != api::RespCommandResult::Kind::Quit &&
            result.value.size() > owner_.config_.max_result_bytes) {
          result = api::respError(
              "LIMIT", "RESP command result exceeds configured limit");
        }
        bool close_after_write = false;
        std::string encoded;
        switch (result.kind) {
        case api::RespCommandResult::Kind::SimpleString:
          encoded = RespReplyEncoder::simple(result.value);
          break;
        case api::RespCommandResult::Kind::BulkString:
          encoded = RespReplyEncoder::bulk(result.value);
          break;
        case api::RespCommandResult::Kind::Null:
          encoded = RespReplyEncoder::nullBulk();
          break;
        case api::RespCommandResult::Kind::Hello:
          encoded = RespReplyEncoder::hello();
          break;
        case api::RespCommandResult::Kind::Quit:
          encoded = RespReplyEncoder::simple("OK");
          close_after_write = true;
          break;
        case api::RespCommandResult::Kind::Error:
          increment(owner_.metrics_.command_errors);
          if (result.error_code == "WRONGAUTH" ||
              result.error_code == "NOAUTH") {
            increment(owner_.metrics_.auth_failures);
          }
          encoded = RespReplyEncoder::error(
              result.error_code.empty() ? "ERR" : result.error_code,
              result.value);
          break;
        }
        queueReply(sequence, std::move(encoded), close_after_write);
      } catch (...) {
        stop();
      }
    }

    void queueTerminalError(std::string_view code,
                            std::string_view message) noexcept {
      try {
        ++in_flight_;
        queueReply(next_sequence_++, RespReplyEncoder::error(code, message),
                   true);
      } catch (...) {
        stop();
      }
    }

    void queueReply(std::uint64_t sequence, std::string reply,
                    bool close_after_write) {
      if (write_queue_bytes_ + reply.size() >
          owner_.config_.max_write_queue_bytes) {
        increment(owner_.metrics_.slow_reader_disconnects);
        stop();
        return;
      }
      write_queue_bytes_ += reply.size();
      replies_.emplace(sequence,
                       PendingReply{std::move(reply), close_after_write});
      flushReady();
    }

    void flushReady() {
      if (writing_ || stopped_) {
        return;
      }
      const auto found = replies_.find(next_write_sequence_);
      if (found == replies_.end()) {
        return;
      }
      writing_ = true;
      write_buffer_ = std::move(found->second.bytes);
      close_after_write_ = found->second.close_after_write;
      replies_.erase(found);
      write_queue_bytes_ -= write_buffer_.size();
      auto self = shared_from_this();
      boost::asio::async_write(
          socket_, boost::asio::buffer(write_buffer_),
          [this, self](const boost::system::error_code &error, std::size_t) {
            if (stopped_) {
              return;
            }
            if (error) {
              increment(owner_.metrics_.slow_reader_disconnects);
              stop();
              return;
            }
            writing_ = false;
            --in_flight_;
            ++next_write_sequence_;
            if (close_after_write_) {
              stop();
              return;
            }
            if (in_flight_ < owner_.config_.max_commands_per_connection) {
              beginRead();
            }
            flushReady();
          });
    }

    void armIdleTimer() {
      timer_.expires_after(owner_.config_.idle_timeout);
      auto self = shared_from_this();
      timer_.async_wait([this, self](const boost::system::error_code &error) {
        if (!error && !stopped_) {
          stop();
        }
      });
    }

    void armReadTimer() {
      read_timer_.expires_after(owner_.config_.read_timeout);
      auto self = shared_from_this();
      read_timer_.async_wait(
          [this, self](const boost::system::error_code &error) {
            if (!error && !stopped_) {
              stop();
            }
          });
    }

    [[nodiscard]] std::optional<api::RespAuthenticatedIdentity>
    authenticatedIdentity() const {
      std::lock_guard lock(identity_mutex_);
      return identity_;
    }

    void publishIdentity(api::RespAuthenticatedIdentity identity) {
      std::lock_guard lock(identity_mutex_);
      identity_ = std::move(identity);
    }

    Implementation &owner_;
    tcp::socket socket_;
    boost::asio::steady_timer timer_;
    boost::asio::steady_timer read_timer_;
    std::uint64_t identifier_;
    std::function<void()> removed_;
    RespCommandParser parser_;
    std::array<char, 64 * 1024> read_buffer_{};
    std::unordered_map<std::uint64_t, std::vector<std::string>>
        owned_arguments_;
    std::optional<api::RespAuthenticatedIdentity> identity_;
    mutable std::mutex identity_mutex_;
    std::shared_future<void> command_tail_;
    struct PendingReply {
      std::string bytes;
      bool close_after_write = false;
    };
    std::map<std::uint64_t, PendingReply> replies_;
    std::string write_buffer_;
    std::size_t write_queue_bytes_ = 0;
    std::uint64_t next_sequence_ = 0;
    std::uint64_t next_write_sequence_ = 0;
    std::size_t in_flight_ = 0;
    bool writing_ = false;
    bool reading_ = false;
    bool close_after_write_ = false;
    std::atomic<bool> stopped_{true};
  };

public:
  Implementation(
      RespServer::Config config,
      std::shared_ptr<const api::RespEndpointRegistry::Snapshot> registry,
      std::shared_ptr<AuthMiddleware> auth)
      : config_(std::move(config)), registry_(std::move(registry)),
        auth_(std::move(auth)), acceptor_(io_) {
    if (!registry_ || !auth_) {
      throw std::invalid_argument("RESP3 requires registry and AuthMiddleware");
    }
    if (config_.host.empty() || config_.worker_threads == 0 ||
        config_.max_connections == 0 || config_.max_frame_bytes == 0 ||
        config_.max_commands_per_connection == 0 ||
        config_.max_arguments == 0 || config_.max_argument_bytes == 0 ||
        config_.max_result_bytes == 0 || config_.max_write_queue_bytes == 0 ||
        config_.idle_timeout <= std::chrono::milliseconds::zero() ||
        config_.read_timeout <= std::chrono::milliseconds::zero() ||
        config_.operation_timeout <= std::chrono::milliseconds::zero()) {
      throw std::invalid_argument("RESP3 listener settings must be bounded");
    }
  }

  ~Implementation() { stop(); }

  void start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) {
      return;
    }
    stopping_.store(false);
    const auto endpoint = tcp::endpoint(
        boost::asio::ip::make_address(config_.host), config_.port);
    try {
      acceptor_.open(endpoint.protocol());
      acceptor_.set_option(boost::asio::socket_base::reuse_address(true));
      acceptor_.bind(endpoint);
      acceptor_.listen();
      bound_port_.store(acceptor_.local_endpoint().port(),
                        std::memory_order_release);
      if (io_.stopped()) {
        io_.restart();
      }
      doAccept();
      io_thread_ = std::thread([this] { io_.run(); });
      for (std::size_t index = 0; index < config_.worker_threads; ++index) {
        workers_.emplace_back([this] { workerLoop(); });
      }
    } catch (...) {
      running_.store(false);
      boost::system::error_code ignored;
      acceptor_.cancel(ignored);
      acceptor_.close(ignored);
      io_.stop();
      if (io_thread_.joinable()) {
        io_thread_.join();
      }
      stopping_.store(true);
      work_cv_.notify_all();
      for (auto &worker : workers_) {
        if (worker.joinable()) {
          worker.join();
        }
      }
      throw;
    }
    THEMIS_INFO("RESP3 listener started on {}:{}", config_.host,
                bound_port_.load());
  }

  void stop() noexcept {
    if (!running_.exchange(false)) {
      stopping_.store(true);
      work_cv_.notify_all();
      return;
    }
    try {
      boost::asio::post(io_, [self = shared_from_this()] {
        boost::system::error_code ignored;
        self->acceptor_.cancel(ignored);
        self->acceptor_.close(ignored);
        std::unordered_map<std::uint64_t, std::shared_ptr<Session>> sessions;
        {
          std::lock_guard lock(self->sessions_mutex_);
          sessions.swap(self->sessions_);
        }
        for (const auto &[id, session] : sessions) {
          static_cast<void>(id);
          session->stop();
        }
        self->io_.stop();
      });
    } catch (...) {
    }
    if (io_thread_.joinable()) {
      io_thread_.join();
    }
    stopping_.store(true);
    work_cv_.notify_all();
    for (auto &worker : workers_) {
      if (worker.joinable()) {
        worker.join();
      }
    }
    workers_.clear();
    bound_port_.store(0);
    THEMIS_INFO("RESP3 listener stopped");
  }

  bool enqueue(WorkItem item) {
    std::lock_guard lock(work_mutex_);
    if (stopping_.load() ||
        work_.size() >=
            config_.max_commands_per_connection * config_.max_connections) {
      return false;
    }
    work_.push_back(std::move(item));
    work_cv_.notify_one();
    return true;
  }

  std::size_t activeSessionCount() const {
    std::lock_guard lock(sessions_mutex_);
    return sessions_.size();
  }

  RespServer::Metrics snapshot() const noexcept {
    return {metrics_.accepted_connections.load(),
            metrics_.rejected_connections.load(),
            metrics_.commands_received.load(),
            metrics_.command_errors.load(),
            metrics_.auth_failures.load(),
            metrics_.operation_timeouts.load(),
            metrics_.slow_reader_disconnects.load()};
  }

  [[nodiscard]] bool isRunning() const noexcept { return running_.load(); }

  [[nodiscard]] std::uint16_t port() const noexcept {
    return bound_port_.load();
  }

private:
  void doAccept() {
    auto self = shared_from_this();
    acceptor_.async_accept([this, self](const boost::system::error_code &error,
                                        tcp::socket socket) {
      if (error) {
        if (running_.load() && error != boost::asio::error::operation_aborted) {
          doAccept();
        }
        return;
      }
      if (!running_.load()) {
        boost::system::error_code ignored;
        socket.close(ignored);
        return;
      }
      {
        std::lock_guard lock(sessions_mutex_);
        if (sessions_.size() >= config_.max_connections) {
          increment(metrics_.rejected_connections);
          boost::system::error_code ignored;
          socket.close(ignored);
          doAccept();
          return;
        }
      }
      const auto id = next_session_id_++;
      auto session = std::make_shared<Session>(
          *this, std::move(socket), id,
          [weak_self = weak_from_this(), id]() noexcept {
            if (auto self = weak_self.lock()) {
              std::lock_guard lock(self->sessions_mutex_);
              self->sessions_.erase(id);
            }
          });
      {
        std::lock_guard lock(sessions_mutex_);
        sessions_.emplace(id, session);
      }
      increment(metrics_.accepted_connections);
      session->start();
      doAccept();
    });
  }

  void workerLoop() {
    while (true) {
      WorkItem work;
      {
        std::unique_lock lock(work_mutex_);
        work_cv_.wait(lock,
                      [this] { return stopping_.load() || !work_.empty(); });
        if (work_.empty()) {
          return;
        }
        work = std::move(work_.front());
        work_.pop_front();
      }
      api::RespCommandResult result;
      try {
        work.predecessor.wait();
      } catch (...) {
      }
      auto session = work.session.lock();
      bool authentication_failed = false;
      if (!session) {
        authentication_failed = true;
      }
      if (session && work.endpoint->requires_authentication) {
        work.invocation.identity = session->authenticatedIdentity();
        if (!work.invocation.identity) {
          result = api::respError("NOAUTH", "authentication required");
          authentication_failed = true;
        } else if (!work.endpoint->required_scope.empty() &&
                   !auth_->validateCredentialRevision(
                       work.invocation.identity->credential_revision_handle,
                       work.endpoint->required_scope)) {
          result = api::respError("NOPERM", "credential scope was revoked");
          authentication_failed = true;
        }
      }
      bool deadline_exceeded = Clock::now() >= work.deadline;
      if (!deadline_exceeded && !authentication_failed) {
        try {
          result = work.endpoint->handler(work.invocation);
        } catch (const std::exception &) {
          result = api::respError("INTERNAL", "command handler failed");
        }
        deadline_exceeded = Clock::now() >= work.deadline;
      }
      if (result.authenticated && session) {
        session->publishIdentity(*result.authenticated);
      }
      try {
        work.completed->set_value();
      } catch (...) {
      }
      if (session) {
        boost::asio::post(io_, [session, sequence = work.sequence,
                                result = std::move(result),
                                deadline_exceeded]() mutable {
          session->complete(sequence, std::move(result), deadline_exceeded);
        });
      }
    }
  }

  RespServer::Config config_;
  std::shared_ptr<const api::RespEndpointRegistry::Snapshot> registry_;
  std::shared_ptr<AuthMiddleware> auth_;
  boost::asio::io_context io_;
  tcp::acceptor acceptor_;
  std::thread io_thread_;
  std::vector<std::thread> workers_;
  std::atomic<bool> running_{false};
  std::atomic<bool> stopping_{false};
  std::atomic<std::uint16_t> bound_port_{0};
  mutable std::mutex sessions_mutex_;
  std::unordered_map<std::uint64_t, std::shared_ptr<Session>> sessions_;
  std::uint64_t next_session_id_ = 1;
  std::mutex work_mutex_;
  std::condition_variable work_cv_;
  std::deque<WorkItem> work_;
  struct AtomicMetrics {
    std::atomic<std::uint64_t> accepted_connections{0};
    std::atomic<std::uint64_t> rejected_connections{0};
    std::atomic<std::uint64_t> commands_received{0};
    std::atomic<std::uint64_t> command_errors{0};
    std::atomic<std::uint64_t> auth_failures{0};
    std::atomic<std::uint64_t> operation_timeouts{0};
    std::atomic<std::uint64_t> slow_reader_disconnects{0};
  } metrics_;
};

RespServer::RespServer(
    Config config,
    std::shared_ptr<const api::RespEndpointRegistry::Snapshot> registry,
    std::shared_ptr<AuthMiddleware> auth)
    : implementation_(std::make_shared<Implementation>(
          std::move(config), std::move(registry), std::move(auth))) {}

RespServer::~RespServer() { stop(); }

void RespServer::start() {
  if (started_.exchange(true)) {
    return;
  }
  try {
    implementation_->start();
  } catch (...) {
    started_.store(false);
    throw;
  }
}

void RespServer::stop() noexcept {
  if (implementation_) {
    implementation_->stop();
  }
  started_.store(false);
}

bool RespServer::isRunning() const noexcept {
  return started_.load() && implementation_->isRunning();
}

std::uint16_t RespServer::boundPort() const noexcept {
  return implementation_->port();
}

std::size_t RespServer::activeSessionCount() const {
  return implementation_->activeSessionCount();
}

RespServer::Metrics RespServer::metrics() const noexcept {
  return implementation_->snapshot();
}

} // namespace themis::network

#endif
