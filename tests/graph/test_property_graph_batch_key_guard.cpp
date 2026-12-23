#include "index/property_graph.h"
#include "storage/base_entity.h"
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

class PropertyGraphBatchKeyGuardTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic_uint64_t sequence{0};
        for (unsigned attempt = 0; attempt < 128; ++attempt) {
            const auto candidate = std::filesystem::temp_directory_path() /
                ("themis_property_batch_guard_" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                 "_" + std::to_string(sequence.fetch_add(1)));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                path_ = candidate.string();
                break;
            }
            ASSERT_TRUE(!error || error == std::errc::file_exists) << error.message();
        }
        ASSERT_FALSE(path_.empty());
        themis::RocksDBWrapper::Config config;
        config.db_path = path_;
        config.enable_blobdb = false;
        db_ = std::make_unique<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());
        graph_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    }

    void TearDown() override {
        graph_.reset();
        if (db_) db_->close();
        db_.reset();
        std::error_code error;
        if (!path_.empty()) std::filesystem::remove_all(path_, error);
    }

    static themis::BaseEntity node(const std::string& id, const std::string& labels) {
        themis::BaseEntity result(id);
        result.setField("id", id);
        result.setField("_labels", labels);
        return result;
    }

    static themis::BaseEntity edge(const std::string& id, const std::string& from,
                                   const std::string& to, const std::string& type = "") {
        themis::BaseEntity result(id);
        result.setField("id", id);
        result.setField("_from", from);
        result.setField("_to", to);
        if (!type.empty()) result.setField("_type", type);
        return result;
    }

    bool rawPut(const std::string& key, const std::vector<uint8_t>& value) {
        return db_->getRawDB()->Put(
            rocksdb::WriteOptions{}, key,
            rocksdb::Slice(reinterpret_cast<const char*>(value.data()), value.size())).ok();
    }

    bool rawPut(const std::string& key, std::string_view value) {
        return db_->getRawDB()->Put(
            rocksdb::WriteOptions{}, key,
            rocksdb::Slice(value.data(), value.size())).ok();
    }

    bool rawDelete(const std::string& key) {
        return db_->getRawDB()->Delete(rocksdb::WriteOptions{}, key).ok();
    }

    bool seedRawEdge(const themis::BaseEntity& value, const std::string& graphId) {
        const auto id = value.getFieldAsString("id");
        const auto from = value.getFieldAsString("_from");
        const auto to = value.getFieldAsString("_to");
        if (!id || !from || !to) return false;

        const std::vector<uint8_t> outValue(to->begin(), to->end());
        const std::vector<uint8_t> inValue(from->begin(), from->end());
        if (!rawPut("edge:" + graphId + ":" + *id, value.serialize()) ||
            !rawPut("graph:out:" + graphId + ":" + *from + ":" + *id, outValue) ||
            !rawPut("graph:in:" + graphId + ":" + *to + ":" + *id, inValue)) {
            return false;
        }
        if (const auto type = value.getFieldAsString("_type"); type) {
            return rawPut("type:" + graphId + ":" + *type + ":" + *id,
                          std::vector<uint8_t>{});
        }
        return true;
    }

    std::string path_;
    std::unique_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::PropertyGraphManager> graph_;
};

TEST_F(PropertyGraphBatchKeyGuardTest, DuplicateEdgeRollsBackAndPreservesExistingRecords) {
    ASSERT_TRUE(graph_->addEdge(edge("link", "root", "target"), "g").ok);
    const auto original = db_->get("edge:g:link").value();
    ASSERT_TRUE(original);
    const auto status = graph_->addEdgesBatch({
        edge("link", "other", "first"),
        edge("link", "another", "second")
    }, "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("duplicate edge key"), std::string::npos);
    EXPECT_EQ(db_->get("edge:g:link").value(), original);
    EXPECT_TRUE(db_->get("graph:out:g:root:link").value());
    EXPECT_TRUE(db_->get("graph:in:g:target:link").value());
    EXPECT_FALSE(db_->get("graph:out:g:other:link").value());
    EXPECT_FALSE(db_->get("graph:in:g:first:link").value());
    graph_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());
    graph_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    EXPECT_EQ(db_->get("edge:g:link").value(), original);
    EXPECT_TRUE(db_->get("graph:out:g:root:link").value());
    EXPECT_TRUE(db_->get("graph:in:g:target:link").value());
    EXPECT_FALSE(db_->get("graph:out:g:other:link").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, RejectsSingleEdgeWithAmbiguousComponentsBeforeWrites) {
    struct Case {
        themis::BaseEntity edge;
        std::string graphId;
    };
    const std::vector<Case> cases{
        {edge("edge:id", "root", "target", "T"), "g"},
        {edge("from", "root:other", "target", "T"), "g"},
        {edge("to", "root", "target:other", "T"), "g"},
        {edge("type", "root", "target", "T:other"), "g"},
        {edge("graph", "root", "target", "T"), "g:other"},
        {edge("", "root", "target", "T"), "g"},
        {edge("empty-from", "", "target", "T"), "g"},
        {edge("empty-to", "root", "", "T"), "g"}
    };
    for (size_t i = 0; i < cases.size(); ++i) {
        const auto& test = cases[i];
        const auto id = test.edge.getFieldAsString("id").value_or("");
        const auto from = test.edge.getFieldAsString("_from").value_or("");
        const auto to = test.edge.getFieldAsString("_to").value_or("");
        SCOPED_TRACE(std::to_string(i));
        const auto status = graph_->addEdge(test.edge, test.graphId);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("ambiguous"), std::string::npos);
        EXPECT_FALSE(db_->get("edge:" + test.graphId + ":" + id).value());
        EXPECT_FALSE(db_->get("graph:out:" + test.graphId + ":" + from + ":" + id).value());
        EXPECT_FALSE(db_->get("graph:in:" + test.graphId + ":" + to + ":" + id).value());
        EXPECT_FALSE(db_->get("type:" + test.graphId + ":T:" + id).value());
    }
}

TEST_F(PropertyGraphBatchKeyGuardTest, RejectsAmbiguousLaterBatchEdgeWithoutCommittingEarlierWrites) {
    const auto status = graph_->addEdgesBatch({
        edge("good", "root", "target", "T"),
        edge("bad", "root:other", "target", "T")
    }, "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("ambiguous"), std::string::npos);
    EXPECT_FALSE(db_->get("edge:g:good").value());
    EXPECT_FALSE(db_->get("graph:out:g:root:good").value());
    EXPECT_FALSE(db_->get("edge:g:bad").value());
    EXPECT_FALSE(db_->get("graph:out:g:root:other:bad").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, DeleteEdgeRejectsAmbiguousStoredEndpointsWithoutDeleting) {
    ASSERT_TRUE(seedRawEdge(edge("bad", "root:other", "target", "T"), "g"));

    const auto status = graph_->deleteEdge("bad", "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("ambiguous"), std::string::npos);
    EXPECT_TRUE(db_->get("edge:g:bad").value());
    EXPECT_TRUE(db_->get("graph:out:g:root:other:bad").value());
    EXPECT_TRUE(db_->get("graph:in:g:target:bad").value());
    EXPECT_TRUE(db_->get("type:g:T:bad").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, DeleteEdgeRejectsMismatchedStoredIdentityWithoutDeleting) {
    auto malformed = edge("other", "root", "target", "T");
    ASSERT_TRUE(rawPut("edge:g:bad", malformed.serialize()));
    ASSERT_TRUE(rawPut("graph:out:g:root:bad", std::string_view("target")));
    ASSERT_TRUE(rawPut("graph:in:g:target:bad", std::string_view("root")));
    ASSERT_TRUE(rawPut("type:g:T:bad", std::vector<uint8_t>{}));

    const auto status = graph_->deleteEdge("bad", "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("identity"), std::string::npos);
    EXPECT_TRUE(db_->get("edge:g:bad").value());
    EXPECT_TRUE(db_->get("graph:out:g:root:bad").value());
    EXPECT_TRUE(db_->get("graph:in:g:target:bad").value());
    EXPECT_TRUE(db_->get("type:g:T:bad").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, DeleteNodeRejectsAmbiguousCallerComponentsWithoutDeleting) {
    ASSERT_TRUE(rawPut("node:g:other:root", node("root", "L").serialize()));
    ASSERT_TRUE(rawPut("label:g:other:L:root", std::vector<uint8_t>{}));

    const auto status = graph_->deleteNode("root", "g:other");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("ambiguous"), std::string::npos);
    EXPECT_TRUE(db_->get("node:g:other:root").value());
    EXPECT_TRUE(db_->get("label:g:other:L:root").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, DuplicateNodeAndLabelAliasRollBack) {
    ASSERT_TRUE(graph_->addNode(node("c", "Original"), "g").ok);
    const auto original = db_->get("node:g:c").value();
    ASSERT_TRUE(original);
    auto status = graph_->addNodesBatch({
        node("c", "Changed"), node("c", "Other")
    }, "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("duplicate node key"), std::string::npos);
    EXPECT_EQ(db_->get("node:g:c").value(), original);
    EXPECT_TRUE(db_->get("label:g:Original:c").value());
    EXPECT_FALSE(db_->get("label:g:Changed:c").value());

    status = graph_->addNodesBatch({node("c", "a:b"), node("b:c", "a")}, "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("colliding label key"), std::string::npos);
    EXPECT_EQ(db_->get("node:g:c").value(), original);
    EXPECT_FALSE(db_->get("node:g:b:c").value());
    EXPECT_FALSE(db_->get("label:g:a:b:c").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, InvalidLaterRecordDoesNotCommitEarlierWrites) {
    themis::BaseEntity invalid("bad");
    invalid.setField("id", std::string("bad"));
    EXPECT_FALSE(graph_->addEdgesBatch({edge("good", "root", "target"), invalid}, "g").ok);
    EXPECT_FALSE(db_->get("edge:g:good").value());
    EXPECT_FALSE(db_->get("graph:out:g:root:good").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsAmbiguousAdjacencyWithoutDeletingAnyRecords) {
    for (const bool incoming : {false, true}) {
        const std::string graphId = incoming ? "incoming" : "outgoing";
        SCOPED_TRACE(graphId);
        ASSERT_TRUE(graph_->addNode(node("root", "L"), graphId).ok);
        ASSERT_TRUE(graph_->addEdge(edge("a", "root", "other", "T"), graphId).ok);
        ASSERT_TRUE(seedRawEdge(
            incoming ? edge("x:y", "other", "root", "T")
                     : edge("x:y", "root", "other", "T"), graphId));
        ASSERT_TRUE(graph_->addEdge(edge("y", "unrelated", "elsewhere", "T"), graphId).ok);
        const std::vector<std::string> keys{
            "node:" + graphId + ":root", "label:" + graphId + ":L:root",
            "edge:" + graphId + ":a", "edge:" + graphId + ":x:y",
            "edge:" + graphId + ":y", "graph:out:" + graphId + ":root:a",
            "graph:in:" + graphId + ":other:a",
            "graph:out:" + graphId + ":unrelated:y",
            "graph:in:" + graphId + ":elsewhere:y",
            "type:" + graphId + ":T:y",
            incoming ? "graph:in:" + graphId + ":root:x:y"
                     : "graph:out:" + graphId + ":root:x:y"
        };
        std::vector<std::vector<uint8_t>> before;
        for (const auto& key : keys) {
            const auto value = db_->get(key).value();
            ASSERT_TRUE(value) << key;
            before.push_back(*value);
        }
        const auto status = graph_->deleteNode("root", graphId);
        EXPECT_FALSE(status.ok);
        EXPECT_NE(status.message.find("ambiguous"), std::string::npos);
        for (size_t i = 0; i < keys.size(); ++i) {
            EXPECT_EQ(db_->get(keys[i]).value(), before[i]) << keys[i];
        }
    }
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsEmptyAdjacencySuffix) {
    for (const std::string direction : {"out", "in"}) {
        SCOPED_TRACE(direction);
        ASSERT_TRUE(graph_->addNode(node("root", "L"), direction).ok);
        const auto key = "graph:" + direction + ":" + direction + ":root:";
        ASSERT_TRUE(rawPut(key, std::vector<uint8_t>{}));
        EXPECT_FALSE(graph_->deleteNode("root", direction).ok);
        EXPECT_TRUE(db_->get("node:" + direction + ":root").value());
        EXPECT_TRUE(db_->get("label:" + direction + ":L:root").value());
        EXPECT_TRUE(db_->get(key).value());
    }
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsAnotherNodesPrefixAlias) {
    ASSERT_TRUE(graph_->addNode(node("root", "L"), "g").ok);
    ASSERT_TRUE(seedRawEdge(edge("link", "root:other", "target", "T"), "g"));
    const auto status = graph_->deleteNode("root", "g");
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(db_->get("node:g:root").value());
    EXPECT_TRUE(db_->get("edge:g:link").value());
    EXPECT_TRUE(db_->get("graph:out:g:root:other:link").value());
    EXPECT_TRUE(db_->get("graph:in:g:target:link").value());
    EXPECT_TRUE(db_->get("type:g:T:link").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsAdjacencyToUnrelatedEdge) {
    for (const std::string direction : {"out", "in"}) {
        SCOPED_TRACE(direction);
        ASSERT_TRUE(graph_->addNode(node("root", "L"), direction).ok);
        ASSERT_TRUE(graph_->addEdge(edge("victim", "other", "target", "T"), direction).ok);
        const std::string alias = "graph:" + direction + ":" + direction + ":root:victim";
        ASSERT_TRUE(rawPut(alias, std::string_view("target")));
        const auto edgeKey = "edge:" + direction + ":victim";
        const auto original = db_->get(edgeKey).value();
        ASSERT_TRUE(original);

        const auto status = graph_->deleteNode("root", direction);
        EXPECT_FALSE(status.ok);
        EXPECT_EQ(db_->get(edgeKey).value(), original);
        EXPECT_TRUE(db_->get(alias).value());
        EXPECT_TRUE(db_->get("node:" + direction + ":root").value());
        EXPECT_TRUE(db_->get("graph:out:" + direction + ":other:victim").value());
        EXPECT_TRUE(db_->get("graph:in:" + direction + ":target:victim").value());
        EXPECT_TRUE(db_->get("type:" + direction + ":T:victim").value());
    }
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsDamagedReciprocalAdjacencyAtomically) {
    for (const bool missing : {false, true}) {
        const std::string graphId = missing ? "missing" : "mismatch";
        SCOPED_TRACE(graphId);
        ASSERT_TRUE(graph_->addNode(node("root", "L"), graphId).ok);
        ASSERT_TRUE(graph_->addEdge(edge("good", "root", "first", "T"), graphId).ok);
        ASSERT_TRUE(graph_->addEdge(edge("bad", "root", "second", "T"), graphId).ok);
        const auto reciprocal = "graph:in:" + graphId + ":second:bad";
        if (missing) ASSERT_TRUE(rawDelete(reciprocal));
        else ASSERT_TRUE(rawPut(reciprocal, std::string_view("wrong")));

        EXPECT_FALSE(graph_->deleteNode("root", graphId).ok);
        EXPECT_TRUE(db_->get("node:" + graphId + ":root").value());
        EXPECT_TRUE(db_->get("edge:" + graphId + ":good").value());
        EXPECT_TRUE(db_->get("edge:" + graphId + ":bad").value());
        EXPECT_TRUE(db_->get("graph:out:" + graphId + ":root:good").value());
        EXPECT_TRUE(db_->get("graph:in:" + graphId + ":first:good").value());
        EXPECT_TRUE(db_->get("graph:out:" + graphId + ":root:bad").value());
    }
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsOrphanAdjacency) {
    ASSERT_TRUE(graph_->addNode(node("root", "L"), "g").ok);
    ASSERT_TRUE(rawPut("graph:out:g:root:orphan", std::string_view("target")));
    EXPECT_FALSE(graph_->deleteNode("root", "g").ok);
    EXPECT_TRUE(db_->get("node:g:root").value());
    EXPECT_TRUE(db_->get("graph:out:g:root:orphan").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeRejectsIncorrectIdentityOrAdjacencyValue) {
    for (const std::string defect : {"node", "edge", "adjacency"}) {
        SCOPED_TRACE(defect);
        ASSERT_TRUE(graph_->addNode(node("root", "L"), defect).ok);
        ASSERT_TRUE(graph_->addEdge(edge("link", "root", "target", "T"), defect).ok);
        if (defect == "node") {
            ASSERT_TRUE(rawPut("node:" + defect + ":root", node("wrong", "L").serialize()));
        } else if (defect == "edge") {
            ASSERT_TRUE(rawPut("edge:" + defect + ":link", edge("wrong", "root", "target", "T").serialize()));
        } else {
            ASSERT_TRUE(rawPut("graph:out:" + defect + ":root:link", std::string_view("wrong")));
        }
        EXPECT_FALSE(graph_->deleteNode("root", defect).ok);
        EXPECT_TRUE(db_->get("node:" + defect + ":root").value());
        EXPECT_TRUE(db_->get("edge:" + defect + ":link").value());
        EXPECT_TRUE(db_->get("graph:out:" + defect + ":root:link").value());
        EXPECT_TRUE(db_->get("graph:in:" + defect + ":target:link").value());
    }
}

TEST_F(PropertyGraphBatchKeyGuardTest, NodeCascadeDeletesUnambiguousEdgesInBothDirections) {
    ASSERT_TRUE(graph_->addNode(node("root", "L"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("out", "root", "other", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("in", "other", "root", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("loop", "root", "root", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("keep", "other", "elsewhere", "T"), "g").ok);
    const auto status = graph_->deleteNode("root", "g");
    ASSERT_TRUE(status.ok) << status.message;
    for (const auto& key : {"node:g:root", "label:g:L:root", "edge:g:out", "edge:g:in", "edge:g:loop",
                            "graph:out:g:root:out", "graph:in:g:other:out",
                            "graph:out:g:other:in", "graph:in:g:root:in",
                            "graph:out:g:root:loop", "graph:in:g:root:loop",
                            "type:g:T:out", "type:g:T:in", "type:g:T:loop"}) {
        EXPECT_FALSE(db_->get(key).value()) << key;
    }
    EXPECT_TRUE(db_->get("edge:g:keep").value());
    EXPECT_TRUE(db_->get("graph:out:g:other:keep").value());
    EXPECT_TRUE(db_->get("graph:in:g:elsewhere:keep").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, ValidBatchesSurviveRestartAndUseExistingReaders) {
    ASSERT_TRUE(graph_->addNodesBatch({
        node("root", "[\"L\",\"L\"]"), node("target", "L")
    }, "g").ok);
    ASSERT_TRUE(graph_->addEdgesBatch({edge("link", "root", "target", "T")}, "g").ok);
    graph_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());
    graph_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    EXPECT_TRUE(graph_->getNode("root", "g").first.ok);
    EXPECT_TRUE(graph_->getEdge("link", "g").first.ok);
    const auto [outStatus, outgoing] = graph_->getOutgoingEdges("root", "g");
    ASSERT_TRUE(outStatus.ok) << outStatus.message;
    ASSERT_EQ(outgoing.size(), 1u);
    const auto [bfsStatus, nodes] = graph_->traverseBFS("root", "g", 1);
    ASSERT_TRUE(bfsStatus.ok) << bfsStatus.message;
    ASSERT_EQ(nodes.size(), 2u);
    EXPECT_EQ(nodes[1], "target");
    ASSERT_TRUE(graph_->deleteEdge("link", "g").ok);
    EXPECT_FALSE(db_->get("edge:g:link").value());
    EXPECT_FALSE(db_->get("graph:out:g:root:link").value());
    EXPECT_FALSE(db_->get("graph:in:g:target:link").value());
    EXPECT_FALSE(db_->get("type:g:T:link").value());
}

TEST_F(PropertyGraphBatchKeyGuardTest, ParallelDisjointBatchesRemainReadable) {
    std::atomic_uint failures{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&, i] {
            const auto suffix = std::to_string(i);
            if (!graph_->addEdgesBatch({edge("id" + suffix, "from" + suffix,
                                            "to" + suffix)}, "g").ok) {
                ++failures;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    EXPECT_EQ(failures.load(), 0u);
    for (int i = 0; i < 4; ++i) {
        const auto suffix = std::to_string(i);
        EXPECT_TRUE(graph_->getEdge("id" + suffix, "g").first.ok);
        EXPECT_TRUE(db_->get("graph:out:g:from" + suffix + ":id" + suffix).value());
        EXPECT_TRUE(db_->get("graph:in:g:to" + suffix + ":id" + suffix).value());
    }
}

} // namespace
