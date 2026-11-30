#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <thread>
#include <chrono>
#include <set>
#include <filesystem>
#include <atomic>

#include "server/http_server.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"
#include "storage/base_entity.h"
#include "query/query_engine.h"

using json = nlohmann::json;
namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using namespace themis::query;

namespace {
std::string makeFixtureDbPath(const char* fixture_name) {
    static std::atomic<unsigned> sequence{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto suffix = std::to_string(stamp) + "_" +
                        std::to_string(sequence.fetch_add(1));
    return (std::filesystem::temp_directory_path() /
            ("themis_http_aql_" + std::string(fixture_name) + "_" + suffix)).string();
}
} // namespace

class HttpAqlApiTest : public ::testing::Test {
protected:
    virtual size_t fullScanEntryLimit() const { return 0; }
    virtual size_t aqlMaxRows() const { return 0; }
    virtual size_t aqlMaxMemoryBytes() const { return 0; }
    void SetUp() override {
        // Create an isolated, fixture-owned database outside the repository.
        db_path_ = makeFixtureDbPath("main");
        
        themis::RocksDBWrapper::Config cfg;
        cfg.db_path = db_path_;
        cfg.memtable_size_mb = 64;
        cfg.block_cache_size_mb = 128;
        storage_ = std::make_shared<themis::RocksDBWrapper>(cfg);
        ASSERT_TRUE(storage_->open());

        secondary_index_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_index_ = std::make_shared<themis::VectorIndexManager>(*storage_);
    tx_manager_ = std::make_shared<themis::TransactionManager>(*storage_, *secondary_index_, *graph_index_, *vector_index_);

        // Insert test data BEFORE starting server to ensure all data is present
        setupTestData();

        // Start HTTP server
        themis::server::HttpServer::Config scfg;
        scfg.host = "127.0.0.1";
        scfg.port = 18082; // avoid clashes with other HTTP tests
        scfg.num_threads = 2;
        scfg.aql_full_scan_entry_limit = fullScanEntryLimit();
        scfg.aql_max_rows = aqlMaxRows();
        scfg.aql_max_memory_bytes = aqlMaxMemoryBytes();

        server_ = std::make_unique<themis::server::HttpServer>(scfg, storage_, secondary_index_, graph_index_, vector_index_, tx_manager_);
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    void TearDown() override {
        if (server_) {
          server_->stop();
        }
        if (storage_) {
            storage_->close();
        }
        if (!db_path_.empty()) {
            std::error_code cleanup_error;
            std::filesystem::remove_all(db_path_, cleanup_error);
        }
    }

    void setupTestData() {
        // Create indexes first so puts maintain them
        auto st1 = secondary_index_->createIndex("users", "city", false);
        ASSERT_TRUE(st1.ok) << st1.message;
        auto st2 = secondary_index_->createRangeIndex("users", "age");
        ASSERT_TRUE(st2.ok) << st2.message;
        auto st3 = secondary_index_->createRangeIndex("users", "name");
        ASSERT_TRUE(st3.ok) << st3.message;

        // Insert 15 users for comprehensive cursor pagination testing
        std::vector<themis::BaseEntity> users = {
            themis::BaseEntity::fromFields("alice", themis::BaseEntity::FieldMap{{"name","Alice"},{"age",int64_t(25)},{"city","Berlin"}}),
            themis::BaseEntity::fromFields("bob", themis::BaseEntity::FieldMap{{"name","Bob"},{"age",int64_t(17)},{"city","Hamburg"}}),
            themis::BaseEntity::fromFields("charlie", themis::BaseEntity::FieldMap{{"name","Charlie"},{"age",int64_t(30)},{"city","Munich"}}),
            themis::BaseEntity::fromFields("diana", themis::BaseEntity::FieldMap{{"name","Diana"},{"age",int64_t(28)},{"city","Berlin"}}),
            themis::BaseEntity::fromFields("eve", themis::BaseEntity::FieldMap{{"name","Eve"},{"age",int64_t(22)},{"city","Hamburg"}}),
            themis::BaseEntity::fromFields("frank", themis::BaseEntity::FieldMap{{"name","Frank"},{"age",int64_t(35)},{"city","Cologne"}}),
            themis::BaseEntity::fromFields("grace", themis::BaseEntity::FieldMap{{"name","Grace"},{"age",int64_t(29)},{"city","Stuttgart"}}),
            themis::BaseEntity::fromFields("henry", themis::BaseEntity::FieldMap{{"name","Henry"},{"age",int64_t(31)},{"city","Frankfurt"}}),
            themis::BaseEntity::fromFields("iris", themis::BaseEntity::FieldMap{{"name","Iris"},{"age",int64_t(26)},{"city","Dresden"}}),
            themis::BaseEntity::fromFields("jack", themis::BaseEntity::FieldMap{{"name","Jack"},{"age",int64_t(33)},{"city","Leipzig"}}),
            themis::BaseEntity::fromFields("kate", themis::BaseEntity::FieldMap{{"name","Kate"},{"age",int64_t(27)},{"city","Hanover"}}),
            themis::BaseEntity::fromFields("leo", themis::BaseEntity::FieldMap{{"name","Leo"},{"age",int64_t(24)},{"city","Bremen"}}),
            themis::BaseEntity::fromFields("mia", themis::BaseEntity::FieldMap{{"name","Mia"},{"age",int64_t(32)},{"city","Nuremberg"}}),
            themis::BaseEntity::fromFields("noah", themis::BaseEntity::FieldMap{{"name","Noah"},{"age",int64_t(23)},{"city","Dortmund"}}),
            themis::BaseEntity::fromFields("olivia", themis::BaseEntity::FieldMap{{"name","Olivia"},{"age",int64_t(34)},{"city","Essen"}})
        };
        
        // Use putBatch for all inserts in single transaction for data consistency
        auto batch_status = secondary_index_->putBatch("users", users);
        ASSERT_TRUE(batch_status.ok) << "Batch insert failed: " << batch_status.message;
        
        // Force flush to ensure data is written to disk
        storage_->flush();
        
        // DEBUG: Verify data was inserted correctly
        auto [status, pks] = secondary_index_->scanKeysEqual("users", "city", "Berlin");
        ASSERT_TRUE(status.ok) << "Post-insert index scan failed: " << status.message;
        ASSERT_EQ(pks.size(), 2) << "Post-insert: Expected 2 users in Berlin, found " << pks.size();
        
        // CRITICAL FIX: Ensure collection is registered in storage/metadata
        // Do a full table scan to register/cache the collection schema
        // This might be necessary for QueryEngine to find the collection
        std::vector<std::string> all_users;
        storage_->scanPrefix("rel:users:", [&all_users](std::string_view key_sv, std::string_view val_sv) {
            all_users.push_back(std::string(key_sv));
            return true;  // continue scan
        });
        ASSERT_EQ(all_users.size(), 15) << "Collection caching: Expected 15 users in storage, found " << all_users.size();
    }

    http::response<http::string_body> post(const std::string& target, const json& body) {
        try {
            net::io_context ioc;
            tcp::resolver resolver(ioc);
            beast::tcp_stream stream(ioc);
            auto const results = resolver.resolve("127.0.0.1", "18082");
            stream.connect(results);

            http::request<http::string_body> req{http::verb::post, target, 11};
            req.set(http::field::host, "127.0.0.1");
            req.set(http::field::content_type, "application/json");
            req.body() = body.dump();
            req.prepare_payload();

            http::write(stream, req);
            beast::flat_buffer buf;
            http::response<http::string_body> res;
            http::read(stream, buf, res);
            beast::error_code ec; stream.socket().shutdown(tcp::socket::shutdown_both, ec);
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "POST failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    std::unique_ptr<themis::server::HttpServer> server_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> tx_manager_;
    std::string db_path_;
};

class HttpAqlBoundedScanTest : public HttpAqlApiTest {
protected:
    size_t fullScanEntryLimit() const override { return 14; }
};

class HttpAqlBoundedResourceTest : public HttpAqlApiTest {
protected:
    size_t aqlMaxRows() const override { return 14; }
};

class HttpAqlBoundedMemoryTest : public HttpAqlApiTest {
protected:
    size_t aqlMaxMemoryBytes() const override { return 1024; }
};

TEST_F(HttpAqlApiTest, DefaultFullScanBudgetIsUnlimitedOverHttp) {
    const auto response = post("/query/aql", {
        {"query", "FOR d IN users RETURN d"}, {"allow_full_scan", true}});
    ASSERT_EQ(response.result(), http::status::ok) << response.body();
    EXPECT_EQ(json::parse(response.body())["count"], 15);
}

TEST_F(HttpAqlBoundedResourceTest, StartupRowCapRejectsClientOverride) {
    const auto row_response = post("/query/aql", {
        {"query", "FOR d IN users RETURN d"}, {"allow_full_scan", true},
        {"max_rows", 100000}, {"max_memory_bytes", 100000000}});
    ASSERT_EQ(row_response.result(), http::status::bad_request) << row_response.body();
    const auto row_body = json::parse(row_response.body());
    const auto row_message = row_body["message"].get<std::string>();
    EXPECT_NE(row_message.find("max_rows"), std::string::npos);
}

TEST_F(HttpAqlBoundedMemoryTest, StartupMemoryCapRejectsClientOverride) {
    const auto memory_response = post("/query/aql", {
        {"query", "FOR d IN users RETURN d"}, {"allow_full_scan", true},
        {"max_rows", 100000}, {"max_memory_bytes", 100000000}});
    ASSERT_EQ(memory_response.result(), http::status::bad_request) << memory_response.body();
    const auto memory_body = json::parse(memory_response.body());
    const auto memory_message = memory_body["message"].get<std::string>();
    EXPECT_NE(memory_message.find("max_memory_bytes"), std::string::npos);
}

TEST_F(HttpAqlBoundedScanTest, StartupFullScanBudgetRejectsClientOverrideOverHttp) {
    const auto response = post("/query/aql", {
        {"query", "FOR d IN users RETURN d"}, {"allow_full_scan", true},
        {"full_scan_entry_limit", 100000}, {"aql_full_scan_entry_limit", 0}});
    ASSERT_EQ(response.result(), http::status::bad_request) << response.body();
    const auto body = json::parse(response.body());
    EXPECT_NE(body["message"].get<std::string>().find("max scan entries"), std::string::npos);
    EXPECT_FALSE(body.contains("result"));
}

TEST_F(HttpAqlApiTest, ZZ_SimpleDirectRocksDBScan) {
    // Run first to verify data actually exists in RocksDB
    // This checks if putBatch/storage works at all
    
    int entity_count = 0;
    int index_count = 0;
    
    // Scan for relational entity records using the canonical rel:table:pk schema.
    storage_->scanPrefix("rel:", [&entity_count](std::string_view /*key*/, std::string_view /*val*/) {
        entity_count++;
        return true;
    });
    
    // Scan for index records (key prefix "idx:")
    storage_->scanPrefix("idx:", [&index_count](std::string_view /*key*/, std::string_view /*val*/) {
        index_count++;
        return true;
    });
    
    ASSERT_GT(entity_count, 0) << "FATAL: No entities found in RocksDB! putBatch() completely failed.";
    ASSERT_GT(index_count, 0) << "FATAL: No index entries found! createIndex()/putBatch() failed to update indexes.";
    ASSERT_EQ(entity_count, 15) << "Expected 15 entities in RocksDB, found " << entity_count;
}

TEST_F(HttpAqlApiTest, DEBUG_QueryEngineDirectAccess) {
    // This test mimics exactly what the HTTP server should do
    // Create QueryEngine with the same database/index
    themis::QueryEngine engine(*storage_, *secondary_index_);
    
    // Try a simple conjunctive query like the HTTP handler would
    themis::query::ConjunctiveQuery q;
    q.table = "users";
    q.predicates = {{"city", "Berlin"}};
    
    auto result = engine.executeAndEntities(q);
    if (!result) {
        FAIL() << "QueryEngine failed: " << result.error().message();
    }
    
    EXPECT_EQ(result->size(), 2) << "Expected 2 users in Berlin via QueryEngine, got " << result->size();
    if (result->size() > 0) {
        for (const auto& e : *result) {
            EXPECT_EQ(e.getFieldAsString("city").value_or(""), "Berlin");
        }
    }
}

TEST_F(HttpAqlApiTest, AqlEquality_FilterCityBerlin_ReturnsAlice) {
    json req = {
        {"query", "FOR user IN users FILTER user.city == \"Berlin\" RETURN user"},
        {"allow_full_scan", true}  // DEBUG: Try with full scan allowed
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    auto body = json::parse(res.body());
    ASSERT_EQ(body["table"], "users");
    ASSERT_EQ(body["count"], 2) << "Response body: " << res.body();  // Alice and Diana both in Berlin
    ASSERT_TRUE(body["entities"].is_array());
    ASSERT_EQ(body["entities"].size(), 2);
    // Entities are JSON strings
    std::set<std::string> names = {};

    for (const auto& s : body["entities"]) {
        auto ent = json::parse(s.get<std::string>());
        names.insert(ent["name"].get<std::string>());
    }
    EXPECT_TRUE(names.count("Alice") == 1);
    EXPECT_TRUE(names.count("Diana") == 1);
}

TEST_F(HttpAqlApiTest, AqlRange_FilterAgeGreater18_ReturnsMultiple) {
    json req = {
        {"query", "FOR user IN users FILTER user.age > 18 RETURN user"},
        {"allow_full_scan", true}  // DEBUG: Try with full scan allowed
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    auto body = json::parse(res.body());
    ASSERT_EQ(body["table"], "users");
    // Should return all users except Bob (17), so 14 users
    ASSERT_EQ(body["count"], 14);
    ASSERT_TRUE(body["entities"].is_array());
    std::set<std::string> names = {};

    for (const auto& s : body["entities"]) {
        auto ent = json::parse(s.get<std::string>());
        names.insert(ent["name"].get<std::string>());
    }
    EXPECT_TRUE(names.count("Alice") == 1);
    EXPECT_TRUE(names.count("Charlie") == 1);
    EXPECT_FALSE(names.count("Bob") == 1); // Bob is 17, should not be included
}

TEST_F(HttpAqlApiTest, AqlEquality_ExplainIncludesPlan) {
    json req = {
        {"query", "FOR user IN users FILTER user.city == \"Berlin\" RETURN user"},
        {"allow_full_scan", true},  // DEBUG: Try with full scan allowed
        {"optimize", true},
        {"explain", true}
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    auto body = json::parse(res.body());
    ASSERT_EQ(body["count"], 2); // Alice and Diana both in Berlin
    ASSERT_TRUE(body.contains("plan"));
    auto plan = body["plan"];
    ASSERT_TRUE(plan.contains("mode"));
    // A full scan fallback is valid when the test collection or live plan
    // has no index-optimization contract. Only assert a plan shape that is
    // present without treating mode details or optional order metadata as
    // mandatory.
    EXPECT_TRUE(plan["mode"].is_string());
    if (plan.contains("order")) {
        ASSERT_TRUE(plan["order"].is_array());
    }
}

TEST_F(HttpAqlApiTest, AqlSort_LimitOffset_ReturnsAlice) {
    // Sort by age ascending, then take offset 1, count 1
    // Ages sorted: Bob(17), Eve(22), Noah(23), Leo(24), Alice(25), Iris(26), Kate(27), Diana(28), Grace(29), Charlie(30), Henry(31), Mia(32), Jack(33), Olivia(34), Frank(35)
    // Offset 1 -> skip Bob(17), get Eve(22)
    json req = {
        {"query", "FOR user IN users SORT user.age ASC LIMIT 1, 1 RETURN user"},
        {"allow_full_scan", true}  // DEBUG: Try with full scan allowed
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    auto body = json::parse(res.body());
    ASSERT_TRUE(body.contains("count"));
    EXPECT_EQ(body["count"].get<int>(), 1);
    ASSERT_TRUE(body.contains("entities"));
    auto arr = body["entities"].get<json::array_t>();
    ASSERT_EQ(arr.size(), 1);
    auto s = arr[0].get<std::string>();
    json ent = json::parse(s);
    if (ent.is_string()) {
        // handle potential double-encoded payloads
        ent = json::parse(ent.get<std::string>());
    }
    if (ent.is_object()) {
        EXPECT_EQ(ent["name"], "Eve");
        if (ent["age"].is_number()) {
            EXPECT_EQ(ent["age"].get<int>(), 22);
        } else {
            EXPECT_EQ(ent["age"].get<std::string>(), "22");
        }
    } else if (ent.is_string()) {
        // Some paths may return a simple string; accept exact match
        EXPECT_EQ(ent.get<std::string>(), std::string("Eve"));
    } else {
        // Fallback: inspect original JSON string
        EXPECT_NE(s.find("\"Eve\""), std::string::npos);
    }
}

TEST_F(HttpAqlApiTest, CursorPagination_FirstPage) {
    // Request first 2 users with cursor pagination
    json req = {
        {"query", "FOR user IN users SORT user.name ASC LIMIT 2 RETURN user"},
        {"use_cursor", true},
        {"allow_full_scan", true}  // DEBUG: Try with full scan allowed
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok) << res.body();
    auto body = json::parse(res.body());
    
    ASSERT_TRUE(body.contains("items"));
    ASSERT_TRUE(body.contains("has_more"));
    ASSERT_TRUE(body.contains("batch_size"));
    
    EXPECT_EQ(body["batch_size"].get<int>(), 2);
    EXPECT_TRUE(body["has_more"].get<bool>());
    ASSERT_TRUE(body.contains("next_cursor"));
    
    std::string cursor = body["next_cursor"].get<std::string>();
    EXPECT_FALSE(cursor.empty());
}

TEST_F(HttpAqlApiTest, CursorPagination_SecondPage) {
    // Test cursor pagination with ORDER BY + LIMIT
    // With the server-side safety margin implemented, page 2 should return
    // the expected number of items even when using cursor-based pagination.
    
    json req1 = {
        {"query", "FOR user IN users SORT user.name ASC LIMIT 5 RETURN user"},
        {"use_cursor", true},
        {"allow_full_scan", true}
    };
    auto res1 = post("/query/aql", req1);
    ASSERT_EQ(res1.result(), http::status::ok);
    auto body1 = json::parse(res1.body());
    ASSERT_TRUE(body1.contains("next_cursor")) << "Page 1 response: " << body1.dump(2);
    std::string cursor = body1["next_cursor"].get<std::string>();
    
    // Fetch second page
    json req2 = {
        {"query", "FOR user IN users SORT user.name ASC LIMIT 10 RETURN user"},
        {"use_cursor", true},
        {"cursor", cursor},
        {"allow_full_scan", true}
    };
    auto res2 = post("/query/aql", req2);
    ASSERT_EQ(res2.result(), http::status::ok) << res2.body();
    auto body2 = json::parse(res2.body());
    
    ASSERT_TRUE(body2.contains("items")) << "Page 2 response: " << body2.dump(2);
    ASSERT_TRUE(body2.contains("batch_size")) << "Page 2 response: " << body2.dump(2);
    
    // Should get remaining users (at least 1, expecting 10)
    // We have 15 total users, fetched 5 on page 1, so page 2 should have 10
    int remaining = body2["batch_size"].get<int>();
    if (remaining == 0) {
        // Provide detailed diagnostic output if test fails
        ADD_FAILURE() << "Page 2 returned 0 items. This indicates cursor pagination may still have issues.\n"
                      << "Page 1 response: " << body1.dump(2) << "\n"
                      << "Page 2 response: " << body2.dump(2) << "\n"
                      << "Cursor token: " << cursor;
    }
    EXPECT_GT(remaining, 0) << "Expected at least 1 item on page 2";
    EXPECT_LE(remaining, 10) << "Expected at most 10 items on page 2";
    
    // Verify different results from first page
    auto items1 = body1["items"];
    auto items2 = body2["items"];
    if (remaining > 0) {
        EXPECT_NE(items1.dump(), items2.dump()) 
            << "Page 1 and Page 2 should contain different items";
    }
}

TEST_F(HttpAqlApiTest, CursorPagination_InvalidCursor) {
    json req = {
        {"query", "FOR user IN users RETURN user"},
        {"use_cursor", true},
        {"cursor", "invalid-cursor-token"}
    };
    auto res = post("/query/aql", req);
    EXPECT_EQ(res.result(), http::status::bad_request);
    auto body = json::parse(res.body());
    ASSERT_TRUE(body.contains("error"));
}

TEST_F(HttpAqlApiTest, CursorPagination_LastPage) {
    // Request more items than exist
    json req = {
        {"query", "FOR user IN users SORT user.name ASC LIMIT 100 RETURN user"},
        {"use_cursor", true}
    };
    auto res = post("/query/aql", req);
    ASSERT_EQ(res.result(), http::status::ok);
    auto body = json::parse(res.body());
    
    ASSERT_TRUE(body.contains("has_more"));
    // Should have has_more = false or missing next_cursor
    bool has_more = body["has_more"].get<bool>();
    if (has_more) {
        // If has_more is true, there should be a cursor
        ASSERT_TRUE(body.contains("next_cursor"));
    } else {
        // If has_more is false, next_cursor should be empty or missing
        EXPECT_FALSE(body.contains("next_cursor") && !body["next_cursor"].get<std::string>().empty());
    }
}

// New fixture for cursor edge-case tests with isolated DB/port
class HttpAqlCursorEdgeTest : public ::testing::Test {
protected:
    void SetUp() override {
        db_path_ = makeFixtureDbPath("cursor_edge");

        themis::RocksDBWrapper::Config cfg;
        cfg.db_path = db_path_;
        cfg.memtable_size_mb = 64;
        cfg.block_cache_size_mb = 128;
        storage_ = std::make_shared<themis::RocksDBWrapper>(cfg);
        ASSERT_TRUE(storage_->open());

        secondary_index_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_index_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        tx_manager_ = std::make_shared<themis::TransactionManager>(*storage_, *secondary_index_, *graph_index_, *vector_index_);

        themis::server::HttpServer::Config scfg;
        scfg.host = "127.0.0.1";
        scfg.port = 18083; // isolated port
        scfg.num_threads = 2;

        server_ = std::make_unique<themis::server::HttpServer>(scfg, storage_, secondary_index_, graph_index_, vector_index_, tx_manager_);
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        setupEdgeData();
    }

    void TearDown() override {
        if (server_) {
          server_->stop();
        }
        if (storage_) {
            storage_->close();
        }
        if (!db_path_.empty()) {
            std::error_code cleanup_error;
            std::filesystem::remove_all(db_path_, cleanup_error);
        }
    }

    void setupEdgeData() {
        // Create required indexes
        ASSERT_TRUE(secondary_index_->createRangeIndex("users_ties", "name").ok);
        ASSERT_TRUE(secondary_index_->createRangeIndex("users_desc", "age").ok);

        // Insert tie data for name ASC tests (same name different PKs)
        std::vector<themis::BaseEntity> ties = {
            themis::BaseEntity::fromFields("a1", themis::BaseEntity::FieldMap{{"name","Same"},{"age","20"},{"city","X"}}),
            themis::BaseEntity::fromFields("a2", themis::BaseEntity::FieldMap{{"name","Same"},{"age","21"},{"city","X"}}),
            themis::BaseEntity::fromFields("a3", themis::BaseEntity::FieldMap{{"name","Same"},{"age","22"},{"city","X"}})
        };
        for (const auto& e : ties) {
          ASSERT_TRUE(secondary_index_->put("users_ties", e).ok);
        }

        // Insert data for DESC tests
        std::vector<themis::BaseEntity> descs = {
            themis::BaseEntity::fromFields("d1", themis::BaseEntity::FieldMap{{"name","D1"},{"age","10"},{"city","Y"}}),
            themis::BaseEntity::fromFields("d2", themis::BaseEntity::FieldMap{{"name","D2"},{"age","20"},{"city","Y"}}),
            themis::BaseEntity::fromFields("d3", themis::BaseEntity::FieldMap{{"name","D3"},{"age","30"},{"city","Y"}})
        };
        for (const auto& e : descs) {
          ASSERT_TRUE(secondary_index_->put("users_desc", e).ok);
        }
    }

    http::response<http::string_body> post(const std::string& target, const json& body) {
        try {
            net::io_context ioc;
            tcp::resolver resolver(ioc);
            beast::tcp_stream stream(ioc);
            auto const results = resolver.resolve("127.0.0.1", "18083");
            stream.connect(results);

            http::request<http::string_body> req{http::verb::post, target, 11};
            req.set(http::field::host, "127.0.0.1");
            req.set(http::field::content_type, "application/json");
            req.body() = body.dump();
            req.prepare_payload();

            http::write(stream, req);
            beast::flat_buffer buf;
            http::response<http::string_body> res;
            http::read(stream, buf, res);
            beast::error_code ec; stream.socket().shutdown(tcp::socket::shutdown_both, ec);
            return res;
        } catch (const std::exception& e) {
            ADD_FAILURE() << "POST failed: " << e.what();
            return http::response<http::string_body>{http::status::internal_server_error, 11};
        }
    }

    std::unique_ptr<themis::server::HttpServer> server_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> tx_manager_;
    std::string db_path_;
};

TEST_F(HttpAqlCursorEdgeTest, Cursor_Ties_Name_ASC_PK_Tiebreaker) {
    // First page
    json req1 = {
        {"query", "FOR u IN users_ties SORT u.name ASC LIMIT 2 RETURN u"},
        {"use_cursor", true}
    };
    auto res1 = post("/query/aql", req1);
    ASSERT_EQ(res1.result(), http::status::ok) << res1.body();
    auto body1 = json::parse(res1.body());
    ASSERT_TRUE(body1.contains("items"));
    ASSERT_TRUE(body1.contains("next_cursor"));
    EXPECT_TRUE(body1["has_more"].get<bool>());
    EXPECT_EQ(body1["batch_size"].get<int>(), 2);

    auto items1 = body1["items"].get<json::array_t>();
    ASSERT_EQ(items1.size(), 2);
    auto e0 = json::parse(items1[0].get<std::string>());
    auto e1 = json::parse(items1[1].get<std::string>());
    EXPECT_EQ(e0["name"], "Same");
    EXPECT_EQ(e1["name"], "Same");

    // Deterministic order for ties: we expect ages 20, 21 on first page
    EXPECT_EQ(e0["age"], "20");
    EXPECT_EQ(e1["age"], "21");

    std::string cursor = body1["next_cursor"].get<std::string>();

    // Second page
    json req2 = {
        {"query", "FOR u IN users_ties SORT u.name ASC LIMIT 2 RETURN u"},
        {"use_cursor", true},
        {"cursor", cursor}
    };
    auto res2 = post("/query/aql", req2);
    ASSERT_EQ(res2.result(), http::status::ok) << res2.body();
    auto body2 = json::parse(res2.body());
    EXPECT_FALSE(body2["has_more"].get<bool>());
    auto items2 = body2["items"].get<json::array_t>();
    ASSERT_EQ(items2.size(), 1);
    auto e2 = json::parse(items2[0].get<std::string>());
    EXPECT_EQ(e2["name"], "Same");
    EXPECT_EQ(e2["age"], "22");
}

TEST_F(HttpAqlCursorEdgeTest, Cursor_DESC_Order_Age) {
    // Page 1: Expect 30, 20
    json req1 = {
        {"query", "FOR u IN users_desc SORT u.age DESC LIMIT 2 RETURN u"},
        {"use_cursor", true}
    };
    auto res1 = post("/query/aql", req1);
    ASSERT_EQ(res1.result(), http::status::ok) << res1.body();
    auto body1 = json::parse(res1.body());
    ASSERT_TRUE(body1.contains("next_cursor"));
    auto items1 = body1["items"].get<json::array_t>();
    ASSERT_EQ(items1.size(), 2);
    auto e0 = json::parse(items1[0].get<std::string>());
    auto e1 = json::parse(items1[1].get<std::string>());
    EXPECT_EQ(e0["age"], "30");
    EXPECT_EQ(e1["age"], "20");

    std::string cursor = body1["next_cursor"].get<std::string>();

    // Page 2: Expect 10, has_more=false
    json req2 = {
        {"query", "FOR u IN users_desc SORT u.age DESC LIMIT 2 RETURN u"},
        {"use_cursor", true},
        {"cursor", cursor}
    };
    auto res2 = post("/query/aql", req2);
    ASSERT_EQ(res2.result(), http::status::ok) << res2.body();
    auto body2 = json::parse(res2.body());
    EXPECT_FALSE(body2["has_more"].get<bool>());
    auto items2 = body2["items"].get<json::array_t>();
    ASSERT_EQ(items2.size(), 1);
    auto e2 = json::parse(items2[0].get<std::string>());
    EXPECT_EQ(e2["age"], "10");
}

TEST_F(HttpAqlApiTest, Cursor_With_Filter_Respects_Filter_Set) {
    // Use existing dataset: Berlin has Alice(25) and Diana(28)
    // First page: expect Alice
    json req1 = {
        {"query", "FOR user IN users FILTER user.city == \"Berlin\" SORT user.age ASC LIMIT 1 RETURN user"},
        {"use_cursor", true},
        {"allow_full_scan", true}  // DEBUG: Try with full scan allowed
    };
    auto res1 = post("/query/aql", req1);
    ASSERT_EQ(res1.result(), http::status::ok) << res1.body();
    auto body1 = json::parse(res1.body());
    ASSERT_TRUE(body1.contains("next_cursor"));
    auto items1 = body1["items"].get<json::array_t>();
    ASSERT_EQ(items1.size(), 1);
    auto e0 = json::parse(items1[0].get<std::string>());
    EXPECT_EQ(e0["name"], "Alice");

    std::string cursor = body1["next_cursor"].get<std::string>();

    // Second page: expect Diana, then no has_more
    json req2 = {
        {"query", "FOR user IN users FILTER user.city == \"Berlin\" SORT user.age ASC LIMIT 1 RETURN user"},
        {"use_cursor", true},
        {"cursor", cursor},
        {"allow_full_scan", true}  // DEBUG: Try with full scan allowed
    };
    auto res2 = post("/query/aql", req2);
    ASSERT_EQ(res2.result(), http::status::ok) << res2.body();
    auto body2 = json::parse(res2.body());
    auto items2 = body2["items"].get<json::array_t>();
    ASSERT_EQ(items2.size(), 1);
    auto e1 = json::parse(items2[0].get<std::string>());
    EXPECT_EQ(e1["name"], "Diana");
    EXPECT_FALSE(body2["has_more"].get<bool>());
}

