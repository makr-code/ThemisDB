#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace themis::utils {

/**
 * @brief NTP endpoint configuration used by NtpClockProvider.
 */
struct NtpServer {
    std::string host;
    std::string port{"123"};
};

/**
 * @brief Runtime policy for network time synchronization.
 */
struct NtpClockConfig {
    std::vector<NtpServer> servers;
    std::chrono::milliseconds timeout{2000};
    std::chrono::seconds refresh_interval{60};
    std::chrono::milliseconds max_skew{250};
    std::chrono::seconds max_sample_age{300};
};

enum class TimeSynchronizationState {
    Unavailable,
    Synchronized,
    Stale,
    Invalid
};

enum class TimeSynchronizationFailure {
    None,
    NoSample,
    TransportUnavailable,
    Timeout,
    MalformedPacket,
    ExcessiveSkew,
    InternalError
};

/**
 * @brief Immutable health and synchronization snapshot.
 *
 * sampled_at is a local system-clock timestamp associated with the last
 * accepted sample. The offset is valid only while state is Synchronized.
 */
struct TimeSynchronizationSnapshot {
    TimeSynchronizationState state{TimeSynchronizationState::Unavailable};
    TimeSynchronizationFailure failure{TimeSynchronizationFailure::NoSample};
    std::string source;
    std::chrono::system_clock::time_point sampled_at;
    std::chrono::nanoseconds offset{0};
    std::chrono::milliseconds sample_age{0};
    std::string detail;
};

/**
 * @brief Reusable wall-clock provider contract for synchronized time sources.
 *
 * Implementations provide a wall time only when their synchronization state is
 * acceptable. now() must fail closed instead of silently returning host wall
 * time when synchronization is unavailable, stale, or invalid.
 *
 * @thread_safety Implementations are responsible for documenting concurrent
 * access guarantees. Callers may retain a shared_ptr beyond configuration
 * setup to consume the provider from multiple threads.
 */
class IWallClockProvider {
public:
    virtual ~IWallClockProvider() = default;

    /**
     * @brief Obtain a synchronized wall-clock timestamp.
     * @return Current synchronized system_clock timestamp.
     * @throws std::runtime_error-derived exception when synchronization is not
     *         valid enough to serve the result.
     */
    [[nodiscard]] virtual std::chrono::system_clock::time_point now() const = 0;

    /**
     * @brief Read the current synchronization health snapshot.
     * @return Immutable state, source, sample time, offset, age, and diagnosis.
     */
    [[nodiscard]] virtual TimeSynchronizationSnapshot snapshot() const = 0;
};

/**
 * @brief Result from one transport-level UDP/NTP exchange.
 */
struct NtpTransportResult {
    bool available{false};
    bool timed_out{false};
    std::vector<std::uint8_t> packet;
    std::chrono::system_clock::time_point sent_at;
    std::chrono::system_clock::time_point received_at;
    std::string detail;
};

/**
 * @brief Injectable transport boundary for one NTP request.
 *
 * The implementation may fill the mutable 48-byte request's transmit timestamp
 * immediately before sending it and must populate local sent_at and received_at
 * timestamps for successful exchanges. The NTP provider validates the returned
 * packet and server timestamps; no transport result is trusted solely by type.
 *
 * @thread_safety Implementations may be called by one or more refresh callers and
 * must provide their own synchronization if required.
 */
class NtpTransport {
public:
    virtual ~NtpTransport() = default;

    /**
     * @brief Query one NTP endpoint.
     * @param server Non-empty endpoint identity and service name or numeric port.
     * @param timeout Positive total request timeout.
     * @param request Mutable 48-byte NTP client request owned by the caller.
     * @return Transport result; available is false for timeouts or network errors.
     */
    [[nodiscard]] virtual NtpTransportResult query(
        const NtpServer& server,
        std::chrono::milliseconds timeout,
        std::span<std::uint8_t, 48> request) = 0;
};

/**
 * @brief Boost.Asio UDP transport used by the production NTP provider.
 *
 * DNS, UDP send, and receive are bounded by the query timeout. Responses are
 * accepted from the connected endpoint, but NTPv4 packets are not
 * cryptographically authenticated.
 */
class NtpUdpTransport final : public NtpTransport {
public:
    [[nodiscard]] NtpTransportResult query(
        const NtpServer& server,
        std::chrono::milliseconds timeout,
        std::span<std::uint8_t, 48> request) override;
};

class NtpClockUnavailableError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class NtpClockInvalidError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/**
 * @brief Thread-safe network-synchronized wall-clock provider.
 *
 * A successfully validated NTP sample caches a bounded offset, corrected
 * sampling time, and monotonic sample anchor. now() advances from that anchor
 * using monotonic elapsed time, so unsynchronized local wall-clock steps cannot
 * move the provider. It throws when unavailable, invalid, or stale.
 *
 * @thread_safety start(), stop(), refresh(), now(), and snapshot() are safe for
 * concurrent use. Network refreshes are serialized. A periodic background
 * refresh thread is created only by start().
 */
class NtpClockProvider final : public IWallClockProvider {
public:
    using WallTimeSource =
        std::function<std::chrono::system_clock::time_point()>;
    using MonotonicTimeSource =
        std::function<std::chrono::steady_clock::time_point()>;

    /**
     * @brief Construct a provider using Boost.Asio and system clocks.
     * @param config Non-empty server list, positive timeout, refresh interval,
     *        and max-age, plus a non-negative max-skew policy. max_skew rejects
     *        excessive offsets.
     * @throws std::invalid_argument for an invalid policy.
     */
    explicit NtpClockProvider(NtpClockConfig config);

    /**
     * @brief Construct a provider with injected transport and time sources.
     * @param config Valid synchronization policy.
     * @param transport Non-null transport implementation.
     * @param wall_now Non-empty thread-safe local wall-time source.
     * @param monotonic_now Non-empty thread-safe monotonic time source.
     * @throws std::invalid_argument for invalid arguments or policy.
     * @note Time-source injection supports deterministic validation and does not
     *       bypass packet, skew, or staleness checks.
     */
    NtpClockProvider(
        NtpClockConfig config,
        std::shared_ptr<NtpTransport> transport,
        WallTimeSource wall_now,
        MonotonicTimeSource monotonic_now);

    ~NtpClockProvider();

    NtpClockProvider(const NtpClockProvider&) = delete;
    NtpClockProvider& operator=(const NtpClockProvider&) = delete;
    NtpClockProvider(NtpClockProvider&&) = delete;
    NtpClockProvider& operator=(NtpClockProvider&&) = delete;

    /**
     * @brief Start periodic background synchronization.
     * @note The first request runs immediately on the background thread. Calling
     *       start() more than once is idempotent.
     */
    void start();

    /**
     * @brief Stop periodic synchronization and join its background thread.
     * @note stop() is idempotent and preserves the last accepted sample.
     */
    void stop();

    /**
     * @brief Refresh from configured servers in order until one sample is valid.
     * @return true if a fresh synchronized sample was accepted.
     * @note This operation performs network I/O and can take timeout multiplied
     *       by the number of configured servers. No unsynchronized fallback is
     *       installed on failure.
     */
    [[nodiscard]] bool refresh();

    /**
     * @brief Return current synchronized wall time.
     * @return Local wall-clock time corrected by a fresh validated NTP offset.
     * @throws NtpClockUnavailableError when no fresh sample exists.
     * @throws NtpClockInvalidError when the latest usable state is invalid.
     * @note The operation does not fall back to system_clock::now().
     */
    [[nodiscard]] std::chrono::system_clock::time_point now() const override;

    /**
     * @brief Return a thread-safe synchronization health snapshot.
     * @return State, failure reason, source, sample timestamp, offset, age, and
     *         last diagnostic.
     */
    [[nodiscard]] TimeSynchronizationSnapshot snapshot() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Adapt a wall-clock provider to a WallClockProvider-compatible callback.
 * @param provider Shared provider whose lifetime is retained by the callable.
 * @return Callable that invokes now() and preserves fail-closed behavior.
 * @throws std::invalid_argument if provider is null.
 */
[[nodiscard]] std::function<std::chrono::system_clock::time_point()>
wallClockProvider(std::shared_ptr<IWallClockProvider> provider);

} // namespace themis::utils

