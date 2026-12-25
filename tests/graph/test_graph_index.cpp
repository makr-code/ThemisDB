#include <gtest/gtest.h>
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "sharding/entity_wal_outbox.h"
#include "sharding/wal_manager.h"
#include "server/graph_api_handler.h"
#include "transaction/transaction_manager.h"
#include <rocksdb/env.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;
namespace http = boost::beast::http;

class GraphIndexTest : public ::testing::Test {
protected:
    void removeTestDbPath() {
        std::error_code ec;
        for (int attempt = 0; attempt < 12; ++attempt) {
            ec.clear();
            fs::remove_all(test_db_path_, ec);
            if (!fs::exists(test_db_path_)) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (ec) {
            ADD_FAILURE() << "remove_all failed for " << test_db_path_ << ": " << ec.message();
        } else {
            ADD_FAILURE() << "remove_all could not clear stale directory: " << test_db_path_;
        }
    }

    void SetUp() override {
        test_db_path_ = "./data/themis_graph_index_test";
        removeTestDbPath();

        themis::RocksDBWrapper::Config config;
        config.db_path = test_db_path_;
        config.memtable_size_mb = 64;
        config.block_cache_size_mb = 256;
        config.max_background_jobs = 2;
        config.compression_default = "lz4";
        config.compression_bottommost = "zstd";

        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        graph_mgr_ = std::make_shared<themis::GraphIndexManager>(*db_);
    }

    void TearDown() override {
        if (graph_mgr_) {
            graph_mgr_.reset();
        }
        if (db_) {
            db_->close();
            db_.reset();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        removeTestDbPath();
    }

    std::string test_db_path_;
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::GraphIndexManager> graph_mgr_;
};

TEST_F(GraphIndexTest, AddEdge_CreatesOutdexAndIndex) {
    themis::BaseEntity edge("edge1");
    edge.setField("id", "edge1");
    edge.setField("_from", "user1");
    edge.setField("_to", "user2");

    auto st = graph_mgr_->addEdge(edge);
    ASSERT_TRUE(st.ok) << st.message;

    // Check outdex: graph:out:user1:edge1 -> user2
    auto [outStatus, outNeighbors] = graph_mgr_->outNeighbors("user1");
    ASSERT_TRUE(outStatus.ok) << outStatus.message;
    ASSERT_EQ(outNeighbors.size(), 1u);
    EXPECT_EQ(outNeighbors[0], "user2");

    // Check index: graph:in:user2:edge1 -> user1
    auto [inStatus, inNeighbors] = graph_mgr_->inNeighbors("user2");
    ASSERT_TRUE(inStatus.ok) << inStatus.message;
    ASSERT_EQ(inNeighbors.size(), 1u);
    EXPECT_EQ(inNeighbors[0], "user1");
}

TEST_F(GraphIndexTest, DeleteEdge_RemovesIndices) {
    themis::BaseEntity edge("edge1");
    edge.setField("id", "edge1");
    edge.setField("_from", "user1");
    edge.setField("_to", "user2");
    graph_mgr_->addEdge(edge);

    auto st = graph_mgr_->deleteEdge("edge1");
    ASSERT_TRUE(st.ok) << st.message;

    // Verify indices are removed
    auto [outStatus, outNeighbors] = graph_mgr_->outNeighbors("user1");
    ASSERT_TRUE(outStatus.ok) << outStatus.message;
    EXPECT_EQ(outNeighbors.size(), 0u);

    auto [inStatus, inNeighbors] = graph_mgr_->inNeighbors("user2");
    ASSERT_TRUE(inStatus.ok) << inStatus.message;
    EXPECT_EQ(inNeighbors.size(), 0u);
}

TEST_F(GraphIndexTest, SameIdReplacement_AtomicallyCleansOldAdjacency) {
    themis::BaseEntity old_edge("replace");
    old_edge.setField("id", "replace");
    old_edge.setField("_from", "A");
    old_edge.setField("_to", "B");
    old_edge.setField("_type", "old-type");
    ASSERT_TRUE(graph_mgr_->addEdge(old_edge).ok);
    ASSERT_TRUE(graph_mgr_->rebuildTopology().ok);

    themis::BaseEntity replacement("replace");
    replacement.setField("id", "replace");
    replacement.setField("_from", "C");
    replacement.setField("_to", "D");
    replacement.setField("_type", "new-type");
    const auto outcome = graph_mgr_->addEdgeWithOutcome(replacement);
    ASSERT_TRUE(outcome.status.ok) << outcome.status.message;
    EXPECT_TRUE(outcome.committedChange);
    EXPECT_EQ(outcome.previousFrom, "A");
    EXPECT_EQ(outcome.previousTo, "B");

    const auto read = [this](std::string_view key) {
        auto result = db_->get(key);
        EXPECT_TRUE(result.has_value());
        return result.value();
    };
    EXPECT_FALSE(read(themis::KeySchema::makeGraphOutdexKey("A", "replace")));
    EXPECT_FALSE(read(themis::KeySchema::makeGraphIndexKey("B", "replace")));
    EXPECT_EQ(read(themis::KeySchema::makeGraphOutdexKey("C", "replace")),
              std::make_optional(std::vector<uint8_t>{'D'}));
    EXPECT_EQ(read(themis::KeySchema::makeGraphIndexKey("D", "replace")),
              std::make_optional(std::vector<uint8_t>{'C'}));

    auto [old_out_status, old_out] = graph_mgr_->outNeighbors("A");
    ASSERT_TRUE(old_out_status.ok);
    EXPECT_TRUE(old_out.empty());
    auto [new_out_status, new_out] = graph_mgr_->outNeighbors("C");
    ASSERT_TRUE(new_out_status.ok);
    ASSERT_EQ(new_out.size(), 1u);
    EXPECT_EQ(new_out.front(), "D");

    auto stored = db_->get(themis::KeySchema::makeGraphEdgeKey("replace"));
    ASSERT_TRUE(stored.has_value());
    ASSERT_TRUE(stored.value().has_value());
    const auto persisted = themis::BaseEntity::deserialize(
        "replace", themis::BaseEntity::Blob(*stored.value()));
    EXPECT_EQ(persisted.getFieldAsString("_from"), "C");
    EXPECT_EQ(persisted.getFieldAsString("_to"), "D");
    EXPECT_EQ(persisted.getFieldAsString("_type"), "new-type");

    const auto deleted = graph_mgr_->deleteEdgeWithOutcome("replace");
    ASSERT_TRUE(deleted.status.ok) << deleted.status.message;
    EXPECT_TRUE(deleted.committedChange);
    EXPECT_EQ(deleted.previousFrom, "C");
    EXPECT_EQ(deleted.previousTo, "D");
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphEdgeKey("replace")));
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphOutdexKey("C", "replace")));
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphIndexKey("D", "replace")));
}

TEST_F(GraphIndexTest, RepeatedWritesAndDeletesAreIdempotent) {
    themis::BaseEntity edge("stable");
    edge.setField("id", "stable");
    edge.setField("_from", "A");
    edge.setField("_to", "B");

    ASSERT_TRUE(graph_mgr_->addEdge(edge).ok);
    ASSERT_TRUE(graph_mgr_->rebuildTopology().ok);
    ASSERT_TRUE(graph_mgr_->addEdge(edge).ok);

    auto [out_status, adjacency] = graph_mgr_->outAdjacency("A");
    ASSERT_TRUE(out_status.ok);
    ASSERT_EQ(adjacency.size(), 1u);
    EXPECT_EQ(adjacency.front().edgeId, "stable");
    EXPECT_EQ(adjacency.front().targetPk, "B");
    EXPECT_EQ(graph_mgr_->getTopologyEdgeCount(), 1u);

    ASSERT_TRUE(graph_mgr_->deleteEdge("stable").ok);
    ASSERT_TRUE(graph_mgr_->deleteEdge("stable").ok);
    EXPECT_EQ(graph_mgr_->getTopologyEdgeCount(), 0u);
}

TEST_F(GraphIndexTest, HttpMutationUsesAuthoritativeGraphIndex) {
    themis::server::GraphApiHandler handler(db_, graph_mgr_, nullptr);
    auto create_request = [](std::string id, std::string from, std::string to) {
        http::request<http::string_body> request{http::verb::post, "/graph/edge", 11};
        request.body() = nlohmann::json{
            {"id", std::move(id)},
            {"_from", std::move(from)},
            {"_to", std::move(to)}}.dump();
        request.prepare_payload();
        return request;
    };

    const auto created = handler.handleEdgeCreate(
        create_request("http-edge", "http-a", "http-b"));
    ASSERT_EQ(created.result(), http::status::created) << created.body();
    const auto repeated = handler.handleEdgeCreate(
        create_request("http-edge", "http-a", "http-b"));
    EXPECT_EQ(repeated.result(), http::status::created) << repeated.body();

    const auto replaced = handler.handleEdgeCreate(
        create_request("http-edge", "http-c", "http-d"));
    ASSERT_EQ(replaced.result(), http::status::created) << replaced.body();
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphOutdexKey(
        "http-a", "http-edge")));
    EXPECT_TRUE(db_->get(themis::KeySchema::makeGraphOutdexKey(
        "http-c", "http-edge")));

    http::request<http::string_body> delete_request{
        http::verb::delete_, "/graph/edge/http-edge", 11};
    const auto deleted = handler.handleEdgeDelete(delete_request);
    ASSERT_EQ(deleted.result(), http::status::ok) << deleted.body();
    const auto repeated_delete = handler.handleEdgeDelete(delete_request);
    EXPECT_EQ(repeated_delete.result(), http::status::ok) << repeated_delete.body();
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphEdgeKey("http-edge")));
}

TEST_F(GraphIndexTest, HttpCanonicalExistingEdgeReplacementPublishesUpdateWal) {
    themis::SecondaryIndexManager secondary(*db_);
    themis::VectorIndexManager vector(*db_);
    auto transactions = std::make_shared<themis::TransactionManager>(
        *db_, secondary, *graph_mgr_, vector);
    transactions->setEntityWALOutboxRequired(true);
    db_->requireCanonicalEntityWAL();

    themis::sharding::WALManagerConfig wal_config;
    wal_config.wal_directory =
        (std::filesystem::path(test_db_path_) / "canonical-edge-wal").string();
    auto wal = std::make_shared<themis::sharding::WALManager>(wal_config);
    auto relay =
        std::make_shared<themis::sharding::EntityWALOutboxRelay>(
            db_, wal);
    themis::server::GraphApiHandler handler(
        db_, graph_mgr_, nullptr, transactions, relay);

    auto create_request = [](std::string id, std::string from, std::string to) {
        http::request<http::string_body> request{
            http::verb::post, "/graph/edge", 11};
        request.body() = nlohmann::json{
            {"id", std::move(id)},
            {"_from", std::move(from)},
            {"_to", std::move(to)},
            {"_graph", "default"}}.dump();
        request.prepare_payload();
        return request;
    };

    const auto created = handler.handleEdgeCreate(
        create_request("canonical-http-edge", "old-from", "old-to"));
    ASSERT_EQ(created.result(), http::status::created) << created.body();

    const auto replaced = handler.handleEdgeCreate(
        create_request("canonical-http-edge", "new-from", "new-to"));
    ASSERT_EQ(replaced.result(), http::status::created) << replaced.body();

    const auto entries = wal->readRange(wal->getOldestLSN());
    ASSERT_EQ(entries.size(), 2u);
    EXPECT_EQ(entries.front().type,
              themis::sharding::WALEntryType::INSERT);
    EXPECT_EQ(entries.back().type,
              themis::sharding::WALEntryType::UPDATE);
    EXPECT_EQ(
        entries.back().data.at("entity").at("_from"),
        "new-from");
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphOutdexKey(
        "old-from", "canonical-http-edge")));
    EXPECT_TRUE(db_->get(themis::KeySchema::makeGraphOutdexKey(
        "new-from", "canonical-http-edge")));
}

TEST_F(GraphIndexTest, ConcurrentReadersSeeCompleteReplacementPublication) {
    themis::BaseEntity old_edge("moving");
    old_edge.setField("id", "moving");
    old_edge.setField("_from", "A");
    old_edge.setField("_to", "B");
    ASSERT_TRUE(graph_mgr_->addEdge(old_edge).ok);
    ASSERT_TRUE(graph_mgr_->rebuildTopology().ok);

    themis::BaseEntity new_edge("moving");
    new_edge.setField("id", "moving");
    new_edge.setField("_from", "A");
    new_edge.setField("_to", "C");

    std::atomic<bool> stop{false};
    std::atomic<bool> invalid{false};
    std::thread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            const auto [status, adjacency] = graph_mgr_->outAdjacency("A");
            if (!status.ok || adjacency.size() != 1 ||
                adjacency.front().edgeId != "moving" ||
                (adjacency.front().targetPk != "B" &&
                 adjacency.front().targetPk != "C")) {
                invalid.store(true, std::memory_order_release);
                return;
            }
        }
    });

    bool writer_failed = false;
    for (int i = 0; i < 50; ++i) {
        if (!graph_mgr_->addEdge(i % 2 == 0 ? new_edge : old_edge).ok) {
            writer_failed = true;
            break;
        }
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    EXPECT_FALSE(writer_failed);
    EXPECT_FALSE(invalid.load(std::memory_order_acquire));
}

TEST_F(GraphIndexTest, IncrementalNotificationsAreSerializedDuringRegistrationChurn) {
    themis::BaseEntity edge("notification-edge");
    edge.setField("id", "notification-edge");
    edge.setField("_from", "A");
    edge.setField("_to", "B");
    ASSERT_TRUE(graph_mgr_->addEdge(edge).ok);

    themis::graph::GraphQueryOptimizer optimizer(*graph_mgr_);
    std::atomic<int> callbackCount{0};
    const auto stable = optimizer.registerIncrementalBFS(
        "A", 1, {},
        [&callbackCount](const themis::graph::GraphQueryOptimizer::IncrementalQueryResult&) {
            callbackCount.fetch_add(1, std::memory_order_relaxed);
        });

    std::atomic<bool> start{false};
    std::thread notifier([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (int i = 0; i < 50; ++i) {
            themis::graph::GraphQueryOptimizer::GraphChangeSet changes;
            changes.addEdgeAdded(
                "notification-edge", "A", "B");
            optimizer.onGraphChange(changes);
        }
    });
    std::thread churn([&] {
        while (!start.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        for (int i = 0; i < 50; ++i) {
            const auto handle = optimizer.registerIncrementalBFS(
                "A", 1, {},
                [](const themis::graph::GraphQueryOptimizer::IncrementalQueryResult&) {});
            optimizer.unregisterIncrementalQuery(handle);
        }
    });

    start.store(true, std::memory_order_release);
    notifier.join();
    churn.join();
    optimizer.unregisterIncrementalQuery(stable);
    EXPECT_EQ(callbackCount.load(std::memory_order_relaxed), 50);
}

TEST_F(GraphIndexTest, IncrementalNotificationFailureRollsBackOnlyFailedBaseline) {
    themis::BaseEntity edge("notification-failure");
    edge.setField("id", "notification-failure");
    edge.setField("_from", "A");
    edge.setField("_to", "B");
    ASSERT_TRUE(graph_mgr_->addEdge(edge).ok);

    themis::graph::GraphQueryOptimizer optimizer(*graph_mgr_);
    std::atomic<int> successfulCallbacks{0};
    optimizer.registerIncrementalBFS(
        "A", 1, {},
        [](const themis::graph::GraphQueryOptimizer::IncrementalQueryResult&) {
            throw std::runtime_error("synthetic callback failure");
        });
    optimizer.registerIncrementalBFS(
        "A", 1, {},
        [&successfulCallbacks](
            const themis::graph::GraphQueryOptimizer::IncrementalQueryResult&) {
            successfulCallbacks.fetch_add(1, std::memory_order_relaxed);
        });

    themis::graph::GraphQueryOptimizer::GraphChangeSet changes;
    changes.addEdgeAdded("notification-failure", "A", "B");
    EXPECT_THROW(optimizer.onGraphChange(changes), std::runtime_error);
    EXPECT_EQ(successfulCallbacks.load(std::memory_order_relaxed), 1);
    EXPECT_THROW(optimizer.onGraphChange(changes), std::runtime_error);
    EXPECT_EQ(successfulCallbacks.load(std::memory_order_relaxed), 2);
}

TEST_F(GraphIndexTest, ReentrantNotificationDoesNotReplayOlderCallbackDelta) {
    themis::BaseEntity edge("reentrant");
    edge.setField("id", "reentrant");
    edge.setField("_from", "A");
    edge.setField("_to", "B");
    ASSERT_TRUE(graph_mgr_->addEdge(edge).ok);

    themis::graph::GraphQueryOptimizer optimizer(*graph_mgr_);
    bool nested = false;
    std::vector<std::size_t> observedOrders;
    themis::graph::GraphQueryOptimizer::GraphChangeSet inner;
    inner.addEdgeAdded("reentrant-inner", "A", "C");

    optimizer.registerIncrementalBFS(
        "A", 1, {},
        [](const themis::graph::GraphQueryOptimizer::IncrementalQueryResult&) {});
    optimizer.registerIncrementalBFS(
        "A", 1, {},
        [&](const themis::graph::GraphQueryOptimizer::IncrementalQueryResult& result) {
            observedOrders.push_back(result.current.size());
            if (!nested) {
                nested = true;
                themis::BaseEntity added("reentrant-inner");
                added.setField("id", "reentrant-inner");
                added.setField("_from", "A");
                added.setField("_to", "C");
                EXPECT_TRUE(graph_mgr_->addEdge(added).ok);
                optimizer.onGraphChange(inner);
            }
        });

    themis::graph::GraphQueryOptimizer::GraphChangeSet outer;
    outer.addEdgeAdded("reentrant", "A", "B");
    optimizer.onGraphChange(outer);
    EXPECT_EQ(observedOrders.size(), 2u);
}

namespace {

class GraphCommitFailure {
public:
    void arm() noexcept {
        triggered_.store(false, std::memory_order_relaxed);
        armed_.store(true, std::memory_order_release);
    }
    bool shouldFail() noexcept {
        bool expected = true;
        if (!armed_.compare_exchange_strong(
                expected, false, std::memory_order_acq_rel)) {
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

class GraphFaultWalFile final : public rocksdb::WritableFileWrapper {
public:
    GraphFaultWalFile(
        std::unique_ptr<rocksdb::WritableFile> target,
        GraphCommitFailure& failure)
        : rocksdb::WritableFileWrapper(target.get()),
          target_(std::move(target)),
          failure_(failure) {}

    rocksdb::Status Append(const rocksdb::Slice& data) override {
        if (failure_.shouldFail()) {
            return rocksdb::Status::IOError("injected graph WAL append failure");
        }
        return rocksdb::WritableFileWrapper::Append(data);
    }

private:
    std::unique_ptr<rocksdb::WritableFile> target_;
    GraphCommitFailure& failure_;
};

class GraphFaultWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit GraphFaultWalEnv(GraphCommitFailure& failure)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), failure_(failure) {}

    rocksdb::Status NewWritableFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::WritableFile>* result,
        const rocksdb::EnvOptions& options) override {
        auto status = rocksdb::EnvWrapper::NewWritableFile(filename, result, options);
        constexpr std::string_view suffix = ".log";
        if (status.ok() && filename.size() >= suffix.size() &&
            filename.compare(filename.size() - suffix.size(),
                             suffix.size(), suffix) == 0) {
            *result = std::make_unique<GraphFaultWalFile>(
                std::move(*result), failure_);
        }
        return status;
    }

private:
    GraphCommitFailure& failure_;
};

} // namespace

TEST(GraphIndexCommitFailureTest, ReplacementRollsBackStorageAndTopology) {
    const auto path = std::filesystem::temp_directory_path() /
        ("themis_graph_commit_failure_" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    GraphCommitFailure failure;
    GraphFaultWalEnv env(failure);
    themis::RocksDBWrapper::Config config;
    config.db_path = path.string();
    config.env = &env;
    config.enable_wal = true;
    config.enable_blobdb = false;
    auto db = std::make_unique<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db->open());
    auto graph = std::make_unique<themis::GraphIndexManager>(*db);

    themis::BaseEntity old_edge("faulted");
    old_edge.setField("id", "faulted");
    old_edge.setField("_from", "old-from");
    old_edge.setField("_to", "old-to");
    ASSERT_TRUE(graph->addEdge(old_edge).ok);
    ASSERT_TRUE(graph->rebuildTopology().ok);

    themis::BaseEntity replacement("faulted");
    replacement.setField("id", "faulted");
    replacement.setField("_from", "new-from");
    replacement.setField("_to", "new-to");
    failure.arm();
    const auto failed = graph->addEdge(replacement);
    EXPECT_FALSE(failed.ok);
    EXPECT_TRUE(failure.triggered());

    EXPECT_TRUE(db->get(themis::KeySchema::makeGraphOutdexKey(
        "old-from", "faulted")));
    EXPECT_TRUE(db->get(themis::KeySchema::makeGraphIndexKey(
        "old-to", "faulted")));
    EXPECT_FALSE(db->get(themis::KeySchema::makeGraphOutdexKey(
        "new-from", "faulted")));
    auto [out_status, out] = graph->outNeighbors("old-from");
    ASSERT_TRUE(out_status.ok);
    EXPECT_EQ(out, std::vector<std::string>({"old-to"}));

    graph.reset();
    db->close();
    db.reset();

    themis::RocksDBWrapper::Config recovery_config;
    recovery_config.db_path = path.string();
    recovery_config.enable_wal = true;
    recovery_config.enable_blobdb = false;
    db = std::make_unique<themis::RocksDBWrapper>(recovery_config);
    ASSERT_TRUE(db->open());
    graph = std::make_unique<themis::GraphIndexManager>(*db);
    ASSERT_TRUE(graph->addEdge(replacement).ok);
    EXPECT_FALSE(db->get(themis::KeySchema::makeGraphOutdexKey(
        "old-from", "faulted")));
    EXPECT_TRUE(db->get(themis::KeySchema::makeGraphOutdexKey(
        "new-from", "faulted")));

    graph.reset();
    db->close();
    db.reset();
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
    EXPECT_FALSE(ec) << ec.message();
}

TEST_F(GraphIndexTest, MultipleEdges_OutNeighbors) {
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "user1");
    e1.setField("_to", "user2");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "user1");
    e2.setField("_to", "user3");
    graph_mgr_->addEdge(e2);

    auto [outStatus, neighbors] = graph_mgr_->outNeighbors("user1");
    ASSERT_TRUE(outStatus.ok) << outStatus.message;
    ASSERT_EQ(neighbors.size(), 2u);
    EXPECT_TRUE(std::find(neighbors.begin(), neighbors.end(), "user2") != neighbors.end());
    EXPECT_TRUE(std::find(neighbors.begin(), neighbors.end(), "user3") != neighbors.end());
}

TEST_F(GraphIndexTest, BFS_SingleLevel) {
    // user1 -> user2, user3
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "user1");
    e1.setField("_to", "user2");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "user1");
    e2.setField("_to", "user3");
    graph_mgr_->addEdge(e2);

    auto [bfsStatus, order] = graph_mgr_->bfs("user1", 1);
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    ASSERT_EQ(order.size(), 3u); // user1, user2, user3
    EXPECT_EQ(order[0], "user1");
    EXPECT_TRUE(std::find(order.begin(), order.end(), "user2") != order.end());
    EXPECT_TRUE(std::find(order.begin(), order.end(), "user3") != order.end());
}

TEST_F(GraphIndexTest, BFS_TwoLevels) {
    // user1 -> user2 -> user3
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "user1");
    e1.setField("_to", "user2");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "user2");
    e2.setField("_to", "user3");
    graph_mgr_->addEdge(e2);

    auto [bfsStatus, order] = graph_mgr_->bfs("user1", 2);
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], "user1");
    EXPECT_EQ(order[1], "user2");
    EXPECT_EQ(order[2], "user3");
}

TEST_F(GraphIndexTest, BFS_CycleHandling) {
    // user1 -> user2 -> user3 -> user1 (cycle)
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "user1");
    e1.setField("_to", "user2");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "user2");
    e2.setField("_to", "user3");
    graph_mgr_->addEdge(e2);

    themis::BaseEntity e3("edge3");
    e3.setField("id", "edge3");
    e3.setField("_from", "user3");
    e3.setField("_to", "user1");
    graph_mgr_->addEdge(e3);

    auto [bfsStatus, order] = graph_mgr_->bfs("user1", 5);
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    // Should visit each node exactly once despite cycle
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], "user1");
}

// ----------------------------------------------------------------------------
// In-Memory Topology Tests
// ----------------------------------------------------------------------------

TEST_F(GraphIndexTest, RebuildTopology_LoadsFromRocksDB) {
    // Create some edges
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "A");
    e2.setField("_to", "C");
    graph_mgr_->addEdge(e2);

    themis::BaseEntity e3("edge3");
    e3.setField("id", "edge3");
    e3.setField("_from", "B");
    e3.setField("_to", "C");
    graph_mgr_->addEdge(e3);

    // Rebuild topology from RocksDB
    auto st = graph_mgr_->rebuildTopology();
    ASSERT_TRUE(st.ok) << st.message;

    // Verify topology stats
    EXPECT_EQ(graph_mgr_->getTopologyNodeCount(), 3u); // A, B, C
    EXPECT_EQ(graph_mgr_->getTopologyEdgeCount(), 3u); // edge1, edge2, edge3
}

TEST_F(GraphIndexTest, InMemoryTopology_OutNeighbors) {
    // Add edges
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "A");
    e2.setField("_to", "C");
    graph_mgr_->addEdge(e2);

    // Rebuild topology
    auto st = graph_mgr_->rebuildTopology();
    ASSERT_TRUE(st.ok);

    // Query neighbors using in-memory topology (should be O(1))
    auto [outStatus, neighbors] = graph_mgr_->outNeighbors("A");
    ASSERT_TRUE(outStatus.ok) << outStatus.message;
    ASSERT_EQ(neighbors.size(), 2u);
    
    // Order may vary, so check both are present
    EXPECT_TRUE(std::find(neighbors.begin(), neighbors.end(), "B") != neighbors.end());
    EXPECT_TRUE(std::find(neighbors.begin(), neighbors.end(), "C") != neighbors.end());
}

TEST_F(GraphIndexTest, InMemoryTopology_InNeighbors) {
    // Add edges
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "C");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "B");
    e2.setField("_to", "C");
    graph_mgr_->addEdge(e2);

    // Rebuild topology
    auto st = graph_mgr_->rebuildTopology();
    ASSERT_TRUE(st.ok);

    // Query incoming neighbors
    auto [inStatus, inNeighbors] = graph_mgr_->inNeighbors("C");
    ASSERT_TRUE(inStatus.ok) << inStatus.message;
    ASSERT_EQ(inNeighbors.size(), 2u);
    
    EXPECT_TRUE(std::find(inNeighbors.begin(), inNeighbors.end(), "A") != inNeighbors.end());
    EXPECT_TRUE(std::find(inNeighbors.begin(), inNeighbors.end(), "B") != inNeighbors.end());
}

TEST_F(GraphIndexTest, InMemoryTopology_BFS_Performance) {
    // Create a larger graph to test BFS with in-memory topology
    // Chain: 1->2->3->4->5 and 1->6
    for (int i = 1; i <= 5; ++i) {
        themis::BaseEntity edge(std::string("edge") + std::to_string(i));
        edge.setField("id", std::string("edge") + std::to_string(i));
        edge.setField("_from", std::string("node") + std::to_string(i));
        edge.setField("_to", std::string("node") + std::to_string(i + 1));
        graph_mgr_->addEdge(edge);
    }
    
    themis::BaseEntity e6("edge6");
    e6.setField("id", "edge6");
    e6.setField("_from", "node1");
    e6.setField("_to", "node6");
    graph_mgr_->addEdge(e6);

    // Rebuild topology
    auto st = graph_mgr_->rebuildTopology();
    ASSERT_TRUE(st.ok);

    // BFS from node1 with max depth 3
    auto [bfsStatus, order] = graph_mgr_->bfs("node1", 3);
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    
    // Should visit: node1, node2, node6 (depth 1), node3 (depth 2), node4 (depth 3)
    EXPECT_EQ(order.size(), 5u);
    EXPECT_EQ(order[0], "node1");
}

TEST_F(GraphIndexTest, InMemoryTopology_UpdateAfterDelete) {
    // Add edges
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "A");
    e2.setField("_to", "C");
    graph_mgr_->addEdge(e2);

    // Rebuild topology
    auto st = graph_mgr_->rebuildTopology();
    ASSERT_TRUE(st.ok);
    EXPECT_EQ(graph_mgr_->getTopologyEdgeCount(), 2u);

    // Delete one edge
    auto st2 = graph_mgr_->deleteEdge("edge1");
    ASSERT_TRUE(st2.ok);

    // Topology should be updated automatically
    EXPECT_EQ(graph_mgr_->getTopologyEdgeCount(), 1u);
    
    auto [outStatus2, neighbors] = graph_mgr_->outNeighbors("A");
    ASSERT_TRUE(outStatus2.ok) << outStatus2.message;
    ASSERT_EQ(neighbors.size(), 1u);
    EXPECT_EQ(neighbors[0], "C");
}

// ----------------------------------------------------------------------------
// Shortest-Path Tests (Dijkstra & A*)
// ----------------------------------------------------------------------------

TEST_F(GraphIndexTest, Dijkstra_SimpleUnweightedPath) {
    // Graph: A -> B -> C -> D
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "B");
    e2.setField("_to", "C");
    graph_mgr_->addEdge(e2);

    themis::BaseEntity e3("edge3");
    e3.setField("id", "edge3");
    e3.setField("_from", "C");
    e3.setField("_to", "D");
    graph_mgr_->addEdge(e3);

    auto [dijkstraStatus, result] = graph_mgr_->dijkstra("A", "D");
    ASSERT_TRUE(dijkstraStatus.ok) << dijkstraStatus.message;
    
    ASSERT_EQ(result.path.size(), 4u);
    EXPECT_EQ(result.path[0], "A");
    EXPECT_EQ(result.path[1], "B");
    EXPECT_EQ(result.path[2], "C");
    EXPECT_EQ(result.path[3], "D");
    EXPECT_DOUBLE_EQ(result.totalCost, 3.0); // 3 Kanten mit Default-Weight 1.0
}

TEST_F(GraphIndexTest, Dijkstra_WeightedPath) {
    // Graph mit Gewichten:
    // A --(5)--> B --(1)--> D
    // A --(2)--> C --(2)--> D
    // K�rzester Pfad: A -> C -> D (cost = 4)
    
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    e1.setField("_weight", 5.0);
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "B");
    e2.setField("_to", "D");
    e2.setField("_weight", 1.0);
    graph_mgr_->addEdge(e2);

    themis::BaseEntity e3("edge3");
    e3.setField("id", "edge3");
    e3.setField("_from", "A");
    e3.setField("_to", "C");
    e3.setField("_weight", 2.0);
    graph_mgr_->addEdge(e3);

    themis::BaseEntity e4("edge4");
    e4.setField("id", "edge4");
    e4.setField("_from", "C");
    e4.setField("_to", "D");
    e4.setField("_weight", 2.0);
    graph_mgr_->addEdge(e4);

    auto [dijkstraStatus, result] = graph_mgr_->dijkstra("A", "D");
    ASSERT_TRUE(dijkstraStatus.ok) << dijkstraStatus.message;
    
    ASSERT_EQ(result.path.size(), 3u);
    EXPECT_EQ(result.path[0], "A");
    EXPECT_EQ(result.path[1], "C");
    EXPECT_EQ(result.path[2], "D");
    EXPECT_DOUBLE_EQ(result.totalCost, 4.0);
}

TEST_F(GraphIndexTest, Dijkstra_NoPathExists) {
    // Zwei getrennte Komponenten: A -> B, C -> D
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "C");
    e2.setField("_to", "D");
    graph_mgr_->addEdge(e2);

    auto [dijkstraStatus, result] = graph_mgr_->dijkstra("A", "D");
    EXPECT_FALSE(dijkstraStatus.ok);
    EXPECT_TRUE(dijkstraStatus.message.find("Kein Pfad") != std::string::npos);
    (void)result;
}

TEST_F(GraphIndexTest, AStar_WithHeuristic) {
    // Graph: A -> B -> D, A -> C -> D
    // Heuristik bevorzugt B-Pfad
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    e1.setField("_weight", 1.0);
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "B");
    e2.setField("_to", "D");
    e2.setField("_weight", 1.0);
    graph_mgr_->addEdge(e2);

    themis::BaseEntity e3("edge3");
    e3.setField("id", "edge3");
    e3.setField("_from", "A");
    e3.setField("_to", "C");
    e3.setField("_weight", 1.0);
    graph_mgr_->addEdge(e3);

    themis::BaseEntity e4("edge4");
    e4.setField("id", "edge4");
    e4.setField("_from", "C");
    e4.setField("_to", "D");
    e4.setField("_weight", 1.0);
    graph_mgr_->addEdge(e4);

    // Heuristik (admissible): konstant 0 = entspricht Dijkstra
    auto heuristic = [](const std::string&) { return 0.0; };

    auto [aStarStatus, result] = graph_mgr_->aStar("A", "D", heuristic);
    ASSERT_TRUE(aStarStatus.ok) << aStarStatus.message;
    
    ASSERT_EQ(result.path.size(), 3u);
    EXPECT_EQ(result.path[0], "A");
    EXPECT_EQ(result.path[3 - 1], "D");
    EXPECT_DOUBLE_EQ(result.totalCost, 2.0);
}

TEST_F(GraphIndexTest, AStar_WithoutHeuristic_FallsToDijkstra) {
    // Ohne Heuristik sollte A* = Dijkstra sein
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    e1.setField("_weight", 3.0);
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "A");
    e2.setField("_to", "C");
    e2.setField("_weight", 1.0);
    graph_mgr_->addEdge(e2);

    themis::BaseEntity e3("edge3");
    e3.setField("id", "edge3");
    e3.setField("_from", "C");
    e3.setField("_to", "B");
    e3.setField("_weight", 1.0);
    graph_mgr_->addEdge(e3);

    auto [aStarStatus, result] = graph_mgr_->aStar("A", "B", nullptr);
    ASSERT_TRUE(aStarStatus.ok) << aStarStatus.message;
    
    // Kuerszester Pfad: A -> C -> B (cost = 2)
    ASSERT_EQ(result.path.size(), 3u);
    EXPECT_EQ(result.path[0], "A");
    EXPECT_EQ(result.path[1], "C");
    EXPECT_EQ(result.path[2], "B");
    EXPECT_DOUBLE_EQ(result.totalCost, 2.0);
}

TEST_F(GraphIndexTest, Dijkstra_WithInMemoryTopology) {
    // Teste Dijkstra mit aktivierter In-Memory-Topologie
    themis::BaseEntity e1("edge1");
    e1.setField("id", "edge1");
    e1.setField("_from", "A");
    e1.setField("_to", "B");
    e1.setField("_weight", 1.0);
    graph_mgr_->addEdge(e1);

    themis::BaseEntity e2("edge2");
    e2.setField("id", "edge2");
    e2.setField("_from", "B");
    e2.setField("_to", "C");
    e2.setField("_weight", 2.0);
    graph_mgr_->addEdge(e2);

    // Activate in-memory topology
    auto st = graph_mgr_->rebuildTopology();
    ASSERT_TRUE(st.ok);

    auto [dijkstraStatus, result] = graph_mgr_->dijkstra("A", "C");
    ASSERT_TRUE(dijkstraStatus.ok) << dijkstraStatus.message;
    
    ASSERT_EQ(result.path.size(), 3u);
    EXPECT_EQ(result.path[0], "A");
    EXPECT_EQ(result.path[1], "B");
    EXPECT_EQ(result.path[2], "C");
    EXPECT_DOUBLE_EQ(result.totalCost, 3.0);
}

