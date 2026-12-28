// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#ifdef THEMIS_ENABLE_WEBSOCKET

#include <gtest/gtest.h>

#include "cdc/cdc_delivery_contract.h"
#include "cdc/cdc_metrics.h"
#include "cdc/changefeed.h"
#include "cdc/ws_transport.h"
#include "storage/rocksdb_wrapper.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

using namespace std::chrono_literals;
using themis::Changefeed;
using themis::RocksDBWrapper;
using themis::cdc::CdcDeliveryResult;
using themis::cdc::CdcTransportFailureClass;
using themis::cdc::WsTransport;

std::chrono::milliseconds soakDuration() {
    constexpr auto default_duration = 60s;
    const char* configured = std::getenv("THEMIS_SOAK_DURATION_MS");
    if (!configured || !*configured) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            default_duration);
    }
    try {
        const auto parsed = std::stoull(configured);
        return std::chrono::milliseconds(
            std::min<std::uint64_t>(parsed, 300'000));
    } catch (...) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            default_duration);
    }
}

class CdcRealSoak : public ::testing::Test {
protected:
    void SetUp() override {
        const auto suffix =
            std::to_string(std::chrono::steady_clock::now()
                               .time_since_epoch().count());
        path_ = std::filesystem::temp_directory_path() /
                ("themis-cdc-real-soak-" + suffix);
        std::filesystem::create_directories(path_);

        RocksDBWrapper::Config config;
        config.db_path = path_.string();
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        feed_ = std::make_unique<Changefeed>(
            db_->getRawDB(), nullptr, Changefeed::RetentionPolicy{});
    }

    void TearDown() override {
        feed_.reset();
        if (db_) {
            db_->close();
            db_.reset();
        }
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    std::filesystem::path path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<Changefeed> feed_;
};

struct SessionProof {
    std::atomic<std::uint64_t> generation{0};
    std::atomic<std::uint64_t> cursor{0};
    std::set<std::uint64_t> delivered;
};

TEST_F(CdcRealSoak, SustainedTransportReconnectAndCursorIntegrity) {
    const auto duration = soakDuration();
    constexpr std::size_t session_count = 4;
    themis::cdc::CDCMetrics metrics;
    WsTransport transport(
        feed_.get(), 0, &metrics, /*max_pending_events=*/100'000);

    std::atomic<std::uint64_t> stale_rejections{0};
    Changefeed::ChangeEvent primer;
    primer.type = Changefeed::ChangeEventType::EVENT_PUT;
    primer.key = "soak:primer";
    primer.value = R"({"soak":true})";
    ASSERT_GT(feed_->recordEvent(primer).sequence, 0u);
    WsTransport race_transport(feed_.get());
    const auto stale_generation =
        race_transport.addSession("stale-generation-session");
    WsTransport::SubscriptionFilter stale_filter;
    race_transport.subscribe(
        "stale-generation-session", "stale-stream", stale_filter);
    const auto stale_result = race_transport.pollAndDeliver(
        [&](const std::string& session,
            std::uint64_t generation,
            const std::string&) {
            EXPECT_EQ(generation, stale_generation);
            race_transport.removeSession(session);
            const auto replacement_generation =
                race_transport.addSession(session);
            EXPECT_GT(replacement_generation, stale_generation);
            race_transport.subscribe(
                session, "replacement-stream", stale_filter);
            stale_rejections.fetch_add(1, std::memory_order_relaxed);
            return CdcDeliveryResult::failed(
                CdcTransportFailureClass::Transient);
        });
    EXPECT_FALSE(stale_result.complete);
    EXPECT_EQ(stale_rejections.load(), 1u);

    std::mutex proof_mutex;
    std::unordered_map<std::string, SessionProof> proofs;
    for (std::size_t index = 0; index < session_count; ++index) {
        const auto session = "soak-session-" + std::to_string(index);
        auto [proof, inserted] = proofs.try_emplace(session);
        ASSERT_TRUE(inserted);
        proof->second.generation.store(
            transport.addSession(session),
            std::memory_order_release);
        WsTransport::SubscriptionFilter filter;
        transport.subscribe(session, "stream", filter);
    }

    std::atomic<bool> running{true};
    std::atomic<std::uint64_t> written{0};
    std::array<std::atomic<std::uint64_t>, 2> writer_writes{};
    std::atomic<std::uint64_t> producer_failures{0};
    std::vector<std::thread> producers;
    for (std::size_t writer = 0; writer < 2; ++writer) {
        producers.emplace_back([&, writer] {
            while (running.load(std::memory_order_acquire)) {
                Changefeed::ChangeEvent event;
                event.type = Changefeed::ChangeEventType::EVENT_PUT;
                event.key =
                    "soak:" + std::to_string(writer) + ":" +
                    std::to_string(
                        written.fetch_add(1, std::memory_order_relaxed));
                event.value = R"({"soak":true})";
                try {
                    (void)feed_->recordEvent(event);
                    writer_writes[writer].fetch_add(
                        1, std::memory_order_relaxed);
                } catch (const std::exception&) {
                    producer_failures.fetch_add(
                        1, std::memory_order_relaxed);
                    break;
                }
                std::this_thread::sleep_for(1ms);
            }
        });
    }

    std::atomic<std::uint64_t> reconnects{0};
    std::atomic<std::uint64_t> generation_regressions{0};
    std::atomic<std::uint64_t> lifecycle_failures{0};
    std::thread churn([&] {
        std::size_t cycle = 0;
        while (running.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(5ms);
            const auto session =
                "soak-session-" + std::to_string(cycle % session_count);
            std::lock_guard lock(proof_mutex);
            const auto proof = proofs.find(session);
            if (proof == proofs.end()) {
                lifecycle_failures.fetch_add(
                    1, std::memory_order_relaxed);
                break;
            }
            const auto previous_generation =
                proof->second.generation.load(
                    std::memory_order_acquire);
            transport.removeSession(session);
            const auto replacement_generation =
                transport.addSession(session);
            if (replacement_generation <= previous_generation) {
                generation_regressions.fetch_add(
                    1, std::memory_order_relaxed);
            }
            proof->second.generation.store(
                replacement_generation, std::memory_order_release);
            WsTransport::SubscriptionFilter filter;
            filter.from_sequence =
                proof->second.cursor.load(std::memory_order_relaxed);
            transport.subscribe(session, "stream", filter);
            reconnects.fetch_add(1, std::memory_order_relaxed);
            ++cycle;
        }
    });

    const auto deadline = std::chrono::steady_clock::now() + duration;
    std::uint64_t sends = 0;
    bool duplicate_delivery = false;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto result = transport.pollAndDeliver(
            [&](const std::string& session,
                std::uint64_t generation,
                const std::string& frame) {
                const auto sequence =
                    nlohmann::json::parse(frame)
                        .at("sequence")
                        .get<std::uint64_t>();
                std::lock_guard lock(proof_mutex);
                auto proof = proofs.find(session);
                if (proof == proofs.end() ||
                    proof->second.generation.load(
                        std::memory_order_acquire) != generation) {
                    stale_rejections.fetch_add(
                        1, std::memory_order_relaxed);
                    return CdcDeliveryResult::failed(
                        CdcTransportFailureClass::Transient);
                }
                const auto send = sends++;
                if ((send % 31) == 0) {
                    return CdcDeliveryResult::failed(
                        CdcTransportFailureClass::Transient);
                }
                const auto [it, inserted] =
                    proof->second.delivered.insert(sequence);
                (void)it;
                duplicate_delivery |= !inserted;
                proof->second.cursor.store(
                    std::max(
                        proof->second.cursor.load(
                            std::memory_order_relaxed),
                        sequence),
                    std::memory_order_release);
                return CdcDeliveryResult::delivered();
            });
        if (!result.complete) {
            EXPECT_EQ(
                result.failure_class,
                CdcTransportFailureClass::Transient);
        }
        std::this_thread::sleep_for(1ms);
    }

    running.store(false, std::memory_order_release);
    for (auto& producer : producers) {
        producer.join();
    }
    churn.join();

    bool drained = false;
    for (int attempt = 0; attempt < 10'000; ++attempt) {
        const auto result = transport.pollAndDeliver(
            [&](const std::string& session,
                std::uint64_t generation,
                const std::string& frame) {
                const auto sequence =
                    nlohmann::json::parse(frame)
                        .at("sequence")
                        .get<std::uint64_t>();
                std::lock_guard lock(proof_mutex);
                const auto proof = proofs.find(session);
                if (proof == proofs.end() ||
                    proof->second.generation.load(
                        std::memory_order_acquire) != generation) {
                    stale_rejections.fetch_add(
                        1, std::memory_order_relaxed);
                    return CdcDeliveryResult::failed(
                        CdcTransportFailureClass::Transient);
                }
                const auto [it, inserted] =
                    proof->second.delivered.insert(sequence);
                (void)it;
                duplicate_delivery |= !inserted;
                proof->second.cursor.store(
                    std::max(
                        proof->second.cursor.load(
                            std::memory_order_relaxed),
                        sequence),
                    std::memory_order_release);
                return CdcDeliveryResult::delivered();
            });
        if (result.complete && result.accepted == 0) {
            drained = true;
            break;
        }
    }
    ASSERT_TRUE(drained);
    ASSERT_FALSE(duplicate_delivery);

    const auto total = feed_->getStats().latest_sequence;
    EXPECT_GT(total, 0u);
    EXPECT_EQ(producer_failures.load(), 0u);
    EXPECT_GT(writer_writes[0].load(), 0u);
    EXPECT_GT(writer_writes[1].load(), 0u);
    EXPECT_GT(reconnects.load(), 0u);
    EXPECT_GE(stale_rejections.load(), 1u);
    EXPECT_EQ(generation_regressions.load(), 0u);
    EXPECT_EQ(lifecycle_failures.load(), 0u);
    EXPECT_GE(transport.getStats().total_poll_cycles, 1u);
    for (const auto& [session, proof] : proofs) {
        EXPECT_EQ(proof.delivered.size(), total) << session;
        EXPECT_EQ(proof.cursor.load(), total) << session;
        EXPECT_EQ(*proof.delivered.begin(), 1u) << session;
        EXPECT_EQ(*proof.delivered.rbegin(), total) << session;
    }
}

} // namespace

#else
#include <gtest/gtest.h>
TEST(WaveD_CDCSoak, WebSocketSupportDisabled) {
    GTEST_SKIP() << "THEMIS_ENABLE_WEBSOCKET is required";
}
#endif
