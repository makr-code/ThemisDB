#include "index/vector_index.h"
#include "server/buffer_api_handler.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"

#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <memory>

namespace {

namespace http = boost::beast::http;
using json = nlohmann::json;

class BufferVectorHandlerTest : public ::testing::Test {
protected:
    void SetUp() override {
        path = std::filesystem::temp_directory_path() /
            ("themis_buffer_vector_handler_" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
        themis::RocksDBWrapper::Config config;
        config.db_path = path.string();
        config.enable_blobdb = false;
        db = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db->open());
        index = std::make_shared<themis::VectorIndexManager>(*db);
        ASSERT_TRUE(index->init("docs", 3, themis::VectorIndexManager::Metric::L2).ok);
        handler = std::make_unique<themis::server::BufferAPIHandler>(nullptr, index, nullptr);
    }

    void TearDown() override {
        handler.reset();
        index.reset();
        if (db) db->close();
        db.reset();
        std::filesystem::remove_all(path);
    }

    http::request<http::string_body> request(const std::string& body) {
        http::request<http::string_body> req{http::verb::post, "/", 11};
        req.body() = body;
        return req;
    }

    std::filesystem::path path;
    std::shared_ptr<themis::RocksDBWrapper> db;
    std::shared_ptr<themis::VectorIndexManager> index;
    std::unique_ptr<themis::server::BufferAPIHandler> handler;
};

TEST_F(BufferVectorHandlerTest, EnqueuedEmbeddingIsWrittenOnFlush) {
    auto response = handler->handleVectorAddBuffered(
        request(R"({"pk":"doc","embedding":[1,2,3]})"));
    ASSERT_EQ(response.result(), http::status::ok);
    EXPECT_FALSE(index->getVectorByPk("doc"));
    auto flush = handler->handleBufferFlush(request(R"({"buffer":"vector"})"));
    ASSERT_EQ(flush.result(), http::status::ok);
    EXPECT_EQ(json::parse(flush.body())["flushed"]["vector_buffer"], 1);
    const auto vector = index->getVectorByPk("doc");
    ASSERT_TRUE(vector);
    EXPECT_EQ(*vector, (std::vector<float>{1, 2, 3}));
    const auto stored = db->get(themis::KeySchema::makeVectorKey("docs", "doc"));
    ASSERT_TRUE(stored);
    const auto entity = themis::BaseEntity::deserialize("doc", *stored);
    const auto embedding = entity.extractVector("embedding");
    ASSERT_TRUE(embedding);
    EXPECT_EQ(*embedding, (std::vector<float>{1, 2, 3}));
}

TEST_F(BufferVectorHandlerTest, InvalidEmbeddingAndIdentityAreRejectedBeforeEnqueue) {
    for (const auto* body : {
             R"({"pk":"doc","embedding":[1,2]})",
             R"({"pk":"doc","embedding":[1,2,"bad"]})",
             R"({"pk":"doc","embedding":[1,2,1e100]})",
             R"({"pk":"doc"})",
             R"({"pk":"","embedding":[1,2,3]})",
             R"({"pk":"doc","embedding":[1,2,3],"model_id":"x"})",
             R"({"pk":"doc","embedding":[1,2,3],"metadata":{"model_id":"x"}})"}) {
        EXPECT_EQ(handler->handleVectorAddBuffered(request(body)).result(),
                  http::status::bad_request) << body;
    }
    auto flush = handler->handleBufferFlush(request(R"({"buffer":"vector"})"));
    ASSERT_EQ(flush.result(), http::status::ok);
    EXPECT_EQ(json::parse(flush.body())["flushed"]["vector_buffer"], 0);
    EXPECT_FALSE(index->getVectorByPk("doc"));
}

TEST_F(BufferVectorHandlerTest, UninitializedIndexRejectsBeforeEnqueue) {
    handler.reset();
    index = std::make_shared<themis::VectorIndexManager>(*db);
    handler = std::make_unique<themis::server::BufferAPIHandler>(nullptr, index, nullptr);
    EXPECT_EQ(handler->handleVectorAddBuffered(
                  request(R"({"pk":"doc","embedding":[1,2,3]})")).result(),
              http::status::service_unavailable);
    auto flush = handler->handleBufferFlush(request(R"({"buffer":"vector"})"));
    EXPECT_EQ(json::parse(flush.body())["flushed"]["vector_buffer"], 0);
}

TEST_F(BufferVectorHandlerTest, FailedVectorFlushIsReportedAndCanBeRetried) {
    ASSERT_EQ(handler->handleVectorAddBuffered(
                  request(R"({"pk":"doc","embedding":[1,2,3]})")).result(),
              http::status::ok);
    const std::string invalid = "{";
    ASSERT_TRUE(db->put("config:vector",
                        std::vector<uint8_t>(invalid.begin(), invalid.end())));
    const auto failed = handler->handleBufferFlush(request(R"({"buffer":"vector"})"));
    EXPECT_EQ(failed.result(), http::status::internal_server_error);
    const auto body = json::parse(failed.body());
    EXPECT_EQ(body["flushed"]["vector_buffer"], 0);
    EXPECT_NE(body["error"].get<std::string>().find("config:vector"), std::string::npos);
    EXPECT_FALSE(index->getVectorByPk("doc"));
    ASSERT_TRUE(db->del("config:vector"));
    const auto retried = handler->handleBufferFlush(request(R"({"buffer":"vector"})"));
    ASSERT_EQ(retried.result(), http::status::ok);
    EXPECT_EQ(json::parse(retried.body())["flushed"]["vector_buffer"], 1);
    ASSERT_TRUE(index->getVectorByPk("doc"));
}

} // namespace
