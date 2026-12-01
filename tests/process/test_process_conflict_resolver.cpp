/**
 * @file test_process_conflict_resolver.cpp
 * @brief Production-path failure and timeout tests for ProcessConflictResolver.
 */

#include <gtest/gtest.h>

#include "process/process_conflict_resolution_callback.h"
#include "process/process_conflict_resolver.h"

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace {

using themis::process::ConflictMetadata;
using themis::process::ConflictResolverConfig;
using themis::process::ProcessConflictResolver;
using themis::process::ProcessConflictResolverCallback;

class BlockingCallback final : public ProcessConflictResolverCallback {
public:
    explicit BlockingCallback(std::shared_future<void> release)
        : release_(std::move(release)) {}

    std::string Resolve(const ConflictMetadata& metadata) override {
        invocations_.fetch_add(1, std::memory_order_relaxed);
        started_.store(true, std::memory_order_release);
        release_.wait();
        return metadata.v2_id;
    }

    int invocations() const {
        return invocations_.load(std::memory_order_relaxed);
    }

    bool waitUntilStarted(std::chrono::milliseconds timeout) const {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (!started_.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        return started_.load(std::memory_order_acquire);
    }

private:
    std::shared_future<void> release_;
    std::atomic<bool> started_{false};
    std::atomic<int> invocations_{0};
};

class InvalidWinnerCallback final : public ProcessConflictResolverCallback {
public:
    std::string Resolve(const ConflictMetadata&) override {
        return "not-a-candidate";
    }
};

class ThrowingCallback final : public ProcessConflictResolverCallback {
public:
    std::string Resolve(const ConflictMetadata&) override {
        throw std::runtime_error("callback failure");
    }
};

ConflictResolverConfig customConfig(uint32_t timeout_ms = 20) {
    ConflictResolverConfig config;
    config.strategy = "custom";
    config.callback_timeout_ms = timeout_ms;
    return config;
}

}  // namespace

TEST(ProcessConflictResolverTest, ConfiguredTimeoutReturnsBeforeCallbackCompletes) {
    std::promise<void> release;
    const auto callback = std::make_shared<BlockingCallback>(release.get_future().share());
    auto resolver = ProcessConflictResolver::Create(customConfig());
    resolver->RegisterResolver(callback);

    const auto started_at = std::chrono::steady_clock::now();
    const std::string winner =
        resolver->ResolveConflict("model", "v1", 20, "n1", "v2", 10, "n2");
    const auto elapsed = std::chrono::steady_clock::now() - started_at;

    EXPECT_EQ(winner, "v1");
    EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(),
              500);
    EXPECT_LE(callback->invocations(), 1);
    release.set_value();
}

TEST(ProcessConflictResolverTest, TimedOutCallbackAdmissionRemainsBounded) {
    std::promise<void> release;
    const auto callback = std::make_shared<BlockingCallback>(release.get_future().share());
    auto resolver = ProcessConflictResolver::Create(customConfig());
    resolver->RegisterResolver(callback);

    EXPECT_EQ(resolver->ResolveConflict(
                  "model", "v1", 20, "n1", "v2", 10, "n2"),
              "v1");
    ASSERT_TRUE(callback->waitUntilStarted(std::chrono::milliseconds(500)));
    EXPECT_EQ(resolver->ResolveConflict(
                  "model", "v3", 40, "n1", "v4", 30, "n2"),
              "v3");
    EXPECT_EQ(callback->invocations(), 1);
    release.set_value();
}

TEST(ProcessConflictResolverTest, ResolverDestructionDoesNotWaitForTimedOutCallback) {
    std::promise<void> release;
    const auto callback = std::make_shared<BlockingCallback>(release.get_future().share());
    {
        auto resolver = ProcessConflictResolver::Create(customConfig());
        resolver->RegisterResolver(callback);
        EXPECT_EQ(resolver->ResolveConflict(
                      "model", "v1", 20, "n1", "v2", 10, "n2"),
                  "v1");
        ASSERT_TRUE(callback->waitUntilStarted(std::chrono::milliseconds(500)));
    }

    release.set_value();
}

TEST(ProcessConflictResolverTest, InvalidCallbackWinnerUsesDeterministicFallback) {
    auto resolver = ProcessConflictResolver::Create(customConfig());
    resolver->RegisterResolver(std::make_shared<InvalidWinnerCallback>());

    EXPECT_EQ(resolver->ResolveConflict(
                  "model", "v1", 20, "n1", "v2", 10, "n2"),
              "v1");
}

TEST(ProcessConflictResolverTest, CallbackExceptionUsesDeterministicFallback) {
    auto resolver = ProcessConflictResolver::Create(customConfig());
    resolver->RegisterResolver(std::make_shared<ThrowingCallback>());

    EXPECT_EQ(resolver->ResolveConflict(
                  "model", "v1", 10, "n1", "v2", 20, "n2"),
              "v2");
}

TEST(ProcessConflictResolverTest, InvalidStrategyIsRejected) {
    ConflictResolverConfig config;
    config.strategy = "unknown";
    EXPECT_THROW(
        { ProcessConflictResolver::Create(config); },
        std::invalid_argument);
}

TEST(ProcessConflictResolverTest, InvalidConflictInputIsRejected) {
    auto resolver = ProcessConflictResolver::Create(ConflictResolverConfig{});

    EXPECT_THROW(
        resolver->ResolveConflict("", "v1", 1, "n1", "v2", 2, "n2"),
        std::invalid_argument);
    EXPECT_THROW(
        resolver->ResolveConflict("model", "same", 1, "n1", "same", 2, "n2"),
        std::invalid_argument);
}
