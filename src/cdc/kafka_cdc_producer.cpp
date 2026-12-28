/**
 * @file kafka_cdc_producer.cpp
 * @brief Kafka CDC transport and durable delivery checkpoint implementation.
 */

#include "cdc/kafka_cdc_producer.h"

#include "utils/logger.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef THEMIS_ENABLE_KAFKA
#include <librdkafka/rdkafkacpp.h>
#endif

namespace themis {
namespace cdc {
namespace {

constexpr uint32_t kMaxConfigMilliseconds =
    static_cast<uint32_t>(std::numeric_limits<int>::max());
constexpr uint32_t kMaxDeliveryRetries = 1000;
constexpr uint32_t kMaxQueueMessages = 1000000;
constexpr int kPollChunkMs = 100;

[[nodiscard]] bool validCheckpointIdentifier(const std::string& checkpoint_id) {
    if (checkpoint_id.empty() || checkpoint_id.size() > 128) {
        return false;
    }
    return std::all_of(
        checkpoint_id.begin(), checkpoint_id.end(),
        [](unsigned char character) {
            return character >= 0x20 && character != 0x7f;
        });
}

[[nodiscard]] bool validateConfig(const KafkaProducerConfig& config,
                                  std::string& error) {
    if (config.brokers.empty()) {
        error = "Kafka broker list must not be empty";
        return false;
    }
    if (config.single_topic.empty() && config.topic_prefix.empty()) {
        error = "Kafka requires a single topic or non-empty topic prefix";
        return false;
    }
    if (config.single_topic.find_first_of(" \t\r\n") != std::string::npos ||
        config.topic_prefix.find_first_of(" \t\r\n") != std::string::npos) {
        error = "Kafka topic configuration must not contain whitespace";
        return false;
    }
    if (config.acks.empty()) {
        error = "Kafka acknowledgement mode must not be empty";
        return false;
    }
    if (config.poll_interval_ms == 0 ||
        config.poll_interval_ms > kMaxConfigMilliseconds) {
        error = "Kafka poll interval must be in the range 1..INT_MAX";
        return false;
    }
    if (config.broker_startup_timeout_ms == 0 ||
        config.broker_startup_timeout_ms > kMaxConfigMilliseconds) {
        error = "Kafka broker startup timeout must be in the range 1..INT_MAX";
        return false;
    }
    if (config.delivery_timeout_ms == 0 ||
        config.delivery_timeout_ms > kMaxConfigMilliseconds) {
        error = "Kafka delivery timeout must be in the range 1..INT_MAX";
        return false;
    }
    if (config.flush_timeout_ms > kMaxConfigMilliseconds) {
        error = "Kafka flush timeout must not exceed INT_MAX";
        return false;
    }
    if (config.max_delivery_retries > kMaxDeliveryRetries) {
        error = "Kafka delivery retry count exceeds the configured safety bound";
        return false;
    }
    if (config.retry_backoff_ms > kMaxConfigMilliseconds) {
        error = "Kafka retry backoff must not exceed INT_MAX";
        return false;
    }
    if (config.max_queue_messages == 0 ||
        config.max_queue_messages > kMaxQueueMessages) {
        error = "Kafka queue capacity must be in the range 1..1000000";
        return false;
    }
    if (config.linger_ms < 0) {
        error = "Kafka linger interval must not be negative";
        return false;
    }
    if (config.max_in_flight <= 0) {
        error = "Kafka maximum in-flight request count must be positive";
        return false;
    }
    if (!validCheckpointIdentifier(config.checkpoint_id)) {
        error = "Kafka checkpoint identifier must be 1..128 printable bytes";
        return false;
    }
    return true;
}

std::unique_ptr<KafkaCDCBackend> makeKafkaBackend();

#ifdef THEMIS_ENABLE_KAFKA

class LibrdkafkaBackend final : public KafkaCDCBackend {
public:
    LibrdkafkaBackend() = default;
    ~LibrdkafkaBackend() override { stop(); }

    [[nodiscard]] bool deliveryCapable() const noexcept override {
        return true;
    }

    [[nodiscard]] bool start(
        const KafkaProducerConfig& config,
        DeliveryCallback callback,
        std::string& error) override {
        std::lock_guard<std::mutex> lock(mutex_);
        stopLocked();
        callback_ = std::move(callback);
        config_ = config;
        delivery_cb_ = std::make_unique<DeliveryReportCallback>(*this);

        std::unique_ptr<RdKafka::Conf> conf(
            RdKafka::Conf::create(RdKafka::Conf::CONF_GLOBAL));
        if (!conf) {
            error = "Failed to create librdkafka configuration";
            return false;
        }

        auto set = [&](const std::string& key, const std::string& value) {
            std::string local_error;
            if (conf->set(key, value, local_error) ==
                RdKafka::Conf::CONF_OK) {
                return true;
            }
            error = "Failed to configure Kafka option '" + key + "': " +
                    local_error;
            return false;
        };

        if (!set("bootstrap.servers", config.brokers) ||
            !set("acks", config.acks) ||
            !set("enable.idempotence",
                 config.enable_idempotence ? "true" : "false") ||
            !set("linger.ms", std::to_string(config.linger_ms)) ||
            !set("max.in.flight.requests.per.connection",
                 std::to_string(config.max_in_flight)) ||
            !set("queue.buffering.max.messages",
                 std::to_string(config.max_queue_messages)) ||
            !set("message.send.max.retries",
                 std::to_string(config.max_delivery_retries)) ||
            !set("retry.backoff.ms",
                 std::to_string(config.retry_backoff_ms))) {
            return false;
        }
        if (!config.security_protocol.empty() &&
            !set("security.protocol", config.security_protocol)) {
            return false;
        }
        if (!config.sasl_mechanism.empty() &&
            !set("sasl.mechanism", config.sasl_mechanism)) {
            return false;
        }
        if (!config.sasl_username.empty() &&
            !set("sasl.username", config.sasl_username)) {
            return false;
        }
        if (!config.sasl_password.empty() &&
            !set("sasl.password", config.sasl_password)) {
            return false;
        }
        if (!config.ssl_ca_location.empty() &&
            !set("ssl.ca.location", config.ssl_ca_location)) {
            return false;
        }
        if (conf->set("dr_cb", delivery_cb_.get(), error) !=
            RdKafka::Conf::CONF_OK) {
            error = "Failed to register Kafka delivery callback: " + error;
            return false;
        }

        std::unique_ptr<RdKafka::Producer> producer(
            RdKafka::Producer::create(conf.get(), error));
        if (!producer) {
            error = "Failed to create librdkafka producer: " + error;
            return false;
        }
        producer_ = std::move(producer);

        RdKafka::Metadata* raw_metadata = nullptr;
        const auto metadata_result = producer_->metadata(
            true, nullptr, &raw_metadata,
            static_cast<int>(config.broker_startup_timeout_ms));
        std::unique_ptr<RdKafka::Metadata> metadata(raw_metadata);
        if (metadata_result != RdKafka::ERR_NO_ERROR) {
            error = "Kafka broker metadata is unavailable: " +
                    RdKafka::err2str(metadata_result);
            stopLocked();
            return false;
        }
        return true;
    }

    void stop() noexcept override {
        std::lock_guard<std::mutex> lock(mutex_);
        stopLocked();
    }

    [[nodiscard]] EnqueueResult enqueue(
        const std::string& topic, const std::string& key,
        const std::string& payload, uint64_t sequence,
        bool checkpoint_on_success) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!producer_) {
            return EnqueueResult::Unavailable;
        }
        if (static_cast<uint32_t>(producer_->outq_len()) >=
            config_.max_queue_messages) {
            return EnqueueResult::QueueFull;
        }

        auto* topic_handle = getOrCreateTopicLocked(topic);
        if (topic_handle == nullptr) {
            return EnqueueResult::Failed;
        }
        auto context = std::make_unique<DeliveryContext>();
        context->sequence = sequence;
        context->checkpoint_on_success = checkpoint_on_success;
        const auto result = producer_->produce(
            topic_handle, RdKafka::Topic::PARTITION_UA,
            RdKafka::Producer::RK_MSG_COPY,
            const_cast<char*>(payload.data()), payload.size(),
            &key, context.get());
        if (result == RdKafka::ERR_NO_ERROR) {
            context.release();
            return EnqueueResult::Accepted;
        }
        if (result == RdKafka::ERR__QUEUE_FULL) {
            return EnqueueResult::QueueFull;
        }
        if (result == RdKafka::ERR__STATE) {
            return EnqueueResult::Unavailable;
        }
        THEMIS_WARN("LibrdkafkaBackend: produce failed for key='{}': {}",
                    key, RdKafka::err2str(result));
        return EnqueueResult::Failed;
    }

    void poll(int timeout_ms) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (producer_) {
            producer_->poll(timeout_ms);
        }
    }

    [[nodiscard]] bool flush(int timeout_ms) override {
        std::lock_guard<std::mutex> lock(mutex_);
        return producer_ != nullptr &&
               producer_->flush(timeout_ms) == RdKafka::ERR_NO_ERROR;
    }

    [[nodiscard]] size_t queuedMessages() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return producer_ ? static_cast<size_t>(producer_->outq_len()) : 0;
    }

private:
    struct DeliveryContext {
        uint64_t sequence{0};
        bool checkpoint_on_success{false};
    };

    class DeliveryReportCallback final : public RdKafka::DeliveryReportCb {
    public:
        explicit DeliveryReportCallback(LibrdkafkaBackend& backend)
            : backend_(backend) {}

        void dr_cb(RdKafka::Message& message) override {
            std::unique_ptr<DeliveryContext> context(
                static_cast<DeliveryContext*>(message.msg_opaque()));
            const bool delivered = message.err() == RdKafka::ERR_NO_ERROR;
            std::string error;
            if (!delivered) {
                error = message.errstr();
            }
            const uint64_t sequence = context ? context->sequence : 0;
            const bool checkpoint = context &&
                                    context->checkpoint_on_success;
            try {
                if (backend_.callback_) {
                    backend_.callback_(sequence, checkpoint, error);
                }
            } catch (const std::exception& ex) {
                THEMIS_ERROR(
                    "LibrdkafkaBackend: delivery callback threw: {}", ex.what());
            } catch (...) {
                THEMIS_ERROR(
                    "LibrdkafkaBackend: delivery callback threw an unknown error");
            }
        }

    private:
        LibrdkafkaBackend& backend_;
    };

    [[nodiscard]] RdKafka::Topic* getOrCreateTopicLocked(
        const std::string& topic_name) {
        if (const auto found = topics_.find(topic_name); found != topics_.end()) {
            return found->second.get();
        }
        std::string error;
        std::unique_ptr<RdKafka::Conf> topic_config(
            RdKafka::Conf::create(RdKafka::Conf::CONF_TOPIC));
        if (!topic_config) {
            return nullptr;
        }
        std::unique_ptr<RdKafka::Topic> topic(RdKafka::Topic::create(
            producer_.get(), topic_name, topic_config.get(), error));
        if (!topic) {
            THEMIS_ERROR("LibrdkafkaBackend: failed to create topic '{}': {}",
                         topic_name, error);
            return nullptr;
        }
        auto* raw = topic.get();
        topics_.emplace(topic_name, std::move(topic));
        return raw;
    }

    void stopLocked() noexcept {
        topics_.clear();
        producer_.reset();
        delivery_cb_.reset();
        callback_ = {};
    }

    mutable std::mutex mutex_;
    KafkaProducerConfig config_;
    DeliveryCallback callback_;
    std::unique_ptr<DeliveryReportCallback> delivery_cb_;
    std::unique_ptr<RdKafka::Producer> producer_;
    std::unordered_map<std::string, std::unique_ptr<RdKafka::Topic>> topics_;
};

std::unique_ptr<KafkaCDCBackend> makeKafkaBackend() {
    return std::make_unique<LibrdkafkaBackend>();
}

#else

std::unique_ptr<KafkaCDCBackend> makeKafkaBackend() {
    return nullptr;
}

#endif

[[nodiscard]] std::string checkpointValidationError(
    const Changefeed& changefeed, uint64_t checkpoint) {
    const auto stats = changefeed.getStats();
    if (checkpoint > stats.latest_sequence) {
        return "Kafka checkpoint is ahead of the owning Changefeed";
    }
    const auto low_watermark = stats.watermarks.low_watermark;
    if (low_watermark > 0 && checkpoint != std::numeric_limits<uint64_t>::max() &&
        low_watermark > checkpoint + 1) {
        return "Kafka checkpoint cannot be resumed because retained events "
               "expired before it";
    }
    return {};
}

void sleepInterruptible(uint32_t milliseconds, const std::atomic<bool>& keep) {
    auto remaining = milliseconds;
    while (remaining > 0 && keep.load(std::memory_order_acquire)) {
        const auto chunk = std::min<uint32_t>(remaining, 10);
        std::this_thread::sleep_for(std::chrono::milliseconds(chunk));
        remaining -= chunk;
    }
}

std::string collectionFromEventKey(const std::string& key) {
    const auto separator = key.find(':');
    return separator == std::string::npos ? key : key.substr(0, separator);
}

} // namespace

KafkaCDCProducer::KafkaCDCProducer(
    Changefeed* changefeed, KafkaProducerConfig config, CDCMetrics* metrics)
    : KafkaCDCProducer(changefeed, std::move(config), metrics,
                       makeKafkaBackend()) {}

KafkaCDCProducer::KafkaCDCProducer(
    Changefeed* changefeed, KafkaProducerConfig config, CDCMetrics* metrics,
    std::unique_ptr<KafkaCDCBackend> backend)
    : changefeed_(changefeed)
    , config_(std::move(config))
    , metrics_(metrics)
    , backend_(std::move(backend)) {}

KafkaCDCProducer::~KafkaCDCProducer() {
    stop();
}

bool KafkaCDCProducer::start() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (running_.load(std::memory_order_acquire)) {
        return true;
    }
    if (thread_.joinable()) {
        thread_.join();
    }

    setAvailability(KafkaProducerAvailability::Starting);
    if (!backend_ || !backend_->deliveryCapable()) {
        recordError("Kafka backend is not available in this build");
        setAvailability(KafkaProducerAvailability::Unavailable);
        return false;
    }
    if (changefeed_ == nullptr) {
        recordError("Kafka transport requires an owning Changefeed");
        setAvailability(KafkaProducerAvailability::Failed);
        return false;
    }

    std::string error;
    if (!validateConfig(config_, error)) {
        recordError(std::move(error));
        setAvailability(KafkaProducerAvailability::Failed);
        return false;
    }

    uint64_t checkpoint = 0;
    try {
        checkpoint = changefeed_->loadConsumerCheckpoint(config_.checkpoint_id)
                         .value_or(0);
        error = checkpointValidationError(*changefeed_, checkpoint);
    } catch (const std::exception& ex) {
        error = ex.what();
    } catch (...) {
        error = "Unknown error while loading Kafka checkpoint";
    }
    if (!error.empty()) {
        recordError(std::move(error));
        setAvailability(KafkaProducerAvailability::Failed);
        return false;
    }
    last_sequence_.store(checkpoint, std::memory_order_release);

    {
        std::lock_guard<std::mutex> backend_lock(backend_mutex_);
        bool started = false;
        try {
            started = backend_->start(
                config_,
                [this](uint64_t sequence, bool checkpoint_on_success,
                       const std::string& delivery_error) {
                    onDelivery(sequence, checkpoint_on_success, delivery_error);
                },
                error);
        } catch (const std::exception& ex) {
            error = ex.what();
        } catch (...) {
            error = "Unknown Kafka backend startup failure";
        }
        if (!started) {
            if (error.empty()) {
                error = "Kafka backend startup failed";
            }
            backend_->stop();
            backend_started_ = false;
            recordError(error);
            setAvailability(KafkaProducerAvailability::Unavailable);
            return false;
        }
        backend_started_ = true;
    }

    running_.store(true, std::memory_order_release);
    setAvailability(KafkaProducerAvailability::Ready);
    try {
        thread_ = std::thread(&KafkaCDCProducer::pollingThread, this);
    } catch (const std::exception& ex) {
        running_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> backend_lock(backend_mutex_);
        backend_->stop();
        backend_started_ = false;
        recordError(std::string("Failed to start Kafka polling thread: ") +
                    ex.what());
        setAvailability(KafkaProducerAvailability::Failed);
        return false;
    }

    THEMIS_INFO("KafkaCDCProducer: ready (checkpoint={}, brokers={})",
                checkpoint, config_.brokers);
    return true;
}

void KafkaCDCProducer::stop() {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    running_.store(false, std::memory_order_release);
    if (thread_.joinable()) {
        thread_.join();
    }
    if (backend_ && backend_started_) {
        {
            std::lock_guard<std::mutex> backend_lock(backend_mutex_);
            if (!backend_->flush(static_cast<int>(config_.flush_timeout_ms))) {
                recordError("Kafka flush did not complete before stop timeout");
                setAvailability(KafkaProducerAvailability::Failed);
            }
        }
        {
            std::lock_guard<std::mutex> backend_lock(backend_mutex_);
            backend_->stop();
        }
        backend_started_ = false;
    }
    if (availability_.load(std::memory_order_acquire) ==
        KafkaProducerAvailability::Ready) {
        setAvailability(KafkaProducerAvailability::Disabled);
    }
}

bool KafkaCDCProducer::publish(const Changefeed::ChangeEvent& event) {
    if (!isReady()) {
        recordError("Kafka transport is not ready");
        return false;
    }
    return enqueue(event, false);
}

bool KafkaCDCProducer::deliveryCapable() const noexcept {
    return backend_ != nullptr && backend_->deliveryCapable();
}

bool KafkaCDCProducer::isReady() const noexcept {
    return running_.load(std::memory_order_acquire) &&
           availability_.load(std::memory_order_acquire) ==
               KafkaProducerAvailability::Ready;
}

uint64_t KafkaCDCProducer::deliveryFailureCount() const noexcept {
    return error_total_.load(std::memory_order_relaxed);
}

KafkaProducerStats KafkaCDCProducer::getStats() const {
    KafkaProducerStats stats;
    stats.delivered_total =
        delivered_total_.load(std::memory_order_relaxed);
    stats.error_total = error_total_.load(std::memory_order_relaxed);
    stats.poll_cycles = poll_cycles_.load(std::memory_order_relaxed);
    stats.checkpoint_sequence =
        last_sequence_.load(std::memory_order_relaxed);
    stats.delivery_capable = deliveryCapable();
    stats.running = running_.load(std::memory_order_relaxed);
    stats.availability = availability_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(status_mutex_);
        stats.last_error = last_error_;
    }
    return stats;
}

void KafkaCDCProducer::setStatusCallback(
    std::function<void(const KafkaProducerStats&)> callback) {
    std::lock_guard lock(status_callback_mutex_);
    status_callback_ = std::move(callback);
}

std::string KafkaCDCProducer::topicForEvent(
    const Changefeed::ChangeEvent& event) const {
    if (!config_.single_topic.empty()) {
        return config_.single_topic;
    }
    return config_.topic_prefix + collectionFromEventKey(event.key);
}

std::string KafkaCDCProducer::payloadForEvent(
    const Changefeed::ChangeEvent& event) const {
    if (config_.use_debezium_format) {
        DebeziumFormatter formatter(config_.debezium_config);
        return formatter.toJson(event, collectionFromEventKey(event.key)).dump();
    }
    return event.toJson().dump();
}

bool KafkaCDCProducer::enqueue(const Changefeed::ChangeEvent& event,
                               bool checkpoint_on_success) {
    const auto topic = topicForEvent(event);
    const auto payload = payloadForEvent(event);

    for (uint32_t attempt = 0; attempt <= config_.max_delivery_retries;
         ++attempt) {
        if (!isReady()) {
            return false;
        }
        KafkaCDCBackend::EnqueueResult result =
            KafkaCDCBackend::EnqueueResult::Failed;
        {
            std::lock_guard<std::mutex> backend_lock(backend_mutex_);
            if (backend_->queuedMessages() >= config_.max_queue_messages) {
                result = KafkaCDCBackend::EnqueueResult::QueueFull;
            } else {
                result = backend_->enqueue(
                    topic, event.key, payload, event.sequence,
                    checkpoint_on_success);
            }
        }
        if (result == KafkaCDCBackend::EnqueueResult::Accepted) {
            return true;
        }
        if (attempt == config_.max_delivery_retries ||
            result == KafkaCDCBackend::EnqueueResult::Unavailable ||
            result == KafkaCDCBackend::EnqueueResult::Failed) {
            recordError("Kafka queue admission failed for sequence " +
                        std::to_string(event.sequence));
            return false;
        }
        sleepInterruptible(
            config_.retry_backoff_ms,
            running_);
        {
            std::lock_guard<std::mutex> backend_lock(backend_mutex_);
            backend_->poll(
                static_cast<int>(std::min<uint32_t>(
                    config_.poll_interval_ms, kPollChunkMs)));
        }
    }
    return false;
}

void KafkaCDCProducer::pollingThread() {
    while (running_.load(std::memory_order_acquire)) {
        poll_cycles_.fetch_add(1, std::memory_order_relaxed);
        Changefeed::ListOptions options;
        options.from_sequence =
            last_sequence_.load(std::memory_order_relaxed);
        options.limit = 1;

        std::vector<Changefeed::ChangeEvent> events;
        try {
            events = changefeed_->listEvents(options);
        } catch (const std::exception& ex) {
            recordError(std::string("Kafka Changefeed scan failed: ") +
                        ex.what());
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            break;
        } catch (...) {
            recordError("Kafka Changefeed scan failed with an unknown error");
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            break;
        }

        if (!events.empty()) {
            const auto expected =
                last_sequence_.load(std::memory_order_relaxed) + 1;
            if (events.front().sequence != expected) {
                recordError(
                    "Kafka checkpoint cannot advance across a non-contiguous "
                    "Changefeed sequence");
                setAvailability(KafkaProducerAvailability::Failed);
                running_.store(false, std::memory_order_release);
                break;
            }
            if (!deliverAutomaticEvent(events.front())) {
                break;
            }
            continue;
        }

        try {
            std::lock_guard<std::mutex> backend_lock(backend_mutex_);
            backend_->poll(0);
        } catch (const std::exception& ex) {
            recordError(std::string("Kafka backend poll failed: ") + ex.what());
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            break;
        }
        sleepInterruptible(config_.poll_interval_ms, running_);
    }
}

bool KafkaCDCProducer::deliverAutomaticEvent(
    const Changefeed::ChangeEvent& event) {
    for (uint32_t attempt = 0; attempt <= config_.max_delivery_retries;
         ++attempt) {
        bool enqueued = false;
        {
            std::lock_guard<std::mutex> pending_lock(
                pending_delivery_mutex_);
            pending_delivery_sequence_ = event.sequence;
            pending_delivery_result_.store(0, std::memory_order_release);

            enqueued = enqueue(event, true);
            if (enqueued) {
                pending_delivery_deadline_ =
                    std::chrono::steady_clock::now() +
                    std::chrono::milliseconds(config_.delivery_timeout_ms);
            }
        }

        if (!enqueued) {
            pending_delivery_result_.store(-2, std::memory_order_release);
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            return false;
        }

        const auto delivery_deadline =
            std::chrono::steady_clock::now() +
            std::chrono::milliseconds(config_.delivery_timeout_ms);
        while (running_.load(std::memory_order_acquire) &&
               pending_delivery_result_.load(std::memory_order_acquire) == 0) {
            if (std::chrono::steady_clock::now() >= delivery_deadline) {
                pending_delivery_result_.store(
                    -2, std::memory_order_release);
                recordError(
                    "Kafka delivery callback timed out for sequence " +
                    std::to_string(event.sequence));
                setAvailability(KafkaProducerAvailability::Failed);
                running_.store(false, std::memory_order_release);
                return false;
            }
            try {
                std::lock_guard<std::mutex> backend_lock(backend_mutex_);
                backend_->poll(static_cast<int>(std::min<uint32_t>(
                    config_.poll_interval_ms, kPollChunkMs)));
            } catch (const std::exception& ex) {
                recordError(std::string("Kafka backend poll failed: ") +
                            ex.what());
                pending_delivery_result_.store(-2,
                                               std::memory_order_release);
                setAvailability(KafkaProducerAvailability::Failed);
                running_.store(false, std::memory_order_release);
                return false;
            }
        }

        const int result =
            pending_delivery_result_.load(std::memory_order_acquire);
        if (result == 1) {
            return true;
        }
        if (!running_.load(std::memory_order_acquire) || result == -2) {
            return false;
        }
        if (attempt == config_.max_delivery_retries) {
            recordError("Kafka delivery retries exhausted for sequence " +
                        std::to_string(event.sequence));
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            return false;
        }
        sleepInterruptible(config_.retry_backoff_ms, running_);
    }
    return false;
}

void KafkaCDCProducer::onDelivery(
    uint64_t sequence, bool checkpoint_on_success,
    const std::string& delivery_error) {
    if (!delivery_error.empty() && !checkpoint_on_success) {
        recordError("Kafka manual delivery failed: " + delivery_error);
        return;
    }

    if (checkpoint_on_success) {
        std::lock_guard<std::mutex> pending_lock(pending_delivery_mutex_);
        if (sequence != pending_delivery_sequence_ ||
            pending_delivery_result_.load(std::memory_order_acquire) != 0) {
            recordError("Kafka backend reported a stale delivery callback");
            return;
        }
        if (std::chrono::steady_clock::now() >= pending_delivery_deadline_) {
            pending_delivery_result_.store(-2, std::memory_order_release);
            recordError(
                "Kafka delivery callback timed out for sequence " +
                std::to_string(sequence));
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            return;
        }
        if (!delivery_error.empty()) {
            recordError("Kafka delivery failed for sequence " +
                        std::to_string(sequence) + ": " + delivery_error);
            pending_delivery_result_.store(-1, std::memory_order_release);
            return;
        }

        delivered_total_.fetch_add(1, std::memory_order_relaxed);
        if (metrics_) {
            metrics_->kafka_delivered_total.fetch_add(
                1, std::memory_order_relaxed);
        }

        bool persisted = false;
        try {
            persisted = changefeed_->storeConsumerCheckpoint(
                config_.checkpoint_id, sequence);
        } catch (const std::exception& ex) {
            recordError(std::string(
                            "Kafka checkpoint persistence threw: ") +
                        ex.what());
        } catch (...) {
            recordError("Kafka checkpoint persistence threw an unknown error");
        }
        if (!persisted) {
            pending_delivery_result_.store(-2, std::memory_order_release);
            recordError("Kafka checkpoint persistence failed for sequence " +
                        std::to_string(sequence));
            setAvailability(KafkaProducerAvailability::Failed);
            running_.store(false, std::memory_order_release);
            return;
        }

        last_sequence_.store(sequence, std::memory_order_release);
        pending_delivery_result_.store(1, std::memory_order_release);
        return;
    }

    if (delivery_error.empty()) {
        delivered_total_.fetch_add(1, std::memory_order_relaxed);
        if (metrics_) {
            metrics_->kafka_delivered_total.fetch_add(
                1, std::memory_order_relaxed);
        }
    }
}

void KafkaCDCProducer::recordError(std::string message) {
    THEMIS_WARN("KafkaCDCProducer: {}", message);
    error_total_.fetch_add(1, std::memory_order_relaxed);
    if (metrics_) {
        metrics_->kafka_error_total.fetch_add(1, std::memory_order_relaxed);
    }
    {
        std::lock_guard<std::mutex> lock(status_mutex_);
        last_error_ = std::move(message);
    }
}

void KafkaCDCProducer::setAvailability(
    KafkaProducerAvailability availability, std::string error) {
    availability_.store(availability, std::memory_order_release);
    if (!error.empty()) {
        std::lock_guard<std::mutex> lock(status_mutex_);
        last_error_ = std::move(error);
    }
    std::function<void(const KafkaProducerStats&)> callback;
    {
        std::lock_guard lock(status_callback_mutex_);
        callback = status_callback_;
    }
    if (callback) {
        try {
            callback(getStats());
        } catch (const std::exception& ex) {
            THEMIS_ERROR("KafkaCDCProducer: status callback threw: {}", ex.what());
        } catch (...) {
            THEMIS_ERROR("KafkaCDCProducer: status callback threw");
        }
    }
}

} // namespace cdc
} // namespace themis
