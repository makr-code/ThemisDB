#include "index/graph_index.h"
#include "index/property_graph.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

class GraphLegacyCollisionGuardTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic_uint64_t sequence{0};
        path_ = (std::filesystem::temp_directory_path() /
            ("themis_graph_collision_guard_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "_" + std::to_string(sequence.fetch_add(1)))).string();
        themis::RocksDBWrapper::Config config;
        config.db_path = path_;
        config.enable_blobdb = false;
        db_ = std::make_unique<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        graph_ = std::make_unique<themis::GraphIndexManager>(*db_);
        property_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    }

    void TearDown() override {
        property_.reset();
        graph_.reset();
        if (db_) db_->close();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    static themis::BaseEntity edge(const std::string& id, const std::string& from,
                                   const std::string& to) {
        themis::BaseEntity e(id);
        e.setField("id", id);
        e.setField("_from", from);
        e.setField("_to", to);
        return e;
    }

    bool rawPut(const std::string& key, const std::vector<uint8_t>& value) {
        return db_->getRawDB()->Put(
            rocksdb::WriteOptions{}, key,
            rocksdb::Slice(reinterpret_cast<const char*>(value.data()), value.size())).ok();
    }

    void seedPropertyEdge() {
        ASSERT_TRUE(property_->addEdge(edge("link", "root", "target"), "g").ok);
    }

    void expectPropertyAdjacencyIntact() {
        auto out = db_->get("graph:out:g:root:link").value();
        auto in = db_->get("graph:in:g:target:link").value();
        ASSERT_TRUE(out);
        ASSERT_TRUE(in);
        EXPECT_EQ(std::string(out->begin(), out->end()), "target");
        EXPECT_EQ(std::string(in->begin(), in->end()), "root");
        EXPECT_TRUE(db_->get("edge:g:link").value());
    }

    void expectOverwriteRejected(const themis::BaseEntity& existing,
                                 const themis::BaseEntity& replacement,
                                 const std::string& suffix) {
        const auto id = replacement.getFieldAsString("id");
        ASSERT_TRUE(id);
        const auto key = themis::KeySchema::makeGraphEdgeKey(*id);
        const auto stored = existing.serialize();
        ASSERT_TRUE(rawPut(key, stored));

        EXPECT_FALSE(graph_->addEdge(replacement).ok) << suffix << " direct add";

        auto batch = db_->createWriteBatch();
        ASSERT_TRUE(batch);
        const auto batchSentinelKey = "test:sentinel:" + suffix + ":batch";
        const std::vector<uint8_t> batchSentinel{0x01, 0x02};
        batch->put(batchSentinelKey, batchSentinel);
        EXPECT_FALSE(graph_->addEdge(replacement, *batch).ok) << suffix << " batch add";
        ASSERT_TRUE(batch->commit());

        auto txn = db_->beginTransaction();
        ASSERT_TRUE(txn && txn->isActive());
        const auto transactionSentinelKey = "test:sentinel:" + suffix + ":transaction";
        const std::vector<uint8_t> transactionSentinel{0x03, 0x04};
        ASSERT_TRUE(txn->put(transactionSentinelKey, transactionSentinel));
        EXPECT_FALSE(graph_->addEdge(replacement, *txn).ok) << suffix << " transaction add";
        ASSERT_TRUE(txn->commit());

        EXPECT_EQ(db_->get(key).value(), stored);
        EXPECT_FALSE(db_->get("graph:out:replacement-root:" + *id).value());
        EXPECT_FALSE(db_->get("graph:in:replacement-target:" + *id).value());
        EXPECT_EQ(db_->get(batchSentinelKey).value(), batchSentinel);
        EXPECT_EQ(db_->get(transactionSentinelKey).value(), transactionSentinel);
    }

    std::string path_;
    std::unique_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::GraphIndexManager> graph_;
    std::unique_ptr<themis::PropertyGraphManager> property_;
};

TEST_F(GraphLegacyCollisionGuardTest, RejectsCollidingAddsBeforeAnyWrites) {
    seedPropertyEdge();
    const auto colliding = edge("link", "g:root", "target");
    EXPECT_FALSE(graph_->addEdge(colliding).ok);
    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    EXPECT_FALSE(graph_->addEdge(colliding, *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    EXPECT_FALSE(graph_->addEdge(colliding, *txn).ok);
    ASSERT_TRUE(txn->commit());
    EXPECT_FALSE(db_->get("edge:link").value());
    expectPropertyAdjacencyIntact();
}

TEST_F(GraphLegacyCollisionGuardTest, RejectsOverwriteOfAmbiguousExistingRecord) {
    seedPropertyEdge();
    const auto replacement = edge("link", "replacement-root", "replacement-target");
    expectOverwriteRejected(edge("link", "g:root", "target"), replacement,
                            "ambiguous-existing");
    expectPropertyAdjacencyIntact();
}

TEST_F(GraphLegacyCollisionGuardTest, RejectsOverwriteWhenExistingEndpointsAreMissing) {
    seedPropertyEdge();
    themis::BaseEntity malformed("link");
    malformed.setField("id", std::string("link"));
    malformed.setField("_from", std::string("root"));
    const auto replacement = edge("link", "replacement-root", "replacement-target");
    expectOverwriteRejected(malformed, replacement, "missing-endpoint");
    expectPropertyAdjacencyIntact();
}

TEST_F(GraphLegacyCollisionGuardTest, RejectsOverwriteWhenExistingEndpointIsEncrypted) {
    seedPropertyEdge();
    auto encrypted = edge("link", "opaque-from", "target");
    encrypted.setField("encrypt_fields", std::string("[\"_from\"]"));
    const auto replacement = edge("link", "replacement-root", "replacement-target");
    expectOverwriteRejected(encrypted, replacement, "encrypted-endpoint");
    expectPropertyAdjacencyIntact();
}

TEST_F(GraphLegacyCollisionGuardTest, RejectsAmbiguousExistingDeletesEvenIfCallerCommits) {
    seedPropertyEdge();
    // Reproduce a legacy GraphIndex document whose out key aliases the
    // PropertyGraph out key, without first overwriting the property record.
    const auto legacy = edge("link", "g:root", "target").serialize();
    ASSERT_TRUE(rawPut(themis::KeySchema::makeGraphEdgeKey("link"), legacy));
    EXPECT_FALSE(graph_->deleteEdge("link").ok);
    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    EXPECT_FALSE(graph_->deleteEdge("link", *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    EXPECT_FALSE(graph_->deleteEdge("link", *txn).ok);
    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(db_->get("edge:link").value(), legacy);
    expectPropertyAdjacencyIntact();
    txn.reset();
    batch.reset();
    property_.reset();
    graph_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());
    graph_ = std::make_unique<themis::GraphIndexManager>(*db_);
    property_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    expectPropertyAdjacencyIntact();
    const auto [status, result] = graph_->boundedBfs(
        "root", "g", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);
    EXPECT_EQ(result.nodes[1].vertexId, "target");
}

TEST_F(GraphLegacyCollisionGuardTest, RejectsAllAmbiguousComponentsAndPreservesMalformedDocument) {
    for (const auto& e : {edge("a:b", "a", "b"), edge("id", "a:b", "c"),
                          edge("id", "a", "b:c")}) {
        EXPECT_FALSE(graph_->addEdge(e).ok);
    }
    seedPropertyEdge();
    EXPECT_FALSE(graph_->deleteEdge("g:link").ok);
    themis::BaseEntity malformed("bad");
    malformed.setField("id", std::string("bad"));
    const auto bytes = malformed.serialize();
    ASSERT_TRUE(rawPut("edge:bad", bytes));
    EXPECT_FALSE(graph_->deleteEdge("bad").ok);
    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    EXPECT_FALSE(graph_->deleteEdge("bad", *batch).ok);
    ASSERT_TRUE(batch->commit());
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    EXPECT_FALSE(graph_->deleteEdge("bad", *txn).ok);
    ASSERT_TRUE(txn->commit());
    EXPECT_EQ(db_->get("edge:bad").value(), bytes);
    expectPropertyAdjacencyIntact();
}

TEST_F(GraphLegacyCollisionGuardTest, UnambiguousEdgeStillRoundTrips) {
    ASSERT_TRUE(graph_->addEdge(edge("link", "root", "target")).ok);
    EXPECT_TRUE(db_->get("graph:out:root:link").value());
    ASSERT_TRUE(graph_->deleteEdge("link").ok);
    EXPECT_FALSE(db_->get("edge:link").value());
    EXPECT_FALSE(db_->get("graph:out:root:link").value());
    EXPECT_FALSE(db_->get("graph:in:target:link").value());
}

TEST_F(GraphLegacyCollisionGuardTest, ParallelRejectedMutationsDoNotRemovePropertyAdjacency) {
    seedPropertyEdge();
    const auto legacy = edge("link", "g:root", "target");
    ASSERT_TRUE(rawPut("edge:link", legacy.serialize()));
    std::atomic_uint failures{0};
    std::vector<std::thread> threads;
    for (int n = 0; n < 4; ++n) {
        threads.emplace_back([&] {
            const auto candidate = edge("link", "g:root", "target");
            for (int i = 0; i < 10; ++i) {
                if (graph_->addEdge(candidate).ok || graph_->deleteEdge("link").ok) {
                    ++failures;
                }
            }
        });
    }
    for (auto& thread : threads) thread.join();
    EXPECT_EQ(failures.load(), 0u);
    expectPropertyAdjacencyIntact();
}

} // namespace
