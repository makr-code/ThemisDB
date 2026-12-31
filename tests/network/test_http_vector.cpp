#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <thread>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <algorithm>
#include <string>
#include <cctype>

#include "server/http_server.h"
#include "server/vector_api_handler.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"

using json = nlohmann::json;
namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;

class HttpVectorApiTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        std::string suffix = info ? std::string(info->test_suite_name()) + "_" + info->name() : "default";
        std::replace_if(suffix.begin(), suffix.end(), [](unsigned char c) { return !std::isalnum(c); }, '_');
        auto now = std::chrono::high_resolution_clock::now().time_since_epoch().count();

        db_path_ = std::filesystem::temp_directory_path() / ("themis_http_vector_test_" + suffix + "_" + std::to_string(now));
        save_dir_ = db_path_.parent_path() / (db_path_.filename().string() + "_save");
        std::filesystem::create_directories(db_path_);

        themis::RocksDBWrapper::Config cfg;
        cfg.db_path = db_path_.string();
        cfg.memtable_size_mb = 64;
        cfg.block_cache_size_mb = 128;
        storage_ = std::make_shared<themis::RocksDBWrapper>(cfg);
        ASSERT_TRUE(storage_->open());

        secondary_index_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_index_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        tx_manager_ = std::make_shared<themis::TransactionManager>(*storage_, *secondary_index_, *graph_index_, *vector_index_);

        // Initialize vector index
        auto st = vector_index_->init("test_docs", 3, themis::VectorIndexManager::Metric::COSINE, 16, 200, 64);
        ASSERT_TRUE(st.ok) << st.message;

        // Start HTTP server
        port_ = static_cast<uint16_t>(21000 + (now % 10000));
        themis::server::HttpServer::Config scfg;
        scfg.host = "127.0.0.1";
        scfg.port = port_;
        scfg.num_threads = 2;

        server_ = std::make_unique<themis::server::HttpServer>(scfg, storage_, secondary_index_, graph_index_, vector_index_, tx_manager_);
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        setupTestData();
        // Enable vector metadata encryption schema for collection "test_docs"
        // Schema shape expected by server: { collections: { test_docs: { encryption: { enabled: true, fields: ["content"] }}}}
        nlohmann::json es = {
            {"collections", {
                {"test_docs", {
                    {"encryption", {
                        {"enabled", true},
                        {"fields", nlohmann::json::array({"content"})}
                    }}
                }}
            }}
        };
        auto estr = es.dump();
        storage_->put("config:encryption_schema", std::vector<uint8_t>(estr.begin(), estr.end()));
    }

    void TearDown() override {
        if (server_) {
            server_->stop(
                themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        tx_manager_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        if (storage_) {
            storage_->close();
            storage_.reset();
        }
        if (!db_path_.empty()) {
            std::filesystem::remove_all(db_path_);
        }
        if (!save_dir_.empty()) {
            std::filesystem::remove_all(save_dir_);
        }
    }

    void setupTestData() {
        // Insert test vectors
        themis::BaseEntity e1("doc1");
        e1.setField("embedding", std::vector<float>{1.0f, 0.0f, 0.0f});
        e1.setField("content", "first document");
        const auto e1_status = vector_index_->addEntity(e1, "embedding");
        ASSERT_TRUE(e1_status.ok) << e1_status.message;

        themis::BaseEntity e2("doc2");
        e2.setField("embedding", std::vector<float>{0.0f, 1.0f, 0.0f});
        e2.setField("content", "second document");
        const auto e2_status = vector_index_->addEntity(e2, "embedding");
        ASSERT_TRUE(e2_status.ok) << e2_status.message;

        themis::BaseEntity e3("doc3");
        e3.setField("embedding", std::vector<float>{0.0f, 0.0f, 1.0f});
        e3.setField("content", "third document");
        ASSERT_TRUE(vector_index_->addEntity(e3, "embedding").ok);
    }

    void clearVectorIndex() {
        const std::string prefix = themis::KeySchema::makeVectorKey(vector_index_->getObjectName(), "");
        std::vector<std::string> pks;
        storage_->scanPrefix(prefix, [&](std::string_view key, std::string_view) {
            const auto parsed = themis::KeySchema::parseKey(key);
            EXPECT_TRUE(parsed.has_value()) << key;
            if (!parsed) {
                return false;
            }
            pks.emplace_back(parsed->primary_key);
            return true;
        });
        for (const auto& pk : pks) {
            vector_index_->removeByPk(pk);
        }
    }

    void replaceServerWithScann(std::string_view object_name,
                                size_t leaves = 1,
                                size_t leaves_to_search = 1) {
        if (server_) {
            server_->stop(
                themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        tx_manager_.reset();
        vector_index_.reset();

        vector_index_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        themis::VectorIndexManager::AdvancedIndexConfig config;
        config.enabled = true;
        config.index_type =
            themis::VectorIndexManager::AdvancedIndexConfig::Type::SCANN;
        config.scann_num_leaves = leaves;
        config.scann_leaves_to_search = leaves_to_search;
        config.scann_reorder_num_neighbors = 200;
        config.pq_m = 1;
        const auto configured =
            vector_index_->setAdvancedIndexConfig(config);
        ASSERT_TRUE(configured.ok) << configured.message;
        const auto initialized = vector_index_->init(
            object_name, 3, themis::VectorIndexManager::Metric::L2);
        ASSERT_TRUE(initialized.ok) << initialized.message;
        vector_index_->setVectorEncryptionEnabled(false);
        tx_manager_ = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_index_, *graph_index_, *vector_index_);

        ++port_;
        themis::server::HttpServer::Config scfg;
        scfg.host = "127.0.0.1";
        scfg.port = port_;
        scfg.num_threads = 2;
        server_ = std::make_unique<themis::server::HttpServer>(
            scfg, storage_, secondary_index_, graph_index_, vector_index_,
            tx_manager_);
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    http::response<http::string_body> httpPostResponse(const std::string& target, const json& body) {
        net::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);

        auto const results = resolver.resolve("127.0.0.1", std::to_string(port_));
        stream.connect(results);

        http::request<http::string_body> req{http::verb::post, target, 11};
        req.set(http::field::host, "127.0.0.1");
        req.set(http::field::content_type, "application/json");
        req.body() = body.dump();
        req.prepare_payload();

        http::write(stream, req);

        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);

        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);

        return res;
    }

    json httpPost(const std::string& target, const json& body) {
        return json::parse(httpPostResponse(target, body).body());
    }

    json httpGet(const std::string& target) {
        net::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);

        auto const results = resolver.resolve("127.0.0.1", std::to_string(port_));
        stream.connect(results);

        http::request<http::string_body> req{http::verb::get, target, 11};
        req.set(http::field::host, "127.0.0.1");

        http::write(stream, req);

        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);

        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);

        return json::parse(res.body());
    }

    json httpPut(const std::string& target, const json& body) {
        net::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);

        auto const results = resolver.resolve("127.0.0.1", std::to_string(port_));
        stream.connect(results);

        http::request<http::string_body> req{http::verb::put, target, 11};
        req.set(http::field::host, "127.0.0.1");
        req.set(http::field::content_type, "application/json");
        req.body() = body.dump();
        req.prepare_payload();

        http::write(stream, req);

        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);

        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);

        return json::parse(res.body());
    }

    json httpDelete(const std::string& target, const json& body) {
        net::io_context ioc;
        tcp::resolver resolver(ioc);
        beast::tcp_stream stream(ioc);

        auto const results = resolver.resolve("127.0.0.1", std::to_string(port_));
        stream.connect(results);

        http::request<http::string_body> req{http::verb::delete_, target, 11};
        req.set(http::field::host, "127.0.0.1");
        req.set(http::field::content_type, "application/json");
        req.body() = body.dump();
        req.prepare_payload();

        http::write(stream, req);

        beast::flat_buffer buffer;
        http::response<http::string_body> res;
        http::read(stream, buffer, res);

        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);

        return json::parse(res.body());
    }

    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> tx_manager_;
    std::unique_ptr<themis::server::HttpServer> server_;
    std::filesystem::path db_path_;
    std::filesystem::path save_dir_;
    uint16_t port_{0};
};

TEST_F(HttpVectorApiTest, VectorIndexStats_ReturnsConfiguration) {
    auto response = httpGet("/vector/index/stats");

    ASSERT_TRUE(response.contains("objectName"));
    EXPECT_EQ(response["objectName"], "test_docs");
    
    ASSERT_TRUE(response.contains("dimension"));
    EXPECT_EQ(response["dimension"], 3);
    
    ASSERT_TRUE(response.contains("metric"));
    EXPECT_EQ(response["metric"], "COSINE");
    
    ASSERT_TRUE(response.contains("vectorCount"));
    EXPECT_EQ(response["vectorCount"], 3); // 3 docs inserted in setup
    
    ASSERT_TRUE(response.contains("M"));
    EXPECT_EQ(response["M"], 16);
    
    ASSERT_TRUE(response.contains("efConstruction"));
    EXPECT_EQ(response["efConstruction"], 200);
    
    ASSERT_TRUE(response.contains("efSearch"));
    EXPECT_EQ(response["efSearch"], 64);
}

TEST_F(HttpVectorApiTest, VectorBatchInsertFailsClosedWithoutScopedWriter) {
    // Insert with metadata field 'content' which is marked encrypted by schema
    json request = {
        {"vector_field", "embedding"},
        {"items", json::array({
            json{{"pk","sec1"},{"vector", {1.0f, 0.0f, 0.0f}}, {"fields", json{{"content","secret meta"}}}}
        })}
    };
    auto resp = httpPost("/vector/batch_insert", request);
    ASSERT_TRUE(resp.contains("error"));
    EXPECT_TRUE(resp["error"].get<bool>());
    const auto stored = storage_->get("test_docs:sec1");
    ASSERT_TRUE(stored) << stored.error().message();
    EXPECT_FALSE(stored.value().has_value());
}

TEST_F(HttpVectorApiTest, VectorIndexConfigGet_ReturnsCurrentConfig) {
    auto response = httpGet("/vector/index/config");

    ASSERT_TRUE(response.contains("objectName"));
    EXPECT_EQ(response["objectName"], "test_docs");
    
    ASSERT_TRUE(response.contains("efSearch"));
    EXPECT_EQ(response["efSearch"], 64);
    
    ASSERT_TRUE(response.contains("M"));
    ASSERT_TRUE(response.contains("efConstruction"));
    ASSERT_TRUE(response.contains("hnswEnabled"));
    ASSERT_TRUE(response.contains("fallbackPersistenceSupported"));
#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
    EXPECT_EQ(response["fallbackPersistenceSupported"], !vector_index_->isAdvancedIndexEnabled());
#else
    EXPECT_EQ(response["fallbackPersistenceSupported"], false);
#endif
}

TEST_F(HttpVectorApiTest, VectorIndexConfigPut_UpdatesEfSearch) {
    // Update efSearch to 100
    json request = {{"efSearch", 100}};
    auto response = httpPut("/vector/index/config", request);

    ASSERT_TRUE(response.contains("message"));
    EXPECT_EQ(response["message"], "Vector index configuration updated");
    
    // Verify it was updated
    auto config = httpGet("/vector/index/config");
    EXPECT_EQ(config["efSearch"], 100);
}

TEST_F(HttpVectorApiTest, VectorIndexConfigPut_RejectsInvalidEfSearch) {
    // Try invalid efSearch (too large)
    json request = {{"efSearch", 50000}};
    auto response = httpPut("/vector/index/config", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
    if (response["message"].is_string()) {
        EXPECT_NE(response["message"].get<std::string>().find("efSearch must be between"), std::string::npos);
    } else {
        FAIL() << "Expected 'message' field to be a string";
    }
}

TEST_F(HttpVectorApiTest, VectorIndexSave_FailsClosedWithoutVerifiedGeneration) {
    if (!vector_index_->isHnswEnabled()) {
        GTEST_SKIP() << "HNSW unavailable";
    }
    const auto save_dir = save_dir_.string();
    
    std::filesystem::remove_all(save_dir);
    json request = {{"directory", save_dir}};
    auto response = httpPost("/vector/index/save", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_TRUE(response["error"].get<bool>());
    EXPECT_TRUE(response["message"].get<std::string>().find(
                    "verified database generation") != std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(save_dir));
}

TEST_F(HttpVectorApiTest, VectorIndexLoad_FailsClosedWithoutVerifiedSnapshot) {
    if (!vector_index_->isHnswEnabled()) {
        GTEST_SKIP() << "HNSW unavailable";
    }
    const auto save_dir = save_dir_.string();
    
    std::filesystem::remove_all(save_dir);
    json load_request = {{"directory", save_dir}};
    auto load_response = httpPost("/vector/index/load", load_request);

    ASSERT_TRUE(load_response.contains("error"));
    EXPECT_TRUE(load_response["error"].get<bool>());
    EXPECT_FALSE(std::filesystem::exists(save_dir));
    auto config = httpGet("/vector/index/config");
    EXPECT_EQ(config["objectName"], "test_docs");
    EXPECT_EQ(config["dimension"], 3);
    EXPECT_EQ(config["metric"], "COSINE");
}

#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
TEST_F(HttpVectorApiTest, VectorIndexPersistenceSupportsCanonicalFallbackField) {
    if (vector_index_->isHnswEnabled()) {
        GTEST_SKIP() << "Requires the non-HNSW backend";
    }
    const auto request = json{{"directory", save_dir_.string()}};
    const auto save = httpPostResponse("/vector/index/save", request);
    EXPECT_EQ(save.result(), http::status::ok);
    EXPECT_EQ(json::parse(save.body())["message"],
              "Vector index saved successfully");
    EXPECT_TRUE(std::filesystem::exists(save_dir_));
}

TEST_F(HttpVectorApiTest, FallbackPersistenceColdRestoreAndRejectsStaleOrCorruptSnapshot) {
    themis::VectorIndexManager writer(*storage_);
    ASSERT_TRUE(writer.init("fallback_docs", 3, themis::VectorIndexManager::Metric::DOT).ok);
    for (const auto& pk : {"issue:123", "pr:456"}) {
        themis::BaseEntity entity(pk);
        entity.setField("embedding", std::vector<float>{pk == std::string("issue:123") ? 2.0f : 1.0f, 0.0f, 0.0f});
        ASSERT_TRUE(writer.addEntity(entity).ok);
    }
    const auto save = writer.saveIndex(save_dir_.string());
    ASSERT_TRUE(save.ok) << save.message;

    themis::VectorIndexManager restored(*storage_);
    const auto load = restored.loadIndex(save_dir_.string());
    ASSERT_TRUE(load.ok) << load.message;
    EXPECT_EQ(restored.getObjectName(), "fallback_docs");
    EXPECT_EQ(restored.getMetric(), themis::VectorIndexManager::Metric::DOT);
    auto [status, results] = restored.searchKnn({1.0f, 0.0f, 0.0f}, 2);
    ASSERT_TRUE(status.ok) << status.message;
    ASSERT_EQ(results.size(), 2u);
    EXPECT_EQ(results.front().pk, "issue:123");

    themis::VectorIndexManager mismatch(*storage_);
    ASSERT_TRUE(mismatch.init("other", 3).ok);
    EXPECT_FALSE(mismatch.loadIndex(save_dir_.string()).ok);
    EXPECT_EQ(mismatch.getObjectName(), "other");

    themis::VectorIndexManager wrong_dimension(*storage_);
    ASSERT_TRUE(wrong_dimension.init("fallback_docs", 2, themis::VectorIndexManager::Metric::DOT).ok);
    EXPECT_FALSE(wrong_dimension.loadIndex(save_dir_.string()).ok);
    themis::VectorIndexManager wrong_metric(*storage_);
    ASSERT_TRUE(wrong_metric.init("fallback_docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    EXPECT_FALSE(wrong_metric.loadIndex(save_dir_.string()).ok);

    themis::BaseEntity changed("issue:123");
    changed.setField("embedding", std::vector<float>{0.0f, 1.0f, 0.0f});
    ASSERT_TRUE(writer.updateEntity(changed).ok);
    EXPECT_FALSE(restored.loadIndex(save_dir_.string()).ok);
    auto [after_stale, stale_results] = restored.searchKnn({1.0f, 0.0f, 0.0f}, 2);
    ASSERT_TRUE(after_stale.ok);
    ASSERT_EQ(stale_results.size(), 2u);
    EXPECT_EQ(stale_results.front().pk, "issue:123");

    std::ofstream corrupt(save_dir_ / "fallback-index.json", std::ios::binary | std::ios::trunc);
    corrupt << "corrupt";
    corrupt.close();
    EXPECT_FALSE(restored.loadIndex(save_dir_.string()).ok);
    auto [after_corrupt, corrupt_results] = restored.searchKnn({1.0f, 0.0f, 0.0f}, 2);
    ASSERT_TRUE(after_corrupt.ok);
    ASSERT_EQ(corrupt_results.size(), 2u);
    EXPECT_EQ(corrupt_results.front().pk, "issue:123");
}

TEST_F(HttpVectorApiTest, FallbackPersistenceSupportsEmptyAndCosineIndexes) {
    themis::VectorIndexManager writer(*storage_);
    ASSERT_TRUE(writer.init("empty_docs", 3, themis::VectorIndexManager::Metric::L2).ok);
    ASSERT_TRUE(writer.saveIndex(save_dir_.string()).ok);
    themis::VectorIndexManager empty(*storage_);
    ASSERT_TRUE(empty.loadIndex(save_dir_.string()).ok);
    EXPECT_EQ(empty.getVectorCount(), 0u);
    EXPECT_EQ(empty.getMetric(), themis::VectorIndexManager::Metric::L2);

    themis::VectorIndexManager cosine(*storage_);
    ASSERT_TRUE(cosine.init("cosine_docs", 3, themis::VectorIndexManager::Metric::COSINE).ok);
    themis::BaseEntity entity("issue:123");
    entity.setField("embedding", std::vector<float>{3.0f, 4.0f, 0.0f});
    ASSERT_TRUE(cosine.addEntity(entity).ok);
    ASSERT_TRUE(cosine.saveIndex(save_dir_.string()).ok);
    themis::VectorIndexManager restored(*storage_);
    ASSERT_TRUE(restored.loadIndex(save_dir_.string()).ok);
    auto [status, results] = restored.searchKnn({3.0f, 4.0f, 0.0f}, 1);
    ASSERT_TRUE(status.ok);
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].pk, "issue:123");
}

TEST_F(HttpVectorApiTest, FallbackPersistenceRejectsEncryptionAndInvalidConfiguration) {
    themis::VectorIndexManager writer(*storage_);
    ASSERT_TRUE(writer.init("plaintext_docs", 3).ok);
    ASSERT_TRUE(writer.saveIndex(save_dir_.string()).ok);
    for (const auto* key : {"config:vector", "config:hnsw"}) {
        for (const auto* config : {R"({"encryption_enabled":true})",
                                   R"({"encryption_enabled":"false"})", "invalid"}) {
            ASSERT_TRUE(storage_->put(key, std::string_view(config)));
            EXPECT_FALSE(writer.saveIndex(save_dir_.string()).ok);
            themis::VectorIndexManager restored(*storage_);
            EXPECT_FALSE(restored.loadIndex(save_dir_.string()).ok);
        }
        ASSERT_TRUE(storage_->del(key));
    }
    themis::VectorIndexManager restored(*storage_);
    EXPECT_TRUE(restored.loadIndex(save_dir_.string()).ok);
}

TEST_F(HttpVectorApiTest, FallbackPersistenceRejectsNonFiniteVectors) {
    themis::VectorIndexManager writer(*storage_);
    ASSERT_TRUE(writer.init("nonfinite_docs", 3, themis::VectorIndexManager::Metric::DOT).ok);
    themis::BaseEntity entity("issue:123");
    entity.setField("embedding", std::vector<float>{std::numeric_limits<float>::infinity(), 0.0f, 0.0f});
    EXPECT_FALSE(writer.addEntity(entity).ok);
    EXPECT_EQ(writer.getVectorCount(), 0u);
}
#endif

TEST_F(HttpVectorApiTest, VectorIndexLoad_FailsOnInvalidDirectory) {
    json request = {{"directory", "./nonexistent_dir_12345"}};
    auto response = httpPost("/vector/index/load", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
    if (response["message"].is_string()) {
        EXPECT_NE(response["message"].get<std::string>().find("Failed to load index"), std::string::npos);
    } else {
        FAIL() << "Expected 'message' field to be a string";
    }
}

TEST_F(HttpVectorApiTest, VectorIndexLoad_RequiresDirectory) {
    json request = {}; // Missing directory parameter
    auto response = httpPost("/vector/index/load", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
    if (response["message"].is_string()) {
        EXPECT_NE(response["message"].get<std::string>().find("Missing required field: directory"), std::string::npos);
    } else {
        FAIL() << "Expected 'message' field to be a string";
    }
}

TEST_F(HttpVectorApiTest, VectorSearch_FindsNearestNeighbors) {
    // Search for vectors near [1, 0, 0] - should find doc1 first
    json request = {
        {"vector", {1.0f, 0.0f, 0.0f}},
        {"k", 2}
    };
    auto response = httpPost("/vector/search", request);

    ASSERT_TRUE(response.contains("results")) << "Response: " << response.dump();
    ASSERT_TRUE(response.contains("count"));
    ASSERT_TRUE(response.contains("k"));
    EXPECT_EQ(response["k"], 2);
    
    auto results = response["results"];
    ASSERT_TRUE(results.is_array());
    EXPECT_GE(results.size(), 1); // At least one result
    EXPECT_LE(results.size(), 2); // At most k results
    
    // First result should be doc1 with smallest distance
    EXPECT_EQ(results[0]["pk"], "doc1");
    if (results[0]["distance"].is_number()) {
        EXPECT_LT(results[0]["distance"].get<float>(), 0.1f); // Very close (cosine distance)
    } else {
        FAIL() << "Expected 'distance' field to be a number";
    }
}

TEST_F(HttpVectorApiTest, VectorSearch_RejectsUnverifiableModelIdentity) {
    for (const json& identity : std::vector<json>{"model-a", "model-b", "", nullptr, 42}) {
        for (bool cursor : {false, true}) {
            SCOPED_TRACE(identity.dump());
            json request = {{"vector", {1.0, 0.0, 0.0}}, {"k", 1},
                            {"model_id", identity}};
            if (cursor) {
                request["use_cursor"] = true;
                request["cursor"] = "1";
            }
            const auto response = httpPostResponse("/vector/search", request);
            ASSERT_EQ(response.result(), http::status::bad_request) << response.body();
            const auto body = json::parse(response.body());
            EXPECT_EQ(body.at("message"), "Field 'model_id' cannot be verified by the vector index");
            EXPECT_FALSE(body.contains("results"));
            EXPECT_FALSE(body.contains("items"));
        }
    }
}

TEST_F(HttpVectorApiTest, VectorBatchInsert_RejectsUnverifiableIdentityBeforeAnyWrite) {
    for (int location = 0; location < 3; ++location) {
        for (const json& identity : std::vector<json>{"model-a", "model-b", "", nullptr, 42}) {
            SCOPED_TRACE("location=" + std::to_string(location) + ", identity=" + identity.dump());
            json request = {
                {"vector_field", "embedding"},
                {"items", json::array({
                    json{{"pk", "identity-first"}, {"vector", {1.0, 0.0, 0.0}}},
                    json{{"pk", "identity-second"}, {"vector", {0.0, 1.0, 0.0}}}
                })}
            };
            if (location == 0) request["model_id"] = identity;
            if (location == 1) request["items"][1]["model_id"] = identity;
            if (location == 2) request["items"][1]["fields"] = {{"model_id", identity}};
            const auto response = httpPostResponse("/vector/batch_insert", request);
            ASSERT_EQ(response.result(), http::status::bad_request) << response.body();
            EXPECT_EQ(json::parse(response.body()).at("message"),
                      "Field 'model_id' cannot be verified by the vector index");
            const auto first = storage_->get(
                themis::KeySchema::makeVectorKey(
                    "test_docs", "identity-first"));
            const auto second = storage_->get(
                themis::KeySchema::makeVectorKey(
                    "test_docs", "identity-second"));
            ASSERT_TRUE(first) << first.error().message();
            ASSERT_TRUE(second) << second.error().message();
            EXPECT_FALSE(first.value().has_value());
            EXPECT_FALSE(second.value().has_value());
            const auto search = httpPostResponse("/vector/search", {{"vector", {1.0, 0.0, 0.0}}, {"k", 10}});
            ASSERT_EQ(search.result(), http::status::ok) << search.body();
            EXPECT_EQ(json::parse(search.body()).at("count"), 3);
        }
    }
}

TEST_F(HttpVectorApiTest, VectorBatchInsert_IdentityPreflightPrecedesAutoInit) {
    auto uninitialized = std::make_shared<themis::VectorIndexManager>(*storage_);
    themis::server::VectorApiHandler handler(storage_, uninitialized, nullptr);
    http::request<http::string_body> req{http::verb::post, "/vector/batch_insert", 11};
    req.body() = json{
        {"items", json::array({
            json{{"pk", "first"}, {"vector", {1.0, 0.0, 0.0}}},
            json{{"pk", "second"}, {"vector", {0.0, 1.0, 0.0}}, {"model_id", "model-a"}}
        })}
    }.dump();
    req.prepare_payload();
    const auto response = handler.handleBatchInsert(req);
    EXPECT_EQ(response.result(), http::status::bad_request) << response.body();
    EXPECT_LE(uninitialized->getDimension(), 0);
    const auto stored = storage_->get(
        themis::KeySchema::makeVectorKey("vectors", "first"));
    ASSERT_TRUE(stored) << stored.error().message();
    EXPECT_FALSE(stored.value().has_value());
}

TEST_F(HttpVectorApiTest, VectorSearch_RespectsKParameter) {
    // Search with k=1
    json request = {
        {"vector", {0.5f, 0.5f, 0.0f}},
        {"k", 1}
    };
    auto response = httpPost("/vector/search", request);

    ASSERT_TRUE(response.contains("results"));
    EXPECT_EQ(response["count"], 1);
    
    auto results = response["results"];
    ASSERT_EQ(results.size(), 1);
}

TEST_F(HttpVectorApiTest, VectorSearchScannIncompleteTopKIsExplicitAtHttpBoundary) {
    replaceServerWithScann("scann_http_partial", 3, 1);
    const auto config = httpGet("/vector/index/config");
    EXPECT_EQ(config.at("searchBackend"), "scann");
    EXPECT_EQ(config.at("advancedSearchEnabled"), true);
    std::vector<themis::BaseEntity> entities;
    for (size_t i = 0; i < 9; ++i) {
        themis::BaseEntity entity("pk-" + std::to_string(i));
        entity.setField(
            "embedding",
            std::vector<float>{
                static_cast<float>((i / 3) + 1),
                static_cast<float>((i % 3) + 1),
                static_cast<float>(i + 1)});
        entities.push_back(std::move(entity));
    }
    ASSERT_TRUE(vector_index_->addBatch(entities).ok);

    const auto response = httpPostResponse(
        "/vector/search",
        json{{"vector", {1.0f, 1.0f, 1.0f}}, {"k", 9}});
    ASSERT_EQ(response.result(), http::status::partial_content) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("complete"), false);
    EXPECT_EQ(body.at("backend"), "scann");
    EXPECT_EQ(body.at("fallback"), false);
    EXPECT_TRUE(body.contains("incomplete_reason"));
    EXPECT_LT(body.at("count"), 9);
}

TEST_F(HttpVectorApiTest, VectorSearchFaissBuildAvailabilityFailsClosedAtHandlerBoundary) {
    auto rejected = std::make_shared<themis::VectorIndexManager>(*storage_);
    themis::VectorIndexManager::AdvancedIndexConfig config;
    config.enabled = true;
    config.index_type =
        themis::VectorIndexManager::AdvancedIndexConfig::Type::IVF_FLAT;
    const auto configure = rejected->setAdvancedIndexConfig(config);
#ifndef THEMIS_HAS_FAISS
    ASSERT_FALSE(configure.ok);
    EXPECT_NE(configure.message.find("THEMIS_HAS_FAISS"),
              std::string::npos);
    const auto initialized = rejected->init(
        "rejected-faiss", 3, themis::VectorIndexManager::Metric::L2);
    ASSERT_FALSE(initialized.ok);
#else
    ASSERT_TRUE(configure.ok) << configure.message;
    const auto initialized = rejected->init(
        "faiss-http", 3, themis::VectorIndexManager::Metric::L2);
    ASSERT_TRUE(initialized.ok) << initialized.message;
    EXPECT_TRUE(rejected->isAdvancedIndexEnabled());
    // An empty FAISS IVF index is not queried; add enough training data before
    // claiming an HTTP success contract.
    return;
#endif

    themis::server::VectorApiHandler handler(storage_, rejected, nullptr);
    http::request<http::string_body> req{
        http::verb::post, "/vector/search", 11};
    req.set(http::field::content_type, "application/json");
    req.body() = json{{"vector", {1.0f, 0.0f, 0.0f}}, {"k", 1}}.dump();
    req.prepare_payload();
    const auto response = handler.handleSearch(req);
    EXPECT_EQ(response.result(), http::status::internal_server_error)
        << response.body();
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("error"), true);
    EXPECT_FALSE(body.contains("results"));
    EXPECT_FALSE(rejected->isAdvancedIndexEnabled());
}

TEST_F(HttpVectorApiTest, VectorSearchScannFilterReportsExactFallbackAtHttpBoundary) {
    replaceServerWithScann("scann_http_filter", 1, 1);
    const auto group_index =
        secondary_index_->createIndex("scann_http_filter", "group", true);
    ASSERT_TRUE(group_index.ok) << group_index.message;

    for (size_t i = 0; i < 2; ++i) {
        themis::BaseEntity entity("pk-" + std::to_string(i));
        entity.setField(
            "embedding",
            std::vector<float>{static_cast<float>(i), 1.0f, 0.0f});
        entity.setField("group", i == 0 ? "wanted" : "other");
        ASSERT_TRUE(vector_index_->addEntity(entity).ok);
        ASSERT_TRUE(secondary_index_->put("scann_http_filter", entity).ok);
    }

    const auto direct = httpPostResponse(
        "/vector/search",
        json{{"vector", {0.0f, 1.0f, 0.0f}}, {"k", 2}});
    ASSERT_EQ(direct.result(), http::status::ok) << direct.body();
    const auto direct_body = json::parse(direct.body());
    EXPECT_EQ(direct_body.at("backend"), "scann");
    EXPECT_EQ(direct_body.at("fallback"), false);
    EXPECT_EQ(direct_body.at("complete"), true);
    ASSERT_EQ(direct_body.at("count"), 2);
    EXPECT_EQ(direct_body.at("results").at(0).at("pk"), "pk-0");
    EXPECT_FLOAT_EQ(
        direct_body.at("results").at(0).at("distance").get<float>(), 0.0f);

    const auto response = httpPostResponse(
        "/vector/search",
        json{{"vector", {0.0f, 1.0f, 0.0f}},
             {"k", 2},
             {"filter", {{"group", "wanted"}}}});
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_EQ(body.at("complete"), true);
    EXPECT_EQ(body.at("backend"), "brute-force");
    EXPECT_EQ(body.at("fallback"), true);
    ASSERT_EQ(body.at("count"), 1);
    EXPECT_EQ(body.at("results").at(0).at("pk"), "pk-0");
    EXPECT_FLOAT_EQ(
        body.at("results").at(0).at("distance").get<float>(), 0.0f);
}

TEST_F(HttpVectorApiTest, VectorSearch_RejectsUnsupportedFilters) {
    const std::vector<json> filters = {
        nullptr, true, false, 42, 1.5, "", "content",
        json::array(), json::array({json{{"content", "first document"}}}),
        json{{"content", json{{"nested", true}}}}
    };
    for (const auto& filter : filters) {
        // Cover unpaginated search, the first page, and a continuation page.
        for (int page = 0; page < 3; ++page) {
            SCOPED_TRACE("filter=" + filter.dump() + ", page=" + std::to_string(page));
            json request = {
                {"vector", {1.0f, 0.4f, 0.1f}},
                {"k", 1},
                {"filter", filter}
            };
            if (page > 0) {
                request["use_cursor"] = true;
                if (page == 2) request["cursor"] = "1";
            }
            const auto response = httpPostResponse("/vector/search", request);
            ASSERT_EQ(response.result(), http::status::bad_request) << response.body();
            const auto body = json::parse(response.body());
            EXPECT_EQ(body.at("error"), true);
            EXPECT_EQ(body.at("status_code"), 400);
            EXPECT_FALSE(body.contains("results"));
            EXPECT_FALSE(body.contains("items"));
            EXPECT_FALSE(body.contains("next_cursor"));
        }
    }
}

TEST_F(HttpVectorApiTest, VectorSearchFiltersPreserveJsonScalarTypes) {
    ASSERT_TRUE(secondary_index_->createIndex("test_docs", "typed", true).ok);

    const std::vector<std::pair<std::string, themis::Value>> typed_values{
        {"doc1", themis::Value{std::string("42")}},
        {"doc2", themis::Value{int64_t{42}}},
        {"doc3", themis::Value{true}}};
    for (const auto& [pk, value] : typed_values) {
        themis::BaseEntity entity(pk);
        entity.setField("typed", value);
        ASSERT_TRUE(secondary_index_->put("test_docs", entity).ok);
    }

    for (const auto& [filter, expected_pk] :
         std::vector<std::pair<json, std::string>>{
             {json{{"typed", "42"}}, "doc1"},
             {json{{"typed", 42}}, "doc2"},
             {json{{"typed", true}}, "doc3"}}) {
        const auto response = httpPostResponse(
            "/vector/search",
            json{{"vector", {1.0f, 1.0f, 1.0f}},
                 {"k", 3},
                 {"filter", filter}});
        ASSERT_EQ(response.result(), http::status::ok) << response.body();
        const auto body = json::parse(response.body());
        ASSERT_EQ(body.at("count"), 1) << response.body();
        EXPECT_EQ(body.at("results").at(0).at("pk"), expected_pk);
    }
}

TEST_F(HttpVectorApiTest, VectorSearch_EmptyFilterPreservesUnfilteredResults) {
    json request = {{"vector", {1.0f, 0.4f, 0.1f}}, {"k", 3}};
    const auto unfiltered = httpPostResponse("/vector/search", request);
    ASSERT_EQ(unfiltered.result(), http::status::ok) << unfiltered.body();
    const auto expected = json::parse(unfiltered.body());
    ASSERT_EQ(expected.at("count"), 3);
    ASSERT_EQ(expected.at("results").size(), 3);
    EXPECT_EQ(expected.at("results").at(0).at("pk"), "doc1");
    request["filter"] = json::object();
    const auto empty_filter = httpPostResponse("/vector/search", request);
    ASSERT_EQ(empty_filter.result(), http::status::ok) << empty_filter.body();
    EXPECT_EQ(json::parse(empty_filter.body()), expected);

    request.erase("filter");
    request["k"] = 1;
    request["use_cursor"] = true;
    for (size_t offset = 0; offset <= 3; ++offset) {
        SCOPED_TRACE("offset=" + std::to_string(offset));
        if (offset > 0) request["cursor"] = std::to_string(offset);
        const auto page = httpPostResponse("/vector/search", request);
        ASSERT_EQ(page.result(), http::status::ok) << page.body();
        const auto expected_page = json::parse(page.body());
        EXPECT_EQ(expected_page.at("batch_size"), offset < 3 ? 1 : 0);
        EXPECT_EQ(expected_page.at("has_more"), offset < 2);
        if (offset < 3) {
            ASSERT_EQ(expected_page.at("items").size(), 1);
            EXPECT_EQ(expected_page.at("items").at(0), expected.at("results").at(offset));
        } else {
            EXPECT_TRUE(expected_page.at("items").empty());
        }
        if (offset < 2) {
            EXPECT_EQ(expected_page.at("next_cursor"), std::to_string(offset + 1));
        } else {
            EXPECT_FALSE(expected_page.contains("next_cursor"));
        }
        request["filter"] = json::object();
        const auto filtered_page = httpPostResponse("/vector/search", request);
        ASSERT_EQ(filtered_page.result(), http::status::ok) << filtered_page.body();
        EXPECT_EQ(json::parse(filtered_page.body()), expected_page);
        request.erase("filter");
    }
}

TEST_F(HttpVectorApiTest, VectorSearch_DefaultsK) {
    // Search without k (should default to 10)
    json request = {
        {"vector", {0.0f, 0.0f, 1.0f}}
    };
    auto response = httpPost("/vector/search", request);

    ASSERT_TRUE(response.contains("k"));
    EXPECT_EQ(response["k"], 10); // Default value
    
    // Should return all 3 vectors since we only have 3 in total
    EXPECT_EQ(response["count"], 3);
}

TEST_F(HttpVectorApiTest, VectorSearch_ValidatesDimension) {
    // Wrong dimension (2D instead of 3D)
    json request = {
        {"vector", {1.0f, 0.0f}},
        {"k", 1}
    };
    auto response = httpPost("/vector/search", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
    if (response["message"].is_string()) {
        EXPECT_NE(response["message"].get<std::string>().find("dimension mismatch"), std::string::npos);
    } else {
        FAIL() << "Expected 'message' field to be a string";
    }
}

TEST_F(HttpVectorApiTest, VectorSearch_RequiresVectorField) {
    json request = {
        {"k", 5}
    };
    auto response = httpPost("/vector/search", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
    if (response["message"].is_string()) {
        EXPECT_NE(response["message"].get<std::string>().find("Missing required field: vector"), std::string::npos);
    } else {
        FAIL() << "Expected 'message' field to be a string";
    }
}

TEST_F(HttpVectorApiTest, VectorSearch_RejectsInvalidK) {
    json request = {
        {"vector", {1.0f, 0.0f, 0.0f}},
        {"k", 0}
    };
    auto response = httpPost("/vector/search", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
    if (response["message"].is_string()) {
        EXPECT_NE(response["message"].get<std::string>().find("k' must be greater than 0"), std::string::npos);
    } else {
        FAIL() << "Expected 'message' field to be a string";
    }
}

TEST_F(HttpVectorApiTest, VectorBatchInsertDoesNotUseGlobalFallback) {
    // Insert two additional docs via batch_insert with vector_field 'vec'
    json request = {
        {"vector_field", "embedding"},
        {"items", json::array({
            json{{"pk","doc4"},{"vector", {1.0f, 0.0f, 0.0f}}, {"fields", json{{"content","fourth"}}}},
            json{{"pk","doc5"},{"vector", {0.0f, 1.0f, 0.0f}}, {"fields", json{{"content","fifth"}}}}
        })}
    };
    auto resp = httpPost("/vector/batch_insert", request);
    ASSERT_TRUE(resp.contains("error"));
    EXPECT_TRUE(resp["error"].get<bool>());
    EXPECT_FALSE(vector_index_->getVectorByPk("doc4").has_value());
    EXPECT_FALSE(vector_index_->getVectorByPk("doc5").has_value());
}

TEST_F(HttpVectorApiTest, VectorBatchInsert_InvalidVectorField_ReturnsError) {
    json request = {
        {"vector_field", "../bad_field"},
        {"items", json::array({
            json{{"pk", "doc_bad"}, {"vector", {1.0f, 0.0f, 0.0f}}}
        })}
    };
    auto response = httpPost("/vector/batch_insert", request);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_EQ(response["error"], true);
    ASSERT_TRUE(response.contains("message"));
}

TEST_F(HttpVectorApiTest, VectorDeleteFailsClosedWithoutScopedWriter) {
    json delByPk = {{"pks", json::array({"doc2"})}};
    auto delResp1 = httpDelete("/vector/by-filter", delByPk);
    ASSERT_TRUE(delResp1.contains("error"));
    EXPECT_TRUE(delResp1["error"].get<bool>());
    EXPECT_TRUE(vector_index_->getVectorByPk("doc2").has_value());
}

TEST_F(HttpVectorApiTest, VectorSearch_CursorPagination_Works) {
    // Insert a few extras to ensure more than k results
    json batch = {
        {"vector_field", "embedding"},
        {"items", json::array({
            json{{"pk","p1"},{"vector", {1.0f, 0.0f, 0.0f}}},
            json{{"pk","p2"},{"vector", {1.0f, 0.0f, 0.0f}}},
            json{{"pk","p3"},{"vector", {1.0f, 0.0f, 0.0f}}}
        })}
    };
    (void)httpPost("/vector/batch_insert", batch);

    // Page 1
    json req1 = {
        {"vector", {1.0f, 0.0f, 0.0f}},
        {"k", 2},
        {"use_cursor", true}
    };
    auto r1 = httpPost("/vector/search", req1);
    ASSERT_TRUE(r1.contains("items"));
    ASSERT_TRUE(r1.contains("has_more"));
    auto items1 = r1["items"];
    ASSERT_EQ(items1.size(), 2);
    bool has_more = r1["has_more"].get<bool>();
    ASSERT_TRUE(r1.contains("next_cursor") || !has_more);
    if (!has_more) return; // nothing more to test

    // Page 2 using cursor
    std::string cursor = {};
    if (r1["next_cursor"].is_string()) {
        cursor = r1["next_cursor"].get<std::string>();
    } else {
        FAIL() << "Expected 'next_cursor' field to be a string";
    }
    json req2 = {
        {"vector", {1.0f, 0.0f, 0.0f}},
        {"k", 2},
        {"use_cursor", true},
        {"cursor", cursor}
    };
    auto r2 = httpPost("/vector/search", req2);
    ASSERT_TRUE(r2.contains("items"));
    auto items2 = r2["items"];
    ASSERT_GE(items2.size(), 1);
}

TEST_F(HttpVectorApiTest, VectorIndexStats_DOTMetric_NoNormalization) {
    // Create a new index with DOT metric to test HTTP API metric handling
    const auto db_path_dot = (db_path_.parent_path() / (db_path_.filename().string() + "_dot")).string();
    std::filesystem::remove_all(db_path_dot);
    
    themis::RocksDBWrapper::Config cfg;
    cfg.db_path = db_path_dot;
    cfg.memtable_size_mb = 64;
    cfg.block_cache_size_mb = 128;
    auto storage_dot = std::make_shared<themis::RocksDBWrapper>(cfg);
    ASSERT_TRUE(storage_dot->open());
    
    auto vector_index_dot = std::make_shared<themis::VectorIndexManager>(*storage_dot);
    auto st = vector_index_dot->init("docs_dot", 2, themis::VectorIndexManager::Metric::DOT, 16, 200, 64);
    ASSERT_TRUE(st.ok) << st.message;
    
    // Add vectors with different magnitudes (DOT does NOT normalize)
    themis::BaseEntity e1("doc1");
    e1.setField("embedding", std::vector<float>{1.0f, 0.0f});
    ASSERT_TRUE(vector_index_dot->addEntity(e1, "embedding").ok);
    
    themis::BaseEntity e2("doc2");
    e2.setField("embedding", std::vector<float>{10.0f, 0.0f}); // 10x magnitude
    ASSERT_TRUE(vector_index_dot->addEntity(e2, "embedding").ok);
    
    // Verify DOT metric configuration
    EXPECT_EQ(vector_index_dot->getMetric(), themis::VectorIndexManager::Metric::DOT);
    EXPECT_EQ(vector_index_dot->getVectorCount(), 2u);
    
    // Search with DOT - higher dot product = better (lower distance after negation)
    std::vector<float> query{1.0f, 0.0f};
    auto [search_st, results] = vector_index_dot->searchKnn(query, 2);
    ASSERT_TRUE(search_st.ok);
    ASSERT_EQ(results.size(), 2u);
    
    // doc2 should rank first (dot=10.0 > dot=1.0)
    EXPECT_EQ(results[0].pk, "doc2");
    EXPECT_EQ(results[1].pk, "doc1");
    
    // Distance should be negative dot product
    EXPECT_LT(results[0].distance, results[1].distance);
    
    storage_dot->close();
    std::filesystem::remove_all(db_path_dot);
}


// ============================================================
// Tests: POST /vector/index/incremental-reindex
// ============================================================

TEST_F(HttpVectorApiTest, IncrementalReindex_UnscopedEmptyIndexFailsClosed) {
    clearVectorIndex();

    // No vectors in the index
    auto response = httpPost("/vector/index/incremental-reindex", json::object());

    ASSERT_TRUE(response.contains("error"));
    EXPECT_TRUE(response["error"].get<bool>());
    EXPECT_NE(response["message"].get<std::string>().find(
                  "namespace ownership and generation"),
              std::string::npos);
}

TEST_F(HttpVectorApiTest, IncrementalReindex_UnscopedPopulatedIndexFailsClosed) {
    clearVectorIndex();

    // Insert three vectors via the API
    json batch = {
        {"vector_field", "embedding"},
        {"items", json::array({
            json{{"pk","ir1"}, {"vector", {1.0f, 0.0f, 0.0f}}},
            json{{"pk","ir2"}, {"vector", {0.0f, 1.0f, 0.0f}}},
            json{{"pk","ir3"}, {"vector", {0.0f, 0.0f, 1.0f}}}
        })}
    };
    auto ins = httpPost("/vector/batch_insert", batch);
    ASSERT_TRUE(ins.contains("error"));
    EXPECT_TRUE(ins["error"].get<bool>());

    auto response = httpPost("/vector/index/incremental-reindex", json::object());

    ASSERT_TRUE(response.contains("error"));
    EXPECT_TRUE(response["error"].get<bool>());
    EXPECT_NE(response["message"].get<std::string>().find(
                  "namespace ownership and generation"),
              std::string::npos);
}

TEST_F(HttpVectorApiTest, IncrementalReindex_UnscopedCustomThresholdFailsClosed) {
    json body = {
        {"rebuild_threshold", 0.50f}
    };
    auto response = httpPost("/vector/index/incremental-reindex", body);

    ASSERT_TRUE(response.contains("error"));
    EXPECT_TRUE(response["error"].get<bool>());
    EXPECT_NE(response["message"].get<std::string>().find(
                  "namespace ownership and generation"),
              std::string::npos);
}

TEST_F(HttpVectorApiTest, IncrementalReindex_InvalidJson_ReturnsBadRequest) {
    // Send malformed JSON directly through the beast HTTP layer
    namespace beast = boost::beast;
    namespace http  = beast::http;
    namespace net   = boost::asio;
    using tcp = net::ip::tcp;

    net::io_context ioc;
    tcp::socket sock(ioc);
    tcp::resolver resolver(ioc);
    auto eps = resolver.resolve("127.0.0.1", std::to_string(port_));
    net::connect(sock, eps);

    http::request<http::string_body> req(http::verb::post, "/vector/index/incremental-reindex", 11);
    req.set(http::field::host, "127.0.0.1");
    req.set(http::field::content_type, "application/json");
    req.body() = "{ this is not valid json }";
    req.prepare_payload();
    http::write(sock, req);

    beast::flat_buffer buf;
    http::response<http::string_body> res;
    http::read(sock, buf, res);

    EXPECT_EQ(res.result(), http::status::bad_request);
}
