#include "index/property_graph.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <rocksdb/db.h>
#include <rocksdb/write_batch.h>
#include <rocksdb/utilities/transaction_db.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

class PropertyGraphQueryKeySuffixTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic_uint64_t sequence{0};
        const char* configured = std::getenv("THEMIS_GRAPH_TEST_DIR");
        const auto parent = configured && *configured
            ? std::filesystem::path(configured)
            : std::filesystem::temp_directory_path();
        path_ = (parent /
            ("themis_property_query_suffix_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "_" + std::to_string(sequence.fetch_add(1)))).string();
        std::error_code error;
        ASSERT_TRUE(std::filesystem::create_directory(path_, error))
            << "test directory must be newly created: " << path_ << " " << error.message();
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
        // The freshly created test directory is intentionally retained.
    }

    static themis::BaseEntity edge(const std::string& id, const std::string& from,
                                   const std::string& to, const std::string& type) {
        themis::BaseEntity result(id);
        result.setField("id", id);
        result.setField("_from", from);
        result.setField("_to", to);
        result.setField("_type", type);
        return result;
    }

    bool rawPut(const std::string& key, const std::vector<uint8_t>& value) {
        return db_->getRawDB()->Put(
            rocksdb::WriteOptions{}, key,
            rocksdb::Slice(reinterpret_cast<const char*>(value.data()), value.size())).ok();
    }

    std::string path_;
    std::unique_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::PropertyGraphManager> graph_;
};

TEST_F(PropertyGraphQueryKeySuffixTest, TypeQueryUsesCompleteColonBearingEdgeId) {
    ASSERT_TRUE(graph_->addEdge(edge("part:link", "root", "target", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("link", "other", "elsewhere", "T"), "g").ok);
    const auto [status, edges] = graph_->getEdgesByType("T", "g");
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(edges.size(), 2u);
    EXPECT_EQ(edges[0].edgeId, "link");
    EXPECT_EQ(edges[1].edgeId, "part:link");
    EXPECT_EQ(edges[1].fromPk, "root");
    EXPECT_EQ(edges[1].toPk, "target");
    graph_.reset();
    db_->close();
    ASSERT_TRUE(db_->open());
    graph_ = std::make_unique<themis::PropertyGraphManager>(*db_);
    const auto [reopenStatus, reopened] = graph_->getEdgesByType("T", "g");
    ASSERT_TRUE(reopenStatus.ok) << reopenStatus.message;
    ASSERT_EQ(reopened.size(), 2u);
    EXPECT_EQ(reopened[1].edgeId, "part:link");
}

TEST_F(PropertyGraphQueryKeySuffixTest, TypeQueryFiltersPrefixAliasesAndMismatchedDocuments) {
    ASSERT_TRUE(graph_->addEdge(edge("link", "root", "target", "T:other"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("other:link", "a", "b", "different"), "g").ok);
    const auto [status, edges] = graph_->getEdgesByType("T", "g");
    ASSERT_TRUE(status.ok) << status.message;
    EXPECT_TRUE(edges.empty());
    const auto [exactStatus, exact] = graph_->getEdgesByType("T:other", "g");
    ASSERT_TRUE(exactStatus.ok) << exactStatus.message;
    ASSERT_EQ(exact.size(), 1u);
    EXPECT_EQ(exact[0].edgeId, "link");
}

TEST_F(PropertyGraphQueryKeySuffixTest, TypedOutgoingUsesFullIdAndChecksEndpoints) {
    ASSERT_TRUE(graph_->addEdge(edge("part:link", "root", "target", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("link", "root:other", "wrong", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("other:link", "elsewhere", "wrong", "T"), "g").ok);
    const auto [status, edges] = graph_->getTypedOutEdges("root", "T", "g");
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(edges.size(), 1u);
    EXPECT_EQ(edges[0].edgeId, "part:link");
    EXPECT_EQ(edges[0].fromPk, "root");
    EXPECT_EQ(edges[0].toPk, "target");
    const auto [exactStatus, exact] = graph_->getTypedOutEdges("root:other", "T", "g");
    ASSERT_TRUE(exactStatus.ok) << exactStatus.message;
    ASSERT_EQ(exact.size(), 1u);
    EXPECT_EQ(exact[0].edgeId, "link");
}

TEST_F(PropertyGraphQueryKeySuffixTest, TypedOutgoingReportsStaleAdjacencyWithoutPartialResults) {
    ASSERT_TRUE(graph_->addEdge(edge("a-good", "root", "target", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("z-bad", "root", "target", "T"), "g").ok);
    ASSERT_TRUE(rawPut("graph:out:g:root:z-bad", std::vector<uint8_t>{'b', 'a', 'd'}));
    const auto [status, edges] = graph_->getTypedOutEdges("root", "T", "g");
    EXPECT_FALSE(status.ok);
    EXPECT_NE(status.message.find("inconsistent outgoing adjacency"), std::string::npos);
    EXPECT_TRUE(edges.empty());
    EXPECT_TRUE(db_->get("edge:g:z-bad"));
    EXPECT_TRUE(db_->get("graph:out:g:root:z-bad"));
    const auto [otherStatus, other] = graph_->getTypedOutEdges("root", "different", "g");
    EXPECT_FALSE(otherStatus.ok);
    EXPECT_TRUE(other.empty());
}

TEST_F(PropertyGraphQueryKeySuffixTest, MatchingDocumentMissingEndpointReturnsErrorWithoutPartialResults) {
    ASSERT_TRUE(graph_->addEdge(edge("a-good", "root", "target", "T"), "g").ok);
    ASSERT_TRUE(graph_->addEdge(edge("z-bad", "root", "target", "T"), "g").ok);
    themis::BaseEntity incomplete("z-bad");
    incomplete.setField("id", "z-bad");
    incomplete.setField("_from", "root");
    incomplete.setField("_type", "T");
    ASSERT_TRUE(rawPut("edge:g:z-bad", incomplete.serialize()));
    const auto [typeStatus, byType] = graph_->getEdgesByType("T", "g");
    EXPECT_FALSE(typeStatus.ok);
    EXPECT_NE(typeStatus.message.find("missing endpoints"), std::string::npos);
    EXPECT_TRUE(byType.empty());
    const auto [outStatus, outgoing] = graph_->getTypedOutEdges("root", "T", "g");
    EXPECT_FALSE(outStatus.ok);
    EXPECT_NE(outStatus.message.find("inconsistent outgoing adjacency"), std::string::npos);
    EXPECT_TRUE(outgoing.empty());
}

TEST_F(PropertyGraphQueryKeySuffixTest, TypeQueryReportsMissingSourceOnMatchingDocument) {
    ASSERT_TRUE(graph_->addEdge(edge("link", "root", "target", "T"), "g").ok);
    themis::BaseEntity incomplete("link");
    incomplete.setField("id", "link");
    incomplete.setField("_to", "target");
    incomplete.setField("_type", "T");
    ASSERT_TRUE(rawPut("edge:g:link", incomplete.serialize()));
    const auto [status, edges] = graph_->getEdgesByType("T", "g");
    EXPECT_FALSE(status.ok);
    EXPECT_TRUE(edges.empty());
}

TEST_F(PropertyGraphQueryKeySuffixTest, AtomicConcurrentUpdatesDoNotCreateMixedSnapshotErrors) {
    ASSERT_TRUE(graph_->addEdge(edge("link", "root", "a", "T"), "g").ok);
    std::atomic_bool writeFailed{false};
    std::thread writer([&] {
        for (int i = 0; i < 100; ++i) {
            const std::string target = (i % 2 == 0) ? "a" : "b";
            rocksdb::WriteBatch batch;
            const auto serialized = edge("link", "root", target, "T").serialize();
            const std::vector<uint8_t> endpoint(target.begin(), target.end());
            batch.Put("edge:g:link", rocksdb::Slice(
                reinterpret_cast<const char*>(serialized.data()), serialized.size()));
            batch.Put("graph:out:g:root:link", rocksdb::Slice(
                reinterpret_cast<const char*>(endpoint.data()), endpoint.size()));
            if (!db_->getRawDB()->Write(rocksdb::WriteOptions{}, &batch).ok()) {
                writeFailed = true;
                return;
            }
        }
    });
    bool readFailed = false;
    for (int i = 0; i < 200; ++i) {
        const auto [status, edges] = graph_->getTypedOutEdges("root", "T", "g");
        if (!status.ok || edges.size() != 1 ||
            (edges[0].toPk != "a" && edges[0].toPk != "b")) {
            readFailed = true;
            break;
        }
    }
    writer.join();
    EXPECT_FALSE(writeFailed.load());
    EXPECT_FALSE(readFailed);
}

TEST_F(PropertyGraphQueryKeySuffixTest, QueriesFilterMismatchedStoredEdgeId) {
    ASSERT_TRUE(graph_->addEdge(edge("link", "root", "target", "T"), "g").ok);
    const auto mismatched = edge("different", "root", "target", "T").serialize();
    ASSERT_TRUE(rawPut("edge:g:link", mismatched));
    const auto [typeStatus, byType] = graph_->getEdgesByType("T", "g");
    const auto [outStatus, outgoing] = graph_->getTypedOutEdges("root", "T", "g");
    ASSERT_TRUE(typeStatus.ok) << typeStatus.message;
    ASSERT_TRUE(outStatus.ok) << outStatus.message;
    EXPECT_TRUE(byType.empty());
    EXPECT_TRUE(outgoing.empty());
}

} // namespace
