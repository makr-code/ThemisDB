#include <gtest/gtest.h>

#include "analytics/model_artifact_store.h"
#include "analytics/automl.h"
#include "analytics/forecasting.h"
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

std::string validAutoMLPayload(double offset = 0.0) {
    std::vector<themisdb::analytics::DataPoint> rows;
    for (int index = 0; index < 8; ++index) {
        themisdb::analytics::DataPoint row;
        row.set("x", static_cast<double>(index));
        row.set("target", offset + 2.0 * static_cast<double>(index));
        rows.push_back(std::move(row));
    }
    themisdb::analytics::AutoMLConfig config;
    config.target = "target";
    config.task = themisdb::analytics::AutoMLTask::REGRESSION;
    config.metric = themisdb::analytics::AutoMLMetric::R2;
    config.max_trials = 1;
    config.cv_folds = 2;
    config.feature_engineering = false;
    config.ensemble = false;
    config.algorithms = {themisdb::analytics::ModelAlgorithm::LINEAR_REGRESSION};
    themisdb::analytics::AutoML automl;
    return automl.trainRegressor(rows, config).serialize();
}

std::string validForecastPayload() {
    themisdb::analytics::TimeSeries series;
    for (int index = 0; index < 12; ++index) {
        series.push(
            1'700'000'000'000LL + static_cast<int64_t>(index) * 60'000,
            10.0 + static_cast<double>(index));
    }
    themisdb::analytics::ForecastModel model(
        themisdb::analytics::ForecastMethod::LINEAR_REGRESSION);
    model.fit(series);
    return model.serialize();
}

class CapturingAuditLogger final : public themis::utils::AuditLogger {
public:
    void logEvent(const nlohmann::json& event) override {
        events.push_back(event);
    }

    std::vector<nlohmann::json> events;
};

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
                 {"analytics:artifacts:read", "analytics:artifacts:write",
                  "analytics:artifacts:purge"});
        addToken("writer-b", "writer-b", "tenant-b",
                 {"analytics:artifacts:read", "analytics:artifacts:write",
                  "analytics:artifacts:purge"});
        addToken("reader-a", "reader-a", "tenant-a",
                 {"analytics:artifacts:read"});
        addToken("purge-only", "purge-only", "tenant-a",
                 {"analytics:artifacts:purge"});
        addToken("no-tenant", "no-tenant", "",
                 {"analytics:artifacts:read", "analytics:artifacts:write"});
        audit_ = std::make_shared<CapturingAuditLogger>();
        handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
            storage_, auth_, 1024 * 1024, 1, 1, audit_);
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
    std::shared_ptr<CapturingAuditLogger> audit_;
    std::unique_ptr<themis::server::ModelArtifactApiHandler> handler_;
};

TEST_F(ModelArtifactApiHandlerTest, ProvidesTenantScopedBoundedImmutableCrud) {
    const auto payload = validAutoMLPayload();
    auto put = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", payload);
    put.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(put).result(), http::status::created);

    auto retry = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a", payload);
    retry.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(retry).result(), http::status::ok);

    auto conflict = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a",
        validAutoMLPayload(1.0));
    conflict.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(conflict).result(), http::status::conflict);

    auto read = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a");
    const auto read_response = handler_->handle(read);
    EXPECT_EQ(read_response.result(), http::status::ok);
    EXPECT_EQ(read_response.body(), payload);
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
    const auto payload = validAutoMLPayload();
    auto put = makeRequest(http::verb::put, target, "writer-a", payload);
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
            storage_, auth_, 1024 * 1024, 1, 1, audit_);
        return true;
    };
    ASSERT_TRUE(reopen());

    EXPECT_EQ(handler_->handle(put).result(), http::status::ok);
    auto read_a = makeRequest(http::verb::get, target, "writer-a");
    auto read_b = makeRequest(http::verb::get, target, "writer-b");
    const auto read_response = handler_->handle(read_a);
    EXPECT_EQ(read_response.result(), http::status::ok);
    EXPECT_EQ(read_response.body(), payload);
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
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "reader-a",
        validAutoMLPayload());
    read_only_write.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(read_only_write).result(), http::status::forbidden);

    auto oversized = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a",
        std::string(1024 * 1024 + 1, 'x'));
    oversized.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(oversized).result(), http::status::payload_too_large);

    auto wrong_type = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a",
        validAutoMLPayload());
    wrong_type.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(wrong_type).result(), http::status::unsupported_media_type);

    auto page_too_large = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts?page_size=2", "reader-a");
    EXPECT_EQ(handler_->handle(page_too_large).result(), http::status::bad_request);
    EXPECT_THROW(
        themis::server::ModelArtifactApiHandler(storage_, auth_, 4, 1, 0),
        std::invalid_argument);
}

TEST_F(ModelArtifactApiHandlerTest, RejectsUnsupportedAndIncompatibleModelPayloads) {
    auto unsupported = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/onnx/risk/v1", "writer-a",
        validAutoMLPayload());
    unsupported.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(unsupported).result(),
              http::status::unprocessable_entity);

    auto malformed = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a",
        "not-a-model");
    malformed.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(malformed).result(),
              http::status::unprocessable_entity);

    auto cross_kind = makeRequest(
        http::verb::put, "/api/v1/ml/artifacts/forecast/risk/v1", "writer-a",
        validAutoMLPayload());
    cross_kind.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(cross_kind).result(),
              http::status::unprocessable_entity);

    const auto valid = makeRequest(
        http::verb::get, "/api/v1/ml/artifacts/automl/risk/v1", "writer-a");
    EXPECT_EQ(handler_->handle(valid).result(), http::status::not_found);
}

TEST_F(ModelArtifactApiHandlerTest, DistinguishesCorruptionAndLoweredStoredPayloadLimit) {
    const std::string target = "/api/v1/ml/artifacts/automl/risk/v1";
    const auto payload = validAutoMLPayload();
    auto put = makeRequest(http::verb::put, target, "writer-a", payload);
    put.set(http::field::content_type, "application/octet-stream");
    ASSERT_EQ(handler_->handle(put).result(), http::status::created);

    handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
        storage_, auth_, 3, 1, 1, audit_);
    auto shorter = makeRequest(http::verb::put, target, "writer-a", "new");
    shorter.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(shorter).result(), http::status::payload_too_large);

    handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
        storage_, auth_, 1024 * 1024, 1, 1, audit_);
    const std::string key = "_ml_model_artifacts:74656e616e742d61/6175746f6d6c/7269736b/7631";
    const auto bytes = storage_->get(key);
    ASSERT_TRUE(bytes);
    auto entity = themis::BaseEntity::deserialize(key, *bytes);
    entity.setField("payload", std::vector<uint8_t>{'b', 'a', 'd', '!'});
    ASSERT_TRUE(storage_->put(key, entity.serialize()));
    EXPECT_EQ(handler_->handle(shorter).result(), http::status::internal_server_error);
}

TEST_F(ModelArtifactApiHandlerTest, AcceptsEncodedCursorAndKeepsPaginationTenantScoped) {
    const auto payload = validForecastPayload();
    for (const auto* version : {"v1", "v2"}) {
        auto put = makeRequest(http::verb::put,
            std::string("/api/v1/ml/artifacts/forecast/sales/") + version,
            "writer-a", payload);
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

TEST_F(ModelArtifactApiHandlerTest, PurgesOnlyTombstonedRetentionElapsedArtifact) {
    themisdb::analytics::ModelArtifactStore store(storage_, 1024 * 1024, 1);
    const themisdb::analytics::ModelArtifactIdentity identity{
        "tenant-a", "automl", "risk", "v1"};
    ASSERT_EQ(store.put(identity, validAutoMLPayload()),
              themisdb::analytics::ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store.tombstone(identity),
              themisdb::analytics::ModelArtifactStore::TombstoneStatus::Tombstoned);

    auto purge_scope_only = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/automl/risk/v1/purge",
        "purge-only",
        R"({"minimum_retention_ms":1})");
    purge_scope_only.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(purge_scope_only).result(), http::status::forbidden);

    auto before = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/automl/risk/v1/purge",
        "writer-a",
        R"({})");
    before.set(http::field::content_type, "application/json");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const auto before_response = handler_->handle(before);
    ASSERT_EQ(before_response.result(), http::status::ok);

    EXPECT_EQ(store.get(identity, 4096).status,
              themisdb::analytics::ModelArtifactStore::ReadStatus::NotFound);
    ASSERT_EQ(audit_->events.size(), 1U);
    EXPECT_EQ(audit_->events[0].at("event_type"), "DATA_DELETE");
    EXPECT_EQ(audit_->events[0].at("details").at("operation"), "artifact_purge");
    EXPECT_EQ(audit_->events[0].at("details").at("correlation_id"), "unavailable");

    auto missing = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/automl/risk/missing/purge",
        "writer-a",
        R"({})");
    missing.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(missing).result(), http::status::not_found);
}

TEST_F(ModelArtifactApiHandlerTest, PurgeRequiresDedicatedScope) {
    themisdb::analytics::ModelArtifactStore store(storage_, 1024 * 1024, 1);
    const themisdb::analytics::ModelArtifactIdentity identity{
        "tenant-a", "automl", "risk", "v1"};
    ASSERT_EQ(store.put(identity, validAutoMLPayload()),
              themisdb::analytics::ModelArtifactStore::PutStatus::Stored);
    ASSERT_EQ(store.tombstone(identity),
              themisdb::analytics::ModelArtifactStore::TombstoneStatus::Tombstoned);

    addToken("writer-no-purge", "writer-no-purge", "tenant-a",
             {"analytics:artifacts:read", "analytics:artifacts:write"});
    auto denied = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/automl/risk/v1/purge",
        "writer-no-purge",
        R"({})");
    denied.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(denied).result(), http::status::forbidden);
}

TEST_F(ModelArtifactApiHandlerTest, PurgeRejectsClientRetentionOverride) {
    auto override = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/automl/risk/v1/purge",
        "writer-a",
        R"({"minimum_retention_ms":1})");
    override.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(override).result(), http::status::bad_request);
}

TEST_F(ModelArtifactApiHandlerTest, ListsTrustedTrainingRunsWithTenantScopedCursors) {
    themisdb::analytics::ModelArtifactStore store(storage_, 4096, 1);
    using CreateStatus = themisdb::analytics::ModelArtifactStore::TrainingRunCreateStatus;
    ASSERT_EQ(store.createTrainingRun(
        {"tenant-a", "run-a"}, {"sales", "revision-a"}), CreateStatus::Created);
    ASSERT_EQ(store.createTrainingRun(
        {"tenant-a", "run-b"}, {"sales", "revision-b"}), CreateStatus::Created);
    ASSERT_EQ(store.createTrainingRun(
        {"tenant-b", "run-a"}, {"orders", "revision-other-tenant"}), CreateStatus::Created);

    auto first = makeRequest(http::verb::get,
        "/api/v1/ml/artifacts/training-runs?page_size=1", "reader-a");
    const auto first_response = handler_->handle(first);
    ASSERT_EQ(first_response.result(), http::status::ok);
    const auto first_json = nlohmann::json::parse(first_response.body());
    ASSERT_EQ(first_json.at("runs").size(), 1U);
    EXPECT_EQ(first_json.at("runs")[0].at("run_id"), "run-a");
    EXPECT_EQ(first_json.at("runs")[0].at("dataset_revision_ref"), "revision-a");
    EXPECT_FALSE(first_json.at("runs")[0].at("dataset_revision_verified").get<bool>());
    EXPECT_EQ(first_json.at("runs")[0].at("status"), "QUEUED");
    const auto cursor = first_json.at("next_cursor").get<std::string>();
    ASSERT_FALSE(cursor.empty());

    std::string encoded_cursor;
    constexpr char hex[] = "0123456789ABCDEF";
    for (const unsigned char ch : cursor) {
        encoded_cursor.push_back('%');
        encoded_cursor.push_back(hex[ch >> 4]);
        encoded_cursor.push_back(hex[ch & 0x0f]);
    }
    auto next = makeRequest(http::verb::get,
        "/api/v1/ml/artifacts/training-runs?page_size=1&cursor=" + encoded_cursor,
        "reader-a");
    const auto next_response = handler_->handle(next);
    ASSERT_EQ(next_response.result(), http::status::ok);
    const auto next_json = nlohmann::json::parse(next_response.body());
    ASSERT_EQ(next_json.at("runs").size(), 1U);
    EXPECT_EQ(next_json.at("runs")[0].at("run_id"), "run-b");
    EXPECT_TRUE(next_json.at("next_cursor").get<std::string>().empty());

    auto other_tenant_cursor = makeRequest(http::verb::get,
        "/api/v1/ml/artifacts/training-runs?cursor=" + encoded_cursor, "writer-b");
    EXPECT_EQ(handler_->handle(other_tenant_cursor).result(), http::status::bad_request);

    auto oversized_page = makeRequest(http::verb::get,
        "/api/v1/ml/artifacts/training-runs?page_size=2", "reader-a");
    EXPECT_EQ(handler_->handle(oversized_page).result(), http::status::bad_request);

    auto create = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/training-runs",
        "writer-a",
        R"({"run_id":"http-run-1","dataset_collection":"sales","dataset_revision_ref":"opaque-1"})");
    create.set(http::field::content_type, "application/json");
    const auto created = handler_->handle(create);
    ASSERT_EQ(created.result(), http::status::created) << created.body();
    const auto created_json = nlohmann::json::parse(created.body());
    EXPECT_EQ(created_json.at("run_id").get<std::string>(), "http-run-1");
    EXPECT_FALSE(created_json.at("dataset_revision_verified").get<bool>());
    ASSERT_EQ(audit_->events.size(), 1U);
    EXPECT_EQ(audit_->events[0].at("event_type"), "DATA_WRITE");
    EXPECT_EQ(audit_->events[0].at("user_id"), "writer-a");
    EXPECT_EQ(audit_->events[0].at("details").at("operation"), "training_run_create");
    EXPECT_EQ(audit_->events[0].at("details").at("tenant_id"), "tenant-a");

    auto retry = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/training-runs",
        "writer-a",
        R"({"run_id":"http-run-1","dataset_collection":"sales","dataset_revision_ref":"opaque-1"})");
    retry.set(http::field::content_type, "application/json");
    const auto retried = handler_->handle(retry);
    ASSERT_EQ(retried.result(), http::status::ok) << retried.body();
    EXPECT_TRUE(nlohmann::json::parse(retried.body()).at("unchanged").get<bool>());
    EXPECT_EQ(audit_->events.size(), 1U);

    auto conflict = makeRequest(
        http::verb::post,
        "/api/v1/ml/artifacts/training-runs",
        "writer-a",
        R"({"run_id":"http-run-1","dataset_collection":"sales","dataset_revision_ref":"opaque-2"})");
    conflict.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(conflict).result(), http::status::conflict);
    EXPECT_EQ(audit_->events.size(), 1U);

    auto invalid_transition = makeRequest(
        http::verb::patch,
        "/api/v1/ml/artifacts/training-runs/http-run-1",
        "writer-a",
        R"({"expected_status":"QUEUED","status":"COMPLETED"})");
    invalid_transition.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(invalid_transition).result(), http::status::conflict);
    EXPECT_EQ(audit_->events.size(), 1U);

    auto transition = makeRequest(
        http::verb::patch,
        "/api/v1/ml/artifacts/training-runs/http-run-1",
        "writer-a",
        R"({"expected_status":"QUEUED","status":"RUNNING"})");
    transition.set(http::field::content_type, "application/json");
    const auto transitioned = handler_->handle(transition);
    ASSERT_EQ(transitioned.result(), http::status::ok) << transitioned.body();
    EXPECT_EQ(nlohmann::json::parse(transitioned.body()).at("status"), "RUNNING");
    ASSERT_EQ(audit_->events.size(), 2U);
    EXPECT_EQ(audit_->events[1].at("event_type"), "DATA_WRITE");
    EXPECT_EQ(audit_->events[1].at("details").at("operation"),
              "training_run_transition");
    EXPECT_EQ(audit_->events[1].at("details").at("from_status"), "QUEUED");
    EXPECT_EQ(audit_->events[1].at("details").at("to_status"), "RUNNING");

    auto stale_transition = makeRequest(
        http::verb::patch,
        "/api/v1/ml/artifacts/training-runs/http-run-1",
        "writer-a",
        R"({"expected_status":"QUEUED","status":"CANCELLED"})");
    stale_transition.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(stale_transition).result(), http::status::conflict);
    EXPECT_EQ(audit_->events.size(), 2U);
}

TEST_F(ModelArtifactApiHandlerTest, RejectsMalformedAndDuplicateEncodedQueryParameters) {
    for (const auto* query : {"cursor=%", "cursor=%2", "cursor=%GG",
                              "page_size=1&%70age_size=1"}) {
        auto request = makeRequest(http::verb::get,
            std::string("/api/v1/ml/artifacts?") + query, "reader-a");
        EXPECT_EQ(handler_->handle(request).result(), http::status::bad_request);
    }
}

TEST_F(ModelArtifactApiHandlerTest, PromotesAndReadsTenantScopedVersionAliases) {
    const std::string v1_path = "/api/v1/ml/artifacts/automl/risk/v1";
    const std::string v2_path = "/api/v1/ml/artifacts/automl/risk/v2";
    const std::string alias_path =
        "/api/v1/ml/artifacts/automl/risk/aliases/production";
    const auto old_payload = validAutoMLPayload();
    const auto new_payload = validAutoMLPayload(1.0);
    for (const auto& [path, payload] :
         std::vector<std::pair<std::string, std::string>>{
             {v1_path, old_payload}, {v2_path, new_payload}}) {
        auto put = makeRequest(http::verb::put, path, "writer-a", payload);
        put.set(http::field::content_type, "application/octet-stream");
        ASSERT_EQ(handler_->handle(put).result(), http::status::created);
    }

    auto create = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"v1","expected_version":null})");
    create.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(create).result(), http::status::ok);

    auto stale_same_target = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"v1","expected_version":"stale"})");
    stale_same_target.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(stale_same_target).result(), http::status::conflict);

    auto stale = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"v2","expected_version":"stale"})");
    stale.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(stale).result(), http::status::conflict);

    auto promote = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"v2","expected_version":"v1"})");
    promote.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(promote).result(), http::status::ok);

    auto read_only_promote = makeRequest(
        http::verb::put, alias_path, "reader-a",
        R"({"version":"v1","expected_version":"v2"})");
    read_only_promote.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(read_only_promote).result(), http::status::forbidden);

    auto read = makeRequest(http::verb::get, alias_path, "reader-a");
    auto response = handler_->handle(read);
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response.body(), new_payload);
    EXPECT_EQ(response[http::field::content_type], "application/octet-stream");
    EXPECT_EQ(response["X-Themis-Artifact-Version"], "v2");
    EXPECT_FALSE(response[http::field::etag].empty());

    auto foreign_read = makeRequest(http::verb::get, alias_path, "writer-b");
    EXPECT_EQ(handler_->handle(foreign_read).result(), http::status::not_found);

    handler_.reset();
    storage_.reset();
    themis::RocksDBWrapper::Config config;
    config.db_path = db_path_;
    config.enable_wal = true;
    storage_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(storage_->open());
    handler_ = std::make_unique<themis::server::ModelArtifactApiHandler>(
        storage_, auth_, 1024 * 1024, 1, 1, audit_);
    response = handler_->handle(read);
    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response.body(), new_payload);
    EXPECT_EQ(response["X-Themis-Artifact-Version"], "v2");

    auto remove = makeRequest(http::verb::delete_, v2_path, "writer-a");
    ASSERT_EQ(handler_->handle(remove).result(), http::status::ok);
    EXPECT_EQ(handler_->handle(read).result(), http::status::gone);

    ASSERT_EQ(audit_->events.size(), 5U);
    EXPECT_EQ(audit_->events[0].at("details").at("operation"), "artifact_publish");
    EXPECT_EQ(audit_->events[1].at("details").at("operation"), "artifact_publish");
    EXPECT_EQ(audit_->events[2].at("event_type"), "DATA_WRITE");
    EXPECT_EQ(audit_->events[2].at("details").at("operation"),
              "artifact_alias_promote");
    EXPECT_EQ(audit_->events[2].at("details").at("version"), "v1");
    EXPECT_EQ(audit_->events[3].at("details").at("operation"),
              "artifact_alias_promote");
    EXPECT_EQ(audit_->events[3].at("details").at("version"), "v2");
    EXPECT_EQ(audit_->events[4].at("event_type"), "DATA_DELETE");
    EXPECT_EQ(audit_->events[4].at("details").at("operation"),
              "artifact_tombstone");

    auto remove_again = makeRequest(http::verb::delete_, v2_path, "writer-a");
    ASSERT_EQ(handler_->handle(remove_again).result(), http::status::ok);
    EXPECT_EQ(audit_->events.size(), 5U);
}

TEST_F(ModelArtifactApiHandlerTest, RejectsMalformedAliasPromotionRequests) {
    const std::string alias_path =
        "/api/v1/ml/artifacts/automl/risk/aliases/production";
    auto wrong_type = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"v1","expected_version":null})");
    wrong_type.set(http::field::content_type, "application/octet-stream");
    EXPECT_EQ(handler_->handle(wrong_type).result(), http::status::unsupported_media_type);

    auto extra_field = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"v1","expected_version":null,"tenant_id":"tenant-a"})");
    extra_field.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(extra_field).result(), http::status::bad_request);

    auto invalid_version = makeRequest(
        http::verb::put, alias_path, "writer-a",
        R"({"version":"../v1","expected_version":null})");
    invalid_version.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(invalid_version).result(), http::status::bad_request);

    auto oversized = makeRequest(http::verb::put, alias_path, "writer-a",
        std::string(16 * 1024 + 1, ' '));
    oversized.set(http::field::content_type, "application/json");
    EXPECT_EQ(handler_->handle(oversized).result(), http::status::payload_too_large);

    auto query = makeRequest(
        http::verb::get, alias_path + "?version=v1", "reader-a");
    EXPECT_EQ(handler_->handle(query).result(), http::status::bad_request);
}

} // namespace
