#include <gtest/gtest.h>

#include "cdc/debezium_format.h"
#include "cdc/icdc_transport.h"
#include "cdc/kafka_cdc_producer.h"
#include "storage/rocksdb_wrapper.h"

#include <rocksdb/options.h>
#include <rocksdb/utilities/transaction_db.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using themis::Changefeed;
using themis::RocksDBWrapper;
using namespace themis::cdc;

class TestKafkaBackend final : public KafkaCDCBackend {
public:
    struct EnqueuedMessage {
        std::string topic;
        std::string key;
        std::string payload;
        uint64_t sequence{0};
        bool checkpoint_on_success{false};
        bool completed{false};
    };

    [[nodiscard]] bool deliveryCapable() const noexcept override {
        return capable;
    }

    [[nodiscard]] bool start(
        const KafkaProducerConfig&,
        DeliveryCallback callback,
        std::string& error) override {
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = std::move(callback);
        ++start_calls;
        if (!start_result) {
            error = "injected backend unavailable";
        }
        return start_result;
    }

    void stop() noexcept override {
        stopped.store(true, std::memory_order_release);
    }

    [[nodiscard]] EnqueueResult enqueue(
        const std::string& topic, const std::string& key,
        const std::string& payload, uint64_t sequence,
        bool checkpoint_on_success) override {
        EnqueueResult result;
        std::chrono::milliseconds delay{0};
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++enqueue_attempts;
            result = enqueue_result;
            delay = enqueue_delay;
        }
        if (delay.count() > 0) {
            std::this_thread::sleep_for(delay);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (result == EnqueueResult::Accepted) {
                messages_.push_back(
                    {topic, key, payload, sequence,
                     checkpoint_on_success, false});
                ++pending_count;
            }
            changed_.notify_all();
        }
        return result;
    }

    void poll(int timeout_ms) override {
        DeliveryCallback callback;
        uint64_t callback_sequence = 0;
        bool callback_checkpoint = false;
        std::chrono::milliseconds callback_delay{0};
        {
            std::unique_lock<std::mutex> lock(mutex_);
            changed_.wait_for(lock, std::chrono::milliseconds(
                                       std::max(1, std::min(timeout_ms, 5))));
            if (callback_from_poll_.has_value()) {
                callback_sequence = callback_from_poll_->sequence;
                callback_checkpoint =
                    callback_from_poll_->checkpoint_on_success;
                callback_delay = callback_from_poll_->delay;
                callback_from_poll_.reset();
                callback = callback_;
            }
        }
        if (callback) {
            std::this_thread::sleep_for(callback_delay);
            callback(callback_sequence, callback_checkpoint, "");
        }
    }

    void deliverDuringNextPoll(
        uint64_t sequence,
        std::chrono::milliseconds delay,
        bool checkpoint_on_success = true) {
        std::lock_guard<std::mutex> lock(mutex_);
        callback_from_poll_ = CallbackFromPoll{
            sequence, checkpoint_on_success, delay};
        changed_.notify_all();
    }

    [[nodiscard]] bool flush(int) override {
        return flush_result;
    }

    [[nodiscard]] size_t queuedMessages() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return pending_count;
    }

    [[nodiscard]] bool waitForEnqueueCount(
        size_t count,
        std::chrono::milliseconds timeout = std::chrono::milliseconds(2000))
        const {
        std::unique_lock<std::mutex> lock(mutex_);
        return changed_.wait_for(
            lock, timeout, [&] { return messages_.size() >= count; });
    }

    [[nodiscard]] bool waitForEnqueueAttempts(
        size_t count,
        std::chrono::milliseconds timeout = std::chrono::milliseconds(2000))
        const {
        std::unique_lock<std::mutex> lock(mutex_);
        return changed_.wait_for(
            lock, timeout, [&] { return enqueue_attempts >= count; });
    }

    [[nodiscard]] size_t messageCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return messages_.size();
    }

    [[nodiscard]] EnqueuedMessage message(size_t index) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return messages_.at(index);
    }

    void deliver(uint64_t sequence, std::string error = {}) {
        DeliveryCallback callback;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& message : messages_) {
                if (message.sequence == sequence && !message.completed) {
                    message.completed = true;
                    --pending_count;
                    callback = callback_;
                    break;
                }
            }
        }
        ASSERT_TRUE(callback) << "No pending injected Kafka message";
        const bool checkpoint = [this, sequence] {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& message : messages_) {
                if (message.sequence == sequence && message.completed) {
                    return message.checkpoint_on_success;
                }
            }
            return false;
        }();
        callback(sequence, checkpoint, error);
    }

    bool capable{true};
    std::chrono::milliseconds enqueue_delay{0};
    bool start_result{true};
    bool flush_result{true};
    EnqueueResult enqueue_result{EnqueueResult::Accepted};
    size_t start_calls{0};
    size_t enqueue_attempts{0};
    std::atomic<bool> stopped{false};

private:
    mutable std::mutex mutex_;
    mutable std::condition_variable changed_;
    DeliveryCallback callback_;
    std::vector<EnqueuedMessage> messages_;
    size_t pending_count{0};
    struct CallbackFromPoll {
        uint64_t sequence;
        bool checkpoint_on_success;
        std::chrono::milliseconds delay;
    };
    std::optional<CallbackFromPoll> callback_from_poll_;
};

template <typename Predicate>
[[nodiscard]] bool waitFor(Predicate&& predicate,
                           std::chrono::milliseconds timeout =
                               std::chrono::milliseconds(3000)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return predicate();
}

class KafkaCDCProducerTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix =
            std::to_string(std::chrono::steady_clock::now()
                               .time_since_epoch()
                               .count());
        path_ = std::filesystem::temp_directory_path() /
                ("themis-cdc-kafka-" + suffix);
        std::filesystem::create_directories(path_);
        reopenDatabase();
    }

    void TearDown() override {
        feed_.reset();
        db_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    void reopenDatabase() {
        feed_.reset();
        db_.reset();
        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        config.merge_operator_preset =
            RocksDBWrapper::Config::MergeOperatorPreset::
                SequenceU64Increment;
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        Changefeed::RetentionPolicy retention;
        retention.enabled = false;
        feed_ = std::make_unique<Changefeed>(
            db_->getDB(), nullptr, retention);
    }

    Changefeed::ChangeEvent makeEvent(std::string key) {
        Changefeed::ChangeEvent event;
        event.type = Changefeed::ChangeEventType::EVENT_PUT;
        event.key = std::move(key);
        event.value = R"({"value":42})";
        event.timestamp_ms = 1740000000000;
        return event;
    }

    KafkaProducerConfig fastConfig() {
        KafkaProducerConfig config;
        config.poll_interval_ms = 5;
        config.retry_backoff_ms = 1;
        config.broker_startup_timeout_ms = 10;
        config.delivery_timeout_ms = 5000;
        config.flush_timeout_ms = 50;
        return config;
    }

    std::filesystem::path path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<Changefeed> feed_;
};

TEST(KafkaCDCProducerContractTest, ConfigAndStatsDefaults) {
    KafkaProducerConfig config;
    EXPECT_EQ(config.brokers, "localhost:9092");
    EXPECT_EQ(config.topic_prefix, "themis.cdc.");
    EXPECT_TRUE(config.single_topic.empty());
    EXPECT_EQ(config.poll_interval_ms, 500u);
    EXPECT_EQ(config.broker_startup_timeout_ms, 5000u);
    EXPECT_EQ(config.delivery_timeout_ms, 10000u);
    EXPECT_EQ(config.max_delivery_retries, 3u);
    EXPECT_EQ(config.max_queue_messages, 1024u);
    EXPECT_EQ(config.checkpoint_id, "kafka-cdc-primary");

    KafkaProducerStats stats;
    EXPECT_FALSE(stats.delivery_capable);
    EXPECT_FALSE(stats.running);
    EXPECT_EQ(stats.checkpoint_sequence, 0u);
    EXPECT_EQ(stats.availability, KafkaProducerAvailability::Disabled);
}

TEST_F(KafkaCDCProducerTest, ImplementsExactICDCTransportContract) {
    static_assert(std::is_base_of_v<ICDCTransport, KafkaCDCProducer>);
    static_assert(std::is_same_v<
                  decltype(static_cast<bool (ICDCTransport::*)()>(
                      &ICDCTransport::start)),
                  bool (ICDCTransport::*)()>);
    static_assert(std::is_same_v<
                  decltype(static_cast<void (ICDCTransport::*)()>(
                      &ICDCTransport::stop)),
                  void (ICDCTransport::*)()>);
    static_assert(std::is_same_v<
                  decltype(static_cast<bool (ICDCTransport::*)(
                      const Changefeed::ChangeEvent&)>(
                      &ICDCTransport::publish)),
                  bool (ICDCTransport::*)(
                      const Changefeed::ChangeEvent&)>);

    auto backend = std::make_unique<TestKafkaBackend>();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));
    ICDCTransport& transport = producer;
    EXPECT_TRUE(transport.start());
    transport.stop();
}

TEST_F(KafkaCDCProducerTest, MissingBackendIsExplicitlyUnavailable) {
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr,
        std::unique_ptr<KafkaCDCBackend>{});
    EXPECT_FALSE(producer.start());
    EXPECT_FALSE(producer.deliveryCapable());
    EXPECT_EQ(producer.getStats().availability,
              KafkaProducerAvailability::Unavailable);
}

TEST_F(KafkaCDCProducerTest, BackendStartupFailureIsUnavailable) {
    auto backend = std::make_unique<TestKafkaBackend>();
    backend->start_result = false;
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));

    EXPECT_FALSE(producer.start());
    EXPECT_EQ(backend_ptr->start_calls, 1u);
    EXPECT_EQ(producer.getStats().availability,
              KafkaProducerAvailability::Unavailable);
    EXPECT_FALSE(producer.isReady());
}

TEST_F(KafkaCDCProducerTest, QueueAdmissionDoesNotAdvanceCheckpoint) {
    const auto recorded = feed_->recordEvent(makeEvent("orders:1"));
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    EXPECT_FALSE(feed_->loadConsumerCheckpoint("kafka-cdc-primary"));
    EXPECT_EQ(producer.getStats().checkpoint_sequence, 0u);

    backend_ptr->deliver(recorded.sequence);
    ASSERT_TRUE(waitFor([&] {
        return feed_->loadConsumerCheckpoint("kafka-cdc-primary")
                   .value_or(0) == recorded.sequence;
    }));
    EXPECT_EQ(producer.getStats().checkpoint_sequence, recorded.sequence);
}

TEST_F(KafkaCDCProducerTest, FailedDeliveryRetriesOnlyUntilBound) {
    const auto recorded = feed_->recordEvent(makeEvent("orders:retry"));
    auto config = fastConfig();
    config.max_delivery_retries = 1;
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    backend_ptr->deliver(recorded.sequence, "injected transient failure");
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(2));
    EXPECT_FALSE(feed_->loadConsumerCheckpoint(config.checkpoint_id));

    backend_ptr->deliver(recorded.sequence);
    ASSERT_TRUE(waitFor([&] {
        return feed_->loadConsumerCheckpoint(config.checkpoint_id)
                   .value_or(0) == recorded.sequence;
    }));
    EXPECT_EQ(backend_ptr->messageCount(), 2u);
}

TEST_F(KafkaCDCProducerTest, DeliveryRetryExhaustionFailsClosed) {
    const auto recorded = feed_->recordEvent(makeEvent("orders:exhaust"));
    auto config = fastConfig();
    config.max_delivery_retries = 2;
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    for (size_t expected = 1; expected <= 3; ++expected) {
        ASSERT_TRUE(backend_ptr->waitForEnqueueCount(expected));
        backend_ptr->deliver(recorded.sequence, "permanent failure");
    }
    ASSERT_TRUE(waitFor([&] {
        return producer.getStats().availability ==
               KafkaProducerAvailability::Failed;
    }));
    EXPECT_EQ(backend_ptr->messageCount(), 3u);
    EXPECT_FALSE(feed_->loadConsumerCheckpoint(config.checkpoint_id));
    EXPECT_FALSE(producer.isReady());
}

TEST_F(KafkaCDCProducerTest, MissingDeliveryCallbackTimesOutAndFailsClosed) {
    const auto recorded =
        feed_->recordEvent(makeEvent("orders:no-callback"));
    auto config = fastConfig();
    config.delivery_timeout_ms = 20;
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    ASSERT_TRUE(waitFor([&] {
        return producer.getStats().availability ==
               KafkaProducerAvailability::Failed;
    }));
    EXPECT_FALSE(producer.getStats().running);
    EXPECT_FALSE(producer.isReady());
    EXPECT_FALSE(feed_->loadConsumerCheckpoint(config.checkpoint_id));
    EXPECT_EQ(backend_ptr->messageCount(), 1u);
    EXPECT_NE(
        producer.getStats().last_error.find(
            std::to_string(recorded.sequence)),
        std::string::npos);
}

TEST_F(KafkaCDCProducerTest,
       LateCallbackAfterTimeoutCannotAdvanceCheckpointBeforeRestart) {
    const auto recorded =
        feed_->recordEvent(makeEvent("orders:late-callback"));
    auto config = fastConfig();
    config.delivery_timeout_ms = 20;
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    auto producer = std::make_unique<KafkaCDCProducer>(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer->start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    ASSERT_TRUE(waitFor([&] {
        return producer->getStats().availability ==
               KafkaProducerAvailability::Failed;
    }));

    backend_ptr->deliver(recorded.sequence);
    EXPECT_FALSE(feed_->loadConsumerCheckpoint(config.checkpoint_id));
    EXPECT_EQ(producer->getStats().availability,
              KafkaProducerAvailability::Failed);
    EXPECT_NE(
        producer->getStats().last_error.find("stale delivery callback"),
        std::string::npos);
    producer.reset();

    auto restarted_backend = std::make_unique<TestKafkaBackend>();
    auto* restarted_ptr = restarted_backend.get();
    producer = std::make_unique<KafkaCDCProducer>(
        feed_.get(), config, nullptr, std::move(restarted_backend));
    ASSERT_TRUE(producer->start());
    ASSERT_TRUE(restarted_ptr->waitForEnqueueCount(1));
    EXPECT_EQ(restarted_ptr->message(0).sequence, recorded.sequence);
    restarted_ptr->deliver(recorded.sequence);
    ASSERT_TRUE(waitFor([&] {
        return feed_->loadConsumerCheckpoint(config.checkpoint_id)
                   .value_or(0) == recorded.sequence;
    }));
}

TEST_F(KafkaCDCProducerTest,
       CallbackAfterDeadlineDuringPollCannotAdvanceCheckpoint) {
    const auto recorded =
        feed_->recordEvent(makeEvent("orders:late-during-poll"));
    auto config = fastConfig();
    config.delivery_timeout_ms = 5;
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    backend_ptr->deliverDuringNextPoll(
        recorded.sequence, std::chrono::milliseconds(20));
    ASSERT_TRUE(waitFor([&] {
        return producer.getStats().availability ==
               KafkaProducerAvailability::Failed;
    }));
    EXPECT_FALSE(feed_->loadConsumerCheckpoint(config.checkpoint_id));
    EXPECT_NE(
        producer.getStats().last_error.find("timed out"),
        std::string::npos);
}

TEST_F(KafkaCDCProducerTest,
       DeliveryTimeoutStartsAfterSuccessfulQueueAdmission) {
    const auto recorded =
        feed_->recordEvent(makeEvent("orders:slow-admission"));
    auto config = fastConfig();
    config.delivery_timeout_ms = 20;
    auto backend = std::make_unique<TestKafkaBackend>();
    backend->enqueue_delay = std::chrono::milliseconds(40);
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    backend_ptr->deliver(recorded.sequence);
    ASSERT_TRUE(waitFor([&] {
        return feed_->loadConsumerCheckpoint(config.checkpoint_id)
                   .value_or(0) == recorded.sequence;
    }));
}

TEST_F(KafkaCDCProducerTest, AutomaticInFlightWindowIsStrictlyBounded) {
    const auto first = feed_->recordEvent(makeEvent("orders:one"));
    const auto second = feed_->recordEvent(makeEvent("orders:two"));
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_EQ(backend_ptr->messageCount(), 1u);

    backend_ptr->deliver(first.sequence);
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(2));
    backend_ptr->deliver(second.sequence);
    ASSERT_TRUE(waitFor([&] {
        return producer.getStats().checkpoint_sequence == second.sequence;
    }));
}

TEST_F(KafkaCDCProducerTest, QueueSaturationUsesBoundedRetry) {
    auto config = fastConfig();
    config.max_delivery_retries = 2;
    auto backend = std::make_unique<TestKafkaBackend>();
    backend->enqueue_result = KafkaCDCBackend::EnqueueResult::QueueFull;
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    EXPECT_FALSE(producer.publish(makeEvent("manual:queue-full")));
    EXPECT_EQ(backend_ptr->enqueue_attempts, 3u);
    EXPECT_TRUE(producer.isReady());
}

TEST_F(KafkaCDCProducerTest, ManualPublishPreservesTopicAndPayload) {
    auto config = fastConfig();
    config.topic_prefix = "db.cdc.";
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    auto event = makeEvent("orders:42");
    event.sequence = 99;
    ASSERT_TRUE(producer.publish(event));
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    const auto message = backend_ptr->message(0);
    EXPECT_EQ(message.topic, "db.cdc.orders");
    EXPECT_EQ(message.key, "orders:42");
    EXPECT_EQ(message.sequence, 99u);
    EXPECT_FALSE(message.checkpoint_on_success);
    EXPECT_EQ(nlohmann::json::parse(message.payload)["key"], "orders:42");
}

TEST_F(KafkaCDCProducerTest, RestartResumesAfterDurableCheckpoint) {
    auto recorded = feed_->recordEvent(makeEvent("orders:before-restart"));
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    auto producer = std::make_unique<KafkaCDCProducer>(
        feed_.get(), fastConfig(), nullptr, std::move(backend));
    ASSERT_TRUE(producer->start());
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    backend_ptr->deliver(recorded.sequence);
    ASSERT_TRUE(waitFor([&] {
        return producer->getStats().checkpoint_sequence == recorded.sequence;
    }));
    producer.reset();

    reopenDatabase();
    recorded = feed_->recordEvent(makeEvent("orders:after-restart"));
    auto restarted_backend = std::make_unique<TestKafkaBackend>();
    auto* restarted_ptr = restarted_backend.get();
    producer = std::make_unique<KafkaCDCProducer>(
        feed_.get(), fastConfig(), nullptr, std::move(restarted_backend));
    ASSERT_TRUE(producer->start());
    ASSERT_TRUE(restarted_ptr->waitForEnqueueCount(1));
    EXPECT_EQ(restarted_ptr->message(0).sequence, recorded.sequence);
}

TEST_F(KafkaCDCProducerTest, RetentionGapFailsClosedAtStartup) {
    feed_->recordEvent(makeEvent("orders:expired"));
    feed_->recordEvent(makeEvent("orders:retained"));
    ASSERT_EQ(feed_->deleteOldEvents(2), 1u);

    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));
    EXPECT_FALSE(producer.start());
    EXPECT_EQ(backend_ptr->start_calls, 0u);
    EXPECT_EQ(producer.getStats().availability,
              KafkaProducerAvailability::Failed);
    EXPECT_NE(producer.getStats().last_error.find("expired"),
              std::string::npos);
}

TEST_F(KafkaCDCProducerTest, CorruptCheckpointFailsClosedAtStartup) {
    rocksdb::WriteOptions options;
    ASSERT_TRUE(db_->getDB()->Put(
        options,
        "changefeed_consumer_checkpoint:kafka-cdc-primary",
        "not-a-sequence").ok());

    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));
    EXPECT_FALSE(producer.start());
    EXPECT_EQ(backend_ptr->start_calls, 0u);
    EXPECT_EQ(producer.getStats().availability,
              KafkaProducerAvailability::Failed);
}

TEST_F(KafkaCDCProducerTest, CheckpointAheadOfFeedFailsClosedAtStartup) {
    feed_->recordEvent(makeEvent("orders:only"));
    ASSERT_TRUE(feed_->storeConsumerCheckpoint(
        "kafka-cdc-primary", 2));

    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), nullptr, std::move(backend));
    EXPECT_FALSE(producer.start());
    EXPECT_EQ(backend_ptr->start_calls, 0u);
    EXPECT_EQ(producer.getStats().availability,
              KafkaProducerAvailability::Failed);
}

TEST_F(KafkaCDCProducerTest, DebeziumPayloadUsesCollectionRouting) {
    auto config = fastConfig();
    config.use_debezium_format = true;
    config.debezium_config.server_name = "test-cluster";
    config.debezium_config.db_name = "testdb";
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), config, nullptr, std::move(backend));

    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(producer.publish(makeEvent("orders:42")));
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    const auto payload =
        nlohmann::json::parse(backend_ptr->message(0).payload);
    EXPECT_EQ(payload["payload"]["source"]["table"], "orders");
    EXPECT_EQ(payload["payload"]["source"]["name"], "test-cluster");
}

TEST_F(KafkaCDCProducerTest, MetricsTrackOnlyConfirmedDeliveriesAndErrors) {
    CDCMetrics metrics;
    auto backend = std::make_unique<TestKafkaBackend>();
    auto* backend_ptr = backend.get();
    KafkaCDCProducer producer(
        feed_.get(), fastConfig(), &metrics, std::move(backend));
    ASSERT_TRUE(producer.start());
    ASSERT_TRUE(producer.publish(makeEvent("manual:metrics")));
    ASSERT_TRUE(backend_ptr->waitForEnqueueCount(1));
    backend_ptr->deliver(0);

    ASSERT_TRUE(waitFor([&] {
        return metrics.kafka_delivered_total.load() == 1u;
    }));
    EXPECT_EQ(metrics.kafka_error_total.load(), 0u);
}

} // namespace
