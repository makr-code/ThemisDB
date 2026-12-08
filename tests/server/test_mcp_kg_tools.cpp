/**
 * @file test_mcp_kg_tools.cpp
 * @brief Focused tests for MCP knowledge graph tool dispatch and errors.
 */

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <rocksdb/env.h>

#include "server/mcp_server.h"
#include "index/graph_index.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include <boost/asio/io_context.hpp>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using json = nlohmann::json;

class FailingSstReadFile final : public rocksdb::RandomAccessFileWrapper {
public:
    FailingSstReadFile(std::unique_ptr<rocksdb::RandomAccessFile> file,
                       std::atomic<bool>& fail_reads,
                       std::atomic<bool>& read_triggered)
        : rocksdb::RandomAccessFileWrapper(file.get()), file_(std::move(file)),
          fail_reads_(fail_reads), read_triggered_(read_triggered) {}

    rocksdb::Status Read(uint64_t offset, size_t length, rocksdb::Slice* result,
                         char* scratch) const override {
        if (fail_reads_.load(std::memory_order_relaxed)) {
            read_triggered_.store(true, std::memory_order_relaxed);
            return rocksdb::Status::IOError("injected SST read failure");
        }
        return rocksdb::RandomAccessFileWrapper::Read(offset, length, result, scratch);
    }

    rocksdb::Status MultiRead(rocksdb::ReadRequest* requests, size_t count) override {
        if (fail_reads_.load(std::memory_order_relaxed)) {
            read_triggered_.store(true, std::memory_order_relaxed);
            for (size_t i = 0; i < count; ++i) {
                requests[i].status = rocksdb::Status::IOError("injected SST read failure");
            }
            return rocksdb::Status::OK();
        }
        return rocksdb::RandomAccessFileWrapper::MultiRead(requests, count);
    }

private:
    std::unique_ptr<rocksdb::RandomAccessFile> file_;
    std::atomic<bool>& fail_reads_;
    std::atomic<bool>& read_triggered_;
};

class FailingSstReadEnv final : public rocksdb::EnvWrapper {
public:
    FailingSstReadEnv() : rocksdb::EnvWrapper(rocksdb::Env::Default()) {}

    rocksdb::Status NewRandomAccessFile(
        const std::string& filename,
        std::unique_ptr<rocksdb::RandomAccessFile>* result,
        const rocksdb::EnvOptions& options) override {
        const auto status =
            rocksdb::EnvWrapper::NewRandomAccessFile(filename, result, options);
        if (status.ok() && std::string_view(filename).ends_with(".sst")) {
            *result = std::make_unique<FailingSstReadFile>(
                std::move(*result), fail_reads_, read_triggered_);
        }
        return status;
    }

    void failSstReads(bool enabled) {
        fail_reads_.store(enabled, std::memory_order_relaxed);
    }

    [[nodiscard]] bool readFailureTriggered() const {
        return read_triggered_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> fail_reads_{false};
    std::atomic<bool> read_triggered_{false};
};

class McpKgToolsTest : public ::testing::Test {
protected:
    static themis::server::McpServer::Config config() {
        themis::server::McpServer::Config result;
        result.enable_stdio = false;
        result.enable_sse = false;
        result.enable_websocket = false;
        return result;
    }

    boost::asio::io_context io;
    FailingSstReadEnv read_env;
    themis::server::McpServer server{io, config()};
    std::filesystem::path database_path;
    std::shared_ptr<themis::RocksDBWrapper> database;

    void SetUp() override {
        server.start();
    }

    void TearDown() override {
        if (database) {
            database->close();
        }
        std::error_code error;
        if (!database_path.empty()) {
            std::filesystem::remove_all(database_path, error);
        }
    }

    void attachOpenDatabase() {
        createAndAttachDatabase(false);
    }

    void attachOpenDatabaseWithoutBlockCache() {
        createAndAttachDatabase(true);
    }

    json callTool(const std::string& tool_name, const json& args) {
        const auto response = server.handleRequest({
            {"jsonrpc", "2.0"},
            {"id", 1},
            {"method", "tools/call"},
            {"params", {{"name", tool_name}, {"arguments", args}}}
        });
        if (!response.contains("result") ||
            !response["result"].contains("content") ||
            response["result"]["content"].empty()) {
            ADD_FAILURE() << response.dump();
            return json::object();
        }
        return json::parse(response["result"]["content"][0]["text"].get<std::string>());
    }

private:
    void createAndAttachDatabase(bool disable_block_cache) {
        database_path = std::filesystem::temp_directory_path() /
            ("themis_mcp_kg_tools_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config db_config;
        db_config.db_path = database_path.string();
        if (disable_block_cache) {
            db_config.block_cache_size_mb = 0;
            db_config.env = &read_env;
        }
        database = std::make_shared<themis::RocksDBWrapper>(db_config);
        ASSERT_TRUE(database->open());
        server.attachDatabase(database);
    }
};

TEST_F(McpKgToolsTest, RejectsMissingRequiredParameters) {
    EXPECT_EQ(callTool("kg_neighbours", json::object())["error"],
              "missing parameter: node_id");
    EXPECT_EQ(callTool("kg_shortest_path", {{"to_node", "n/2"}})["error"],
              "missing parameter: from_node");
    EXPECT_EQ(callTool("kg_shortest_path", {{"from_node", "n/1"}})["error"],
              "missing parameter: to_node");
    EXPECT_EQ(callTool("kg_node_properties", json::object())["error"],
              "missing parameter: node_id");
}

TEST_F(McpKgToolsTest, MissingDatabaseIsAnErrorRatherThanAnEmptyResult) {
    for (const auto& result : {
             callTool("kg_neighbours", {{"node_id", "n/1"}}),
             callTool("kg_shortest_path", {{"from_node", "n/1"}, {"to_node", "n/2"}}),
             callTool("kg_node_properties", {{"node_id", "n/1"}})}) {
        EXPECT_EQ(result["status"], "error");
        EXPECT_EQ(result["message"], "Database not attached or not open");
    }
}

TEST_F(McpKgToolsTest, SameNodeWithoutDatabaseDoesNotInventAPath) {
    const auto result = callTool("kg_shortest_path", {
        {"from_node", "n/1"}, {"to_node", "n/1"}
    });
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["message"], "Database not attached or not open");
    EXPECT_FALSE(result.contains("found"));
}

TEST_F(McpKgToolsTest, NodePropertiesAcceptOnlyUnqualifiedVertexIds) {
    const std::vector<std::string> invalid_ids{
        "", "node:n/1", "rel:users:n/1", std::string(1025, 'x'),
        std::string("bad\nid")
    };
    for (const auto& node_id : invalid_ids) {
        const auto result = callTool("kg_node_properties", {{"node_id", node_id}});
        EXPECT_EQ(result["error_code"], "INVALID_GRAPH_IDENTIFIER") << node_id;
    }
}

TEST_F(McpKgToolsTest, RejectsCollectionBeforeDatabaseAccess) {
    const auto unsupported = callTool("kg_node_properties", {
        {"node_id", "n/1"}, {"collection", "tenant-a"}
    });
    EXPECT_EQ(unsupported["error_code"], "COLLECTION_SCOPE_UNSUPPORTED");

    const auto empty_collection = callTool("kg_node_properties", {
        {"node_id", "n/1"}, {"collection", ""}
    });
    EXPECT_EQ(empty_collection["error_code"], "DATABASE_UNAVAILABLE");
}

TEST_F(McpKgToolsTest, NodePropertiesUseOnlyCanonicalGraphKeys) {
    attachOpenDatabase();
    const std::string raw_entity = R"({"source":"relational raw-key collision"})";
    ASSERT_TRUE(database->put(
        "n/1", std::vector<uint8_t>(raw_entity.begin(), raw_entity.end())));

    const auto relational = themis::BaseEntity::fromFields(
        "n/relational", {{"source", std::string("relational table row")}});
    ASSERT_TRUE(database->put(
        themis::KeySchema::makeRelationalKey("users", "n/relational"),
        relational.serialize()));
    const std::string raw_only = R"({"source":"raw relational row only"})";
    ASSERT_TRUE(database->put(
        "n/raw-only", std::vector<uint8_t>(raw_only.begin(), raw_only.end())));

    const auto graph_entity = themis::BaseEntity::fromFields(
        "n/1", {{"source", std::string("graph")}, {"weight", int64_t{7}}});
    ASSERT_TRUE(database->put(
        themis::KeySchema::makeGraphNodeKey("n/1"), graph_entity.serialize()));

    const auto found = callTool("kg_node_properties", {{"node_id", "n/1"}});
    EXPECT_EQ(found["status"], "success");
    EXPECT_TRUE(found["found"].get<bool>());
    EXPECT_EQ(found["properties"]["source"], "graph");
    EXPECT_EQ(found["properties"]["weight"], 7);
    EXPECT_FALSE(found.contains("collection"));

    const auto raw_collision = callTool("kg_node_properties", {
        {"node_id", "n/relational"}
    });
    EXPECT_EQ(raw_collision["status"], "success");
    EXPECT_FALSE(raw_collision["found"].get<bool>());
    EXPECT_TRUE(raw_collision["properties"].empty());

    const auto raw_only_result = callTool("kg_node_properties", {
        {"node_id", "n/raw-only"}
    });
    EXPECT_EQ(raw_only_result["status"], "success");
    EXPECT_FALSE(raw_only_result["found"].get<bool>());
    EXPECT_TRUE(raw_only_result["properties"].empty());
}

TEST_F(McpKgToolsTest, NodePropertiesDistinguishUnavailableAndCorruptStorage) {
    attachOpenDatabase();
    database->close();
    const auto unavailable = callTool("kg_node_properties", {{"node_id", "n/1"}});
    EXPECT_EQ(unavailable["error_code"], "DATABASE_UNAVAILABLE");

    ASSERT_TRUE(database->open());
    const std::vector<uint8_t> corrupt_blob{0xff, 0x00, 0x01};
    ASSERT_TRUE(database->put(
        themis::KeySchema::makeGraphNodeKey("n/corrupt"), corrupt_blob));
    const auto corrupt = callTool("kg_node_properties", {
        {"node_id", "n/corrupt"}
    });
    EXPECT_EQ(corrupt["error_code"], "DESERIALIZATION_ERROR");
}

TEST_F(McpKgToolsTest, NodePropertiesReportSstReadFailureAsStorageError) {
    attachOpenDatabaseWithoutBlockCache();
    const auto node = themis::BaseEntity::fromFields(
        "n/read-error", {{"label", std::string("persisted graph vertex")}});
    ASSERT_TRUE(database->put(
        themis::KeySchema::makeGraphNodeKey("n/read-error"), node.serialize()));
    database->flush();
    database->close();
    ASSERT_TRUE(database->open());

    read_env.failSstReads(true);
    const auto result = callTool("kg_node_properties", {{"node_id", "n/read-error"}});
    read_env.failSstReads(false);

    EXPECT_TRUE(read_env.readFailureTriggered());
    EXPECT_EQ(result["status"], "error");
    EXPECT_EQ(result["error_code"], "STORAGE_ERROR");
    EXPECT_FALSE(result.contains("found"));
}

} // namespace
