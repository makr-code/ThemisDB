#include "index/graph_index.h"
#include "index/property_graph.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {

class BoundedBfsTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic_uint64_t sequence{0};
        const auto timestamp = std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count();
        dbPath_ = (std::filesystem::temp_directory_path() /
                   ("themis_bounded_bfs_" + std::to_string(timestamp) + "_" +
                    std::to_string(sequence.fetch_add(1)))).string();
        themis::RocksDBWrapper::Config config;
        config.db_path = dbPath_;
        config.enable_blobdb = false;
        db_ = std::make_unique<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        graph_ = std::make_unique<themis::GraphIndexManager>(*db_);
        propertyGraph_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    }

    void TearDown() override {
        propertyGraph_.reset();
        graph_.reset();
        if (db_) {
            db_->close();
            db_.reset();
        }
        std::error_code error;
        std::filesystem::remove_all(dbPath_, error);
    }

    void addNode(const std::string& id, const std::string& graphId) {
        themis::BaseEntity node(id);
        node.setField("id", id);
        ASSERT_TRUE(propertyGraph_->addNode(node, graphId).ok);
    }

    void addEdge(const std::string& id,
                 const std::string& from,
                 const std::string& to,
                 const std::string& type,
                 const std::string& graphId) {
        themis::BaseEntity edge(id);
        edge.setField("id", id);
        edge.setField("_from", from);
        edge.setField("_to", to);
        edge.setField("_type", type);
        ASSERT_TRUE(propertyGraph_->addEdge(edge, graphId).ok);
    }

    bool rawPut(const std::string& key, const std::vector<uint8_t>& value) {
        return db_->getRawDB()->Put(
            rocksdb::WriteOptions{}, key,
            rocksdb::Slice(reinterpret_cast<const char*>(value.data()), value.size())).ok();
    }

    bool rawDelete(const std::string& key) {
        return db_->getRawDB()->Delete(rocksdb::WriteOptions{}, key).ok();
    }

    std::string dbPath_;
    std::unique_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::GraphIndexManager> graph_;
    std::unique_ptr<themis::PropertyGraphManager> propertyGraph_;
};

TEST_F(BoundedBfsTest, AppliesDepthTypeAndGraphScope) {
    addNode("root", "assets");
    addNode("pump", "assets");
    addNode("sensor", "assets");
    addNode("other", "assets");
    addNode("foreign", "other-graph");

    addEdge("root-pump", "root", "pump", "DEPENDS_ON", "assets");
    addEdge("pump-sensor", "pump", "sensor", "DEPENDS_ON", "assets");
    addEdge("root-other-type", "root", "other", "MONITORS", "assets");
    addEdge("foreign-edge", "root", "foreign", "DEPENDS_ON", "other-graph");

    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 2, 8, 16, std::chrono::milliseconds(500), "DEPENDS_ON");
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 3u);
    EXPECT_EQ(result.nodes[0].vertexId, "root");
    EXPECT_EQ(result.nodes[0].depth, 0u);
    EXPECT_EQ(result.nodes[1].vertexId, "pump");
    EXPECT_EQ(result.nodes[1].depth, 1u);
    EXPECT_EQ(result.nodes[1].parentVertexId, "root");
    EXPECT_EQ(result.nodes[1].parentEdgeId, "root-pump");
    EXPECT_EQ(result.nodes[2].vertexId, "sensor");
    EXPECT_EQ(result.nodes[2].depth, 2u);
    EXPECT_EQ(result.nodes[2].parentVertexId, "pump");
    EXPECT_EQ(result.nodes[2].parentEdgeId, "pump-sensor");
    ASSERT_EQ(result.edges.size(), 2u);
    EXPECT_EQ(result.edges[0].edgeId, "root-pump");
    EXPECT_EQ(result.edges[0].fromVertexId, "root");
    EXPECT_EQ(result.edges[0].toVertexId, "pump");
    EXPECT_EQ(result.edges[0].graphId, "assets");
    EXPECT_EQ(result.edges[1].edgeId, "pump-sensor");
    EXPECT_EQ(result.edges[1].fromVertexId, "pump");
    EXPECT_EQ(result.edges[1].toVertexId, "sensor");
    EXPECT_EQ(result.edges[1].graphId, "assets");
    EXPECT_EQ(result.edgesExamined, 6u);
}

TEST_F(BoundedBfsTest, MetersAdjacencyCandidatesAndEdgeDocumentBytes) {
    addNode("root", "assets");
    addNode("pump", "assets");
    addEdge("root-pump", "root", "pump", "DEPENDS_ON", "assets");

    std::size_t candidates = 0;
    std::size_t contentBytes = 0;
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::milliseconds(500), "DEPENDS_ON",
        [&candidates, &contentBytes](std::size_t newCandidates,
                                     std::size_t newContentBytes) {
            candidates += newCandidates;
            contentBytes += newContentBytes;
            return true;
        });

    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);
    EXPECT_EQ(candidates, 2u);
    EXPECT_GT(contentBytes, 0u);
}

TEST_F(BoundedBfsTest, MeterDenialReturnsNoPartialTraversal) {
    addNode("root", "assets");
    addNode("pump", "assets");
    addEdge("root-pump", "root", "pump", "DEPENDS_ON", "assets");

    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::milliseconds(500), "DEPENDS_ON",
        [](std::size_t, std::size_t contentBytes) {
            return contentBytes == 0;
        });

    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(result.nodes.empty());
}

TEST_F(BoundedBfsTest, MeterExceptionFailsClosedWithoutPartialTraversal) {
    addNode("root", "assets");
    addNode("pump", "assets");
    addEdge("root-pump", "root", "pump", "DEPENDS_ON", "assets");

    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::milliseconds(500), "DEPENDS_ON",
        [](std::size_t, std::size_t) -> bool {
            throw std::runtime_error("meter failure");
        });

    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(result.nodes.empty());
}

TEST_F(BoundedBfsTest, UsesOneSnapshotAcrossConcurrentEdgeReplacement) {
    addEdge("link", "root", "old-target", "OLD", "assets");

    bool replaced = false;
    bool mutationSucceeded = false;
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), "OLD",
        [&](std::size_t candidates, std::size_t) {
            if (candidates != 0 && !replaced) {
                replaced = true;
                auto deleted = propertyGraph_->deleteEdge("link", "assets");
                themis::BaseEntity replacement("link");
                replacement.setField("id", "link");
                replacement.setField("_from", "root");
                replacement.setField("_to", "new-target");
                replacement.setField("_type", "NEW");
                mutationSucceeded = deleted.ok &&
                    propertyGraph_->addEdge(replacement, "assets").ok;
            }
            return mutationSucceeded;
        });

    ASSERT_TRUE(replaced);
    ASSERT_TRUE(mutationSucceeded);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);
    EXPECT_EQ(result.nodes[1].vertexId, "old-target");

    const auto [nextStatus, next] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), "NEW");
    ASSERT_TRUE(nextStatus.ok) << nextStatus.message;
    ASSERT_EQ(next.nodes.size(), 2u);
    EXPECT_EQ(next.nodes[1].vertexId, "new-target");
}

TEST_F(BoundedBfsTest, MissingOrMismatchedSnapshotDocumentFailsClosed) {
    addEdge("a", "root", "target", "TYPE", "assets");
    addEdge("b", "root", "other", "TYPE", "assets");
    ASSERT_TRUE(rawDelete("edge:assets:b"));
    const auto [missingStatus, missing] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(missingStatus.ok);
    EXPECT_TRUE(missing.nodes.empty());

    themis::BaseEntity mismatched("b");
    mismatched.setField("id", "b");
    mismatched.setField("_from", "root");
    mismatched.setField("_to", "wrong-target");
    ASSERT_TRUE(rawPut("edge:assets:b", mismatched.serialize()));
    const auto [mismatchStatus, mismatch] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(mismatchStatus.ok);
    EXPECT_TRUE(mismatch.nodes.empty());
}

TEST_F(BoundedBfsTest, MissingOrMismatchedReverseAdjacencyFailsEvenWhenTypeFiltered) {
    addEdge("a", "root", "first", "TYPE", "assets");
    addEdge("b", "root", "second", "OTHER", "assets");
    ASSERT_TRUE(rawDelete("graph:in:assets:second:b"));

    auto [missingStatus, missing] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), "TYPE");
    EXPECT_FALSE(missingStatus.ok);
    EXPECT_TRUE(missing.nodes.empty());

    const std::string wrong = "wrong";
    ASSERT_TRUE(rawPut("graph:in:assets:second:b",
                       std::vector<uint8_t>(wrong.begin(), wrong.end())));
    auto [mismatchStatus, mismatch] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(mismatchStatus.ok);
    EXPECT_TRUE(mismatch.nodes.empty());
}

TEST_F(BoundedBfsTest, ReverseAdjacencyUsesSameSnapshotAndPersistsAcrossReopen) {
    addEdge("link", "root", "target", "TYPE", "assets");
    bool removed = false;
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [&](std::size_t candidates, std::size_t) {
            if (candidates != 0 && !removed) {
                removed = rawDelete("graph:in:assets:target:link");
            }
            return removed;
        });
    ASSERT_TRUE(removed);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);
    EXPECT_EQ(result.nodes[1].vertexId, "target");

    propertyGraph_.reset();
    graph_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());
    graph_ = std::make_unique<themis::GraphIndexManager>(*db_);
    const auto [reopenedStatus, reopened] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(reopenedStatus.ok);
    EXPECT_TRUE(reopened.nodes.empty());
}

TEST_F(BoundedBfsTest, SnapshotSurvivesDeletionByAnotherPropertyGraphManager) {
    addEdge("link", "root", "target", "TYPE", "assets");
    themis::PropertyGraphManager other(*db_);
    bool deleted = false;
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [&](std::size_t candidates, std::size_t) {
            if (candidates != 0 && !deleted) {
                deleted = other.deleteEdge("link", "assets").ok;
            }
            return deleted;
        });
    ASSERT_TRUE(deleted);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);
    EXPECT_EQ(result.nodes[1].vertexId, "target");
    const auto [nextStatus, next] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(nextStatus.ok) << nextStatus.message;
    ASSERT_EQ(next.nodes.size(), 1u);
}

TEST_F(BoundedBfsTest, MissingOutgoingAdjacencyFailsEvenWhenTypeFiltered) {
    addEdge("link", "root", "target", "OTHER", "assets");
    ASSERT_TRUE(rawDelete("graph:out:assets:root:link"));
    ASSERT_TRUE(db_->get("edge:assets:link"));
    ASSERT_TRUE(db_->get("graph:in:assets:target:link"));

    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), "TYPE");
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(result.nodes.empty());
}

TEST_F(BoundedBfsTest, IncomingPreflightDetectsMismatchAndIsScopedAndMetered) {
    addEdge("link", "elsewhere", "target", "OTHER", "assets");
    addEdge("foreign", "root", "target", "TYPE", "other");
    const std::string wrong = "wrong";
    ASSERT_TRUE(rawPut("graph:in:assets:target:link",
                       std::vector<uint8_t>(wrong.begin(), wrong.end())));
    std::size_t candidates = 0;
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [&candidates](std::size_t c, std::size_t) {
            candidates += c;
            return true;
        });
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(result.nodes.empty());
    EXPECT_EQ(candidates, 1u);

    const auto [foreignStatus, foreignResult] = graph_->boundedBfs(
        "root", "other", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(foreignStatus.ok) << foreignStatus.message;
    ASSERT_EQ(foreignResult.nodes.size(), 2u);
}

TEST_F(BoundedBfsTest, IncomingPreflightSharesSnapshotAndObeysBudget) {
    addEdge("link", "root", "target", "TYPE", "assets");
    bool removed = false;
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [&](std::size_t candidates, std::size_t) {
            if (candidates != 0 && !removed) {
                removed = rawDelete("graph:out:assets:root:link");
            }
            return removed;
        });
    ASSERT_TRUE(removed);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);

    const auto [nextStatus, next] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(nextStatus.ok);
    EXPECT_TRUE(next.nodes.empty());

    const auto [deniedStatus, denied] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [](std::size_t, std::size_t) { return false; });
    EXPECT_FALSE(deniedStatus.ok);
    EXPECT_TRUE(denied.nodes.empty());
}

TEST_F(BoundedBfsTest, IncomingPreflightRejectsAmbiguousNamespaceAndOversizedValue) {
    const std::string source = "root";
    ASSERT_TRUE(rawPut("graph:in:assets:foreign:target:link",
                       std::vector<uint8_t>(source.begin(), source.end())));
    const auto [ambiguousStatus, ambiguous] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(ambiguousStatus.ok);
    EXPECT_TRUE(ambiguous.nodes.empty());

    ASSERT_TRUE(rawDelete("graph:in:assets:foreign:target:link"));
    const std::string oversized(1025, 'x');
    ASSERT_TRUE(rawPut("graph:in:assets:target:link",
                       std::vector<uint8_t>(oversized.begin(), oversized.end())));
    const auto [largeStatus, large] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(largeStatus.ok);
    EXPECT_TRUE(large.nodes.empty());
}

TEST_F(BoundedBfsTest, IncomingPreflightCountsDisconnectedEdgesAgainstLimit) {
    addEdge("a", "elsewhere", "first", "TYPE", "assets");
    addEdge("b", "elsewhere", "second", "TYPE", "assets");
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 1, std::chrono::seconds(2));
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(result.nodes.empty());

    const auto [zeroStatus, zero] = graph_->boundedBfs(
        "root", "assets", 0, 1, 1, std::chrono::seconds(2));
    ASSERT_TRUE(zeroStatus.ok) << zeroStatus.message;
    ASSERT_EQ(zero.nodes.size(), 1u);
    EXPECT_EQ(zero.edgesExamined, 0u);
}

TEST_F(BoundedBfsTest, MissingBothAdjacenciesCannotBeDetectedFromIndices) {
    addEdge("link", "root", "target", "TYPE", "assets");
    ASSERT_TRUE(rawDelete("graph:out:assets:root:link"));
    ASSERT_TRUE(rawDelete("graph:in:assets:target:link"));
    ASSERT_TRUE(db_->get("edge:assets:link"));
    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 1u);
    EXPECT_EQ(result.nodes.front().vertexId, "root");
}

TEST_F(BoundedBfsTest, FailsWithoutReturningPartialResultsWhenLimitsAreExceeded) {
    addNode("root", "assets");
    addNode("pump", "assets");
    addNode("sensor", "assets");
    addEdge("root-pump", "root", "pump", "DEPENDS_ON", "assets");
    addEdge("root-sensor", "root", "sensor", "DEPENDS_ON", "assets");

    const auto [vertexStatus, vertexResult] = graph_->boundedBfs(
        "root", "assets", 1, 2, 8, std::chrono::milliseconds(500), "DEPENDS_ON");
    EXPECT_FALSE(vertexStatus.ok);
    EXPECT_TRUE(vertexResult.nodes.empty());

    const auto [edgeStatus, edgeResult] = graph_->boundedBfs(
        "root", "assets", 1, 8, 1, std::chrono::milliseconds(500), "DEPENDS_ON");
    EXPECT_FALSE(edgeStatus.ok);
    EXPECT_TRUE(edgeResult.nodes.empty());
}

TEST_F(BoundedBfsTest, RejectsInvalidBoundsAndReturnsOnlyStartAtZeroDepth) {
    addNode("root", "assets");

    const auto [invalidStatus, invalidResult] = graph_->boundedBfs(
        "root", "assets", 9, 8, 16, std::chrono::milliseconds(500));
    EXPECT_FALSE(invalidStatus.ok);
    EXPECT_TRUE(invalidResult.nodes.empty());

    const auto [status, result] = graph_->boundedBfs(
        "root", "assets", 0, 1, 1, std::chrono::milliseconds(500));
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 1u);
    EXPECT_EQ(result.nodes.front().vertexId, "root");
    EXPECT_EQ(result.edgesExamined, 0u);
}

} // namespace
