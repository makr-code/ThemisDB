#include "utils/ntp_clock_provider.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace themis::utils {
namespace {

using namespace std::chrono_literals;

constexpr std::int64_t kNtpUnixEpochOffsetSeconds = 2208988800LL;

class TestTime {
public:
    std::chrono::system_clock::time_point wall_now() const {
        std::lock_guard lock(mutex_);
        return wall_;
    }

    std::chrono::steady_clock::time_point monotonic_now() const {
        std::lock_guard lock(mutex_);
        return monotonic_;
    }

    void advance(std::chrono::seconds duration) {
        std::lock_guard lock(mutex_);
        wall_ += duration;
        monotonic_ += duration;
    }

    void stepWall(std::chrono::seconds duration) {
        std::lock_guard lock(mutex_);
        wall_ += duration;
    }

private:
    mutable std::mutex mutex_;
    std::chrono::system_clock::time_point wall_{
        std::chrono::system_clock::from_time_t(1767110400)};
    std::chrono::steady_clock::time_point monotonic_;
};

std::uint64_t encodeNtp(std::chrono::system_clock::time_point time) {
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                        time.time_since_epoch())
                        .count();
    const auto seconds = ns / 1000000000LL;
    const auto remainder = ns % 1000000000LL;
    const auto ntp_seconds = static_cast<std::uint32_t>(
        seconds + kNtpUnixEpochOffsetSeconds);
    const auto fraction = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(remainder) << 32U) /
        1000000000ULL);
    return (static_cast<std::uint64_t>(ntp_seconds) << 32U) | fraction;
}

void writeBigEndian64(std::uint8_t* output, std::uint64_t value) {
    for (std::size_t index = 0; index < 8; ++index) {
        output[7 - index] = static_cast<std::uint8_t>(value & 0xffU);
        value >>= 8U;
    }
}

enum class ReplyKind {
    Valid,
    Timeout,
    Malformed
};

struct Reply {
    ReplyKind kind{ReplyKind::Valid};
    std::chrono::nanoseconds offset{0};
};

class ScriptedTransport final : public NtpTransport {
public:
    explicit ScriptedTransport(
        std::vector<Reply> replies,
        std::chrono::system_clock::time_point base,
        Reply fallback = Reply{})
        : replies_(std::move(replies)),
          base_(base),
          fallback_(fallback) {}

    [[nodiscard]] NtpTransportResult query(
        const NtpServer&,
        std::chrono::milliseconds,
        std::span<std::uint8_t, 48> request) override {
        Reply reply;
        {
            std::lock_guard lock(mutex_);
            if (next_reply_ < replies_.size()) {
                reply = replies_[next_reply_++];
            } else {
                reply = fallback_;
            }
            ++calls_;
            calls_changed_.notify_all();
        }

        NtpTransportResult result;
        if (reply.kind == ReplyKind::Timeout) {
            result.timed_out = true;
            result.detail = "injected timeout";
            return result;
        }

        result.available = true;
        result.sent_at = base_;
        result.received_at =
            base_ + std::chrono::duration_cast<
                        std::chrono::system_clock::duration>(100ms);
        writeBigEndian64(request.data() + 40, encodeNtp(result.sent_at));

        std::vector<std::uint8_t> packet(48);
        packet[0] = 0x24; // LI=0, version=4, server mode.
        packet[1] = 2;
        std::copy(
            request.begin() + 40,
            request.end(),
            packet.begin() + 24);
        const auto server_timestamp =
            base_ +
            std::chrono::duration_cast<std::chrono::system_clock::duration>(
                50ms + reply.offset);
        writeBigEndian64(packet.data() + 32, encodeNtp(server_timestamp));
        writeBigEndian64(packet.data() + 40, encodeNtp(server_timestamp));
        result.packet = std::move(packet);
        if (reply.kind == ReplyKind::Malformed) {
            result.packet.resize(20);
        }
        return result;
    }

    [[nodiscard]] std::size_t calls() const {
        std::lock_guard lock(mutex_);
        return calls_;
    }

    [[nodiscard]] bool waitForCalls(
        std::size_t expected,
        std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return calls_changed_.wait_for(
            lock, timeout, [&] { return calls_ >= expected; });
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable calls_changed_;
    std::vector<Reply> replies_;
    std::chrono::system_clock::time_point base_;
    Reply fallback_;
    std::size_t next_reply_{0};
    std::size_t calls_{0};
};

NtpClockConfig testConfig(std::vector<NtpServer> servers) {
    NtpClockConfig config;
    config.servers = std::move(servers);
    config.timeout = 10ms;
    config.refresh_interval = 10s;
    config.max_skew = 500ms;
    config.max_sample_age = 5s;
    return config;
}

std::unique_ptr<NtpClockProvider> makeProvider(
    const NtpClockConfig& config,
    const std::shared_ptr<ScriptedTransport>& transport,
    const std::shared_ptr<TestTime>& time) {
    return std::make_unique<NtpClockProvider>(
        config,
        transport,
        [time] { return time->wall_now(); },
        [time] { return time->monotonic_now(); });
}

TEST(NtpClockProvider, AppliesValidatedOffset) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{{ReplyKind::Valid, 175ms}},
        time->wall_now());
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-primary.example", "123"}}),
        transport,
        time);

    ASSERT_TRUE(provider->refresh());
    EXPECT_EQ(provider->now(), time->wall_now() + 175ms);
    const auto snapshot = provider->snapshot();
    EXPECT_EQ(snapshot.state, TimeSynchronizationState::Synchronized);
    EXPECT_EQ(snapshot.failure, TimeSynchronizationFailure::None);
    EXPECT_EQ(snapshot.source, "ntp-primary.example:123");
    EXPECT_EQ(snapshot.offset, 175ms);
}

TEST(NtpClockProvider, FallsBackToNextConfiguredServer) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{
            {ReplyKind::Timeout, 0ns},
            {ReplyKind::Valid, 25ms}},
        time->wall_now());
    auto provider = makeProvider(
        testConfig({
            NtpServer{"ntp-primary.example", "123"},
            NtpServer{"ntp-secondary.example", "123"}}),
        transport,
        time);

    ASSERT_TRUE(provider->refresh());
    EXPECT_EQ(transport->calls(), 2U);
    EXPECT_EQ(provider->snapshot().source, "ntp-secondary.example:123");
}

TEST(NtpClockProvider, TimeoutFailsClosedAsUnavailable) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{{ReplyKind::Timeout, 0ns}},
        time->wall_now());
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-timeout.example", "123"}}),
        transport,
        time);

    EXPECT_FALSE(provider->refresh());
    const auto snapshot = provider->snapshot();
    EXPECT_EQ(snapshot.state, TimeSynchronizationState::Unavailable);
    EXPECT_EQ(snapshot.failure, TimeSynchronizationFailure::Timeout);
    EXPECT_THROW((void)provider->now(), NtpClockUnavailableError);
}

TEST(NtpClockProvider, MalformedPacketFailsClosedAsInvalid) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{{ReplyKind::Malformed, 0ns}},
        time->wall_now());
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-malformed.example", "123"}}),
        transport,
        time);

    EXPECT_FALSE(provider->refresh());
    EXPECT_EQ(provider->snapshot().state, TimeSynchronizationState::Invalid);
    EXPECT_EQ(
        provider->snapshot().failure,
        TimeSynchronizationFailure::MalformedPacket);
    EXPECT_THROW((void)provider->now(), NtpClockInvalidError);
}

TEST(NtpClockProvider, StaleSampleFailsClosed) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{{ReplyKind::Valid, 10ms}},
        time->wall_now());
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp.example", "123"}}),
        transport,
        time);

    ASSERT_TRUE(provider->refresh());
    time->advance(6s);
    EXPECT_EQ(provider->snapshot().state, TimeSynchronizationState::Stale);
    EXPECT_THROW((void)provider->now(), NtpClockUnavailableError);
}

TEST(NtpClockProvider, RejectsOffsetBeyondMaximumSkew) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{{ReplyKind::Valid, 750ms}},
        time->wall_now());
    auto config =
        testConfig({NtpServer{"ntp-skewed.example", "123"}});
    config.max_skew = 100ms;
    auto provider = makeProvider(config, transport, time);

    EXPECT_FALSE(provider->refresh());
    EXPECT_EQ(provider->snapshot().state, TimeSynchronizationState::Invalid);
    EXPECT_EQ(
        provider->snapshot().failure,
        TimeSynchronizationFailure::ExcessiveSkew);
    EXPECT_THROW((void)provider->now(), NtpClockInvalidError);
}

TEST(NtpClockProvider, IgnoresLocalWallClockStepsBetweenSamples) {
    const auto time = std::make_shared<TestTime>();
    const auto base = time->wall_now();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{{ReplyKind::Valid, 175ms}},
        base);
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-step.example", "123"}}),
        transport,
        time);

    ASSERT_TRUE(provider->refresh());
    const auto synchronized_at_sample = provider->now();
    time->stepWall(30s);
    EXPECT_EQ(provider->now(), synchronized_at_sample);
    time->stepWall(-60s);
    EXPECT_EQ(provider->now(), synchronized_at_sample);
    time->advance(1s);
    EXPECT_EQ(provider->now(), synchronized_at_sample + 1s);
    EXPECT_EQ(provider->snapshot().state,
              TimeSynchronizationState::Synchronized);
}

TEST(NtpClockProvider, ConcurrentRefreshAndSnapshotsAreSafe) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{},
        time->wall_now(),
        Reply{ReplyKind::Valid, 15ms});
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-concurrent.example", "123"}}),
        transport,
        time);
    ASSERT_TRUE(provider->refresh());

    std::atomic<bool> failed{false};
    std::vector<std::thread> workers;
    for (int worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&] {
            for (int iteration = 0; iteration < 100; ++iteration) {
                if (iteration % 7 == 0 && !provider->refresh()) {
                    failed.store(true);
                }
                try {
                    const auto snapshot = provider->snapshot();
                    const auto now = provider->now();
                    if (snapshot.state != TimeSynchronizationState::Synchronized ||
                        now != time->wall_now() + 15ms) {
                        failed.store(true);
                    }
                } catch (const std::exception&) {
                    failed.store(true);
                }
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    EXPECT_FALSE(failed.load());
    EXPECT_GT(transport->calls(), 1U);
}

TEST(NtpClockProvider, BackgroundRefreshPublishesSynchronizedState) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{},
        time->wall_now(),
        Reply{ReplyKind::Valid, 5ms});
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-background.example", "123"}}),
        transport,
        time);

    provider->start();
    ASSERT_TRUE(transport->waitForCalls(1, 1s));
    provider->stop();

    EXPECT_EQ(provider->snapshot().state, TimeSynchronizationState::Synchronized);
    EXPECT_EQ(provider->now(), time->wall_now() + 5ms);
}

TEST(NtpClockProvider, ConcurrentStopCallsJoinOneOwnedBackgroundThread) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{},
        time->wall_now(),
        Reply{ReplyKind::Valid, 5ms});
    auto provider = makeProvider(
        testConfig({NtpServer{"ntp-stop.example", "123"}}),
        transport,
        time);

    provider->start();
    ASSERT_TRUE(transport->waitForCalls(1, 1s));
    std::vector<std::thread> stoppers;
    for (int index = 0; index < 8; ++index) {
        stoppers.emplace_back([&] { provider->stop(); });
    }
    for (auto& stopper : stoppers) {
        stopper.join();
    }

    EXPECT_EQ(provider->snapshot().state,
              TimeSynchronizationState::Synchronized);
    EXPECT_NO_THROW(provider->start());
    EXPECT_NO_THROW(provider->stop());
}

TEST(NtpClockProvider, ExposesReusableTypedAndCallbackInterfaces) {
    const auto time = std::make_shared<TestTime>();
    const auto transport = std::make_shared<ScriptedTransport>(
        std::vector<Reply>{},
        time->wall_now(),
        Reply{ReplyKind::Valid, 12ms});
    std::shared_ptr<IWallClockProvider> provider = makeProvider(
        testConfig({NtpServer{"ntp-interface.example", "123"}}),
        transport,
        time);

    auto ntp_provider =
        std::dynamic_pointer_cast<NtpClockProvider>(provider);
    ASSERT_NE(ntp_provider, nullptr);
    ASSERT_TRUE(ntp_provider->refresh());
    const auto callback = wallClockProvider(provider);

    EXPECT_EQ(provider->snapshot().state,
              TimeSynchronizationState::Synchronized);
    EXPECT_EQ(callback(), time->wall_now() + 12ms);
}

} // namespace
} // namespace themis::utils

