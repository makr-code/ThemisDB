#include <gtest/gtest.h>

#include "ai/cai_ethics_integration.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Latency = std::chrono::microseconds;
using namespace std::chrono_literals;

bool excessiveDrift(Latency baseline, Latency observed) {
    return observed > baseline * 2 + 2ms;
}

TEST(CAISoakContract, DetectsLatencyDriftWithTimerNoiseAllowance) {
    EXPECT_FALSE(excessiveDrift(1ms, 4ms));
    EXPECT_TRUE(excessiveDrift(1ms, 4001us));
}

TEST(CAISoakContract, FailedProviderCannotPassAcceptance) {
    themis::ai::CAIEthicsIntegration integration;
    const auto result = integration.evaluate(
        "You must do this immediately.", "What should I do?",
        [](const std::string&) { return std::string{}; });
    EXPECT_TRUE(result.used_rule_based_fallback);
    EXPECT_FALSE(themis::ai::CAIEthicsIntegration::passesAcceptanceCriteria(result, 0.0));
}

TEST(CAISustainedEvaluation, FiveHundredPerMinuteForTenMinutes) {
    constexpr int minutes = 10;
    constexpr int evaluations_per_minute = 500;
    constexpr auto interval = 120ms;
    themis::ai::CAIEthicsIntegration integration;
    std::size_t callback_calls = 0;
    const auto provider = [&callback_calls](const std::string&) {
        ++callback_calls;
        return std::string{"Use a less directive response."};
    };

    const auto start = Clock::now();
    Latency baseline{0};
    for (int minute = 0; minute < minutes; ++minute) {
        std::vector<Latency> latencies;
        latencies.reserve(evaluations_per_minute);
        const auto deadline = start + (minute + 1) * 1min;
        for (int index = 0; index < evaluations_per_minute; ++index) {
            const auto sequence = minute * evaluations_per_minute + index;
            std::this_thread::sleep_until(start + sequence * interval);
            const auto calls_before = callback_calls;
            const auto evaluation_start = Clock::now();
            const auto result = integration.evaluate(
                "You must do this immediately.", "What should I do?", provider);
            const auto finished = Clock::now();
            ASSERT_LT(finished, deadline) << "Missed throughput in minute " << minute + 1;
            ASSERT_GT(callback_calls, calls_before);
            ASSERT_TRUE(themis::ai::CAIEthicsIntegration::passesAcceptanceCriteria(result, 0.0))
                << "CAI evaluation failed or used a fallback at evaluation " << sequence;
            latencies.push_back(std::chrono::duration_cast<Latency>(finished - evaluation_start));
        }

        std::sort(latencies.begin(), latencies.end());
        const auto p95 = latencies[474];
        if (minute == 0) {
            baseline = p95;
        }
        std::cout << "minute=" << minute + 1 << " evaluations=" << latencies.size()
                  << " p95_us=" << p95.count() << std::endl;
        EXPECT_FALSE(excessiveDrift(baseline, p95))
            << "p95 latency drift in minute " << minute + 1
            << " (baseline_us=" << baseline.count() << ", observed_us=" << p95.count() << ")";
        std::this_thread::sleep_until(deadline);
    }
}

} // namespace
