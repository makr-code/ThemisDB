#include "index/detail/graph_key_codec.h"
#include "index/graph_index.h"
#include "index/property_graph.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using themis::BaseEntity;
using themis::GraphIndexManager;
using themis::PropertyGraphManager;
using themis::RocksDBWrapper;
using namespace themis::index::detail;

class BoundedShortestPathTest
    : public ::testing::TestWithParam<GraphIndexManager::StorageMode> {
protected:
    void SetUp() override {
        static std::uint64_t sequence = 0;
        path_ = (std::filesystem::temp_directory_path() /
                 ("themis_bounded_shortest_path_" +
                  std::to_string(
                      std::chrono::steady_clock::now().time_since_epoch().count()) +
                  "_" + std::to_string(++sequence)))
                    .string();
        RocksDBWrapper::Config config;
        config.db_path = path_;
        config.enable_blobdb = false;
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        graph_ = std::make_unique<GraphIndexManager>(*db_, GetParam());
        if (GetParam() == GraphIndexManager::StorageMode::Legacy) {
            propertyGraph_ = std::make_unique<PropertyGraphManager>(*db_);
        }
    }

    void TearDown() override {
        propertyGraph_.reset();
        graph_.reset();
        if (db_) {
            (void)db_->close();
        }
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    void addNode(const std::string& id) {
        BaseEntity node(id);
        node.setField("id", id);
        if (GetParam() == GraphIndexManager::StorageMode::FreshV2) {
            ASSERT_TRUE(graph_->putNode(node).ok);
        } else {
            ASSERT_TRUE(propertyGraph_->addNode(node, "assets").ok);
        }
    }

    void addEdge(const std::string& id,
                 const std::string& from,
                 const std::string& to,
                 const std::string& type = "LINK") {
        BaseEntity edge(id);
        edge.setField("id", id);
        edge.setField("_from", from);
        edge.setField("_to", to);
        edge.setField("_graph", std::string("assets"));
        edge.setField("_type", type);
        if (GetParam() == GraphIndexManager::StorageMode::FreshV2) {
            ASSERT_TRUE(graph_->addEdge(edge).ok);
        } else {
            ASSERT_TRUE(propertyGraph_->addEdge(edge, "assets").ok);
        }
    }

    bool deleteEdge(const std::string& id) {
        if (GetParam() == GraphIndexManager::StorageMode::FreshV2) {
            return graph_->deleteEdge(id).ok;
        }
        return propertyGraph_->deleteEdge(id, "assets").ok;
    }

    std::string edgeKey(const std::string& id) const {
        if (GetParam() == GraphIndexManager::StorageMode::FreshV2) {
            return graphKey(GraphKeyFamily::index, GraphKeyKind::edge, {id});
        }
        return "edge:assets:" + id;
    }

    std::string reverseKey(
        const std::string& to, const std::string& id) const {
        if (GetParam() == GraphIndexManager::StorageMode::FreshV2) {
            return graphKey(GraphKeyFamily::index, GraphKeyKind::in, {to, id});
        }
        return "graph:in:assets:" + to + ":" + id;
    }

    bool rawPut(std::string_view key, const std::vector<std::uint8_t>& bytes) {
        return db_->getRawDB()
            ->Put(
                rocksdb::WriteOptions{},
                rocksdb::Slice(key.data(), key.size()),
                rocksdb::Slice(
                    reinterpret_cast<const char*>(bytes.data()), bytes.size()))
            .ok();
    }

    bool rawDelete(std::string_view key) {
        return db_->getRawDB()
            ->Delete(
                rocksdb::WriteOptions{},
                rocksdb::Slice(key.data(), key.size()))
            .ok();
    }

    std::string path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<GraphIndexManager> graph_;
    std::unique_ptr<PropertyGraphManager> propertyGraph_;
};

TEST_P(BoundedShortestPathTest, PublishesExactBfsParentsAndShortestPathEdges) {
    addNode("root");
    addNode("middle");
    addNode("target");
    addEdge("root-middle", "root", "middle");
    addEdge("middle-target", "middle", "target");

    const auto [bfsStatus, bfs] = graph_->boundedBfs(
        "root", "assets", 2, 8, 32, std::chrono::seconds(2));
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    ASSERT_EQ(bfs.nodes.size(), 3u);
    EXPECT_EQ(bfs.nodes[1].parentVertexId, "root");
    EXPECT_EQ(bfs.nodes[1].parentEdgeId, "root-middle");
    EXPECT_EQ(bfs.nodes[2].parentVertexId, "middle");
    EXPECT_EQ(bfs.nodes[2].parentEdgeId, "middle-target");
    ASSERT_EQ(bfs.edges.size(), 2u);
    EXPECT_EQ(bfs.edges[0].graphId, "assets");
    EXPECT_EQ(bfs.edges[1].graphId, "assets");

    const auto [status, result] = graph_->boundedShortestPath(
        "root", "target", "assets", 2, 8, 32, std::chrono::seconds(2));
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 3u);
    ASSERT_EQ(result.edges.size(), 2u);
    EXPECT_EQ(result.nodes[0].vertexId, "root");
    EXPECT_EQ(result.nodes[1].vertexId, "middle");
    EXPECT_EQ(result.nodes[2].vertexId, "target");
    EXPECT_EQ(result.edges[0].edgeId, "root-middle");
    EXPECT_EQ(result.edges[0].fromVertexId, "root");
    EXPECT_EQ(result.edges[0].toVertexId, "middle");
    EXPECT_EQ(result.edges[1].edgeId, "middle-target");
}

TEST_P(BoundedShortestPathTest, ValidatesExactEndpointsAndZeroHop) {
    const auto [missingStartStatus, missingStart] =
        graph_->boundedShortestPath(
            "missing", "target", "assets", 0, 1, 1,
            std::chrono::seconds(1));
    EXPECT_FALSE(missingStartStatus.ok);
    EXPECT_EQ(
        missingStartStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::MissingStart);
    EXPECT_TRUE(missingStart.nodes.empty());

    addNode("start");
    const auto [missingTargetStatus, missingTarget] =
        graph_->boundedShortestPath(
            "start", "target", "assets", 1, 2, 2,
            std::chrono::seconds(1));
    EXPECT_FALSE(missingTargetStatus.ok);
    EXPECT_EQ(
        missingTargetStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::MissingTarget);
    EXPECT_TRUE(missingTarget.nodes.empty());

    const auto [zeroStatus, zero] = graph_->boundedShortestPath(
        "start", "start", "assets", 0, 1, 1, std::chrono::seconds(1));
    ASSERT_TRUE(zeroStatus.ok) << zeroStatus.message;
    ASSERT_EQ(zero.nodes.size(), 1u);
    EXPECT_EQ(zero.nodes.front().vertexId, "start");
    EXPECT_EQ(zero.nodes.front().depth, 0u);
    EXPECT_TRUE(zero.edges.empty());
    EXPECT_EQ(zero.edgesExamined, 0u);
}

TEST_P(BoundedShortestPathTest, StopsAtTargetAndHandlesCycles) {
    addNode("root");
    addNode("target");
    addNode("other");
    addNode("cycle");
    addEdge("a-direct", "root", "target");
    addEdge("z-corrupt", "root", "other");
    addEdge("cycle-back", "cycle", "root");
    addEdge("cycle-next", "target", "cycle");
    ASSERT_TRUE(rawPut(edgeKey("z-corrupt"), std::vector<std::uint8_t>{1}));

    const auto [earlyStatus, early] = graph_->boundedShortestPath(
        "root", "target", "assets", 3, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(earlyStatus.ok) << earlyStatus.message;
    ASSERT_EQ(early.nodes.size(), 2u);
    ASSERT_EQ(early.edges.size(), 1u);
    EXPECT_EQ(early.edges.front().edgeId, "a-direct");
    EXPECT_EQ(early.edgesExamined, 1u);

    const auto [cycleStatus, cycle] = graph_->boundedShortestPath(
        "root", "root", "assets", 3, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(cycleStatus.ok) << cycleStatus.message;
    ASSERT_EQ(cycle.nodes.size(), 1u);
    EXPECT_TRUE(cycle.edges.empty());
}

TEST_P(BoundedShortestPathTest, EnforcesDepthVertexAndEdgeLimitsAtExecution) {
    addNode("a");
    addNode("b");
    addNode("c");
    addEdge("a-b", "a", "b");
    addEdge("b-c", "b", "c");

    const auto [depthStatus, depth] = graph_->boundedShortestPath(
        "a", "c", "assets", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(depthStatus.ok) << depthStatus.message;
    EXPECT_TRUE(depth.nodes.empty());
    EXPECT_TRUE(depth.edges.empty());

    const auto [vertexStatus, vertices] = graph_->boundedShortestPath(
        "a", "c", "assets", 2, 2, 8, std::chrono::seconds(2));
    EXPECT_FALSE(vertexStatus.ok);
    EXPECT_EQ(
        vertexStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::WorkLimit);
    EXPECT_TRUE(vertices.nodes.empty());

    const auto [edgeStatus, edges] = graph_->boundedShortestPath(
        "a", "c", "assets", 2, 8, 1, std::chrono::seconds(2));
    EXPECT_FALSE(edgeStatus.ok);
    EXPECT_EQ(
        edgeStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::WorkLimit);
    EXPECT_TRUE(edges.nodes.empty());
}

TEST_P(BoundedShortestPathTest, ClassifiesCancellationDeadlineAndMalformedGraph) {
    addNode("root");
    addNode("target");
    addEdge("link", "root", "target");

    const auto [cancelStatus, cancelled] = graph_->boundedShortestPath(
        "root", "target", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [](std::size_t candidates, std::size_t) {
            return candidates == 0;
        });
    EXPECT_FALSE(cancelStatus.ok);
    EXPECT_EQ(
        cancelStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::Cancelled);
    EXPECT_TRUE(cancelled.nodes.empty());

    const auto [deadlineStatus, deadline] = graph_->boundedShortestPath(
        "root", "target", "assets", 1, 8, 8, std::chrono::milliseconds(1), {},
        [](std::size_t candidates, std::size_t) {
            if (candidates != 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return true;
        });
    EXPECT_FALSE(deadlineStatus.ok);
    EXPECT_EQ(
        deadlineStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::Deadline);
    EXPECT_TRUE(deadline.nodes.empty());

    ASSERT_TRUE(rawDelete(reverseKey("target", "link")));
    const auto [malformedStatus, malformed] = graph_->boundedShortestPath(
        "root", "target", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(malformedStatus.ok);
    EXPECT_EQ(
        malformedStatus.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::MalformedGraph);
    EXPECT_TRUE(malformed.nodes.empty());
}

TEST_P(BoundedShortestPathTest, RejectsMalformedReachableEdgeDocument) {
    addNode("root");
    addNode("target");
    addEdge("link", "root", "target");
    ASSERT_TRUE(rawPut(edgeKey("link"), std::vector<std::uint8_t>{1, 2, 3}));

    const auto [status, result] = graph_->boundedShortestPath(
        "root", "target", "assets", 1, 8, 8, std::chrono::seconds(2));
    EXPECT_FALSE(status.ok);
    EXPECT_EQ(
        status.boundedTraversalError(),
        GraphIndexManager::BoundedTraversalError::MalformedGraph);
    EXPECT_TRUE(result.nodes.empty());
    EXPECT_TRUE(result.edges.empty());
}

TEST_P(BoundedShortestPathTest, UsesOneSnapshotAcrossConcurrentMutation) {
    addNode("root");
    addNode("target");
    addEdge("link", "root", "target");

    bool deleted = false;
    const auto [status, result] = graph_->boundedShortestPath(
        "root", "target", "assets", 1, 8, 8, std::chrono::seconds(2), {},
        [&](std::size_t candidates, std::size_t) {
            if (candidates != 0 && !deleted) {
                deleted = deleteEdge("link");
            }
            return deleted;
        });
    ASSERT_TRUE(deleted);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(result.nodes.size(), 2u);
    EXPECT_EQ(result.edges.front().edgeId, "link");

    const auto [nextStatus, next] = graph_->boundedShortestPath(
        "root", "target", "assets", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(nextStatus.ok) << nextStatus.message;
    EXPECT_TRUE(next.nodes.empty());
}

INSTANTIATE_TEST_SUITE_P(
    StorageModes,
    BoundedShortestPathTest,
    ::testing::Values(
        GraphIndexManager::StorageMode::Legacy,
        GraphIndexManager::StorageMode::FreshV2),
    [](const ::testing::TestParamInfo<GraphIndexManager::StorageMode>& info) {
        return info.param == GraphIndexManager::StorageMode::Legacy
            ? "Legacy"
            : "FreshV2";
    });

} // namespace
