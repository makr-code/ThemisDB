#include "index/detail/graph_key_codec.h"
#include "index/graph_index.h"
#include "index/property_graph.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/utilities/transaction_db.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using themis::BaseEntity;
using themis::GraphIndexManager;
using themis::RocksDBWrapper;
using namespace themis::index::detail;

class GraphV2FreshCutoverTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::uint64_t sequence = 0;
        path_ = (std::filesystem::temp_directory_path() /
                 ("themis_graph_v2_" +
                  std::to_string(
                      std::chrono::steady_clock::now().time_since_epoch().count()) +
                  "_" + std::to_string(++sequence)))
                    .string();
        RocksDBWrapper::Config config;
        config.db_path = path_;
        config.enable_blobdb = false;
        db_ = std::make_unique<RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
    }

    void TearDown() override {
        graph_.reset();
        if (db_) db_->close();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    static BaseEntity edge(std::string id, std::string from, std::string to,
                           std::string graph = "assets") {
        BaseEntity value(id);
        value.setField("id", id);
        value.setField("_from", from);
        value.setField("_to", to);
        value.setField("_graph", graph);
        value.setField("_type", std::string("LINK"));
        return value;
    }

    void activate() {
        graph_ = std::make_unique<GraphIndexManager>(
            *db_, GraphIndexManager::StorageMode::FreshV2);
    }

    bool rawPut(std::string_view key, const std::vector<std::uint8_t>& value) {
        return db_->getRawDB()
            ->Put(rocksdb::WriteOptions{}, rocksdb::Slice(key.data(), key.size()),
                  rocksdb::Slice(reinterpret_cast<const char*>(value.data()),
                                 value.size()))
            .ok();
    }

    std::string path_;
    std::unique_ptr<RocksDBWrapper> db_;
    std::unique_ptr<GraphIndexManager> graph_;
};

TEST_F(GraphV2FreshCutoverTest, WritesAndReadsSeparatorBearingComponentsOnlyInV2) {
    activate();
    const auto value = edge("edge:a", "root:b", "target:c");
    ASSERT_TRUE(graph_->addEdge(value).ok);

    const auto document = graphKey(GraphKeyFamily::index, GraphKeyKind::edge,
                                   {"edge:a"});
    const auto outgoing = graphKey(GraphKeyFamily::index, GraphKeyKind::out,
                                   {"root:b", "edge:a"});
    const auto incoming = graphKey(GraphKeyFamily::index, GraphKeyKind::in,
                                   {"target:c", "edge:a"});
    EXPECT_TRUE(db_->get(document));
    EXPECT_TRUE(db_->get(outgoing));
    EXPECT_TRUE(db_->get(incoming));
    EXPECT_FALSE(db_->get(themis::KeySchema::makeGraphEdgeKey("edge:a")));
    EXPECT_FALSE(db_->get(
        themis::KeySchema::makeGraphOutdexKey("root:b", "edge:a")));
    ASSERT_TRUE(graph_->readEdgeDocument("edge:a"));
    const auto legacyOnly = edge("legacy-only", "legacy:root", "legacy:target");
    ASSERT_TRUE(rawPut(themis::KeySchema::makeGraphEdgeKey("legacy-only"),
                       legacyOnly.serialize()));
    EXPECT_FALSE(graph_->readEdgeDocument("legacy-only"));

    auto [status, adjacency] = graph_->outAdjacency("root:b");
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(adjacency.size(), 1u);
    EXPECT_EQ(adjacency[0].edgeId, "edge:a");
    EXPECT_EQ(adjacency[0].targetPk, "target:c");
    EXPECT_EQ(adjacency[0].graphId, "assets");
}

TEST_F(GraphV2FreshCutoverTest, SeparatorBearingComponentsDoNotCollide) {
    activate();
    ASSERT_TRUE(graph_->addEdge(edge("c", "a:b", "target:one")).ok);
    ASSERT_TRUE(graph_->addEdge(edge("b:c", "a", "target:two")).ok);
    EXPECT_TRUE(graph_->readEdgeDocument("c"));
    EXPECT_TRUE(graph_->readEdgeDocument("b:c"));
    EXPECT_TRUE(db_->get(graphKey(
        GraphKeyFamily::index, GraphKeyKind::out, {"a:b", "c"})));
    EXPECT_TRUE(db_->get(graphKey(
        GraphKeyFamily::index, GraphKeyKind::out, {"a", "b:c"})));
    EXPECT_NE(
        graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a:b", "c"}),
        graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a", "b:c"}));
}

TEST_F(GraphV2FreshCutoverTest, DisablesPropertyGraphOnV2Database) {
    themis::PropertyGraphManager propertyBeforeActivation(*db_);
    activate();
    EXPECT_THROW(
        {
            themis::PropertyGraphManager property(*db_);
        },
        std::runtime_error);
    BaseEntity node("node-before-cutover");
    node.setField("id", "node-before-cutover");
    ASSERT_TRUE(rawPut(themis::KeySchema::makeGraphNodeKey("raw:legacy"),
                       node.serialize()));
    EXPECT_EQ(graph_->getNodeProperties("raw:legacy").status,
              GraphIndexManager::NodePropertiesStatus::NotFound);
    EXPECT_FALSE(graph_->getNodeField("raw:legacy", "id"));
    EXPECT_FALSE(
        propertyBeforeActivation.addNode(node, "default").ok);
}

TEST_F(GraphV2FreshCutoverTest, ReplacementTraversalRebuildDeleteAndRestartStayV2) {
    activate();
    ASSERT_TRUE(graph_->addEdge(edge("link:1", "root:a", "old:b")).ok);
    ASSERT_TRUE(graph_->addEdge(edge("link:1", "root:a", "new:c")).ok);
    ASSERT_TRUE(graph_->addEdge(
        edge("foreign:1", "root:a", "foreign:d", "other")).ok);

    EXPECT_FALSE(db_->get(graphKey(GraphKeyFamily::index, GraphKeyKind::out,
                                  {"root:a", "link:1"})).value_or(std::vector<std::uint8_t>())
                     .empty());
    EXPECT_FALSE(db_->get(graphKey(GraphKeyFamily::index, GraphKeyKind::in,
                                  {"old:b", "link:1"})));
    EXPECT_TRUE(db_->get(graphKey(GraphKeyFamily::index, GraphKeyKind::in,
                                 {"new:c", "link:1"})));

    auto [bfsStatus, bfs] = graph_->boundedBfs(
        "root:a", "assets", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    ASSERT_EQ(bfs.nodes.size(), 2u);
    EXPECT_EQ(bfs.nodes[1].vertexId, "new:c");

    ASSERT_TRUE(graph_->rebuildTopology().ok);
    auto [neighborsStatus, neighbors] = graph_->outNeighbors("root:a");
    ASSERT_TRUE(neighborsStatus.ok);
    EXPECT_EQ(neighbors.size(), 2u);
    EXPECT_NE(std::find(neighbors.begin(), neighbors.end(), "new:c"),
              neighbors.end());

    graph_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());
    activate();
    auto [restartStatus, restartBfs] = graph_->boundedBfs(
        "root:a", "assets", 1, 8, 8, std::chrono::seconds(2));
    ASSERT_TRUE(restartStatus.ok) << restartStatus.message;
    ASSERT_EQ(restartBfs.nodes.size(), 2u);
    ASSERT_TRUE(graph_->deleteEdge("link:1").ok);
    EXPECT_FALSE(graph_->readEdgeDocument("link:1"));
    EXPECT_EQ(graph_->outNeighbors("root:a").second,
              (std::vector<std::string>{"foreign:d"}));
    EXPECT_THROW({
        auto legacy = std::make_unique<GraphIndexManager>(*db_);
    }, std::runtime_error);
}

TEST_F(GraphV2FreshCutoverTest, RefusesUnmarkedNonEmptyAndLegacyMarkedDatabases) {
    ASSERT_TRUE(db_->put("entity:existing", std::vector<std::uint8_t>{1}));
    EXPECT_THROW({
        auto manager = std::make_unique<GraphIndexManager>(
            *db_, GraphIndexManager::StorageMode::FreshV2);
    }, std::runtime_error);

    db_->close();
    ASSERT_TRUE(db_->open());
    const auto clear = db_->getRawDB()->Delete(
        rocksdb::WriteOptions{}, "entity:existing");
    ASSERT_TRUE(clear.ok());
    activate();
    graph_.reset();
    const auto legacy = edge("old:edge", "old:from", "old:to").serialize();
    ASSERT_TRUE(rawPut(themis::KeySchema::makeGraphEdgeKey("old:edge"), legacy));
    EXPECT_THROW({
        auto manager = std::make_unique<GraphIndexManager>(
            *db_, GraphIndexManager::StorageMode::FreshV2);
    }, std::runtime_error);
}

TEST_F(GraphV2FreshCutoverTest, RebuildRejectsOrphanedV2AdjacencyWithoutPublishing) {
    activate();
    ASSERT_TRUE(graph_->addEdge(edge("valid:1", "from:a", "to:b")).ok);
    ASSERT_TRUE(graph_->rebuildTopology().ok);
    ASSERT_TRUE(rawPut(graphKey(GraphKeyFamily::index, GraphKeyKind::out,
                                {"orphan:a", "missing:edge"}),
                       std::vector<std::uint8_t>{'t', 'o'}));
    EXPECT_FALSE(graph_->rebuildTopology().ok);
    auto [status, neighbors] = graph_->outNeighbors("from:a");
    EXPECT_TRUE(status.ok);
    EXPECT_EQ(neighbors, (std::vector<std::string>{"to:b"}));
}

TEST_F(GraphV2FreshCutoverTest, RejectsWritesAfterOwnershipMarkerChanges) {
    themis::PropertyGraphManager propertyBeforeMarkerLoss(*db_);
    activate();
    const std::vector<std::uint8_t> replacement{'x'};
    EXPECT_FALSE(db_->put("themis:graph-storage-mode", replacement));
    EXPECT_FALSE(db_->del("themis:graph-storage-mode"));
    auto protectedMarker = db_->getWithStatus("themis:graph-storage-mode");
    ASSERT_TRUE(protectedMarker);
    ASSERT_TRUE(protectedMarker.value());
    const auto deleteMarker = db_->getRawDB()->Delete(
        rocksdb::WriteOptions{}, "themis:graph-storage-mode");
    ASSERT_TRUE(deleteMarker.ok());
    EXPECT_FALSE(graph_->addEdge(edge("owner:lost", "from:a", "to:b")).ok);
    BaseEntity node("property-after-marker-loss");
    node.setField("id", "property-after-marker-loss");
    EXPECT_FALSE(propertyBeforeMarkerLoss.addNode(node, "default").ok);
}

} // namespace
