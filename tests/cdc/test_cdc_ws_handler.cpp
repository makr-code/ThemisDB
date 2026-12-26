#include <gtest/gtest.h>
#include "cdc/cdc_ws_handler.h"
#include "cdc/changefeed.h"
#include "cdc/consumer_group.h"
#include "storage/rocksdb_wrapper.h"
#include <nlohmann/json.hpp>
#include <rocksdb/env.h>
#include <rocksdb/utilities/transaction_db.h>
#include <atomic>
#include <filesystem>
#include <string_view>
#include <thread>

using namespace themis::cdc;
using themis::RocksDBWrapper;
using json = nlohmann::json;

namespace {

class WalSyncFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_release);
    }

    bool consume() noexcept {
        if (!armed_.exchange(false, std::memory_order_acq_rel)) {
            return false;
        }
        triggered_.store(true, std::memory_order_release);
        return true;
    }

    bool triggered() const noexcept {
        return triggered_.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> armed_{false};
    std::atomic<bool> triggered_{false};
};

class FaultingWalFile final : public rocksdb::WritableFileWrapper {
public:
    FaultingWalFile(std::unique_ptr<rocksdb::WritableFile> target,
                    WalSyncFailure& failure)
        : rocksdb::WritableFileWrapper(target.get()),
          target_(std::move(target)),
          failure_(failure) {}

    rocksdb::Status Sync() override {
        if (failure_.consume()) {
            return rocksdb::Status::IOError(
                "injected CDC acknowledgement WAL sync failure");
        }
        return rocksdb::WritableFileWrapper::Sync();
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    WalSyncFailure& failure_;
};

class FaultingWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit FaultingWalEnv(WalSyncFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status =
            rocksdb::EnvWrapper::NewWritableFile(filename, result, options);
        constexpr std::string_view wal_suffix = ".log";
        if (!status.ok() || filename.size() < wal_suffix.size() ||
            filename.compare(filename.size() - wal_suffix.size(),
                             wal_suffix.size(), wal_suffix) != 0) {
            return status;
        }
        *result =
            std::make_unique<FaultingWalFile>(std::move(*result), failure_);
        return status;
    }

private:
    WalSyncFailure& failure_;
};

} // namespace

// ============================================================================
// Subscribe / Unsubscribe
// ============================================================================

TEST(CdcWsHandlerTest, SubscribeReturnsSubscribedAck) {
    CdcWebSocketHandler handler;

    json frame = {{"action", "subscribe"}, {"id", "sub-1"}, {"collection", "orders"}};
    auto responses = handler.handleFrame(frame);

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "subscribed");
    EXPECT_EQ(responses[0]["id"],     "sub-1");
}

TEST(CdcWsHandlerTest, SubscribeWithoutIdReturnsError) {
    CdcWebSocketHandler handler;

    json frame = {{"action", "subscribe"}, {"collection", "orders"}};
    auto responses = handler.handleFrame(frame);

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerTest, SubscribeCreatesActiveSubscription) {
    CdcWebSocketHandler handler;

    EXPECT_FALSE(handler.hasSubscriptions());

    json frame = {{"action", "subscribe"}, {"id", "s1"}, {"collection", "users"}};
    handler.handleFrame(frame);

    EXPECT_TRUE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerTest, UnsubscribeRemovesSubscription) {
    CdcWebSocketHandler handler;

    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "users"}});
    EXPECT_TRUE(handler.hasSubscriptions());

    auto responses = handler.handleFrame({{"action", "unsubscribe"}, {"id", "s1"}});

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "unsubscribed");
    EXPECT_EQ(responses[0]["id"],     "s1");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerTest, UnsubscribeWithoutIdReturnsError) {
    CdcWebSocketHandler handler;

    auto responses = handler.handleFrame({{"action", "unsubscribe"}});
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerTest, MultipleNamedSubscriptionsCoexist) {
    CdcWebSocketHandler handler;

    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "orders"}});
    handler.handleFrame({{"action", "subscribe"}, {"id", "s2"}, {"collection", "inventory"}});

    EXPECT_TRUE(handler.hasSubscriptions());

    handler.handleFrame({{"action", "unsubscribe"}, {"id", "s1"}});
    EXPECT_TRUE(handler.hasSubscriptions()); // s2 still active

    handler.handleFrame({{"action", "unsubscribe"}, {"id", "s2"}});
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerTest, DuplicateSubscribeIdOverwrites) {
    CdcWebSocketHandler handler;

    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "orders"}});
    // Subscribe again with the same id but different collection
    auto responses = handler.handleFrame(
        {{"action", "subscribe"}, {"id", "s1"}, {"collection", "inventory"}});

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "subscribed");
    EXPECT_TRUE(handler.hasSubscriptions());
}

// ============================================================================
// Ack
// ============================================================================

TEST(CdcWsHandlerTest, AckWithoutIdReturnsError) {
    CdcWebSocketHandler handler;

    auto responses = handler.handleFrame({{"action", "ack"}, {"sequence", 42}});
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerTest, AckForUnknownIdReturnsError) {
    CdcWebSocketHandler handler;

    auto responses = handler.handleFrame(
        {{"action", "ack"}, {"id", "ghost"}, {"sequence", 10}});
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerTest, AckProducesNoResponseOnSuccess) {
    CdcWebSocketHandler handler;
    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "items"}});

    // No pending events yet; ack should be silently accepted
    auto responses = handler.handleFrame(
        {{"action", "ack"}, {"id", "s1"}, {"sequence", 0}});
    EXPECT_TRUE(responses.empty());
}

// ============================================================================
// Unknown action
// ============================================================================

TEST(CdcWsHandlerTest, UnknownActionReturnsError) {
    CdcWebSocketHandler handler;

    auto responses = handler.handleFrame({{"action", "teleport"}});
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

// ============================================================================
// Event-type and key_prefix parsing
// ============================================================================

TEST(CdcWsHandlerTest, CollectionMapsToKeyPrefix) {
    // This tests the frame parsing path; actual event filtering is exercised
    // by integration tests with a live Changefeed.
    CdcWebSocketHandler handler;

    json frame = {{"action", "subscribe"}, {"id", "s1"}, {"collection", "orders"}};
    auto responses = handler.handleFrame(frame);

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "subscribed");
}

TEST(CdcWsHandlerTest, ExplicitKeyPrefixIsRejected) {
    CdcWebSocketHandler handler;

    json frame = {
        {"action",     "subscribe"},
        {"id",         "s1"},
        {"collection", "orders"},
        {"key_prefix", "US-"}
    };
    auto responses = handler.handleFrame(frame);
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerTest, EventTypesArrayParsed) {
    CdcWebSocketHandler handler;

    json frame = {
        {"action",      "subscribe"},
        {"id",          "s1"},
        {"collection",  "items"},
        {"event_types", json::array({"PUT", "DELETE"})}
    };
    auto responses = handler.handleFrame(frame);
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "subscribed");
}

TEST(CdcWsHandlerTest, IdentityScopeIsDelimiterSafe) {
    const auto left = CdcWebSocketHandler::makeIdentityScope(
        "tenant", "a:b");
    const auto right = CdcWebSocketHandler::makeIdentityScope(
        "tenant:a", "b");

    EXPECT_NE(left, right);
    EXPECT_EQ(CdcWebSocketHandler::makeIdentityScope("tenant", "a:b"),
              left);
}

// ============================================================================
// from_sequence in subscribe frame
// ============================================================================

TEST(CdcWsHandlerTest, FromSequenceInSubscribeFrame) {
    CdcWebSocketHandler handler;

    json frame = {
        {"action",        "subscribe"},
        {"id",            "s1"},
        {"collection",    "logs"},
        {"from_sequence", uint64_t(100)}
    };
    auto responses = handler.handleFrame(frame);
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "subscribed");
}

// ============================================================================
// checkRedelivery – no redelivery before timeout
// ============================================================================

TEST(CdcWsHandlerTest, CheckRedeliveryReturnsEmptyBeforeTimeout) {
    CdcWebSocketHandler handler;
    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "x"}});

    // No events polled yet; redelivery queue is empty
    auto redeliveries = handler.checkRedelivery();
    EXPECT_TRUE(redeliveries.empty());
}

// ============================================================================
// hasSubscriptions edge cases
// ============================================================================

TEST(CdcWsHandlerTest, HasSubscriptionsFalseOnFreshHandler) {
    CdcWebSocketHandler handler;
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerTest, HasSubscriptionsTrueAfterSubscribe) {
    CdcWebSocketHandler handler;
    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "c"}});
    EXPECT_TRUE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerTest, HasSubscriptionsFalseAfterAllUnsubscribed) {
    CdcWebSocketHandler handler;
    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "c"}});
    handler.handleFrame({{"action", "unsubscribe"}, {"id", "s1"}});
    EXPECT_FALSE(handler.hasSubscriptions());
}

// ============================================================================
// cdc_ws_overflow_total metric — unit tests (no RocksDB needed)
// ============================================================================

TEST(CdcWsHandlerTest, OverflowCounterStartsAtZero) {
    CdcWebSocketHandler handler;
    EXPECT_EQ(handler.getWsOverflowTotal(), 0u);
}

TEST(CdcWsHandlerTest, OverflowCounterUnchangedWithoutBackpressure) {
    CdcWebSocketHandler handler;
    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "c"}});
    // No events polled; counter should remain 0.
    EXPECT_EQ(handler.getWsOverflowTotal(), 0u);
}

// ============================================================================
// cdc_ws_overflow_total metric — integration test (RocksDB-backed)
// ============================================================================

class CdcWsOverflowTest : public ::testing::Test {
protected:
    static void safeRemoveDbPath(const std::filesystem::path& path) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        if (ec) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            std::filesystem::remove_all(path, ec);
        }
    }

    void SetUp() override {
        static std::atomic<uint64_t> sequence{0};
        test_db_path_ =
            (std::filesystem::temp_directory_path() /
             ("test_cdc_ws_handler_overflow-" +
              std::to_string(
                  std::chrono::steady_clock::now().time_since_epoch().count()) +
              "-" + std::to_string(sequence.fetch_add(1))))
                .string();
        safeRemoveDbPath(test_db_path_);

        RocksDBWrapper::Config cfg;
        cfg.db_path = test_db_path_;
        cfg.env = &fault_env_;
        cfg.merge_operator_preset =
            RocksDBWrapper::Config::MergeOperatorPreset::SequenceU64Increment;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());

        changefeed_ = std::make_unique<themis::Changefeed>(db_->getDB(), nullptr);
    }

    void TearDown() override {
        changefeed_.reset();
        if (db_) {
            db_->close();
        }
        db_.reset();
        safeRemoveDbPath(test_db_path_);
    }

    std::string test_db_path_;
    WalSyncFailure wal_sync_failure_;
    FaultingWalEnv fault_env_{wal_sync_failure_};
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<themis::Changefeed> changefeed_;
};

TEST_F(CdcWsOverflowTest, OverflowCounterIncrementsWhenPendingAckQueueFull) {
    // Create handler with max_pending_ack = 0 to trigger back-pressure immediately
    // on every pollEvents() call for any subscription.
    CdcWebSocketHandler handler(/*max_pending_ack=*/0);

    handler.handleFrame({{"action", "subscribe"}, {"id", "s1"}, {"collection", "items"}});

    EXPECT_EQ(handler.getWsOverflowTotal(), 0u);

    // First poll: pending_ack.size() (0) >= max_pending_ack_ (0) → overflow fires
    handler.pollEvents(*changefeed_);
    EXPECT_EQ(handler.getWsOverflowTotal(), 1u);

    // Second poll: counter keeps incrementing
    handler.pollEvents(*changefeed_);
    EXPECT_EQ(handler.getWsOverflowTotal(), 2u);
}

// ============================================================================
// Consumer-group protocol (v1.8.0) — unit tests (no RocksDB / ConsumerGroupManager)
// ============================================================================

TEST(CdcWsHandlerGroupTest, SubscribeWithGroupIdWithoutManagerFailsClosed) {
    CdcWebSocketHandler handler;

    json frame = {
        {"action",      "subscribe"},
        {"group_id",    "etl-workers"},
        {"consumer_id", "worker-3"},
        {"collection",  "orders"}
    };
    auto responses = handler.handleFrame(frame);

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerGroupTest, SubscribeWithGroupIdAndExplicitIdWithoutManagerFailsClosed) {
    CdcWebSocketHandler handler;

    json frame = {
        {"action",      "subscribe"},
        {"id",          "my-sub"},
        {"group_id",    "etl-workers"},
        {"consumer_id", "worker-3"},
        {"collection",  "orders"}
    };
    auto responses = handler.handleFrame(frame);

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerGroupTest, SubscribeWithNoIdAndNoGroupIdReturnsError) {
    CdcWebSocketHandler handler;

    json frame = {{"action", "subscribe"}, {"collection", "orders"}};
    auto responses = handler.handleFrame(frame);

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerGroupTest, UnsubscribeUnavailableGroupReturnsError) {
    CdcWebSocketHandler handler;

    handler.handleFrame({{"action", "subscribe"},
                          {"group_id", "grp"}, {"consumer_id", "c0"},
                          {"collection", "items"}});
    EXPECT_FALSE(handler.hasSubscriptions());

    auto responses = handler.handleFrame({{"action", "unsubscribe"},
                                           {"group_id", "grp"}, {"consumer_id", "c0"}});
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerGroupTest, AckByGroupIdRejectsUndeliveredSequence) {
    CdcWebSocketHandler handler;

    handler.handleFrame({{"action", "subscribe"},
                          {"group_id", "etl-workers"}, {"consumer_id", "w0"},
                          {"collection", "orders"}});

    auto responses = handler.handleFrame({
        {"action",   "ack"},
        {"group_id", "etl-workers"},
        {"sequence", uint64_t(100)}
    });
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

TEST(CdcWsHandlerGroupTest, SubscribeWithGroupIdNoManagerFailsClosed) {
    CdcWebSocketHandler handler; // no ConsumerGroupManager

    auto responses = handler.handleFrame({
        {"action",      "subscribe"},
        {"group_id",    "etl-workers"},
        {"consumer_id", "worker-3"},
        {"collection",  "orders"}
    });

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST(CdcWsHandlerGroupTest, AckByIdWithNoGroupIdOrIdReturnsError) {
    CdcWebSocketHandler handler;

    auto responses = handler.handleFrame({{"action", "ack"}, {"sequence", 42}});
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
}

// ============================================================================
// Consumer-group integration test (RocksDB-backed, ConsumerGroupManager)
// ============================================================================

class CdcWsGroupIntegrationTest : public ::testing::Test {
protected:
    void safeRemoveDbPath(const std::filesystem::path& path) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        if (ec) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            std::error_code retry_ec;
            std::filesystem::remove_all(path, retry_ec);
        }
    }

    void SetUp() override {
        test_db_path_ = "./data/test_cdc_ws_group_integration";
        safeRemoveDbPath(test_db_path_);

        RocksDBWrapper::Config cfg;
        cfg.db_path = test_db_path_;
        cfg.env = &fault_env_;
        cfg.merge_operator_preset =
            RocksDBWrapper::Config::MergeOperatorPreset::SequenceU64Increment;
        db_ = std::make_unique<RocksDBWrapper>(cfg);
        ASSERT_TRUE(db_->open());

        themis::Changefeed::RetentionPolicy ret;
        ret.enabled = false;
        changefeed_ = std::make_unique<themis::Changefeed>(db_->getDB(), nullptr, ret);

        group_mgr_ = std::make_unique<themis::cdc::ConsumerGroupManager>(
            db_->getDB(), nullptr);

        // Create the group used in all sub-tests (single partition).
        themis::cdc::ConsumerGroupConfig group_cfg;
        group_cfg.group_id       = "etl-workers";
        group_cfg.consumer_count = 1;
        group_mgr_->createGroup(group_cfg);
    }

    void TearDown() override {
        group_mgr_.reset();
        changefeed_.reset();
        if (db_) {
            db_->close();
            db_.reset();
        }
        safeRemoveDbPath(test_db_path_);
    }

    // Insert change events with keys of the form "orders:<suffix>"
    void addOrderEvents(int count) {
        for (int i = 0; i < count; ++i) {
            themis::Changefeed::ChangeEvent ev;
            ev.type  = themis::Changefeed::ChangeEventType::EVENT_PUT;
            ev.key   = "orders:item-" + std::to_string(i);
            ev.value = "{\"qty\":" + std::to_string(i) + "}";
            changefeed_->recordEvent(ev);
        }
    }

    std::string test_db_path_;
    WalSyncFailure wal_sync_failure_;
    FaultingWalEnv fault_env_{wal_sync_failure_};
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<themis::Changefeed> changefeed_;
    std::unique_ptr<themis::cdc::ConsumerGroupManager> group_mgr_;
};

TEST_F(CdcWsGroupIntegrationTest, SubscribeResumesFromCommittedOffset) {
    // Write 5 events and commit offset to sequence of 3rd event.
    addOrderEvents(5);

    // Fetch first three events to determine their sequences.
    themis::Changefeed::ListOptions opts;
    opts.from_sequence = 0;
    opts.limit         = 3;
    auto events = changefeed_->listEvents(opts);
    ASSERT_EQ(events.size(), 3u);

    const uint64_t third_seq = events.back().sequence;
    group_mgr_->recordDelivery(
        "etl-workers", "worker-0", events.back());
    group_mgr_->acknowledgeEvents(
        "etl-workers", "worker-0", third_seq);
    EXPECT_EQ(group_mgr_->getCommittedOffset("etl-workers"), third_seq);

    // Create handler and subscribe in group mode.
    CdcWebSocketHandler handler(CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());

    auto responses = handler.handleFrame({
        {"action",      "subscribe"},
        {"group_id",    "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection",  "orders"}
    });
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "subscribed");

    // Poll should only return events after the committed offset.
    auto frames = handler.pollEvents(*changefeed_);
    for (const auto& f : frames) {
        const uint64_t seq = f.value("sequence", uint64_t(0));
        EXPECT_GT(seq, third_seq)
            << "Expected events only after committed offset " << third_seq;
    }
}

TEST_F(CdcWsGroupIntegrationTest, AckByGroupIdAdvancesCommittedOffset) {
    addOrderEvents(3);

    CdcWebSocketHandler handler(CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    handler.handleFrame({
        {"action",      "subscribe"},
        {"group_id",    "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection",  "orders"}
    });

    // Poll to retrieve events.
    auto frames = handler.pollEvents(*changefeed_);
    ASSERT_FALSE(frames.empty());

    const uint64_t last_seq = frames.back().value("sequence", uint64_t(0));

    // Acknowledge by group_id.
    auto ack_responses = handler.handleFrame({
        {"action",   "ack"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"sequence", last_seq}
    });
    EXPECT_TRUE(ack_responses.empty());  // No response on success

    // Durable committed offset must reflect the ack.
    EXPECT_EQ(group_mgr_->getCommittedOffset("etl-workers"), last_seq);
}

TEST_F(CdcWsGroupIntegrationTest,
       DelimiterCollidingGroupIdentitiesRemainIndependent) {
    for (const auto* group_id : {"a", "a:b"}) {
        ConsumerGroupConfig cfg;
        cfg.group_id = group_id;
        cfg.consumer_count = 1;
        group_mgr_->createGroup(cfg);
    }

    addOrderEvents(1);
    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "a"},
        {"consumer_id", "b:c"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "a:b"},
        {"consumer_id", "c"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");

    const auto frames = handler.pollEvents(*changefeed_);
    ASSERT_EQ(frames.size(), 2u);
    const auto sequence = frames.front()["sequence"].get<uint64_t>();
    EXPECT_TRUE(handler.handleFrame({
        {"action", "ack"},
        {"group_id", "a"},
        {"consumer_id", "b:c"},
        {"sequence", sequence}
    }).empty());
    EXPECT_EQ(group_mgr_->getCommittedOffset("a"), sequence);
    EXPECT_EQ(group_mgr_->getCommittedOffset("a:b"), 0u);
}

TEST_F(CdcWsGroupIntegrationTest,
       ExplicitSubscriptionIdCannotCollideWithGroupIdentity) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "a";
    cfg.consumer_count = 1;
    group_mgr_->createGroup(cfg);

    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "a"},
        {"consumer_id", "b:c"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"id", "a:b:c"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");

    ASSERT_EQ(handler.handleFrame({
        {"action", "unsubscribe"},
        {"id", "a:b:c"}
    })[0]["action"], "unsubscribed");
    EXPECT_TRUE(handler.hasSubscriptions());
    ASSERT_EQ(handler.handleFrame({
        {"action", "unsubscribe"},
        {"group_id", "a"},
        {"consumer_id", "b:c"}
    })[0]["action"], "unsubscribed");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST_F(CdcWsGroupIntegrationTest,
       AckIdRemainsAuthoritativeForAuthorizationAndMutation) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "target-group";
    cfg.consumer_count = 1;
    group_mgr_->createGroup(cfg);

    themis::Changefeed::ChangeEvent ev;
    ev.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
    ev.key = "users:user-1";
    ev.value = "{}";
    const auto sequence = changefeed_->recordEvent(ev).sequence;

    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"id", "allowed"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"id", "target"},
        {"group_id", "target-group"},
        {"consumer_id", "worker-0"},
        {"collection", "users"}
    })[0]["action"], "subscribed");
    ASSERT_EQ(handler.pollEvents(*changefeed_).size(), 1u);

    const json mixed_ack = {
        {"action", "ack"},
        {"id", "allowed"},
        {"group_id", "target-group"},
        {"consumer_id", "worker-0"},
        {"sequence", sequence}
    };
    EXPECT_EQ(handler.subscriptionCollection(mixed_ack), "orders");
    const auto responses = handler.handleFrame(mixed_ack);
    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_EQ(group_mgr_->getCommittedOffset("target-group"), 0u);
}

TEST_F(CdcWsGroupIntegrationTest, MissingGroupSubscriptionFailsClosed) {
    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());

    const auto responses = handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "missing-group"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    });

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST_F(CdcWsGroupIntegrationTest, ReplayFailureTerminatesSubscription) {
    addOrderEvents(1);
    ASSERT_TRUE(db_->getDB()->Put(
        rocksdb::WriteOptions{},
        "changefeed:00000000000000000001",
        "{corrupt").ok());

    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    const auto subscribe = handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    });
    ASSERT_EQ(subscribe.size(), 1u);
    ASSERT_EQ(subscribe[0]["action"], "subscribed");

    const auto frames = handler.pollEvents(*changefeed_);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST_F(CdcWsGroupIntegrationTest, CorruptOffsetSubscriptionFailsWithoutZeroResume) {
    const auto status = db_->getDB()->Put(
        rocksdb::WriteOptions(),
        "cdc_group:etl-workers:offset:1:0",
        "not-a-number");
    ASSERT_TRUE(status.ok()) << status.ToString();

    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    const auto responses = handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    });

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_FALSE(handler.hasSubscriptions());
}

TEST_F(CdcWsGroupIntegrationTest, DeletedGroupStopsSubscriptionBeforeDelivery) {
    addOrderEvents(1);
    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");

    group_mgr_->deleteGroup("etl-workers");
    const auto frames = handler.pollEvents(*changefeed_);

    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0]["action"], "error");
    EXPECT_EQ(frames[0]["id"], "etl-workers:worker-0");
    EXPECT_FALSE(handler.hasSubscriptions());
    EXPECT_TRUE(frames[0]["message"].get<std::string>().find("partition") !=
                std::string::npos);
}

TEST_F(CdcWsGroupIntegrationTest, NonOwnedPartitionIsNotDeliveredOrStuck) {
    ConsumerGroupConfig cfg;
    cfg.group_id = "split-cursor";
    cfg.consumer_count = 2;
    group_mgr_->createGroup(cfg);

    constexpr const char* consumer = "worker-0";
    const auto consumer_partition =
        ConsumerGroupManager::partitionForConsumer(consumer, 2);
    std::string non_owned;
    std::string owned;
    for (int i = 0; i < 100 && (non_owned.empty() || owned.empty()); ++i) {
        const auto candidate = "orders:item-" + std::to_string(i);
        if (ConsumerGroupManager::partitionForKey(candidate, 2) ==
            consumer_partition) {
            if (owned.empty()) {
                owned = candidate;
            }
        } else if (non_owned.empty()) {
            non_owned = candidate;
        }
    }
    ASSERT_FALSE(non_owned.empty());
    ASSERT_FALSE(owned.empty());

    themis::Changefeed::ChangeEvent ev;
    ev.type = themis::Changefeed::ChangeEventType::EVENT_PUT;
    ev.key = non_owned;
    ev.value = "{}";
    ASSERT_GT(changefeed_->recordEvent(ev).sequence, 0u);

    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "split-cursor"},
        {"consumer_id", consumer},
        {"collection", "orders"}
    })[0]["action"], "subscribed");

    EXPECT_TRUE(handler.pollEvents(*changefeed_).empty());

    ev.key = owned;
    ASSERT_GT(changefeed_->recordEvent(ev).sequence, 0u);
    const auto owned_frames = handler.pollEvents(*changefeed_);
    ASSERT_EQ(owned_frames.size(), 1u);
    EXPECT_EQ(owned_frames[0]["key"], owned);
}

TEST_F(CdcWsGroupIntegrationTest, AckAboveDeliveredSequenceIsRejected) {
    addOrderEvents(1);
    CdcWebSocketHandler handler(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    });
    const auto frames = handler.pollEvents(*changefeed_);
    ASSERT_EQ(frames.size(), 1u);
    const auto sent = frames[0]["sequence"].get<uint64_t>();

    const auto responses = handler.handleFrame({
        {"action", "ack"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"sequence", sent + 1}
    });

    ASSERT_EQ(responses.size(), 1u);
    EXPECT_EQ(responses[0]["action"], "error");
    EXPECT_EQ(group_mgr_->getCommittedOffset("etl-workers"), 0u);
}

TEST_F(CdcWsGroupIntegrationTest, AckPersistenceFailureRetainsPendingFrame) {
    addOrderEvents(1);
    CdcWebSocketHandler handler(/*max_pending_ack=*/1, group_mgr_.get());
    handler.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    });
    const auto frames = handler.pollEvents(*changefeed_);
    ASSERT_EQ(frames.size(), 1u);
    const auto sent = frames[0]["sequence"].get<uint64_t>();

    wal_sync_failure_.arm();
    const auto failed_ack = handler.handleFrame({
        {"action", "ack"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"sequence", sent}
    });
    ASSERT_EQ(failed_ack.size(), 1u);
    EXPECT_EQ(failed_ack[0]["action"], "error");
    EXPECT_TRUE(wal_sync_failure_.triggered());

    // The full pending queue proves the frame was retained after commit failure.
    EXPECT_TRUE(handler.pollEvents(*changefeed_).empty());
    EXPECT_EQ(handler.getWsOverflowTotal(), 1u);
}

TEST_F(CdcWsGroupIntegrationTest, ReconnectResumesAfterDurableAck) {
    addOrderEvents(2);
    CdcWebSocketHandler first(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(first.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");
    const auto first_frames = first.pollEvents(*changefeed_);
    ASSERT_EQ(first_frames.size(), 2u);
    const auto acked = first_frames.back()["sequence"].get<uint64_t>();
    EXPECT_TRUE(first.handleFrame({
        {"action", "ack"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"sequence", acked}
    }).empty());

    group_mgr_.reset();
    group_mgr_ = std::make_unique<ConsumerGroupManager>(db_->getDB(), nullptr);
    CdcWebSocketHandler reconnected(
        CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());
    ASSERT_EQ(reconnected.handleFrame({
        {"action", "subscribe"},
        {"group_id", "etl-workers"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    })[0]["action"], "subscribed");
    EXPECT_TRUE(reconnected.pollEvents(*changefeed_).empty());
}

TEST_F(CdcWsGroupIntegrationTest, PartitionFilterDeliverOnlyConsumerEvents) {
    // Create a 2-consumer group so that events are split across two partitions.
    themis::cdc::ConsumerGroupConfig cfg2;
    cfg2.group_id       = "split-group";
    cfg2.consumer_count = 2;
    group_mgr_->createGroup(cfg2);

    // Determine partition assignments for worker-0 and worker-1.
    const uint32_t p0 = themis::cdc::ConsumerGroupManager::partitionForConsumer("worker-0", 2);
    const uint32_t p1 = themis::cdc::ConsumerGroupManager::partitionForConsumer("worker-1", 2);
    // They must be different for this test to be meaningful.
    ASSERT_NE(p0, p1);

    // Add 10 events; their keys are distributed between the two partitions.
    for (int i = 0; i < 10; ++i) {
        themis::Changefeed::ChangeEvent ev;
        ev.type  = themis::Changefeed::ChangeEventType::EVENT_PUT;
        ev.key   = "doc:" + std::to_string(i);
        ev.value = "{}";
        changefeed_->recordEvent(ev);
    }

    CdcWebSocketHandler handler(CdcWebSocketHandler::kMaxPendingAck, group_mgr_.get());

    // Subscribe worker-0.
    handler.handleFrame({{"action", "subscribe"},
                          {"group_id", "split-group"},
                          {"consumer_id", "worker-0"},
                          {"collection", "doc"}});
    // Subscribe worker-1.
    handler.handleFrame({{"action", "subscribe"},
                          {"group_id", "split-group"},
                          {"consumer_id", "worker-1"},
                          {"collection", "doc"}});

    auto frames = handler.pollEvents(*changefeed_);

    // Verify that no event is delivered to a worker whose partition doesn't match.
    for (const auto& f : frames) {
        const std::string key    = f.value("key", std::string{});
        const std::string sub_id = f.value("sub_id", std::string{});
        if (key.empty() || sub_id.empty()) {
          continue;
        }

        // Derive expected partition for this key.
        const uint32_t key_part = themis::cdc::ConsumerGroupManager::partitionForKey(key, 2);

        // Determine which consumer this event was sent to.
        std::string consumer_in_sub = {};
        if (sub_id == "split-group:worker-0") {
          consumer_in_sub = "worker-0";
        }
        else if (sub_id == "split-group:worker-1") consumer_in_sub = "worker-1";
        else continue;  // Unrecognized subscription (skip)

        const uint32_t consumer_part =
            themis::cdc::ConsumerGroupManager::partitionForConsumer(consumer_in_sub, 2);

        EXPECT_EQ(key_part, consumer_part)
            << "Event with key='" << key << "' (partition " << key_part
            << ") was incorrectly delivered to " << sub_id
            << " (partition " << consumer_part << ")";
    }
}

TEST_F(CdcWsGroupIntegrationTest,
       IdentityScopeSeparatesGroupAndConsumerState) {
    const auto append = [](std::string& target, const std::string& value) {
        target += std::to_string(value.size());
        target.push_back(':');
        target += value;
    };
    const auto scoped_group =
        [&append](const std::string& tenant,
                  const std::string& principal) {
            const auto scope =
                CdcWebSocketHandler::makeIdentityScope(tenant, principal);
            std::string result = "cdc-ws-group:v1:";
            append(result, scope);
            append(result, "orders");
            append(result, "shared-group");
            return result;
        };
    const auto scoped_consumer =
        [&append](const std::string& tenant,
                  const std::string& principal) {
            const auto scope =
                CdcWebSocketHandler::makeIdentityScope(tenant, principal);
            std::string result = "cdc-ws-consumer:v1:";
            append(result, scope);
            append(result, "worker-0");
            return result;
        };

    themis::cdc::ConsumerGroupConfig tenant_a_cfg;
    tenant_a_cfg.group_id = scoped_group("tenant-a", "principal-a");
    tenant_a_cfg.consumer_count = 1;
    group_mgr_->createGroup(tenant_a_cfg);

    themis::cdc::ConsumerGroupConfig tenant_b_cfg;
    tenant_b_cfg.group_id = scoped_group("tenant-b", "principal-b");
    tenant_b_cfg.consumer_count = 1;
    group_mgr_->createGroup(tenant_b_cfg);

    addOrderEvents(1);
    CdcWebSocketHandler tenant_a(
        CdcWebSocketHandler::kMaxPendingAck,
        group_mgr_.get(),
        CdcWebSocketHandler::makeIdentityScope(
            "tenant-a", "principal-a"));
    const auto subscription = tenant_a.handleFrame({
        {"action", "subscribe"},
        {"group_id", "shared-group"},
        {"consumer_id", "worker-0"},
        {"collection", "orders"}
    });
    ASSERT_EQ(subscription.size(), 1u);
    ASSERT_EQ(subscription[0]["action"], "subscribed");
    const auto frames = tenant_a.pollEvents(*changefeed_);
    ASSERT_EQ(frames.size(), 1u);
    const auto sequence = frames[0].at("sequence").get<uint64_t>();
    EXPECT_TRUE(tenant_a.handleFrame({
        {"action", "ack"},
        {"group_id", "shared-group"},
        {"consumer_id", "worker-0"},
        {"sequence", sequence}
    }).empty());

    EXPECT_EQ(group_mgr_->getCommittedOffset(
                  tenant_a_cfg.group_id,
                  scoped_consumer("tenant-a", "principal-a")),
              sequence);
    EXPECT_EQ(group_mgr_->getCommittedOffset(
                  tenant_b_cfg.group_id,
                  scoped_consumer("tenant-b", "principal-b")),
              0u);
}
