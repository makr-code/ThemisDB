/**
 * @file kafka_cdc_producer.h
 * @brief Kafka CDC transport and durable delivery checkpoint.
 *
 * The producer is available in every build. A build without librdkafka exposes
 * the same API but returns explicit unavailable outcomes and cannot start.
 */

#pragma once

#include "cdc/cdc_metrics.h"
#include "cdc/changefeed.h"
#include "cdc/debezium_format.h"
#include "cdc/icdc_transport.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <chrono>

namespace themis {
namespace cdc {

struct KafkaProducerConfig {
    std::string brokers{"localhost:9092"};
    std::string topic_prefix{"themis.cdc."};
    std::string single_topic{};
    std::string acks{"all"};
    bool enable_idempotence{true};
    uint32_t poll_interval_ms{500};
    uint32_t broker_startup_timeout_ms{5000};
    /// @brief Maximum wait for one accepted automatic delivery to receive a
    ///        provider callback. Zero is invalid.
    uint32_t delivery_timeout_ms{10000};
    uint32_t retry_backoff_ms{100};
    uint32_t max_delivery_retries{3};
    uint32_t max_queue_messages{1024};
    int linger_ms{5};
    int max_in_flight{5};
    std::string sasl_mechanism{};
    std::string sasl_username{};
    std::string sasl_password{};
    std::string security_protocol{"plaintext"};
    std::string ssl_ca_location{};
    uint32_t flush_timeout_ms{10000};
    bool use_debezium_format{false};
    DebeziumFormatter::Config debezium_config{};

    /**
     * @brief Durable checkpoint namespace in the owning Changefeed database.
     * @note Must be non-empty and must not contain control characters.
     */
    std::string checkpoint_id{"kafka-cdc-primary"};
};

enum class KafkaProducerAvailability : uint8_t {
    Disabled,
    Unavailable,
    Starting,
    Ready,
    Failed
};

struct KafkaProducerStats {
    uint64_t delivered_total{0};
    uint64_t error_total{0};
    uint64_t poll_cycles{0};
    uint64_t checkpoint_sequence{0};
    bool delivery_capable{false};
    bool running{false};
    KafkaProducerAvailability availability{KafkaProducerAvailability::Disabled};
    std::string last_error{};
};

/**
 * @brief Backend boundary for the Kafka client implementation.
 *
 * Production creates exactly one librdkafka-backed implementation when Kafka
 * support was compiled. Embedders and tests may supply another implementation;
 * any injected test double remains outside production targets.
 */
class KafkaCDCBackend {
public:
    enum class EnqueueResult { Accepted, QueueFull, Unavailable, Failed };
    using DeliveryCallback =
        std::function<void(uint64_t, bool checkpoint_on_success,
                           const std::string& delivery_error)>;

    virtual ~KafkaCDCBackend() = default;
    [[nodiscard]] virtual bool deliveryCapable() const noexcept = 0;
    [[nodiscard]] virtual bool start(const KafkaProducerConfig& config,
                                     DeliveryCallback callback,
                                     std::string& error) = 0;
    virtual void stop() noexcept = 0;
    [[nodiscard]] virtual EnqueueResult enqueue(
        const std::string& topic, const std::string& key,
        const std::string& payload, uint64_t sequence,
        bool checkpoint_on_success) = 0;
    virtual void poll(int timeout_ms) = 0;
    [[nodiscard]] virtual bool flush(int timeout_ms) = 0;
    [[nodiscard]] virtual size_t queuedMessages() const = 0;
};

class KafkaCDCProducer : public ICDCTransport {
public:
    /**
     * @brief Construct an owned Kafka CDC transport.
     * @param changefeed Borrowed feed owned by the host; must outlive this object.
     * @param config Immutable transport configuration.
     * @param metrics Optional borrowed metrics sink owned by the host.
     */
    explicit KafkaCDCProducer(Changefeed* changefeed,
                              KafkaProducerConfig config = {},
                              CDCMetrics* metrics = nullptr);

    /**
     * @brief Construct with an injected backend implementation.
     * @param backend Backend implementation transferred to the producer.
     * @note Intended for embedders and isolated tests; production normally uses
     *       the constructor above and the compile-selected librdkafka backend.
     */
    KafkaCDCProducer(Changefeed* changefeed, KafkaProducerConfig config,
                     CDCMetrics* metrics,
                     std::unique_ptr<KafkaCDCBackend> backend);

    ~KafkaCDCProducer() override;

    KafkaCDCProducer(const KafkaCDCProducer&) = delete;
    KafkaCDCProducer& operator=(const KafkaCDCProducer&) = delete;

    [[nodiscard]] bool start() override;
    void stop() override;
    [[nodiscard]] bool publish(const Changefeed::ChangeEvent& event) override;

    [[nodiscard]] bool deliveryCapable() const noexcept override;
    [[nodiscard]] bool isReady() const noexcept override;
    [[nodiscard]] uint64_t deliveryFailureCount() const noexcept override;
    [[nodiscard]] KafkaProducerStats getStats() const;
    /**
     * @brief Install a lifecycle status observer owned by the host.
     * @note Observer calls are made outside transport lifecycle locks.
     */
    void setStatusCallback(
        std::function<void(const KafkaProducerStats&)> callback);

private:
    [[nodiscard]] std::string topicForEvent(
        const Changefeed::ChangeEvent& event) const;
    [[nodiscard]] std::string payloadForEvent(
        const Changefeed::ChangeEvent& event) const;
    [[nodiscard]] bool enqueue(const Changefeed::ChangeEvent& event,
                               bool checkpoint_on_success);
    void pollingThread();
    void onDelivery(uint64_t sequence, bool checkpoint_on_success,
                    const std::string& delivery_error);
    void recordError(std::string message);
    void setAvailability(KafkaProducerAvailability availability,
                         std::string error = {});
    [[nodiscard]] bool deliverAutomaticEvent(
        const Changefeed::ChangeEvent& event);

    Changefeed* changefeed_;
    KafkaProducerConfig config_;
    CDCMetrics* metrics_;
    std::unique_ptr<KafkaCDCBackend> backend_;

    std::atomic<bool> running_{false};
    std::atomic<KafkaProducerAvailability> availability_{
        KafkaProducerAvailability::Disabled};
    std::thread thread_;
    std::atomic<uint64_t> last_sequence_{0};
    std::atomic<int> pending_delivery_result_{0};
    std::atomic<uint64_t> delivered_total_{0};
    std::atomic<uint64_t> error_total_{0};
    std::atomic<uint64_t> poll_cycles_{0};
    std::mutex lifecycle_mutex_;
    std::mutex backend_mutex_;
    std::mutex pending_delivery_mutex_;
    uint64_t pending_delivery_sequence_{0};
    std::chrono::steady_clock::time_point pending_delivery_deadline_{};
    bool backend_started_{false};
    mutable std::mutex status_mutex_;
    std::string last_error_;
    std::mutex status_callback_mutex_;
    std::function<void(const KafkaProducerStats&)> status_callback_;
};

} // namespace cdc
} // namespace themis
