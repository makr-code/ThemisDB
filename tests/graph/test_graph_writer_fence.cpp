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
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#else
#include <windows.h>
#endif

#ifndef THEMIS_ROCKSDB_LOCK_PROBE
#error "THEMIS_ROCKSDB_LOCK_PROBE must name the process-lock probe executable"
#endif

namespace {

int runLockProbe(const std::string& executable, const std::string& path) {
#if defined(_WIN32)
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    std::string command = "\"" + executable + "\" \"" + path + "\"";
    if (!CreateProcessA(executable.c_str(), command.data(), nullptr, nullptr,
                        FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process)) {
        return -1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(exit_code);
#else
    const std::string command = "\"" + executable + "\" \"" + path + "\"";
    const int status = std::system(command.c_str());
    if (status == -1 || !WIFEXITED(status)) return -1;
    return WEXITSTATUS(status);
#endif
}

class GraphWriterFenceTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic_uint64_t sequence{0};
        for (unsigned attempt = 0; attempt < 128; ++attempt) {
            const auto candidate = std::filesystem::temp_directory_path() /
                ("themis_graph_writer_fence_" +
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
        property_a_ = std::make_unique<themis::PropertyGraphManager>(*db_);
        property_b_ = std::make_unique<themis::PropertyGraphManager>(*db_);
        graph_ = std::make_unique<themis::GraphIndexManager>(*db_);
    }

    void TearDown() override {
        graph_.reset();
        property_b_.reset();
        property_a_.reset();
        if (db_) db_->close();
        db_.reset();
        std::error_code error;
        if (!path_.empty()) std::filesystem::remove_all(path_, error);
    }

    static themis::BaseEntity node(const std::string& id) {
        themis::BaseEntity value(id);
        value.setField("id", id);
        value.setField("_labels", std::string("test"));
        return value;
    }

    static themis::BaseEntity propertyEdge(const std::string& id,
                                          const std::string& from,
                                          const std::string& to) {
        themis::BaseEntity value(id);
        value.setField("id", id);
        value.setField("_from", from);
        value.setField("_to", to);
        return value;
    }

    static themis::BaseEntity indexEdge(const std::string& id,
                                        const std::string& from,
                                        const std::string& to) {
        themis::BaseEntity value(id);
        value.setField("id", id);
        value.setField("_from", from);
        value.setField("_to", to);
        return value;
    }

    std::string path_;
    std::unique_ptr<themis::RocksDBWrapper> db_;
    std::unique_ptr<themis::PropertyGraphManager> property_a_;
    std::unique_ptr<themis::PropertyGraphManager> property_b_;
    std::unique_ptr<themis::GraphIndexManager> graph_;
};

TEST_F(GraphWriterFenceTest, ConcurrentManagersKeepPropertyEdgeRecordAndAdjacencyAtomic) {
    constexpr int kRounds = 24;
    for (int round = 0; round < kRounds; ++round) {
        const auto suffix = std::to_string(round);
        const auto graph_id = "g" + suffix;
        const auto edge_id = "e" + suffix;
        ASSERT_TRUE(property_a_->addNode(node("root"), graph_id).ok);

        std::atomic_bool start{false};
        std::thread writer([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            EXPECT_TRUE(property_a_->addEdge(
                propertyEdge(edge_id, "root", "target"), graph_id).ok);
        });
        std::thread deleter([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            EXPECT_TRUE(property_b_->deleteNode("root", graph_id).ok);
        });
        start.store(true, std::memory_order_release);
        writer.join();
        deleter.join();

        const auto edge = db_->get("edge:" + graph_id + ":" + edge_id);
        const auto out = db_->get("graph:out:" + graph_id + ":root:" + edge_id);
        const auto in = db_->get("graph:in:" + graph_id + ":target:" + edge_id);
        ASSERT_TRUE(edge);
        ASSERT_TRUE(out);
        ASSERT_TRUE(in);
        EXPECT_EQ(edge.value().has_value(), out.value().has_value());
        EXPECT_EQ(edge.value().has_value(), in.value().has_value());
        if (edge.value()) {
            EXPECT_EQ(std::string(
                out.value()->begin(), out.value()->end()), "target");
            EXPECT_EQ(std::string(
                in.value()->begin(), in.value()->end()), "root");
        }
    }
}

TEST_F(GraphWriterFenceTest, GenericWrapperBatchAndTransactionWritesRejectGraphPrefixes) {
    const std::vector<std::pair<std::string, std::vector<uint8_t>>> graph_keys{
        {"edge:g:e", {1}}, {"node:g:n", {2}}, {"label:g:l:n", {3}},
        {"type:g:t:e", {4}}, {"graph:out:g:n:e", {5}},
    };
    for (const auto& [key, value] : graph_keys) {
        EXPECT_FALSE(db_->put(key, value)) << key;
        EXPECT_FALSE(db_->del(key)) << key;
    }

    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    batch->put("edge:g:from-batch", std::vector<uint8_t>{6});
    EXPECT_FALSE(batch->commit());

    auto indexed_batch = db_->createWriteBatchWithIndex();
    ASSERT_TRUE(indexed_batch);
    indexed_batch->put("graph:in:g:n:e", std::vector<uint8_t>{7});
    EXPECT_FALSE(indexed_batch->commit());

    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    EXPECT_FALSE(txn->put("edge:g:from-transaction", std::vector<uint8_t>{8}));
    ASSERT_TRUE(txn->put("sentinel:graph-transaction", std::vector<uint8_t>{9}));
    EXPECT_TRUE(txn->commit());

    for (const auto& [key, unused] : graph_keys) {
        (void)unused;
        const auto read = db_->get(key);
        ASSERT_TRUE(read) << key << ": " << read.error().message();
        EXPECT_FALSE(read.value()) << key;
    }
    const auto batch_read = db_->get("edge:g:from-batch");
    const auto indexed_read = db_->get("graph:in:g:n:e");
    const auto transaction_read = db_->get("edge:g:from-transaction");
    ASSERT_TRUE(batch_read);
    ASSERT_TRUE(indexed_read);
    ASSERT_TRUE(transaction_read);
    EXPECT_FALSE(batch_read.value());
    EXPECT_FALSE(indexed_read.value());
    EXPECT_FALSE(transaction_read.value());
}

TEST_F(GraphWriterFenceTest, RawGraphBatchFailsWhileManagerTransactionIsOwned) {
    auto batch = db_->createWriteBatch();
    ASSERT_TRUE(batch);
    batch->put("sentinel:batch", std::vector<uint8_t>{1});
    const auto batch_status = graph_->addEdge(indexEdge("batch-edge", "from", "to"), *batch);
    EXPECT_FALSE(batch_status.ok);
    EXPECT_NE(batch_status.message.find("caller-owned graph batches"), std::string::npos);
    ASSERT_TRUE(batch->commit());
    const auto sentinel_batch = db_->get("sentinel:batch");
    const auto rejected_batch = db_->get("edge:batch-edge");
    ASSERT_TRUE(sentinel_batch);
    ASSERT_TRUE(rejected_batch);
    EXPECT_TRUE(sentinel_batch.value());
    EXPECT_FALSE(rejected_batch.value());

    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn && txn->isActive());
    ASSERT_TRUE(txn->put("sentinel:transaction", std::vector<uint8_t>{2}));
    const auto txn_status = graph_->addEdge(indexEdge("txn-edge", "from", "to"), *txn);
    EXPECT_TRUE(txn_status.ok) << txn_status.message;
    ASSERT_TRUE(txn->commit());
    const auto sentinel_transaction = db_->get("sentinel:transaction");
    const auto rejected_transaction = db_->get("edge:txn-edge");
    ASSERT_TRUE(sentinel_transaction);
    ASSERT_TRUE(rejected_transaction);
    EXPECT_TRUE(sentinel_transaction.value());
    EXPECT_TRUE(rejected_transaction.value());
}

TEST_F(GraphWriterFenceTest, TransactionDbOpenExcludesAnotherProcessOnTheSamePath) {
    const int result = runLockProbe(THEMIS_ROCKSDB_LOCK_PROBE, path_);
    EXPECT_EQ(result, 0) << "child must verify a database LOCK conflict";
}

TEST_F(GraphWriterFenceTest, LockProbeRejectsNonLockOpenFailure) {
    const auto file_path = std::filesystem::path(path_) / "not-a-database";
    {
        std::ofstream output(file_path, std::ios::binary);
        output << "sentinel";
        ASSERT_TRUE(output.good());
    }
    EXPECT_EQ(runLockProbe(THEMIS_ROCKSDB_LOCK_PROBE, file_path.string()), 2);
    std::ifstream input(file_path, std::ios::binary);
    std::string contents;
    input >> contents;
    EXPECT_EQ(contents, "sentinel");
}

// This explicit negative acceptance check records the remaining public raw
// handle escape. It must not be interpreted as proof that raw writes are fenced.
TEST_F(GraphWriterFenceTest, KnownLimitationRawMutableHandleCanWriteGraphPrefix) {
    ASSERT_NE(db_->getRawDB(), nullptr);
    const auto status = db_->getRawDB()->Put(
        rocksdb::WriteOptions{}, "edge:raw:escape", rocksdb::Slice("value"));
    ASSERT_TRUE(status.ok()) << status.ToString();
    const auto escaped = db_->get("edge:raw:escape");
    ASSERT_TRUE(escaped);
    EXPECT_TRUE(escaped.value());
}

TEST_F(GraphWriterFenceTest, NodePropertiesDistinguishesMissingUnavailableAndDecodeFailure) {
    using Status = themis::GraphIndexManager::NodePropertiesStatus;
    EXPECT_EQ(graph_->getNodeProperties("missing").status, Status::NotFound);
    EXPECT_EQ(graph_->getNodeProperties("bad:id").status, Status::InvalidInput);

    // Inject persisted bytes directly: normal graph writers reject raw node writes.
    auto* raw = db_->getRawDB();
    ASSERT_NE(raw, nullptr);
    const auto key = themis::KeySchema::makeGraphNodeKey("vertex");
    ASSERT_TRUE(raw->Put(rocksdb::WriteOptions{}, key, R"({"name":"Ada"})").ok());
    auto found = graph_->getNodeProperties("vertex");
    ASSERT_EQ(found.status, Status::Found);
    EXPECT_EQ(found.properties.getFieldAsString("name"), "Ada");

    ASSERT_TRUE(raw->Put(rocksdb::WriteOptions{}, key, "").ok());
    EXPECT_EQ(graph_->getNodeProperties("vertex").status, Status::Found);
    ASSERT_TRUE(raw->Put(rocksdb::WriteOptions{}, key, R"({"broken":)").ok());
    EXPECT_EQ(graph_->getNodeProperties("vertex").status, Status::DeserializationError);

    db_->close();
    EXPECT_EQ(graph_->getNodeProperties("missing").status, Status::DatabaseUnavailable);
    EXPECT_EQ(graph_->getNodeProperties("vertex").status, Status::DatabaseUnavailable);
}

} // namespace
