#include <gtest/gtest.h>

#include "server/model_artifact_api_handler.h"
#include "storage/base_entity.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace {

namespace http = boost::beast::http;

class ModelArtifactApiHandlerTest : public ::testing::Test {
protected:
    void SetUp() override {
        static std::atomic<uint64_t> next_id{0};
        const auto id = next_id.fetch_add(1, std::memory_order_relaxed);
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("themis_model_artifact_api_" +
                     std::to_string(std::chrono::steady_clock::now()
                                        .time_since_epoch().count()) +
                     "_" + std::to_string(id))).string();

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_;
        config.enable_wal = true;
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());

        auth_ = std::make_shared<themis::AuthMiddleware>();
        addToken("writer-a", "writer-a", "tenant-a",
                 {"analytics:artifacts:read", "analytics:artifacts:write"});
        addToken("writer-b", "writer-b", "tenant-b",
                 {"analytics:artifacts:read", "analytics:artifacts:write"});
        addToken("reader-a", "reader-a", "tenant-a",
                 {"analytics:artifacts:read"});
        addToken("no-tenant", "no-tenant", "",
                 {"analytics:artifacts:read", "analytics:artifacts:write"});
        handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
            storage_, auth_, 4, 1);
    }

    void TearDown() override {
        handler_.reset();
        storage_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    void addToken(
        std::string token,
        std::string user_id,
        std::string tenant_id,
        std::unordered_set<std::string> scopes) {
        themis::AuthMiddleware::TokenConfig config;
        config.token = std::move(token);
        config.user_id = std::move(user_id);
        config.tenant_id = std::move(tenant_id);
        config.scopes = std::move(scopes);
        auth_->addToken(config);
    }

    http::request<http::string_body> makeRequest(
        http::verb method,
        const std::string& target,
        const std::string& token = {},
        std::string body = {}) const {
        http::request<http::string_body> request{method, target, 11};
        if (!token.empty()) {
            request.set(http::field::authorization, "Bearer " + token);
        }
        request.body() = std::move(body);
        request.prepare_payload();
        return request;
    }

    std::string db_path_;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    std::unique_ptr<themis::server::ModelArtifactApiHandler> handler_;
};

TEST_F(ModelArtifactApiHandlerTest, ProvidesTenantScopedBoundedImmutableCrud) {
    auto put = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", "data");
    put.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(put).result(), http::status::created);

    auto retry = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", "data");
    retry.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(retry).result(), http::status::ok);

    auto conflict = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", "diff");
    conflict.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(conflict).result(), http::status::conflict);

    auto read = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a");
    const auto read_response = handler_->handle(read);
    EXPECT_EQ(read_response.result(), http::status::ok);
    EXPECT_EQ(read_response.body(), "data");
    EXPECT_FALSE(read_response[http::field::etag].empty());
    EXPECT_EQ(read_response[http::field::cache_control], "no-store");

    auto spoofed_read = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts/automl/risk/v1", "writer-b");
    spoofed_read.set("X-Tenant-ID", "tenant-a");
    EXPECT_EQ(handler_->handle(spoofed_read).result(), http::status::not_found);

    auto list = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts?page_size=1", "reader-a");
    const auto list_response = handler_->handle(list);
    EXPECT_EQ(list_response.result(), http::status::ok);
    EXPECT_NE(list_response.body().find("\"model_id\":\"risk\""), std::string::npos);

    auto remove = makeRequest(
        http::verb::delete_, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a");
    EXPECT_EQ(handler_->handle(remove).result(), http::status::ok);
    EXPECT_EQ(handler_->handle(read).result(), http::status::gone);
    EXPECT_EQ(handler_->handle(remove).result(), http::status::ok);
}

TEST_F(ModelArtifactApiHandlerTest, RetainsTenantScopedCrudAndTombstoneAcrossRestart) {
    const std::string target = "/api/v1/ml/artifacts/automl/risk/v1";
    auto put = makeRequest(http::verb::put, target, "writer-a", "data");
    put.set(http::field::content_type, "application/octet-stream");
    ASSERT_EQ(handler_->handle(put).result(), http::status::created);

    auto reopen = [&] {
        handler_.reset();
        storage_.reset();
        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_;
        config.enable_wal = true;
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        if (!storage_->open()) {
            return false;
        }
        handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
            storage_, auth_, 4, 1);
        return true;
    };
    ASSERT_TRUE(reopen());

    EXPECT_EQ(handler_->handle(put).result(), http::status::ok);
    auto read_a = makeRequest(http::verb::get, target, "writer-a");
    auto read_b = makeRequest(http::verb::get, target, "writer-b");
    const auto read_response = handler_->handle(read_a);
    EXPECT_EQ(read_response.result(), http::status::ok);
    EXPECT_EQ(read_response.body(), "data");
    EXPECT_EQ(handler_->handle(read_b).result(), http::status::not_found);
    auto remove = makeRequest(http::verb::delete_, target, "writer-a");
    ASSERT_EQ(handler_->handle(remove).result(), http::status::ok);

    ASSERT_TRUE(reopen());

    EXPECT_EQ(handler_->handle(read_a).result(), http::status::gone);
    EXPECT_EQ(handler_->handle(read_b).result(), http::status::not_found);
    EXPECT_EQ(handler_->handle(put).result(), http::status::conflict);
    EXPECT_EQ(handler_->handle(remove).result(), http::status::ok);
}

TEST_F(ModelArtifactApiHandlerTest, FailsClosedAndRejectsUnsupportedBoundsAndMediaTypes) {
    auto unauthenticated = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts", {});
    EXPECT_EQ(handler_->handle(unauthenticated).result(), http::status::unauthorized);

    auto tenantless = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts", "no-tenant");
    tenantless.set("X-Tenant-ID", "tenant-a");
    EXPECT_EQ(handler_->handle(tenantless).result(), http::status::forbidden);

    auto read_only_write = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "reader-a", "data");
    read_only_write.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(read_only_write).result(), http::status::forbidden);

    auto oversized = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", "large");
    oversized.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(oversized).result(), http::status::payload_too_large);

    auto wrong_type = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", "data");
    wrong_type.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(wrong_type).result(), http::status::unsupported_media_type);

    auto page_too_large = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts?page_size=2", "reader-a");
    EXPECT_EQ(handler_->handle(page_too_large).result(), http::status::bad_request);
}

TEST_F(ModelArtifactApiHandlerTest, DistinguishesCorruptionAndLoweredStoredPayloadLimit) {
    const std::string target = "/api/v1/ml/artifacts/automl/risk/v1";
    auto put = makeRequest(http::verb::put, target, "writer-a", "data");
    put.set(http::field::content_type, "application/octet-stream");
    ASSERT_EQ(handler_->handle(put).result(), http::status::created);

    handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
        storage_, auth_, 3, 1);
    auto shorter = makeRequest(http::verb::put, target, "writer-a", "new");
    shorter.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(shorter).result(), http::status::payload_too_large);

    handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
        storage_, auth_, 4, 1);
    const std::string key = "_ml_model_artifacts:74656e616e742d61/6175746f6d6c/7269736b/7631";
    const auto bytes = storage_->get(key);
    ASSERT_TRUE(bytes);
    auto entity = themis::BaseEntity::deserialize(key, *bytes);
    entity.setField("payload", std::vector<uint8_t>{'b', 'a', 'd', '!'});
    ASSERT_TRUE(storage_->put(key, entity.serialize()));
    EXPECT_EQ(handler_->handle(shorter).result(), http::status::internal_server_error);
}

TEST_F(ModelArtifactApiHandlerTest, AcceptsEncodedCursorAndKeepsPaginationTenantScoped) {
    for (const auto* version : {"v1", "v2"}) {
        auto put = makeRequest(http::verb::put,
            std::string("/api/v1/ml/artifacts/forecast/sales/") + version,
            "writer-a", "data");
        put.set(http::field::content_type, "application/octet-stream");
        ASSERT_EQ(handler_->handle(put).result(), http::status::created);
    }

    auto first = makeRequest(http::verb::get, "/api/v1/ml/artifacts?page_size=1", "reader-a");
    const auto first_response = handler_->handle(first);
    ASSERT_EQ(first_response.result(), http::status::ok);
    const auto first_json = nlohmann::json::parse(first_response.body());
    ASSERT_EQ(first_json.at("artifacts").size(), 1U);
    ASSERT_EQ(first_json.at("artifacts")[0].at("version"), "v1");
    const auto cursor = first_json.at("next_cursor").get<std::string>();
    ASSERT_FALSE(cursor.empty());

    std::string encoded;
    constexpr char hex[] = "0123456789ABCDEF";
    for (const unsigned char ch : cursor) {
        encoded.push_back('%');
        encoded.push_back(hex[ch >> 4]);
        encoded.push_back(hex[ch & 0x0f]);
    }
    auto next = makeRequest(http::verb::get,
        "/api/v1/ml/artifacts?page_size=1&cursor=" + encoded, "reader-a");
    const auto next_response = handler_->handle(next);
    ASSERT_EQ(next_response.result(), http::status::ok);
    const auto next_json = nlohmann::json::parse(next_response.body());
    ASSERT_EQ(next_json.at("artifacts").size(), 1U);
    EXPECT_EQ(next_json.at("artifacts")[0].at("version"), "v2");
    EXPECT_TRUE(next_json.at("next_cursor").get<std::string>().empty());

    auto foreign = makeRequest(http::verb::get,
        "/api/v1/ml/artifacts?cursor=" + encoded, "writer-b");
    EXPECT_EQ(handler_->handle(foreign).result(), http::status::bad_request);
}

TEST_F(ModelArtifactApiHandlerTest, RejectsMalformedAndDuplicateEncodedQueryParameters) {
    for (const auto* query : {"cursor=%", "cursor=%2", "cursor=%GG",
                              "page_size=1&%70age_size=1"}) {
        auto request = makeRequest(http::verb::get,
            std::string("/api/v1/ml/artifacts?") + query, "reader-a");
        EXPECT_EQ(handler_->handle(request).result(), http::status::bad_request);
    }
}

} // namespace
