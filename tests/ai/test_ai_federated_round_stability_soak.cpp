#include <gtest/gtest.h>

#include "importers/federated_learning.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using Coordinator = themis::importers::FederatedImportCoordinator::FederatedTrainingCoordinator;
using ParticipantGradient = Coordinator::ParticipantGradient;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr int kRoundsPerMinute = 10;
constexpr int kSoakMinutes = 30;
constexpr auto kRoundInterval = 1min / kRoundsPerMinute;

std::vector<ParticipantGradient> participantGradients(double parameter) {
    std::vector<ParticipantGradient> updates;
    updates.reserve(10);
    for (int participant = 0; participant < 10; ++participant) {
        const double target = participant % 2 == 0 ? 0.5 : 1.5;
        updates.push_back({
            "node-" + std::to_string(participant),
            {2.0 * (parameter - target)},
            1
        });
    }
    return updates;
}

double applyRound(Coordinator& coordinator, double parameter, int round) {
    const auto result = coordinator.aggregateRound(
        participantGradients(parameter), "FedAvg", false, "stability-round-" + std::to_string(round));
    EXPECT_EQ(result.participants, 10u);
    EXPECT_EQ(result.total_samples, 10u);
    EXPECT_EQ(result.aggregated_gradient.size(), 1u);
    if (result.aggregated_gradient.size() != 1) {
        return parameter;
    }

    const double gradient = result.aggregated_gradient.front();
    EXPECT_TRUE(std::isfinite(gradient));
    EXPECT_EQ(result.algorithm_used, "FedAvg");
    constexpr double learning_rate = 0.05;
    return parameter - learning_rate * gradient;
}

TEST(FederatedRoundStabilityContract, RepeatedFedAvgRoundsRemainConvergent) {
    Coordinator coordinator;
    double parameter = 0.0;
    double previous_error = std::abs(parameter - 1.0);

    for (int round = 0; round < 30; ++round) {
        parameter = applyRound(coordinator, parameter, round);
        ASSERT_TRUE(std::isfinite(parameter));
        const double error = std::abs(parameter - 1.0);
        EXPECT_LE(error, previous_error + 1e-12);
        previous_error = error;
    }
    EXPECT_LT(previous_error, 0.05);
}

TEST(FederatedRoundStabilityContract, RejectsMismatchedParticipantDimensions) {
    Coordinator coordinator;
    const std::vector<ParticipantGradient> updates = {
        {"node-1", {1.0, 2.0}, 1},
        {"node-2", {1.0}, 1},
    };

    EXPECT_THROW(coordinator.aggregateRound(updates), std::invalid_argument);
}

TEST(FederatedRoundStabilitySoak, ThirtyMinutesAtTenRoundsPerMinute) {
    Coordinator coordinator;
    double parameter = 0.0;
    double previous_minute_error = std::abs(parameter - 1.0);
    const auto start = Clock::now();
    std::chrono::microseconds max_round_latency{0};

    for (int round = 0; round < kRoundsPerMinute * kSoakMinutes; ++round) {
        const auto scheduled = start + round * kRoundInterval;
        std::this_thread::sleep_until(scheduled);
        const auto round_start = Clock::now();
        parameter = applyRound(coordinator, parameter, round);
        const auto round_end = Clock::now();
        ASSERT_TRUE(std::isfinite(parameter)) << "Non-finite model parameter at round " << round + 1;
        ASSERT_LE(round_end, scheduled + kRoundInterval)
            << "Missed the 10-rounds-per-minute cadence at round " << round + 1;

        const auto latency = std::chrono::duration_cast<std::chrono::microseconds>(round_end - round_start);
        max_round_latency = std::max(max_round_latency, latency);

        if ((round + 1) % kRoundsPerMinute == 0) {
            const int minute = (round + 1) / kRoundsPerMinute;
            const double error = std::abs(parameter - 1.0);
            ASSERT_LE(error, previous_minute_error + 1e-12)
                << "Convergence regressed in minute " << minute;
            previous_minute_error = error;

            std::cout << "minute=" << minute
                      << " rounds=" << kRoundsPerMinute
                      << " parameter=" << parameter
                      << " error=" << error
                      << " max_round_latency_us=" << max_round_latency.count()
                      << std::endl;
            max_round_latency = std::chrono::microseconds{0};
        }
    }

    EXPECT_LT(previous_minute_error, 1e-6);
    std::this_thread::sleep_until(start + std::chrono::minutes{kSoakMinutes});
}

} // namespace
