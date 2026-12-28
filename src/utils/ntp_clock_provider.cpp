#include "utils/ntp_clock_provider.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <boost/asio/buffer.hpp>
#include <boost/asio/ip/udp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/system/error_code.hpp>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace themis::utils {
namespace {

using udp = boost::asio::ip::udp;

constexpr std::array<std::uint8_t, 48> makeRequest() {
    std::array<std::uint8_t, 48> request{};
    request[0] = 0x23; // LI=0, version=4, mode=3 (client).
    return request;
}

constexpr std::int64_t kNtpUnixEpochOffsetSeconds = 2208988800LL;

std::uint64_t readBigEndian64(const std::uint8_t* bytes) {
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < 8; ++index) {
        value = (value << 8U) | bytes[index];
    }
    return value;
}

void writeBigEndian64(std::uint8_t* bytes, std::uint64_t value) {
    for (std::size_t index = 0; index < 8; ++index) {
        bytes[7 - index] = static_cast<std::uint8_t>(value & 0xffU);
        value >>= 8U;
    }
}

std::chrono::system_clock::time_point decodeNtpTimestamp(
    const std::uint8_t* bytes,
    std::chrono::system_clock::time_point local_reference) {
    const auto packed = readBigEndian64(bytes);
    const auto raw_seconds = static_cast<std::uint32_t>(packed >> 32U);
    const auto fraction = static_cast<std::uint32_t>(packed & 0xffffffffULL);
    const auto local_seconds =
        std::chrono::duration_cast<std::chrono::seconds>(
            local_reference.time_since_epoch())
            .count() +
        kNtpUnixEpochOffsetSeconds;

    const auto lower_era =
        std::floor(static_cast<long double>(local_seconds) / 4294967296.0L);
    std::int64_t best_seconds = 0;
    long double best_distance = std::numeric_limits<long double>::max();
    for (std::int64_t delta = -1; delta <= 1; ++delta) {
        const auto era = static_cast<std::int64_t>(lower_era) + delta;
        const auto candidate_ntp_seconds =
            era * 4294967296LL + static_cast<std::int64_t>(raw_seconds);
        const auto distance =
            std::abs(static_cast<long double>(candidate_ntp_seconds) -
                     static_cast<long double>(local_seconds));
        if (distance < best_distance) {
            best_distance = distance;
            best_seconds = candidate_ntp_seconds;
        }
    }

    const auto unix_seconds = best_seconds - kNtpUnixEpochOffsetSeconds;
    const auto nanos =
        static_cast<std::int64_t>(
            (static_cast<long double>(fraction) * 1000000000.0L) /
            4294967296.0L);
    return std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            std::chrono::nanoseconds(
                unix_seconds * 1000000000LL + nanos)));
}

void encodeNtpTimestamp(
    std::uint8_t* bytes,
    std::chrono::system_clock::time_point time) {
    const auto unix_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            time.time_since_epoch())
                            .count();
    if (unix_ns < 0) {
        throw std::invalid_argument("NTP transmit time precedes Unix epoch");
    }
    const auto unix_seconds = unix_ns / 1000000000LL;
    const auto fraction_nanos = unix_ns % 1000000000LL;
    const auto ntp_seconds =
        static_cast<std::uint32_t>(unix_seconds + kNtpUnixEpochOffsetSeconds);
    const auto fraction = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(fraction_nanos) << 32U) /
        1000000000ULL);
    writeBigEndian64(
        bytes,
        (static_cast<std::uint64_t>(ntp_seconds) << 32U) | fraction);
}

std::chrono::nanoseconds absoluteDuration(std::chrono::nanoseconds duration) {
    return duration.count() < 0 ? -duration : duration;
}

std::string endpointName(const NtpServer& server) {
    return server.host + ":" + server.port;
}

struct ParsedNtpSample {
    std::chrono::nanoseconds offset;
};

struct SampleFailure {
    TimeSynchronizationFailure failure;
    std::string detail;
};

bool parsePacket(
    const std::vector<std::uint8_t>& packet,
    std::span<const std::uint8_t, 48> request,
    std::chrono::system_clock::time_point sent_at,
    std::chrono::system_clock::time_point received_at,
    std::chrono::nanoseconds max_skew,
    ParsedNtpSample& sample,
    SampleFailure& failure) {
    if (packet.size() < 48) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP response is shorter than 48 bytes"};
        return false;
    }
    const auto leap = (packet[0] >> 6U) & 0x03U;
    const auto version = (packet[0] >> 3U) & 0x07U;
    const auto mode = packet[0] & 0x07U;
    if (leap == 3 || (version != 3 && version != 4) || mode != 4) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP response mode, version, or leap indicator is invalid"};
        return false;
    }
    if (packet[1] == 0 || packet[1] > 15) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP server reported unsynchronized or invalid stratum"};
        return false;
    }
    if (!std::equal(request.begin() + 40, request.end(),
                    packet.begin() + 24)) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP response origin timestamp does not match the request"};
        return false;
    }
    if (readBigEndian64(packet.data() + 32) == 0 ||
        readBigEndian64(packet.data() + 40) == 0) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP response contains an empty server timestamp"};
        return false;
    }

    const auto server_receive = decodeNtpTimestamp(packet.data() + 32,
                                                   received_at);
    const auto server_transmit = decodeNtpTimestamp(packet.data() + 40,
                                                    received_at);
    if (server_transmit < server_receive) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP server transmit timestamp precedes receive timestamp"};
        return false;
    }

    const auto outbound = server_receive - sent_at;
    const auto inbound = server_transmit - received_at;
    const auto outbound_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(outbound).count();
    const auto inbound_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(inbound).count();
    if (outbound_ns > (std::numeric_limits<std::int64_t>::max() / 2) ||
        outbound_ns < (std::numeric_limits<std::int64_t>::min() / 2) ||
        inbound_ns > (std::numeric_limits<std::int64_t>::max() / 2) ||
        inbound_ns < (std::numeric_limits<std::int64_t>::min() / 2)) {
        failure = {TimeSynchronizationFailure::MalformedPacket,
                   "NTP timestamp arithmetic overflow"};
        return false;
    }
    sample.offset = std::chrono::nanoseconds(
        (outbound_ns + inbound_ns) / 2);
    if (absoluteDuration(sample.offset) > max_skew) {
        failure = {TimeSynchronizationFailure::ExcessiveSkew,
                   "NTP offset exceeds configured max_skew"};
        return false;
    }
    return true;
}

} // namespace

NtpTransportResult NtpUdpTransport::query(
    const NtpServer& server,
    std::chrono::milliseconds timeout,
    std::span<std::uint8_t, 48> request) {
    boost::asio::io_context io;
    udp::resolver resolver(io);
    udp::socket socket(io);
    boost::asio::steady_timer timer(io);
    NtpTransportResult result;
    bool completed = false;

    const auto finish = [&](NtpTransportResult value) {
        if (completed) {
            return;
        }
        completed = true;
        result = std::move(value);
        boost::system::error_code ignored;
        timer.cancel();
        if (socket.is_open()) {
            socket.cancel(ignored);
        }
        resolver.cancel();
        io.stop();
    };

    timer.expires_after(timeout);
    timer.async_wait([&](const boost::system::error_code& ec) {
        if (ec == boost::asio::error::operation_aborted) {
            return;
        }
        NtpTransportResult timed_out;
        timed_out.timed_out = true;
        timed_out.detail = "NTP UDP request timed out";
        finish(std::move(timed_out));
    });

    resolver.async_resolve(
        server.host,
        server.port,
        [&](const boost::system::error_code& resolve_error,
            udp::resolver::results_type endpoints) {
            if (resolve_error) {
                NtpTransportResult failure;
                failure.detail =
                    "NTP resolver failed: " + resolve_error.message();
                finish(std::move(failure));
                return;
            }
            if (endpoints.empty()) {
                NtpTransportResult failure;
                failure.detail = "NTP resolver returned no UDP endpoint";
                finish(std::move(failure));
                return;
            }

            const auto endpoint = endpoints.begin()->endpoint();
            try {
                socket.open(endpoint.protocol());
            } catch (const std::exception& exception) {
                NtpTransportResult failure;
                failure.detail =
                    std::string("NTP UDP socket open failed: ") +
                    exception.what();
                finish(std::move(failure));
                return;
            }

            socket.async_connect(
                endpoint,
                [&](const boost::system::error_code& connect_error) {
                    if (connect_error) {
                        NtpTransportResult failure;
                        failure.detail =
                            "NTP UDP connect failed: " +
                            connect_error.message();
                        finish(std::move(failure));
                        return;
                    }

                    const auto sent_at =
                        std::chrono::system_clock::now();
                    try {
                        encodeNtpTimestamp(request.data() + 40, sent_at);
                    } catch (const std::exception& exception) {
                        NtpTransportResult failure;
                        failure.detail = exception.what();
                        finish(std::move(failure));
                        return;
                    }

                    socket.async_send(
                        boost::asio::buffer(request.data(), request.size()),
                        [&](const boost::system::error_code& send_error,
                            std::size_t) {
                            if (send_error) {
                                NtpTransportResult failure;
                                failure.detail =
                                    "NTP UDP send failed: " +
                                    send_error.message();
                                finish(std::move(failure));
                                return;
                            }

                            auto packet =
                                std::make_shared<std::array<std::uint8_t, 512>>();
                            socket.async_receive(
                                boost::asio::buffer(*packet),
                                [&, packet, sent_at](
                                    const boost::system::error_code&
                                        receive_error,
                                    std::size_t bytes_received) {
                                    if (receive_error) {
                                        NtpTransportResult failure;
                                        failure.detail =
                                            "NTP UDP receive failed: " +
                                            receive_error.message();
                                        finish(std::move(failure));
                                        return;
                                    }
                                    NtpTransportResult success;
                                    success.available = true;
                                    success.packet.assign(
                                        packet->begin(),
                                        packet->begin() + bytes_received);
                                    success.sent_at = sent_at;
                                    success.received_at =
                                        std::chrono::system_clock::now();
                                    finish(std::move(success));
                                });
                        });
                });
        });

    try {
        io.run();
    } catch (const std::exception& exception) {
        NtpTransportResult failure;
        failure.detail =
            std::string("NTP UDP operation failed: ") + exception.what();
        finish(std::move(failure));
    }
    if (!completed) {
        result.detail = "NTP UDP operation stopped without a result";
    }
    return result;
}

struct NtpClockProvider::Impl {
    NtpClockConfig config;
    std::shared_ptr<NtpTransport> transport;
    WallTimeSource wall_now;
    MonotonicTimeSource monotonic_now;

    mutable std::mutex state_mutex;
    TimeSynchronizationState state{TimeSynchronizationState::Unavailable};
    TimeSynchronizationFailure failure{TimeSynchronizationFailure::NoSample};
    std::string source;
    std::string detail{"NTP synchronization has not been attempted"};
    std::chrono::system_clock::time_point sampled_at;
    std::chrono::steady_clock::time_point sampled_monotonic_at;
    std::chrono::nanoseconds offset{0};
    bool has_sample{false};

    std::mutex refresh_mutex;
    std::mutex lifecycle_mutex;
    std::condition_variable lifecycle_cv;
    std::condition_variable wake;
    bool stopping{false};
    bool running{false};
    bool joining{false};
    std::thread background;

    explicit Impl(
        NtpClockConfig input_config,
        std::shared_ptr<NtpTransport> input_transport,
        WallTimeSource input_wall_now,
        MonotonicTimeSource input_monotonic_now)
        : config(std::move(input_config)),
          transport(std::move(input_transport)),
          wall_now(std::move(input_wall_now)),
          monotonic_now(std::move(input_monotonic_now)) {}

    TimeSynchronizationSnapshot snapshot() const {
        const auto now_monotonic = monotonic_now();
        std::lock_guard lock(state_mutex);
        TimeSynchronizationSnapshot current;
        current.state = state;
        current.failure = failure;
        current.source = source;
        current.sampled_at = sampled_at;
        current.offset = offset;
        current.detail = detail;
        if (has_sample) {
            const auto age = std::chrono::duration_cast<
                std::chrono::milliseconds>(now_monotonic - sampled_monotonic_at);
            current.sample_age = std::max(age, std::chrono::milliseconds{0});
            if (current.sample_age >
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    config.max_sample_age)) {
                current.state = TimeSynchronizationState::Stale;
                current.failure = TimeSynchronizationFailure::NoSample;
                current.detail =
                    "The last synchronized NTP sample is stale";
            }
        }
        return current;
    }
};

NtpClockProvider::NtpClockProvider(NtpClockConfig config)
    : NtpClockProvider(
          std::move(config),
          std::make_shared<NtpUdpTransport>(),
          [] { return std::chrono::system_clock::now(); },
          [] { return std::chrono::steady_clock::now(); }) {}

NtpClockProvider::NtpClockProvider(
    NtpClockConfig config,
    std::shared_ptr<NtpTransport> transport,
    WallTimeSource wall_now,
    MonotonicTimeSource monotonic_now) {
    if (config.servers.empty()) {
        throw std::invalid_argument("NTP server list must not be empty");
    }
    if (std::any_of(
            config.servers.begin(), config.servers.end(),
            [](const NtpServer& server) {
                return server.host.empty() || server.port.empty();
            })) {
        throw std::invalid_argument("NTP server host and port must not be empty");
    }
    if (config.timeout <= std::chrono::milliseconds{0} ||
        config.refresh_interval <= std::chrono::seconds{0} ||
        config.max_skew < std::chrono::milliseconds{0} ||
        config.max_sample_age <= std::chrono::seconds{0}) {
        throw std::invalid_argument(
            "NTP timeout, refresh interval, max age, and max skew are invalid");
    }
    if (!transport || !wall_now || !monotonic_now) {
        throw std::invalid_argument(
            "NTP transport and time sources must not be empty");
    }
    impl_ = std::make_unique<Impl>(
        std::move(config),
        std::move(transport),
        std::move(wall_now),
        std::move(monotonic_now));
}

NtpClockProvider::~NtpClockProvider() {
    stop();
}

void NtpClockProvider::start() {
    std::unique_lock lock(impl_->lifecycle_mutex);
    impl_->lifecycle_cv.wait(
        lock, [this] { return !impl_->joining; });
    if (impl_->running) {
        return;
    }
    impl_->stopping = false;
    impl_->running = true;
    impl_->background = std::thread([this] {
        while (true) {
            (void) refresh();
            std::unique_lock lock(impl_->lifecycle_mutex);
            if (impl_->stopping ||
                impl_->wake.wait_for(
                    lock,
                    impl_->config.refresh_interval,
                    [this] { return impl_->stopping; })) {
                return;
            }
        }
    });
}

void NtpClockProvider::stop() {
    if (!impl_) {
        return;
    }
    std::thread background;
    {
        std::unique_lock lock(impl_->lifecycle_mutex);
        impl_->lifecycle_cv.wait(
            lock, [this] { return !impl_->joining; });
        if (!impl_->running && !impl_->background.joinable()) {
            return;
        }
        if (impl_->running) {
            impl_->stopping = true;
        }
        impl_->joining = true;
        impl_->wake.notify_all();
        background = std::move(impl_->background);
    }
    if (background.joinable()) {
        background.join();
    }
    {
        std::lock_guard lock(impl_->lifecycle_mutex);
        impl_->running = false;
        impl_->joining = false;
    }
    impl_->lifecycle_cv.notify_all();
}

bool NtpClockProvider::refresh() {
    std::lock_guard refresh_lock(impl_->refresh_mutex);
    SampleFailure last_failure{
        TimeSynchronizationFailure::TransportUnavailable,
        "No NTP server returned a valid sample"};

    for (const auto& server : impl_->config.servers) {
        auto request = makeRequest();
        NtpTransportResult result;
        try {
            result = impl_->transport->query(
                server, impl_->config.timeout, request);
        } catch (const std::exception& exception) {
            last_failure = {
                TimeSynchronizationFailure::TransportUnavailable,
                std::string("NTP transport exception: ") + exception.what()};
            continue;
        } catch (...) {
            last_failure = {
                TimeSynchronizationFailure::InternalError,
                "NTP transport threw an unknown exception"};
            continue;
        }

        if (!result.available) {
            last_failure = result.timed_out
                ? SampleFailure{TimeSynchronizationFailure::Timeout, result.detail}
                : SampleFailure{
                    TimeSynchronizationFailure::TransportUnavailable, result.detail};
            continue;
        }

        ParsedNtpSample parsed{};
        SampleFailure failure{};
        if (!parsePacket(
                result.packet,
                request,
                result.sent_at,
                result.received_at,
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    impl_->config.max_skew),
                parsed,
                failure)) {
            last_failure = std::move(failure);
            continue;
        }

        {
            std::lock_guard lock(impl_->state_mutex);
            impl_->state = TimeSynchronizationState::Synchronized;
            impl_->failure = TimeSynchronizationFailure::None;
            impl_->source = endpointName(server);
            impl_->sampled_at = result.received_at;
            impl_->sampled_monotonic_at = impl_->monotonic_now();
            impl_->offset = parsed.offset;
            impl_->has_sample = true;
            impl_->detail = "Fresh synchronized NTP sample";
        }
        return true;
    }

    const auto current = impl_->snapshot();
    {
        std::lock_guard lock(impl_->state_mutex);
        impl_->failure = last_failure.failure;
        impl_->detail = last_failure.detail;
        if (!impl_->has_sample) {
            impl_->source.clear();
            impl_->state =
                last_failure.failure ==
                        TimeSynchronizationFailure::MalformedPacket ||
                        last_failure.failure ==
                            TimeSynchronizationFailure::ExcessiveSkew
                    ? TimeSynchronizationState::Invalid
                    : TimeSynchronizationState::Unavailable;
        } else if (current.state != TimeSynchronizationState::Synchronized) {
            impl_->state = current.state;
        }
    }
    return false;
}

TimeSynchronizationSnapshot NtpClockProvider::snapshot() const {
    return impl_->snapshot();
}

std::chrono::system_clock::time_point NtpClockProvider::now() const {
    const auto monotonic_now = impl_->monotonic_now();
    std::lock_guard lock(impl_->state_mutex);
    if (impl_->state == TimeSynchronizationState::Invalid) {
        throw NtpClockInvalidError(
            "NTP clock is invalid: " + impl_->detail);
    }
    if (!impl_->has_sample ||
        impl_->state != TimeSynchronizationState::Synchronized) {
        throw NtpClockUnavailableError(
            "NTP clock is unavailable: " + impl_->detail);
    }
    const auto monotonic_elapsed =
        monotonic_now >= impl_->sampled_monotonic_at
            ? monotonic_now - impl_->sampled_monotonic_at
            : std::chrono::steady_clock::duration{0};
    if (std::chrono::duration_cast<std::chrono::milliseconds>(
            monotonic_elapsed) >
        std::chrono::duration_cast<std::chrono::milliseconds>(
            impl_->config.max_sample_age)) {
        throw NtpClockUnavailableError(
            "NTP clock is unavailable: The last synchronized NTP sample "
            "is stale");
    }
    return impl_->sampled_at +
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            impl_->offset +
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                monotonic_elapsed));
}

std::function<std::chrono::system_clock::time_point()>
wallClockProvider(std::shared_ptr<IWallClockProvider> provider) {
    if (!provider) {
        throw std::invalid_argument("NTP clock provider must not be null");
    }
    return [provider = std::move(provider)] { return provider->now(); };
}

} // namespace themis::utils

