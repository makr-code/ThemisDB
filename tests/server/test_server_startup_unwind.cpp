#include <gtest/gtest.h>

#include "cdc/kafka_cdc_producer.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/host_readiness.h"
#include "server/http_server.h"
#include "server/process_worker_stop.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace themis::server {

struct HttpServerLifecycleTestAccess {
    static void setFaultInjector(
        std::function<void(HttpServer::StartupPhase)> injector) {
        std::lock_guard lock(HttpServer::startup_fault_injector_mutex_);
        HttpServer::startup_fault_injector_ = std::move(injector);
    }

    static void setShutdownFaultInjector(
        std::function<void(HttpServer::ShutdownPhase)> injector) {
        std::lock_guard lock(HttpServer::startup_fault_injector_mutex_);
        HttpServer::shutdown_fault_injector_ = std::move(injector);
    }

    static bool isRunning(const HttpServer& server) {
        return server.running_.load(std::memory_order_acquire);
    }

    static bool acceptorOpen(const HttpServer& server) {
        return server.acceptor_.is_open();
    }

    static std::size_t workerCount(const HttpServer& server) {
        return server.threads_.size();
    }

    static std::uint64_t activeConnections(const HttpServer& server) {
        return server.active_connections_.load(std::memory_order_acquire);
    }

    static std::size_t cancellationEntries(HttpServer& server) {
        std::lock_guard lock(server.session_cancellation_mutex_);
        return server.session_cancellations_.size();
    }

    static bool registerCancellation(
        HttpServer& server,
        std::shared_ptr<int> lifetime) {
        std::weak_ptr<int> weak = lifetime;
        return server.registerSessionCancellation(
            [weak] { return !weak.expired(); },
            [weak] { return !weak.expired(); });
    }

    static void failLifecycle(HttpServer& server) {
        std::lock_guard lock(server.lifecycle_mutex_);
        server.lifecycle_state_ = HttpServer::LifecycleState::Failed;
        server.lifecycle_cv_.notify_all();
    }
};

} // namespace themis::server

namespace {

using themis::cdc::KafkaCDCBackend;
using themis::cdc::KafkaProducerConfig;
using themis::server::HostReadiness;
using themis::server::HttpServer;
using themis::server::HttpServerLifecycleTestAccess;

struct BackendState {
    std::atomic<int> starts{0};
    std::atomic<int> stops{0};
};

class CountingKafkaBackend final : public KafkaCDCBackend {
public:
    explicit CountingKafkaBackend(std::shared_ptr<BackendState> state)
        : state_(std::move(state)) {}

    bool deliveryCapable() const noexcept override { return true; }

    bool start(const KafkaProducerConfig&, DeliveryCallback,
               std::string&) override {
        state_->starts.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    void stop() noexcept override {
        state_->stops.fetch_add(1, std::memory_order_relaxed);
    }

    EnqueueResult enqueue(const std::string&, const std::string&,
                          const std::string&, uint64_t, bool) override {
        return EnqueueResult::Failed;
    }

    void poll(int) override {}
    bool flush(int) override { return true; }
    size_t queuedMessages() const override { return 0; }

private:
    std::shared_ptr<BackendState> state_;
};

uint16_t reserveLoopbackPort() {
    boost::asio::io_context context;
    boost::asio::ip::tcp::acceptor acceptor(
        context, boost::asio::ip::tcp::endpoint(
                     boost::asio::ip::make_address("127.0.0.1"), 0));
    return acceptor.local_endpoint().port();
}

void expectPortAvailable(uint16_t port) {
    boost::asio::io_context context;
    boost::asio::ip::tcp::acceptor acceptor(context);
    boost::system::error_code error;
    acceptor.open(boost::asio::ip::tcp::v4(), error);
    ASSERT_FALSE(error) << error.message();
    acceptor.set_option(boost::asio::socket_base::reuse_address(true), error);
    ASSERT_FALSE(error) << error.message();
    acceptor.bind(boost::asio::ip::tcp::endpoint(
                     boost::asio::ip::make_address("127.0.0.1"), port),
                 error);
    EXPECT_FALSE(error) << "startup resource still owns port " << port << ": "
                        << error.message();
}

class ServerStartupUnwindTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis-server-startup-unwind-" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch()
                                .count()));
        std::filesystem::remove_all(path_);

        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = path_.string();
        db_config.merge_operator_preset =
            themis::RocksDBWrapper::Config::MergeOperatorPreset::
                SequenceU64Increment;
        storage_ = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(storage_->open());
        secondary_ =
            std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        transactions_ = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_, *graph_, *vector_);
        readiness_ = std::make_shared<HostReadiness>();
    }

    void TearDown() override {
        HttpServerLifecycleTestAccess::setFaultInjector({});
        HttpServerLifecycleTestAccess::setShutdownFaultInjector({});
        if (server_) {
            server_->stop(
                HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        transactions_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        (void)storage_->close();
        storage_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    HttpServer::Config config() const {
        HttpServer::Config result("127.0.0.1", reserveLoopbackPort(), 2);
        result.health_error_service_enabled = false;
        result.graceful_shutdown_timeout_ms = 20;
        result.host_readiness = readiness_;
        return result;
    }

    void injectFailureAt(HttpServer::StartupPhase failure_phase) {
        HttpServerLifecycleTestAccess::setFaultInjector(
            [failure_phase](HttpServer::StartupPhase phase) {
                if (phase == failure_phase) {
                    throw std::runtime_error("deterministic startup failure");
                }
            });
    }

    void construct() {
        server_ = std::make_unique<HttpServer>(
            config_, storage_, secondary_, graph_, vector_, transactions_);
    }

    void expectFailedReadiness() const {
        const auto snapshot = readiness_->snapshot();
        EXPECT_FALSE(snapshot.at("ready").get<bool>());
        EXPECT_EQ("failed",
                  snapshot.at("components")
                      .at("transport.http")
                      .at("state")
                      .get<std::string>());
    }

    HttpServer::Config config_ = [] { return HttpServer::Config(); }();
    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> transactions_;
    std::shared_ptr<HostReadiness> readiness_;
    std::unique_ptr<HttpServer> server_;
};

TEST_F(ServerStartupUnwindTest, ConstructorFailureUnwindsOwnedWorkersAndMarksReadiness) {
    config_ = config();
    injectFailureAt(HttpServer::StartupPhase::ConstructorWorkersStarted);

    EXPECT_THROW(construct(), std::runtime_error);
    HttpServerLifecycleTestAccess::setFaultInjector({});
    EXPECT_TRUE(storage_->isOpen());
    expectFailedReadiness();
}

TEST_F(ServerStartupUnwindTest, KafkaFailureClosesListenerAndIdempotentlyStopsProducer) {
    config_ = config();
    config_.feature_cdc = true;
    config_.enable_kafka_cdc = true;
    auto state = std::make_shared<BackendState>();
    config_.kafka_cdc_backend_factory =
        [state] { return std::make_unique<CountingKafkaBackend>(state); };
    construct();
    injectFailureAt(HttpServer::StartupPhase::KafkaStarted);
    const auto port = config_.port;

    EXPECT_THROW(server_->start(), std::runtime_error);
    EXPECT_FALSE(HttpServerLifecycleTestAccess::isRunning(*server_));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    EXPECT_TRUE(
        HttpServerLifecycleTestAccess::workerCount(*server_) == 0);
    EXPECT_EQ(1, state->starts.load(std::memory_order_relaxed));
    EXPECT_EQ(1, state->stops.load(std::memory_order_relaxed));
    expectFailedReadiness();
    expectPortAvailable(port);

    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    EXPECT_EQ(1, state->stops.load(std::memory_order_relaxed));
}

TEST_F(ServerStartupUnwindTest, WorkerPoolFailureJoinsAllThreadsAndReleasesListener) {
    config_ = config();
    construct();
    injectFailureAt(HttpServer::StartupPhase::WorkerThreadsStarted);
    const auto port = config_.port;

    EXPECT_THROW(server_->start(), std::runtime_error);
    EXPECT_FALSE(HttpServerLifecycleTestAccess::isRunning(*server_));
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::workerCount(*server_));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    expectFailedReadiness();
    expectPortAvailable(port);
}

TEST_F(ServerStartupUnwindTest, LateAcceptanceFailureRejectsAndDrainsAcceptedSession) {
    config_ = config();
    construct();
    std::promise<void> checkpoint_entered;
    std::promise<void> release_checkpoint;
    auto entered = checkpoint_entered.get_future();
    auto released = release_checkpoint.get_future().share();
    HttpServerLifecycleTestAccess::setFaultInjector(
        [&checkpoint_entered, released](HttpServer::StartupPhase phase) {
            if (phase == HttpServer::StartupPhase::WorkerThreadsStarted) {
                checkpoint_entered.set_value();
                released.wait();
                throw std::runtime_error("late startup acceptance failure");
            }
        });

    std::atomic<bool> failed{false};
    std::thread startup([&] {
        try {
            server_->start();
        } catch (const std::runtime_error&) {
            failed.store(true, std::memory_order_release);
        }
    });
    entered.wait();
    boost::asio::io_context context;
    boost::asio::ip::tcp::socket client(context);
    client.connect(boost::asio::ip::tcp::endpoint(
        boost::asio::ip::make_address("127.0.0.1"), config_.port));
    for (int attempt = 0;
         attempt < 100 &&
         HttpServerLifecycleTestAccess::activeConnections(*server_) == 0;
         ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_GT(HttpServerLifecycleTestAccess::activeConnections(*server_), 0U);

    release_checkpoint.set_value();
    startup.join();
    EXPECT_TRUE(failed.load(std::memory_order_acquire));
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::activeConnections(*server_));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::workerCount(*server_));
    expectFailedReadiness();
    expectPortAvailable(config_.port);
}

TEST_F(ServerStartupUnwindTest, HealthStageFailureStopsHealthAndEarlierWorkerStages) {
    config_ = config();
    config_.health_error_service_enabled = true;
    config_.health_error_service_port = reserveLoopbackPort();
    construct();
    injectFailureAt(HttpServer::StartupPhase::HealthServiceStarted);
    const auto http_port = config_.port;
    const auto health_port = config_.health_error_service_port;

    EXPECT_THROW(server_->start(), std::runtime_error);
    EXPECT_FALSE(HttpServerLifecycleTestAccess::isRunning(*server_));
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::workerCount(*server_));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    expectFailedReadiness();
    expectPortAvailable(http_port);
    expectPortAvailable(health_port);
}

TEST(ProcessStartupLifecycleTest, EveryPhaseFaultUnwindsAcquiredResourcesInReverseOrder) {
    using themis::server::detail::ProcessStartupLifecycle;
    using themis::server::detail::ProcessStartupPhase;

    const std::vector<std::pair<ProcessStartupPhase, std::string>> phases{
        {ProcessStartupPhase::HsmProvider, "security.hsm"},
        {ProcessStartupPhase::WalOutboxRelay, "worker.entity_wal_outbox"},
        {ProcessStartupPhase::WalShipper, "worker.wal_shipper"},
        {ProcessStartupPhase::HandlerProviders, "provider.handlers"},
        {ProcessStartupPhase::ShardRepair, "provider.shard_repair"},
        {ProcessStartupPhase::GrpcTransport, "transport.grpc"},
        {ProcessStartupPhase::Resp3Transport, "transport.resp3"},
        {ProcessStartupPhase::PostgresTransport, "transport.postgres"},
        {ProcessStartupPhase::RetentionWorker, "worker.retention"},
        {ProcessStartupPhase::HttpTransport, "transport.http"},
    };

    for (std::size_t failure_index = 0;
         failure_index < phases.size();
         ++failure_index) {
        SCOPED_TRACE(failure_index);
        auto readiness = std::make_shared<HostReadiness>();
        std::vector<bool> live(phases.size(), false);
        std::vector<std::size_t> cleanup_order;
        {
            ProcessStartupLifecycle lifecycle(
                readiness,
                [failure_phase = phases[failure_index].first](
                    ProcessStartupPhase phase) {
                    if (phase == failure_phase) {
                        throw std::runtime_error(
                            "deterministic process startup failure");
                    }
                });

            for (std::size_t acquired_index = 0;
                 acquired_index <= failure_index;
                 ++acquired_index) {
                readiness->declare(phases[acquired_index].second, true);
                live[acquired_index] = true;
                lifecycle.acquire(
                    phases[acquired_index].second,
                    [&live, &cleanup_order, acquired_index] {
                        live[acquired_index] = false;
                        cleanup_order.push_back(acquired_index);
                    });
                if (acquired_index == failure_index) {
                    EXPECT_THROW(
                        lifecycle.afterPhase(
                            phases[acquired_index].first,
                            phases[acquired_index].second),
                        std::runtime_error);
                } else {
                    EXPECT_NO_THROW(lifecycle.afterPhase(
                        phases[acquired_index].first,
                        phases[acquired_index].second));
                }
            }

            EXPECT_FALSE(readiness->isReady());
            EXPECT_EQ(
                "failed",
                readiness->snapshot()["components"]
                    [phases[failure_index].second]["state"]
                        .get<std::string>());
            lifecycle.rollback();
            EXPECT_EQ(0U, lifecycle.pendingCleanupCount());
            lifecycle.rollback();
        }

        ASSERT_EQ(failure_index + 1, cleanup_order.size());
        for (std::size_t index = 0; index <= failure_index; ++index) {
            EXPECT_EQ(failure_index - index, cleanup_order[index]);
            EXPECT_FALSE(live[failure_index - index]);
        }
    }
}

TEST(ProcessStartupLifecycleTest,
     StopsWorkersAndServicesBeforeReleasingTheirProviders) {
    using themis::server::detail::ProcessStartupLifecycle;
    using themis::server::detail::ProcessStartupPhase;

    struct State {
        int active_workers{1};
        bool service_live{true};
        bool provider_live{true};
        bool storage_lease_live{true};
    } state;
    auto readiness = std::make_shared<HostReadiness>();
    readiness->declare("provider.handlers", true);
    std::vector<std::string> cleanup_order;

    {
        ProcessStartupLifecycle lifecycle(readiness);
        lifecycle.acquire("storage", [&] {
            EXPECT_EQ(0, state.active_workers);
            EXPECT_FALSE(state.service_live);
            EXPECT_TRUE(state.provider_live);
            state.storage_lease_live = false;
            cleanup_order.emplace_back("storage");
        });
        lifecycle.acquire("provider", [&] {
            EXPECT_EQ(0, state.active_workers);
            EXPECT_FALSE(state.service_live);
            EXPECT_TRUE(state.storage_lease_live);
            state.provider_live = false;
            cleanup_order.emplace_back("provider");
        });
        lifecycle.acquire("service", [&] {
            EXPECT_EQ(0, state.active_workers);
            EXPECT_TRUE(state.provider_live);
            EXPECT_TRUE(state.storage_lease_live);
            state.service_live = false;
            cleanup_order.emplace_back("service");
        });
        lifecycle.acquire("worker", [&] {
            EXPECT_TRUE(state.service_live);
            EXPECT_TRUE(state.provider_live);
            state.active_workers = 0;
            cleanup_order.emplace_back("worker");
        });
        lifecycle.afterPhase(
            ProcessStartupPhase::HttpTransport, "provider.handlers");
    }

    EXPECT_EQ(
        std::vector<std::string>(
            {"worker", "service", "provider", "storage"}),
        cleanup_order);
    EXPECT_EQ(0, state.active_workers);
    EXPECT_FALSE(state.service_live);
    EXPECT_FALSE(state.provider_live);
    EXPECT_FALSE(state.storage_lease_live);
    EXPECT_FALSE(readiness->isReady());
}

TEST(ProcessStartupLifecycleTest,
     CleanupContinuesAfterAnOwnerReportsAnErrorAndRemainsIdempotent) {
    using themis::server::detail::ProcessStartupLifecycle;

    int cleanup_calls = 0;
    int dependency_releases = 0;
    ProcessStartupLifecycle lifecycle(std::make_shared<HostReadiness>());
    lifecycle.acquire("dependency", [&] { ++dependency_releases; });
    lifecycle.acquire("failing-owner", [&] {
        ++cleanup_calls;
        throw std::runtime_error("cleanup error");
    });

    EXPECT_NO_THROW(lifecycle.rollback());
    EXPECT_NO_THROW(lifecycle.rollback());
    EXPECT_EQ(1, cleanup_calls);
    EXPECT_EQ(1, dependency_releases);
}

TEST_F(ServerStartupUnwindTest, ConcurrentStopWaitsForInProgressStopCompletion) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());

    std::promise<void> cleanup_entered;
    std::promise<void> release_cleanup;
    auto cleanup_entered_future = cleanup_entered.get_future();
    auto release_cleanup_future = release_cleanup.get_future().share();
    HttpServerLifecycleTestAccess::setShutdownFaultInjector(
        [&cleanup_entered, release_cleanup_future](
            HttpServer::ShutdownPhase phase) {
            if (phase == HttpServer::ShutdownPhase::BeforeIntakeStop) {
                cleanup_entered.set_value();
                release_cleanup_future.wait();
            }
        });

    std::promise<void> first_done;
    std::thread first([&] {
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
        first_done.set_value();
    });
    cleanup_entered_future.wait();
    std::atomic<bool> second_done{false};
    std::thread second([&] {
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
        second_done.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(second_done.load(std::memory_order_acquire));

    release_cleanup.set_value();
    first.join();
    second.join();
    first_done.get_future().wait();
    EXPECT_TRUE(second_done.load(std::memory_order_acquire));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::isRunning(*server_));
}

TEST_F(ServerStartupUnwindTest, StopFailureIsRetryable) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());
    std::atomic<int> attempts{0};
    HttpServerLifecycleTestAccess::setShutdownFaultInjector(
        [&attempts](HttpServer::ShutdownPhase phase) {
            if (phase == HttpServer::ShutdownPhase::BeforeIntakeStop &&
                attempts.fetch_add(1, std::memory_order_relaxed) == 0) {
                throw std::runtime_error("deterministic cleanup failure");
            }
        });

    EXPECT_THROW(
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost),
        std::runtime_error);
    EXPECT_TRUE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    EXPECT_NO_THROW(
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::workerCount(*server_));
}

TEST_F(ServerStartupUnwindTest, DestructorRetriesInterruptedCleanupBeforeReleasingMembers) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());
    const auto port = config_.port;
    std::atomic<int> attempts{0};
    HttpServerLifecycleTestAccess::setShutdownFaultInjector(
        [&attempts](HttpServer::ShutdownPhase phase) {
            if (phase == HttpServer::ShutdownPhase::BeforeIntakeStop &&
                attempts.fetch_add(1, std::memory_order_relaxed) == 0) {
                throw std::runtime_error("deterministic destructor cleanup failure");
            }
        });

    EXPECT_THROW(
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost),
        std::runtime_error);
    server_.reset();
    expectPortAvailable(port);
}

TEST_F(ServerStartupUnwindTest,
       DestructorDoesNotTerminateWhenCleanupFailsTwice) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());
    HttpServerLifecycleTestAccess::setShutdownFaultInjector(
        [](HttpServer::ShutdownPhase phase) {
            if (phase == HttpServer::ShutdownPhase::BeforeIntakeStop) {
                throw std::runtime_error("persistent cleanup failure");
            }
        });

    EXPECT_THROW(
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost),
        std::runtime_error);
    EXPECT_NO_THROW(server_.reset());
}

TEST_F(ServerStartupUnwindTest, StopWaitsForStartupToFinish) {
    config_ = config();
    construct();
    std::promise<void> startup_entered;
    std::promise<void> release_startup;
    auto entered = startup_entered.get_future();
    auto released = release_startup.get_future().share();
    HttpServerLifecycleTestAccess::setFaultInjector(
        [&startup_entered, released](HttpServer::StartupPhase phase) {
            if (phase == HttpServer::StartupPhase::ListenerStarted) {
                startup_entered.set_value();
                released.wait();
            }
        });

    std::thread startup([&] { server_->start(); });
    entered.wait();
    std::atomic<bool> stop_done{false};
    std::thread stopping([&] {
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
        stop_done.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(stop_done.load(std::memory_order_acquire));

    release_startup.set_value();
    startup.join();
    stopping.join();
    EXPECT_TRUE(stop_done.load(std::memory_order_acquire));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::isRunning(*server_));
}

TEST_F(ServerStartupUnwindTest, ConcurrentWaitReturnsOnlyAfterStopJoinsWorkers) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());

    std::atomic<bool> wait_done{false};
    std::thread waiter([&] {
        server_->wait();
        wait_done.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(wait_done.load(std::memory_order_acquire));

    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    waiter.join();
    EXPECT_TRUE(wait_done.load(std::memory_order_acquire));
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::workerCount(*server_));
}

TEST_F(ServerStartupUnwindTest, ExpiredCancellationEntriesArePrunedDuringChurn) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());
    for (int index = 0; index < 5000; ++index) {
        auto lifetime = std::make_shared<int>(index);
        EXPECT_TRUE(HttpServerLifecycleTestAccess::registerCancellation(
            *server_, lifetime));
    }
    EXPECT_LT(HttpServerLifecycleTestAccess::cancellationEntries(*server_), 5000U);

    auto live = std::make_shared<int>(5000);
    EXPECT_TRUE(HttpServerLifecycleTestAccess::registerCancellation(
        *server_, live));
    EXPECT_GE(HttpServerLifecycleTestAccess::cancellationEntries(*server_), 1U);
}

TEST_F(ServerStartupUnwindTest, WaitReturnsForFailedLifecycle) {
    config_ = config();
    construct();
    std::atomic<bool> returned{false};
    std::thread waiter([&] {
        server_->wait();
        returned.store(true, std::memory_order_release);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(returned.load(std::memory_order_acquire));
    HttpServerLifecycleTestAccess::failLifecycle(*server_);
    waiter.join();
    EXPECT_TRUE(returned.load(std::memory_order_acquire));
}

TEST_F(ServerStartupUnwindTest, IdleKeepaliveIsCancelledBeforeStopReturns) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());
    const auto port = config_.port;

    boost::asio::io_context context;
    boost::asio::ip::tcp::socket client(context);
    client.connect(boost::asio::ip::tcp::endpoint(
        boost::asio::ip::make_address("127.0.0.1"), port));
    for (int attempt = 0;
         attempt < 100 &&
         HttpServerLifecycleTestAccess::activeConnections(*server_) == 0;
         ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_GT(HttpServerLifecycleTestAccess::activeConnections(*server_), 0U);

    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    EXPECT_EQ(0U, HttpServerLifecycleTestAccess::workerCount(*server_));
    EXPECT_FALSE(HttpServerLifecycleTestAccess::acceptorOpen(*server_));
    expectPortAvailable(port);

    char byte = 0;
    boost::system::error_code error;
    client.read_some(boost::asio::buffer(&byte, 1), error);
    EXPECT_NE(boost::system::errc::success, error);
}

TEST_F(ServerStartupUnwindTest, DestructorCancelsIdleKeepalive) {
    config_ = config();
    construct();
    ASSERT_NO_THROW(server_->start());
    const auto port = config_.port;

    boost::asio::io_context context;
    boost::asio::ip::tcp::socket client(context);
    client.connect(boost::asio::ip::tcp::endpoint(
        boost::asio::ip::make_address("127.0.0.1"), port));
    for (int attempt = 0;
         attempt < 100 &&
         HttpServerLifecycleTestAccess::activeConnections(*server_) == 0;
         ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    ASSERT_GT(HttpServerLifecycleTestAccess::activeConnections(*server_), 0U);

    server_.reset();
    expectPortAvailable(port);
}

} // namespace
