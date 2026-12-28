#include <gtest/gtest.h>

#include "cdc/kafka_cdc_producer.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "server/http_server.h"
#include "server/host_readiness.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <string>
#include <utility>

namespace {

using themis::cdc::KafkaCDCBackend;
using themis::cdc::KafkaProducerAvailability;
using themis::cdc::KafkaProducerConfig;
using themis::server::HttpServer;

struct BackendState {
    std::atomic<int> starts{0};
    std::atomic<int> stops{0};
    std::atomic<int> flushes{0};
    bool start_result{true};
    bool fail_delivery{false};
    std::mutex flush_mutex;
    std::condition_variable flush_changed;
    bool block_flush{false};
    bool flush_entered{false};
    bool release_flush{false};
    bool block_start{false};
    bool start_entered{false};
    bool release_start{false};
};

class InjectedHostKafkaBackend final : public KafkaCDCBackend {
public:
    explicit InjectedHostKafkaBackend(std::shared_ptr<BackendState> state)
        : state_(std::move(state)) {}

    bool deliveryCapable() const noexcept override { return true; }

    bool start(const KafkaProducerConfig&, DeliveryCallback callback,
               std::string& error) override {
        callback_ = std::move(callback);
        state_->starts.fetch_add(1, std::memory_order_relaxed);
        if (state_->block_start) {
            std::unique_lock lock(state_->flush_mutex);
            state_->start_entered = true;
            state_->flush_changed.notify_all();
            state_->flush_changed.wait(
                lock, [&] { return state_->release_start; });
        }
        if (!state_->start_result) {
            error = "deterministic injected startup failure";
            return false;
        }
        return true;
    }

    void stop() noexcept override {
        state_->stops.fetch_add(1, std::memory_order_relaxed);
    }

    EnqueueResult enqueue(const std::string&, const std::string&,
                          const std::string&, uint64_t sequence,
                          bool checkpoint) override {
        std::lock_guard lock(mutex_);
        sequence_ = sequence;
        checkpoint_ = checkpoint;
        return EnqueueResult::Accepted;
    }

    void poll(int) override {
        DeliveryCallback callback;
        uint64_t sequence = 0;
        bool checkpoint = false;
        {
            std::lock_guard lock(mutex_);
            if (state_->fail_delivery && !failed_) {
                failed_ = true;
                callback = callback_;
                sequence = sequence_;
                checkpoint = checkpoint_;
            }
        }
        if (callback) {
            callback(sequence, checkpoint, "deterministic runtime failure");
        }
    }

    bool flush(int) override {
        state_->flushes.fetch_add(1, std::memory_order_relaxed);
        if (state_->block_flush) {
            std::unique_lock lock(state_->flush_mutex);
            state_->flush_entered = true;
            state_->flush_changed.notify_all();
            state_->flush_changed.wait(
                lock, [&] { return state_->release_flush; });
        }
        return true;
    }

    size_t queuedMessages() const override { return 0; }

private:
    std::shared_ptr<BackendState> state_;
    DeliveryCallback callback_;
    std::mutex mutex_;
    uint64_t sequence_{0};
    bool checkpoint_{false};
    bool failed_{false};
};

} // namespace

namespace themis::server {
struct KafkaHttpTestAccess {
    static bool registerCancellation(
        HttpServer& server, std::function<bool()> cancellation) {
        return server.registerSessionCancellation(std::move(cancellation));
    }

    static uint64_t recordEvent(HttpServer& server) {
        themis::Changefeed::ChangeEvent event;
        event.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
        event.key = "orders:runtime-failure";
        event.value = R"({"id":1})";
        return server.changefeed_->recordEvent(event).sequence;
    }

    static std::size_t cancellationCount(HttpServer& server) {
        std::lock_guard lock(server.session_cancellation_mutex_);
        return server.session_cancellations_.size();
    }

    static bool kafkaReady(const HttpServer& server) {
        return server.kafkaCDCReady();
    }

    static std::unique_lock<std::mutex> holdLifecycle(HttpServer& server) {
        return std::unique_lock<std::mutex>(server.lifecycle_mutex_);
    }

    static void setRunning(HttpServer& server, bool running) {
        server.running_.store(running, std::memory_order_release);
    }
};
} // namespace themis::server

namespace {

class KafkaHostLifecycleTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
            ("themis-cdc-kafka-host-" +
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
    }

    void TearDown() override {
        if (server_) {
            server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        storage_->close();
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    HttpServer::Config config(bool kafka_enabled) {
        HttpServer::Config result("127.0.0.1", 0, 1);
        result.feature_cdc = true;
        result.enable_kafka_cdc = kafka_enabled;
        result.health_error_service_enabled = false;
        result.graceful_shutdown_timeout_ms = 20;
        result.kafka_cdc.poll_interval_ms = 5;
        result.kafka_cdc.broker_startup_timeout_ms = 10;
        result.kafka_cdc.delivery_timeout_ms = 100;
        result.kafka_cdc.flush_timeout_ms = 10;
        return result;
    }

    std::filesystem::path path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> transactions_;
    std::unique_ptr<HttpServer> server_;
};

TEST_F(KafkaHostLifecycleTest, DisabledConfigDoesNotConstructBackendOrProducer) {
    auto state = std::make_shared<BackendState>();
    auto host_config = config(false);
    host_config.kafka_cdc_backend_factory = [state] {
        state->starts.fetch_add(100, std::memory_order_relaxed);
        return std::make_unique<InjectedHostKafkaBackend>(state);
    };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);

    EXPECT_EQ(state->starts.load(), 0);
    EXPECT_FALSE(server_->kafkaCDCStatus().has_value());
}

TEST_F(KafkaHostLifecycleTest, EnabledConfigStartsAndDrainsOneProducer) {
    auto state = std::make_shared<BackendState>();
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);

    ASSERT_NO_THROW(server_->start());
    ASSERT_TRUE(server_->kafkaCDCStatus().has_value());
    EXPECT_EQ(server_->kafkaCDCStatus()->availability,
              KafkaProducerAvailability::Ready);
    EXPECT_EQ(state->starts.load(), 1);

    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    EXPECT_EQ(state->flushes.load(), 1);
    EXPECT_GE(state->stops.load(), 1);
    EXPECT_FALSE(server_->kafkaCDCStatus()->running);
}

TEST_F(KafkaHostLifecycleTest, UnavailableConfiguredBackendFailsStartup) {
    auto state = std::make_shared<BackendState>();
    state->start_result = false;
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);

    EXPECT_THROW(server_->start(), std::runtime_error);
    EXPECT_EQ(state->starts.load(), 1);
    ASSERT_TRUE(server_->kafkaCDCStatus().has_value());
    EXPECT_EQ(server_->kafkaCDCStatus()->availability,
              KafkaProducerAvailability::Unavailable);
}

TEST_F(KafkaHostLifecycleTest, KafkaRequiresOwningCDCFeature) {
    auto host_config = config(true);
    host_config.feature_cdc = false;
    EXPECT_THROW(
        server_ = std::make_unique<HttpServer>(
            host_config, storage_, secondary_, graph_, vector_, transactions_),
        std::invalid_argument);
}

TEST_F(KafkaHostLifecycleTest, StopRejectsAndCancelsLateSessionRegistration) {
    auto state = std::make_shared<BackendState>();
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);
    ASSERT_NO_THROW(server_->start());

    std::atomic<int> cancellations{0};
    ASSERT_TRUE(themis::server::KafkaHttpTestAccess::registerCancellation(
        *server_, [&] {
            cancellations.fetch_add(1, std::memory_order_relaxed);
            return true;
        }));
    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    EXPECT_GE(cancellations.load(), 1);
    EXPECT_EQ(
        themis::server::KafkaHttpTestAccess::cancellationCount(*server_), 1u);

    EXPECT_FALSE(themis::server::KafkaHttpTestAccess::registerCancellation(
        *server_, [&] {
            cancellations.fetch_add(1, std::memory_order_relaxed);
            return false;
        }));
    EXPECT_GE(cancellations.load(), 2);
}

TEST_F(KafkaHostLifecycleTest,
       SessionRegistrationDoesNotWaitOnStartupLifecycleMutex) {
    server_ = std::make_unique<HttpServer>(
        config(false), storage_, secondary_, graph_, vector_, transactions_);
    themis::server::KafkaHttpTestAccess::setRunning(*server_, true);
    auto lifecycle = themis::server::KafkaHttpTestAccess::holdLifecycle(*server_);
    auto registration = std::async(std::launch::async, [&] {
        return themis::server::KafkaHttpTestAccess::registerCancellation(
            *server_, [] { return false; });
    });
    EXPECT_EQ(
        registration.wait_for(std::chrono::seconds(1)),
        std::future_status::ready);
    lifecycle.unlock();
    themis::server::KafkaHttpTestAccess::setRunning(*server_, false);
}

TEST_F(KafkaHostLifecycleTest, CompletedRegistrationsAreCleaned) {
    auto state = std::make_shared<BackendState>();
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);
    ASSERT_NO_THROW(server_->start());

    ASSERT_TRUE(themis::server::KafkaHttpTestAccess::registerCancellation(
        *server_, [] { return false; }));
    ASSERT_TRUE(themis::server::KafkaHttpTestAccess::registerCancellation(
        *server_, [] { return true; }));
    EXPECT_EQ(
        themis::server::KafkaHttpTestAccess::cancellationCount(*server_), 1u);
}

TEST_F(KafkaHostLifecycleTest, RuntimeFailureUpdatesReadinessAndStatusMetrics) {
    auto state = std::make_shared<BackendState>();
    state->fail_delivery = true;
    auto readiness = std::make_shared<themis::server::HostReadiness>();
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);
    server_->setHostReadiness(readiness);
    ASSERT_NO_THROW(server_->start());
    themis::server::KafkaHttpTestAccess::recordEvent(*server_);

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (std::chrono::steady_clock::now() < deadline &&
           server_->kafkaCDCStatus()->availability !=
               KafkaProducerAvailability::Failed) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    const auto status = server_->kafkaCDCStatus();
    ASSERT_TRUE(status.has_value());
    EXPECT_EQ(status->availability, KafkaProducerAvailability::Failed);
    EXPECT_GT(status->error_total, 0u);
    const auto snapshot = readiness->snapshot();
    EXPECT_FALSE(snapshot["ready"].get<bool>());
    EXPECT_EQ(
        snapshot["components"]["transport.kafka_cdc"]["state"],
        "failed");
}

TEST_F(KafkaHostLifecycleTest, ReadinessTracksStartingAndOrderlyStop) {
    auto state = std::make_shared<BackendState>();
    state->block_start = true;
    auto readiness = std::make_shared<themis::server::HostReadiness>();
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);
    server_->setHostReadiness(readiness);
    auto startup = std::async(std::launch::async, [&] { server_->start(); });
    {
        std::unique_lock lock(state->flush_mutex);
        ASSERT_TRUE(state->flush_changed.wait_for(
            lock, std::chrono::seconds(3),
            [&] { return state->start_entered; }));
    }
    EXPECT_EQ(
        readiness->snapshot()["components"]["transport.kafka_cdc"]["state"],
        "pending");
    {
        std::lock_guard lock(state->flush_mutex);
        state->release_start = true;
    }
    state->flush_changed.notify_all();
    ASSERT_EQ(startup.wait_for(std::chrono::seconds(3)),
              std::future_status::ready);
    EXPECT_TRUE(themis::server::KafkaHttpTestAccess::kafkaReady(*server_));
    EXPECT_EQ(
        readiness->snapshot()["components"]["transport.kafka_cdc"]["state"],
        "ready");

    server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    EXPECT_FALSE(themis::server::KafkaHttpTestAccess::kafkaReady(*server_));
    const auto component =
        readiness->snapshot()["components"]["transport.kafka_cdc"];
    EXPECT_EQ(component["enabled"], false);
    EXPECT_EQ(component["state"], "disabled");
}

TEST_F(KafkaHostLifecycleTest, KafkaReadyMetricIsFalseDuringStopFlush) {
    auto state = std::make_shared<BackendState>();
    state->block_flush = true;
    auto host_config = config(true);
    host_config.kafka_cdc_backend_factory =
        [state] { return std::make_unique<InjectedHostKafkaBackend>(state); };
    server_ = std::make_unique<HttpServer>(
        host_config, storage_, secondary_, graph_, vector_, transactions_);
    server_->start();
    auto shutdown = std::async(std::launch::async, [&] {
        server_->stop(HttpServer::StorageShutdownPolicy::DeferToHost);
    });
    {
        std::unique_lock lock(state->flush_mutex);
        ASSERT_TRUE(state->flush_changed.wait_for(
            lock, std::chrono::seconds(3),
            [&] { return state->flush_entered; }));
    }
    EXPECT_FALSE(themis::server::KafkaHttpTestAccess::kafkaReady(*server_));
    {
        std::lock_guard lock(state->flush_mutex);
        state->release_flush = true;
    }
    state->flush_changed.notify_all();
    ASSERT_EQ(shutdown.wait_for(std::chrono::seconds(3)),
              std::future_status::ready);
}

TEST(KafkaHostConfigTest, RejectsUnknownAndMisspelledCDCKeys) {
    nlohmann::json root{
        {"cdc", {
            {"kafak", {
                {"enabled", true}
            }}
        }}
    };
    EXPECT_THROW(
        themis::server::detail::validateKafkaCDCConfigKeys(root),
        std::invalid_argument);

    root = {
        {"cdc", {
            {"kafka", {
                {"enabled", true},
                {"brokerss", "localhost:9092"}
            }}
        }}
    };
    EXPECT_THROW(
        themis::server::detail::validateKafkaCDCConfigKeys(root),
        std::invalid_argument);
}

} // namespace

